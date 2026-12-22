#include "../audio.h"
#include <QCoreApplication>
#include <QProcess>
#include <QTimer>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <pipewire/filter.h>
#include <pipewire/pipewire.h>

struct Node {
  pw_filter *filter{};
  void *port{};
  pw_filter_events events{};
  double tone = 0;
  std::array<float, 48000 * 10> data{};
  unsigned used = 0;
  uint64_t endFrame = 0;
  void start(pw_loop *loop, const char *name, const char *type, double hz = 0) {
    tone = hz;
    events.version = PW_VERSION_FILTER_EVENTS;
    events.process = [](void *o, spa_io_position *p) {
      auto &s = *static_cast<Node *>(o);
      auto n = p->clock.duration;
      float *buffer = (float *)pw_filter_get_dsp_buffer(s.port, n);
      if (!buffer)
        return;
      // A missed callback must leave a gap in the capture. Concatenating
      // the buffers would move one channel ahead by an entire quantum.
      auto position = p->clock.position;
      if (s.endFrame && position > s.endFrame) {
        auto gap = position - s.endFrame;
        if (gap >= s.data.size())
          s.used = 0;
        else
          for (uint64_t i = 0; i < gap; ++i)
            s.data[s.used++ % s.data.size()] = 0;
      } else if (position < s.endFrame) {
        s.used = 0;
      }
      s.endFrame = position + n;
      for (unsigned i = 0; i < n; i++) {
        if (s.tone)
          buffer[i] =
              .07 * sin(2 * M_PI * s.tone * (p->clock.position + i) / 48000.);
        s.data[s.used++ % s.data.size()] = buffer[i];
      }
    };
    filter = pw_filter_new_simple(
        loop, name,
        pw_properties_new("node.name", name, "media.class", type,
                          "node.always-process", "true", "node.autoconnect",
                          "false", nullptr),
        &events, this);
    port = pw_filter_add_port(
        filter, hz ? PW_DIRECTION_OUTPUT : PW_DIRECTION_INPUT,
        PW_FILTER_PORT_FLAG_MAP_BUFFERS, 8,
        pw_properties_new(
            "port.name", "signal", "format.dsp", "32 bit float mono audio",
            "audio.channel",
            !strcmp(name, "speaker") || hz == 2100 ? "FL" : "MONO", nullptr),
        nullptr, 0);
    if (pw_filter_connect(filter, PW_FILTER_FLAG_RT_PROCESS, nullptr, 0) < 0)
      abort();
  }
  void save(const char *path) {
    FILE *f = fopen(path, "wb");
    for (unsigned i = used > data.size() ? used - data.size() : 0; i < used;
         ++i)
      fwrite(&data[i % data.size()], 4, 1, f);
    fclose(f);
  }
};
Node mic, sys, client, speaker;
int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  if (argc != 3 ||
      !qEnvironmentVariable("PIPEWIRE_REMOTE").startsWith("spn-sandbox-"))
    return 1;
  pw_init(nullptr, nullptr);
  auto t = pw_thread_loop_new("test", nullptr);
  auto loop = pw_thread_loop_get_loop(t);
  mic.start(loop, "voice", "Audio/Source", 440);
  sys.start(loop, "system", "Stream/Output/Audio", 2100);
  speaker.start(loop, "speaker", "Audio/Sink");
  pw_thread_loop_start(t);
  Audio audio;
  audio.devices("voice", "speaker");
  int scenario=atoi(argv[1]);
  audio.configure(scenario<=3?scenario:3, .5,.5,.5);
  if(scenario==4)audio.options(6.0206f,false,0,-17.1,false);
  if(scenario==5)audio.options(200,false,0,-17.1,false);
  if(scenario==6)audio.options(0,true,0,-17.1,false);
  if(scenario==7)audio.options(0,false,100,-17.1,false);
  QTimer::singleShot(350, [=] {
    pw_thread_loop_lock(t);
    client.start(loop, "listener", "Stream/Input/Audio");
    pw_thread_loop_unlock(t);
  });
  QTimer::singleShot(650, [&] {
    if (QProcess::execute("pw-link", {"voice:signal", "listener:signal"}) ||
        QProcess::execute("pw-link", {"system:signal", "speaker:signal"}))
      exit(1);
    QTimer::singleShot(500, [&] {
      QProcess::execute("pw-link", {"-l"});
      fprintf(stderr, "%s", qPrintable(audio.status()));
      audio.beginMeasure();audio.play(argv[2], 1, false, false, false,scenario==8?1:0);
    });
  });
  QTimer watch;
  QObject::connect(&watch, &QTimer::timeout, [&] {
    if (audio.position() > 0) {
      watch.stop();
      QTimer::singleShot(2270, Qt::PreciseTimer, &app, &QCoreApplication::quit);
    }
  });
  watch.start(25);
  QTimer::singleShot(70000, &app, &QCoreApplication::quit);
  app.exec();
  fprintf(stderr, "position %.2f", audio.position());
  double rms=audio.endMeasure();
  fprintf(stderr," voice=%.3f dBFS\n",rms);
  if(rms < -27||rms> -25)return 2;
  pw_thread_loop_stop(t);
  for (auto n : {&mic, &sys, &speaker, &client})
    pw_filter_destroy(n->filter);
  // The graph may stop between callbacks. Compare the same clock interval.
  const auto end = std::min(client.endFrame,speaker.endFrame);
  for(auto node:{&client,&speaker}){
    if(node->endFrame-end>node->used)return 3;
    node->used-=node->endFrame-end;
  }
  client.save("mic.raw");
  speaker.save("speaker.raw");
  pw_thread_loop_destroy(t);
}
