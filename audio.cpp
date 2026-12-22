#include "audio.h"
#include "translations/i18n.h"
#include <QCache>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSet>
#include <QSocketNotifier>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <QtEndian>
#include <array>
#include <cmath>
#include <mutex>
#include <pipewire/extensions/metadata.h>
#include <pipewire/filter.h>
#include <pipewire/pipewire.h>
#include <vector>

namespace {
struct Clip {
  QByteArray samples;
  float peak = 1, rms = 1;
};
using Data = std::shared_ptr<Clip>;
// Keep the common uncompressed sample path independent of FFmpeg startup.
QByteArray pcm48(const QString &path) {
  QFile file(path);
  if (!file.open(QFile::ReadOnly) || file.size() > 32 * 1024 * 1024)
    return {};
  auto h = file.read(44);
  if (h.size() != 44 || !h.startsWith("RIFF") || h.mid(8, 8) != "WAVEfmt " ||
      h.mid(36, 4) != "data")
    return {};
  auto u16 = [&](int i) {
    return qFromLittleEndian<quint16>(h.constData() + i);
  };
  auto u32 = [&](int i) {
    return qFromLittleEndian<quint32>(h.constData() + i);
  };
  int channels = u16(22);
  if (u32(16) != 16 || u16(20) != 1 || (channels != 1 && channels != 2) ||
      u32(24) != 48000 || u16(34) != 16 || u32(40) != file.size() - 44)
    return {};
  auto bytes = file.readAll();
  const int frames = bytes.size() / (channels * 2);
  QByteArray samples(frames * 8, Qt::Uninitialized);
  auto dst = reinterpret_cast<float *>(samples.data());
  for (int i = 0; i < frames; i++) {
    auto ptr = bytes.constData() + i * channels * 2;
    float v = qFromLittleEndian<qint16>(ptr) / 32768.f;
    dst[i * 2] = channels == 1 ? v * .70710678f : v;
    dst[i * 2 + 1] = channels == 1
                         ? dst[i * 2]
                         : qFromLittleEndian<qint16>(ptr + 2) / 32768.f;
  }
  return samples;
}
Data decode(QString path) {
  auto clip = std::make_shared<Clip>();
  clip->samples = pcm48(path);
  if (clip->samples.isEmpty()) {
    QProcess ff;
    ff.start("ffmpeg", {"-nostdin", "-loglevel", "error", "-protocol_whitelist",
                        "file", "-threads", "2", "-i", path, "-map", "0:a:0",
                        "-ac", "2", "-ar", "48000", "-f", "f32le", "pipe:1"});
    if (!ff.waitForStarted())
      return {};
    QElapsedTimer timer;
    timer.start();
    while (ff.state() != QProcess::NotRunning) {
      ff.waitForReadyRead(2000);
      clip->samples += ff.readAllStandardOutput();
      if (clip->samples.size() > 256 * 1024 * 1024 || timer.elapsed() > 60000) {
        ff.kill();
        ff.waitForFinished();
        return {};
      }
    }
    if (ff.exitCode() || clip->samples.size() < 8)
      return {};
  }
  auto ptr = reinterpret_cast<float *>(clip->samples.data());
  float peak = .0001f;
  double power = 0;
  for (int i = 0; i < clip->samples.size() / 4; i++) {
    if (!std::isfinite(ptr[i]))
      ptr[i] = 0;
    peak = std::max(peak, std::abs(ptr[i]));
    power += ptr[i] * ptr[i];
  }
  clip->peak = peak;
  clip->rms = std::sqrt(power / (clip->samples.size() / 4) + 1e-12);
  return clip;
}
struct Track {
  Data clip;
  double frame = 0;
  float gain = 1;
  bool loop = false;
  int route = 0;
  QString key;
  float normalization = 1, envelope = 0;
  bool dynamic = false;
  bool running() const { return clip && frame < clip->samples.size() / 8; }
};
struct Device {
  QString name, kind;
};
struct Port {
  int node;
  QString name, channel, direction;
};
using Edge = QPair<int, int>;
float limit(float v) {
  float a = std::abs(v);
  return a <= .9f ? v : std::copysign(1.f - .01f / (a - .8f), v);
}
} // namespace
struct Audio::Impl : QObject {
  std::array<Track, 16> tracks;
  int last = 0, mode = 1;
  float voice = 1, fx = 1, monitor = 1;
  bool paused = false;
  float targetRms = .14f, boost = 1;
  bool block = false, dynamic = false, measuring = false;
  double sum = 0;
  quint64 samples = 0;
  int delay = 0, offset = 0, tail = 0;
  struct Frame {
    float l = 0, r = 0;
    bool block = false;
  };
  std::array<Frame, 48001> buffer{};
  std::atomic<int> overload{0};
  std::mutex m;
  std::atomic<float> meters[3]{};
  int generation = 0, pending = 0;
  QCache<QString, Data> cache{32 * 1024 * 1024};
  QString issue, graph;
  QString source, sink, target = qEnvironmentVariable("SPN_TARGET");
  pw_main_loop *mainloop = nullptr;
  pw_context *context = nullptr;
  pw_core *core = nullptr;
  pw_registry *registry = nullptr;
  pw_filter *filter = nullptr;
  QSocketNotifier *notifier = nullptr;
  pw_registry_events re{};
  pw_core_events ce{};
  pw_filter_events fe{};
  spa_hook rh{}, ch{}, fh{};
  QTimer update, reconnect;
  QHash<int, Device> nodes;
  QHash<int, Port> ports;
  QHash<int, Edge> links;
  QHash<Edge, pw_proxy *> owned;
  // There is one contribution per selected microphone. A client keeps
  // receiving its own physical signal; no cross-device voice routing.
  enum {
    SpeakL,
    SpeakR,
    VoiceL,
    VoiceR,
    InjectL,
    InjectR,
    InjectMono,
    FirstEnd
  };
  static constexpr int stride = FirstEnd - VoiceL;
  QStringList extra;
  struct Channel {
    QByteArray name;
    const char *channel;
    bool input;
    void *port = nullptr;
  };
  std::vector<Channel> channels;
  std::vector<float *> buffers;
  void process(spa_io_position *pos) {
    uint32_t n = pos->clock.duration;
    auto &out = buffers;
    const int countPorts = channels.size();
    for (int i = 0; i < countPorts; ++i)
      out[i] =
          static_cast<float *>(pw_filter_get_dsp_buffer(channels[i].port, n));
    std::unique_lock lock(m, std::try_to_lock);
    if (!lock) {
      for (int i = SpeakL; i < countPorts; ++i)
        if (!channels[i].input && out[i])
          std::fill_n(out[i], n, 0.f);
      return;
    }
    float peaks[3]{};
    const double delta = 48000.0 / std::max(1u, pos->clock.rate.denom);
    Track *live[16];
    int count = 0;
    if (!paused)
      for (auto &track : tracks)
        if (track.running())
          live[count++] = &track;
    if (measuring && out[VoiceL]) {
      for (uint32_t f = 0; f < n; f++) {
        float v = out[VoiceL][f];
        sum += v * v;
      }
      samples += n;
    }
    int hold = std::max(0, overload.load() - int(n));
    if (!count && voice == 1 && !tail) {
      // Silence routes without running the per-sample mixing and limiting path.
      for (int port = 0; port < countPorts; ++port) {
        if (!out[port])
          continue;
        if (!channels[port].input)
          std::fill_n(out[port], n, 0.f);
        else
          for (uint32_t f = 0; f < n; ++f)
            peaks[0] = std::max(peaks[0], std::abs(out[port][f]));
      }
      peaks[2] = peaks[0];
    } else
      for (uint32_t f = 0; f < n; f++) {
        float l = 0, r = 0, sendL = 0, sendR = 0;
        bool sending = false;
        for (int t = 0; t < count; t++) {
          auto &a = *live[t];
          int frames = a.clip->samples.size() / 8;
          if (a.frame >= frames)
            continue;
          auto ptr =
              reinterpret_cast<const float *>(a.clip->samples.constData());
          int i = a.frame, j = std::min(i + 1, frames - 1);
          float frac = a.frame - i;
          float left = std::lerp(ptr[i * 2], ptr[j * 2], frac);
          float right = std::lerp(ptr[i * 2 + 1], ptr[j * 2 + 1], frac);
          float scale = a.gain * a.normalization;
          if (a.dynamic) {
            float energy = .5f * (left * left + right * right);
            a.envelope +=
                (energy - a.envelope) * (energy > a.envelope ? .002f : .0001f);
            scale *=
                std::clamp(targetRms / std::sqrt(a.envelope * a.normalization *
                                                     a.normalization +
                                                 1e-8f),
                           .25f, 2.f);
          }
          int dest = a.route ? a.route : mode;
          if (dest & 1) {
            l += left * scale;
            r += right * scale;
          }
          if (dest & 2) {
            sendL += left * scale;
            sendR += right * scale;
            sending = true;
          }
          a.frame += delta;
          if (a.loop && a.frame >= frames)
            a.frame = std::fmod(a.frame, frames);
        }
        if (out[SpeakL])
          out[SpeakL][f] = limit(l * monitor);
        if (out[SpeakR])
          out[SpeakR][f] = limit(r * monitor);
        Frame sent{sendL * fx * boost, sendR * fx * boost,
                   block && sending && fx > 0};
        if (delay && !paused) {
          int index = offset++ % delay;
          if (offset >= delay)
            offset = 0;
          std::swap(sent, buffer[index]);
          if (sending)
            tail = delay;
          else if (tail > 0)
            --tail;
          else
            sent = {};
        }
        float el = sent.l, er = sent.r;
        float voiceGain = sent.block ? 0.f : voice;
        peaks[1] = std::max({peaks[1], std::abs(el), std::abs(er),
                             std::abs(l * monitor), std::abs(r * monitor)});
        if (peaks[1] > .90f)
          hold = 24000;
        for (int base = 0; base + VoiceL < countPorts; base += stride) {
          float vl = out[base + VoiceL] ? out[base + VoiceL][f] : 0;
          float vr = out[base + VoiceR] ? out[base + VoiceR][f] : vl;
          peaks[0] = std::max({peaks[0], std::abs(vl), std::abs(vr)});
          // Client input already receives the unmodified microphone. PipeWire
          // sums incoming links, so add only the difference, never a second
          // copy of voice.
          auto inject = [&](int port, float v, float e) {
            float mix =
                (voiceGain == 1 && e == 0) ? v : limit(v * voiceGain + e);
            if (std::abs(v * voiceGain + e) > .90f)
              hold = 24000;
            if (out[base + port])
              out[base + port][f] = mix - v;
            peaks[2] = std::max(peaks[2], std::abs(mix));
          };
          inject(InjectL, vl, el);
          inject(InjectR, vr, er);
          inject(InjectMono, vl, .5f * (el + er));
        }
      }
    overload = hold;
    for (int i = 0; i < 3; i++)
      meters[i] =
          std::max(peaks[i], meters[i].load() *
                                 float(std::exp(-double(n) * delta / 7500.)));
  }

  pw_metadata *metadata = nullptr;
  uint32_t metadataId = SPA_ID_INVALID;
  spa_hook metadataHook{};
  pw_metadata_events metadataEvents{};
  QString defaultSource, defaultSink;
  void clearMetadata() {
    if (metadata)
      pw_proxy_destroy(reinterpret_cast<pw_proxy *>(metadata));
    metadata = nullptr;
    metadataId = SPA_ID_INVALID;
    defaultSource.clear();
    defaultSink.clear();
  }
  QSet<int> activeOutputs;
  void route() {
    if (!filter || reconnect.isActive())
      return;
    int self = pw_filter_get_node_id(filter), mic = -1, speakers = -1;
    QHash<int, int> offsets;
    QStringList activeMics;
    for (auto [id, node] : nodes.asKeyValueRange()) {
      if (node.kind == "Audio/Source") {
        if (source.isEmpty()
                ? !defaultSource.isEmpty() && node.name == defaultSource
                : source == node.name)
          mic = id;
        else if (int i = extra.indexOf(node.name); i >= 0) {
          offsets.insert(id, (i + 1) * stride);
          activeMics.append(QString::number(id));
        }
      }
      if (node.kind == "Audio/Sink" &&
          (sink.isEmpty() ? !defaultSink.isEmpty() && node.name == defaultSink
                          : sink == node.name))
        speakers = id;
    }
    if (mic >= 0)
      offsets.insert(mic, 0);
    activeMics.prepend(mic < 0 ? L("нет") : QString::number(mic));
    std::vector<int> ids(channels.size(), -1);
    for (auto [id, p] : ports.asKeyValueRange())
      if (p.node == self)
        for (size_t i = 0; i < channels.size(); ++i)
          if (p.name == channels[i].name)
            ids[i] = id;
    QSet<int> used;
    QSet<int> routed;
    QSet<Edge> wants;
    auto add = [&](int a, int b) {
      if (a >= 0 && b >= 0)
        wants.insert({a, b});
    };
    int listeners = 0;
    for (auto [id, p] : ports.asKeyValueRange()) {
      if (p.node == speakers && p.direction == "in") {
        if (p.channel == "FR")
          add(ids[SpeakR], id);
        if (p.channel == "FL" || p.channel == "MONO")
          add(ids[SpeakL], id);
      }
      if (!offsets.contains(p.node) || p.direction != "out")
        continue;
      bool right = p.channel == "FR";
      if (!right && p.channel != "MONO" && p.channel != "FL")
        continue;
      int base = offsets.value(p.node);
      add(id, ids[base + (right ? VoiceR : VoiceL)]);
      for (auto edge : std::as_const(links)) {
        if (edge.first != id || !ports.contains(edge.second))
          continue;
        auto client = nodes.value(ports.value(edge.second).node);
        if (client.kind != "Stream/Input/Audio" ||
            (!target.isEmpty() && target != client.name))
          continue;
        // If a recording port explicitly combines microphones, avoid
        // injecting the same effect twice or cancelling unrelated voices.
        if (routed.contains(edge.second))
          continue;
        routed.insert(edge.second);
        int contribution =
            base +
            (right ? InjectR : (p.channel == "MONO" ? InjectMono : InjectL));
        used.insert(contribution);
        add(ids[contribution], edge.second);
        ++listeners;
      }
    }
    // A disconnected DSP port may return stale buffers when it is linked
    // again. Retire the graph whenever any contribution loses its last user.
    if (!(activeOutputs - used).isEmpty()) {
      start();
      return;
    }
    activeOutputs = used;
    for (auto edge : owned.keys())
      if (!wants.contains(edge))
        pw_proxy_destroy(owned.take(edge));
    for (auto edge : wants) {
      if (owned.contains(edge))
        continue;
      auto props = pw_properties_new(nullptr, nullptr);
      pw_properties_setf(props, PW_KEY_LINK_OUTPUT_PORT, "%d", edge.first);
      pw_properties_setf(props, PW_KEY_LINK_INPUT_PORT, "%d", edge.second);
      auto obj = static_cast<pw_proxy *>(
          pw_core_create_object(core, "link-factory", PW_TYPE_INTERFACE_Link,
                                PW_VERSION_LINK, &props->dict, 0));
      pw_properties_free(props);
      if (obj)
        owned.insert(edge, obj);
    }
    graph = QString(L("PipeWire · микрофон %1 · выход %2 · входов %3"))
                .arg(activeMics.join(", "),
                     speakers < 0 ? L("нет") : QString::number(speakers))
                .arg(listeners);
  }
  void closeGraph() {
    activeOutputs.clear();
    delete notifier;
    notifier = nullptr;
    update.stop();
    for (auto obj : std::as_const(owned))
      pw_proxy_destroy(obj);
    owned.clear();
    if (filter)
      pw_filter_destroy(filter);
    clearMetadata();
    if (registry)
      pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
    if (core)
      pw_core_disconnect(core);
    if (context)
      pw_context_destroy(context);
    if (mainloop) {
      pw_loop_leave(pw_main_loop_get_loop(mainloop));
      pw_main_loop_destroy(mainloop);
    }
    mainloop = nullptr;
    filter = nullptr;
    registry = nullptr;
    core = nullptr;
    context = nullptr;
    nodes.clear();
    ports.clear();
    links.clear();
  }
  void retry() {
    graph = L("PipeWire · переподключение");
    if (!reconnect.isActive())
      reconnect.start(1500);
  }
  void start() {
    closeGraph();
    mainloop = pw_main_loop_new(nullptr);
    if (!mainloop)
      return retry();
    auto loop = pw_main_loop_get_loop(mainloop);
    pw_loop_enter(loop);
    context = pw_context_new(loop, nullptr, 0);
    if (!context || !(core = pw_context_connect(context, nullptr, 0)))
      return retry();
    ce.version = PW_VERSION_CORE_EVENTS;
    ce.error = [](void *ptr, uint32_t id, int, int res, const char *message) {
      auto a = static_cast<Impl *>(ptr);
      if (res == -EPIPE || id == PW_ID_CORE)
        a->retry();
      else
        qWarning() << "Soundpad link:" << message;
    };
    pw_core_add_listener(core, &ch, &ce, this);
    registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
    if (!registry)
      return retry();
    re.version = PW_VERSION_REGISTRY_EVENTS;
    re.global = [](void *ptr, uint32_t id, uint32_t, const char *type, uint32_t,
                   const spa_dict *props) {
      if (!props)
        return;
      auto a = static_cast<Impl *>(ptr);
      auto get = [&](const char *key) {
        return QString::fromUtf8(spa_dict_lookup(props, key));
      };
      if (!strcmp(type, PW_TYPE_INTERFACE_Metadata) &&
          get("metadata.name") == "default" && !a->metadata) {
        a->metadata = static_cast<pw_metadata *>(
            pw_registry_bind(a->registry, id, type, PW_VERSION_METADATA, 0));
        if (!a->metadata)
          return;
        a->metadataId = id;
        a->metadataEvents.version = PW_VERSION_METADATA_EVENTS;
        a->metadataEvents.property = [](void *data, uint32_t subject,
                                        const char *key, const char *,
                                        const char *value) {
          if (subject != PW_ID_CORE)
            return 0;
          auto self = static_cast<Impl *>(data);
          auto name = QJsonDocument::fromJson(value ? value : "")
                          .object()["name"]
                          .toString();
          if (!key || !strcmp(key, "default.audio.source"))
            self->defaultSource = name;
          if (!key || !strcmp(key, "default.audio.sink"))
            self->defaultSink = name;
          self->update.start(5);
          return 0;
        };
        pw_metadata_add_listener(a->metadata, &a->metadataHook,
                                 &a->metadataEvents, a);
      } else if (!strcmp(type, PW_TYPE_INTERFACE_Node))
        a->nodes[id] = {get(PW_KEY_NODE_NAME), get(PW_KEY_MEDIA_CLASS)};
      else if (!strcmp(type, PW_TYPE_INTERFACE_Port))
        a->ports[id] = {get(PW_KEY_NODE_ID).toInt(), get(PW_KEY_PORT_NAME),
                        get("audio.channel"), get(PW_KEY_PORT_DIRECTION)};
      else if (!strcmp(type, PW_TYPE_INTERFACE_Link))
        a->links[id] = {get(PW_KEY_LINK_OUTPUT_PORT).toInt(),
                        get(PW_KEY_LINK_INPUT_PORT).toInt()};
      else
        return;
      a->update.start(5);
    };
    re.global_remove = [](void *ptr, uint32_t id) {
      auto a = static_cast<Impl *>(ptr);
      if (a->metadataId == id)
        a->clearMetadata();
      a->nodes.remove(id);
      a->ports.remove(id);
      if (a->links.contains(id)) {
        auto e = a->links.take(id);
        if (auto obj = a->owned.take(e))
          pw_proxy_destroy(obj);
      }
      a->update.start(5);
    };
    pw_registry_add_listener(registry, &rh, &re, this);
    filter = pw_filter_new(
        core, "Pulswyn",
        pw_properties_new(PW_KEY_NODE_NAME, "soundpad.native",
                          PW_KEY_MEDIA_CLASS, "Audio/Filter",
                          PW_KEY_NODE_AUTOCONNECT, "false",
                          PW_KEY_NODE_ALWAYS_PROCESS, "true", nullptr));
    if (!filter)
      return retry();
    fe.version = PW_VERSION_FILTER_EVENTS;
    fe.process = [](void *ptr, spa_io_position *position) {
      static_cast<Impl *>(ptr)->process(position);
    };
    pw_filter_add_listener(filter, &fh, &fe, this);
    channels = {{"speakers_FL", "FL", false}, {"speakers_FR", "FR", false}};
    for (int i = 0; i <= extra.size(); ++i) {
      auto prefix =
          i ? "device" + QByteArray::number(i + 1) + "_" : QByteArray();
      channels.push_back({prefix + "voice_FL", "FL", true});
      channels.push_back({prefix + "voice_FR", "FR", true});
      channels.push_back({prefix + "mic_FL", "FL", false});
      channels.push_back({prefix + "mic_FR", "FR", false});
      channels.push_back({prefix + "mic_MONO", "MONO", false});
    }
    buffers.resize(channels.size());
    for (auto &ch : channels) {
      ch.port = pw_filter_add_port(
          filter, ch.input ? PW_DIRECTION_INPUT : PW_DIRECTION_OUTPUT,
          PW_FILTER_PORT_FLAG_MAP_BUFFERS, 8,
          pw_properties_new(PW_KEY_FORMAT_DSP, "32 bit float mono audio",
                            PW_KEY_PORT_NAME, ch.name.constData(),
                            "audio.channel", ch.channel, nullptr),
          nullptr, 0);
      if (!ch.port)
        return retry();
    }
    if (pw_filter_connect(filter, PW_FILTER_FLAG_RT_PROCESS, nullptr, 0) < 0)
      return retry();
    notifier =
        new QSocketNotifier(pw_loop_get_fd(loop), QSocketNotifier::Read, this);
    connect(notifier, &QSocketNotifier::activated, this, [this, loop] {
      auto ret = pw_loop_iterate(loop, 0);
      if (ret < 0 && ret != -EINTR)
        retry();
    });
    pw_loop_iterate(loop, 0);
  }
  Impl() {
    pw_init(nullptr, nullptr);
    source = qEnvironmentVariable("SPN_SOURCE");
    sink = qEnvironmentVariable("SPN_SINK");
    update.setSingleShot(true);
    reconnect.setSingleShot(true);
    connect(&update, &QTimer::timeout, this, &Impl::route);
    connect(&reconnect, &QTimer::timeout, this, &Impl::start);
    start();
  }
  ~Impl() { closeGraph(); }
};
Audio::Audio() : d(new Impl) {}
Audio::~Audio() = default;
void Audio::devices(QString source, QString sink) {
  d->source = qEnvironmentVariable("SPN_SOURCE", source);
  d->sink = qEnvironmentVariable("SPN_SINK", sink);
  d->update.start(0);
}
void Audio::additionalSources(QStringList names) {
  if (qEnvironmentVariableIsSet("SPN_SOURCE"))
    names.clear();
  names.removeAll(QString());
  names.removeDuplicates();
  if (d->extra == names)
    return;
  d->extra = names;
  d->start();
}
void Audio::configure(int mode, float voice, float fx, float speakers) {
  std::lock_guard lock(d->m);
  if (d->mode != mode || fx == 0) {
    d->tail = 0;
    d->buffer.fill({});
  }
  d->mode = mode;
  d->voice = voice;
  d->fx = fx;
  d->monitor = speakers;
}
void Audio::play(QString path, float gain, bool overlap, bool loop,
                 bool normalize, int route, QString soundKey) {
  if (!overlap)
    stop();
  QFileInfo info(path);
  QString key = path + QString::number(info.lastModified().toMSecsSinceEpoch());
  d->issue.clear();
  d->pending++;
  auto ready = [this, gen = d->generation, gain, normalize, loop, route,
                soundKey](Data clip) {
    if (gen != d->generation)
      return;
    d->pending--;
    if (!clip) {
      d->issue = L("Ошибка декодирования или превышен лимит 256 МиБ");
      return;
    }
    Track previous;
    std::lock_guard lock(d->m);
    int idx = (d->last + 1) % d->tracks.size();
    for (int j = 0; j < 16; j++)
      if (!d->tracks[j].running()) {
        idx = j;
        break;
      }
    d->last = idx;
    previous = std::move(d->tracks[idx]);
    float norm =
        normalize ? std::min({8.f, .96f / clip->peak, d->targetRms / clip->rms})
                  : 1.f;
    d->tracks[idx] = {clip,
                      0,
                      gain,
                      loop,
                      route,
                      soundKey,
                      norm,
                      clip->rms * clip->rms,
                      normalize && d->dynamic};
    d->paused = false;
  };
  if (auto cached = d->cache.object(key))
    return ready(*cached);
  auto watcher = new QFutureWatcher<Data>(this);
  connect(watcher, &QFutureWatcher<Data>::finished, this,
          [this, watcher, key, ready] {
            auto clip = watcher->result();
            watcher->deleteLater();
            if (clip)
              d->cache.insert(key, new Data(clip), clip->samples.size());
            ready(clip);
          });
  watcher->setFuture(QtConcurrent::run(decode, path));
}
void Audio::stop() {
  d->generation++;
  d->pending = 0;
  std::array<Track, 16> old;
  std::lock_guard lock(d->m);
  old.swap(d->tracks);
  d->tail = d->offset = 0;
  if (d->delay)
    d->buffer.fill({});
  d->paused = false;
}
void Audio::pause() {
  std::lock_guard lock(d->m);
  d->paused = !d->paused;
}
bool Audio::active() {
  std::lock_guard lock(d->m);
  return d->tail || d->pending ||
         std::any_of(d->tracks.begin(), d->tracks.end(),
                     [](auto &v) { return v.running(); });
}
double Audio::position() {
  std::lock_guard lock(d->m);
  return d->tracks[d->last].frame / 48000.;
}
double Audio::duration() {
  std::lock_guard lock(d->m);
  auto &t = d->tracks[d->last];
  return t.clip ? t.clip->samples.size() / 384000. : 0;
}
void Audio::seek(double seconds) {
  std::lock_guard lock(d->m);
  auto &t = d->tracks[d->last];
  if (t.clip)
    t.frame =
        std::clamp(seconds * 48000., 0., double(t.clip->samples.size() / 8));
}
float Audio::level(int index) {
  return index >= 0 && index < 3 ? d->meters[index].load() : 0;
}
QString Audio::status() { return d->issue.isEmpty() ? d->graph : d->issue; }

void Audio::options(float db, bool block, int delayMs, float rmsDb,
                    bool dynamic) {
  std::lock_guard lock(d->m);
  d->boost = std::pow(10.f, std::clamp(db, -60.f, 200.f) / 20.f);
  d->block = block;
  d->dynamic = dynamic;
  d->targetRms = std::pow(10.f, std::clamp(rmsDb, -60.f, -3.f) / 20.f);
  int delay = std::clamp(delayMs, 0, 1000) * 48;
  if (delay != d->delay) {
    d->delay = delay;
    d->buffer.fill({});
    d->tail = d->offset = 0;
  }
}
void Audio::setGain(QString key, float gain) {
  std::lock_guard lock(d->m);
  for (auto &t : d->tracks)
    if (t.key == key)
      t.gain = gain;
}
void Audio::repeat(bool on) {
  std::lock_guard lock(d->m);
  d->tracks[d->last].loop = on;
}
void Audio::beginMeasure() {
  std::lock_guard lock(d->m);
  d->sum = 0;
  d->samples = 0;
  d->measuring = true;
}
double Audio::endMeasure() {
  std::lock_guard lock(d->m);
  d->measuring = false;
  return d->samples && d->sum > 0 ? 10 * std::log10(d->sum / d->samples) : -120;
}
bool Audio::limiting() { return d->overload > 0; }
bool Audio::paused() {
  std::lock_guard lock(d->m);
  return d->paused;
}
void Audio::setPaused(bool on) {
  std::lock_guard lock(d->m);
  d->paused = on;
}
int Audio::outputMask() {
  std::lock_guard lock(d->m);
  if (d->paused)
    return 0;
  int mask = d->tail ? 2 : 0;
  for (const auto &track : d->tracks)
    if (track.running())
      mask |= track.route ? track.route : d->mode;
  return mask;
}
