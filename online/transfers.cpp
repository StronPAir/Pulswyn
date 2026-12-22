#include "transfers.h"
#include "catalog.h"
#include "providers.h"
#include <QAudioDevice>
#include <QAudioSink>
#include <QMediaDevices>
#include <QtConcurrent/QtConcurrentRun>

namespace {
using Row = QJsonObject;
constexpr qint64 maxBytes = 64LL * 1024 * 1024;
QString key(Row r) {
  return r["source"].toString() + ":" + r["id"].toVariant().toString();
}
QString hash(QByteArray data) {
  return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
}
QString digest(QString path) {
  QFile f(path);
  QCryptographicHash h(QCryptographicHash::Sha256);
  if (!f.open(QIODevice::ReadOnly) || !h.addData(&f))
    return {};
  return h.result().toHex();
}
struct AudioInfo {
  QString extension, sha, duplicate;
  QByteArray peaks;
  double seconds = 0;
};
AudioInfo inspect(QString path, QList<Row> library, bool preview) {
  // Only standalone audio containers. Deny playlist and external-resource
  // demuxers.
  const QStringList input = {
      "-v",
      "error",
      "-protocol_whitelist",
      "file",
      "-format_whitelist",
      "wav,ogg,mp3,flac,aiff,aac,mov,mp4,m4a,3gp,3g2,mj2,matroska,webm",
      "-i",
      path};
  QProcess p;
  auto run = [&](QString program, QStringList args) {
    p.start(program, args);
    if (!p.waitForFinished(30000)) {
      p.kill();
      p.waitForFinished();
      return false;
    }
    return p.exitStatus() == QProcess::NormalExit && !p.exitCode();
  };
  if (!run("ffprobe",
           input + QStringList{"-select_streams", "a:0", "-show_entries",
                               "format=format_name,duration:stream=codec_name",
                               "-of", "json"}))
    return {};
  auto obj = QJsonDocument::fromJson(p.readAllStandardOutput()).object();
  auto fmt = obj["format"].toObject();
  AudioInfo info;
  info.seconds = fmt["duration"].toString().toDouble();
  info.extension = fmt["format_name"].toString().section(',', 0, 0);
  if (info.extension == "mov")
    info.extension = "m4a";
  if (info.extension == "matroska")
    info.extension = "webm";
  if (!QStringList{"wav", "mp3", "flac", "ogg", "aac", "aiff", "webm", "m4a"}
           .contains(info.extension) ||
      obj["streams"].toArray().isEmpty() || !std::isfinite(info.seconds) ||
      info.seconds <= 0 || info.seconds > 690)
    return {};
  // Reuse the validation pass. A mono 8 kHz envelope costs at most 5.6 MB.
  QStringList output =
      preview ? QStringList{"-ac", "1", "-ar", "8000", "-f", "u8", "pipe:1"}
              : QStringList{"-progress", "pipe:1", "-f", "null", "-"};
  if (!run("ffmpeg",
           QStringList{"-nostdin", "-xerror", "-threads", "1"} + input +
               QStringList{"-map", "0:a:0", "-vn", "-t", "691"} + output))
    return {};
  auto stats = p.readAllStandardOutput();
  if (preview) {
    if (stats.isEmpty() || stats.size() > 690 * 8000)
      return {};
    int bins = qMin<qsizetype>(512, stats.size());
    info.peaks.resize(bins);
    for (int i = 0; i < bins; ++i) {
      int peak = 0;
      for (int j = i * stats.size() / bins; j < (i + 1) * stats.size() / bins;
           ++j)
        peak = qMax(peak, qAbs(int(uchar(stats[j])) - 128));
      info.peaks[i] = qMin(127, peak);
    }
  } else if (!QRegularExpression("out_time_us=[1-9]")
                  .match(QString::fromLatin1(stats))
                  .hasMatch())
    return {};
  info.sha = digest(path);
  if (info.sha.isEmpty())
    return {};
  auto size = QFileInfo(path).size();
  for (const Row &r : library) {
    auto local = r["path"].toString();
    QFileInfo file(local);
    if (!file.isFile() || file.size() != size)
      continue;
    if (digest(local) == info.sha) {
      info.duplicate = local;
      break;
    }
  }
  return info;
}
QString clean(QString s) {
  s = s.normalized(QString::NormalizationForm_C)
          .replace(QRegularExpression("[^\\p{L}\\p{N} _()-]"), "_")
          .simplified()
          .left(54);
  return s.isEmpty() ? "sound" : s;
}
} // namespace
struct Transfers::Job {
  // Decode only the bytes accepted by the existing HTTPS transfer.
  // Never give a remote URL or filesystem access to the stream decoder.
  struct Stream {
    QProcess decoder;
    QTimer tick;
    std::unique_ptr<QAudioSink> sink;
    QIODevice *device = nullptr;
    qint64 written = 0;
    ~Stream() {
      tick.stop();
      if (sink)
        sink->reset();
      if (decoder.state() != QProcess::NotRunning) {
        decoder.kill();
        decoder.waitForFinished(1000);
      }
    }
    qint64 position() const {
      return sink ? qMin(written / 192, sink->processedUSecs() / 1000) : 0;
    }
  };
  std::unique_ptr<Stream> stream;
  int pendingSeek = -1;
  Row row;
  QString folder, category, display, path, error, cached;
  bool preview = false, started = false, done = false, paused = false;
  int redirects = 0, percent = 0;
  qint64 total = -1, received = 0;
  QByteArray etag;
  QElapsedTimer clock;
  QPointer<QNetworkReply> reply;
  std::shared_ptr<QTemporaryFile> file;
  QTreeWidgetItem *item = nullptr;
};
Transfers::Transfers(Catalog *c, QNetworkAccessManager *transport)
    : QDialog(c), catalog(c),
      net(transport ? transport : new QNetworkAccessManager(this)) {
  setWindowTitle(tr("Загрузки"));
  resize(800, 460);
  cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
          "/previews";
  auto box = new QVBoxLayout(this);
  auto options = new QFormLayout;
  category = new QComboBox;
  category->setEditable(true);
  category->setCurrentText(prefs.value("online/category").toString());
  connect(category, &QComboBox::currentTextChanged, this,
          [this](QString text) { prefs.setValue("online/category", text); });
  options->addRow(tr("Категория для новых звуков"), category);
  auto folder = new QHBoxLayout;
  location = new QLineEdit(
      prefs
          .value("online/path", QStandardPaths::writableLocation(
                                    QStandardPaths::AppDataLocation) +
                                    "/Online")
          .toString());
  location->setReadOnly(true);
  folder->addWidget(location);
  auto choose = new QPushButton(tr("Выбрать…"));
  folder->addWidget(choose);
  connect(choose, &QPushButton::clicked, this, [this] {
    auto dir = QFileDialog::getExistingDirectory(this, tr("Папка загрузок"),
                                                 location->text());
    if (!dir.isEmpty()) {
      location->setText(dir);
      prefs.setValue("online/path", dir);
    }
  });
  options->addRow(tr("Папка"), folder);
  limit = new QSpinBox;
  limit->setRange(1, 4);
  limit->setValue(prefs.value("online/parallel", 2).toInt());
  connect(limit, &QSpinBox::valueChanged, this, [this](int n) {
    prefs.setValue("online/parallel", n);
    pump();
  });
  options->addRow(tr("Одновременные загрузки"), limit);
  box->addLayout(options);
  list = new QTreeWidget;
  list->setRootIsDecorated(false);
  list->setHeaderLabels({tr("Название"), tr("Источник"), tr("Состояние")});
  list->header()->resizeSection(0, 240);
  list->header()->resizeSection(1, 110);
  box->addWidget(list, 1);
  overall = new QProgressBar;
  box->addWidget(overall);
  auto bar = new QHBoxLayout;
  box->addLayout(bar);
  for (auto pair :
       QList<QPair<QString, QString>>{{"pause", tr("Пауза / продолжить")},
                                      {"cancel", tr("Отмена")},
                                      {"retry", tr("Повторить")},
                                      {"folder", tr("Папка")},
                                      {"more", tr("Ещё…")}}) {
    auto b = new QPushButton(pair.second);
    bar->addWidget(b);
    connect(b, &QPushButton::clicked, this,
            [this, k = pair.first] { action(k); });
  }
  connect(list, &QTreeWidget::itemDoubleClicked, this,
          [this] { action("go"); });
  for (auto v :
       QJsonDocument::fromJson(prefs.value("online/downloads").toByteArray())
           .array())
    addHistory(v.toObject());
  connect(c, &Catalog::clearDownloads, this, [this] { action("clear"); });
  connect(c, &Catalog::showDownloads, this, &Transfers::showManager);
  connect(c, &Catalog::download, this, [this](Row row) { enqueue(row); });
  connect(c, &Catalog::preview, this, [this](Row row) { enqueue(row, true); });
  connect(c, &Catalog::stopPreview, this, &Transfers::stop);
  connect(c, &Catalog::pausePreview, this, [this] {
    if (audition && audition->stream) {
      auto &stream = *audition->stream;
      audition->paused = !audition->paused;
      if (stream.sink) {
        if (audition->paused)
          stream.sink->suspend();
        else
          stream.sink->resume();
      }
      return;
    }
    if (!audition || player.source().isEmpty())
      return;
    if (player.isPlaying())
      player.pause();
    else
      player.play();
  });
  connect(c, &Catalog::seek, this, [this](int v) {
    if (audition && audition->stream)
      audition->pendingSeek = v;
    else if (player.isSeekable())
      player.setPosition(player.duration() * v / 1000);
  });
  connect(c, &Catalog::volumeChanged, this, [this](int v) {
    output.setVolume(v / 100.f);
    if (audition && audition->stream && audition->stream->sink)
      audition->stream->sink->setVolume(output.volume());
    prefs.setValue("online/volume", v);
  });
  connect(c, &Catalog::networkEnabled, this, [this](bool on) {
    if (!on) {
      stop();
      for (int i = 0; i < jobs.size(); ++i)
        cancel(i);
    }
  });
  output.setVolume(prefs.value("online/volume", 70).toInt() / 100.f);
  player.setAudioOutput(&output);
  auto sync = [this] {
    if (!audition)
      return;
    auto r = audition->row;
    if (player.duration() > 0)
      r["duration"] = player.duration() / 1000.;
    catalog->setPreview(
        r, 1000 * player.position() / qMax<qint64>(1, player.duration()),
        player.isPlaying());
  };
  connect(&player, &QMediaPlayer::positionChanged, this, sync);
  connect(&player, &QMediaPlayer::playingChanged, this, sync);
  connect(&player, &QMediaPlayer::mediaStatusChanged, this,
          [this](auto status) {
            if (status == QMediaPlayer::EndOfMedia ||
                status == QMediaPlayer::InvalidMedia)
              QTimer::singleShot(0, this, [this, t = audition, status] {
                if (t && t == audition) {
                  if (status == QMediaPlayer::InvalidMedia)
                    notice(tr("Ошибка воспроизведения"));
                  stop();
                }
              });
          });
}
Transfers::~Transfers() {
  closing = true;
  disconnect(&player, nullptr, this, nullptr);
  player.stop();
  auto all = jobs;
  if (audition)
    all << audition;
  for (auto t : all)
    if (t->reply) {
      t->reply->disconnect(this);
      t->reply->abort();
    }
}
void Transfers::showManager() {
  show();
  raise();
  activateWindow();
}
void Transfers::showEvent(QShowEvent *e) {
  QSignalBlocker b(category);
  auto v = category->currentText();
  category->clear();
  category->addItem("");
  category->addItems(categories());
  category->setCurrentText(v);
  QDialog::showEvent(e);
}
bool Transfers::busy() const {
  return audition || std::any_of(jobs.cbegin(), jobs.cend(),
                                 [](const auto &t) { return !t->done; });
}
void Transfers::syncLibrary() {
  catalog->resetAdded();
  for (auto r : library())
    if (r.contains("online"))
      catalog->setDownload(r["online"].toObject(), 100, r["path"].toString());
}
void Transfers::addHistory(Row r) {
  auto t = std::make_shared<Job>();
  jobs << t;
  t->row = r;
  t->done = true;
  t->path = r["path"].toString();
  t->item = new QTreeWidgetItem(
      list, {r["title"].toString(), r["source"].toString(), t->path});
}
void Transfers::action(QString a) {
  if (a == "more") {
    QMenu m;
    for (auto pair :
         QList<QPair<QString, QString>>{{"go", tr("Перейти к звуку")},
                                        {"edit", tr("Открыть в редакторе")},
                                        {"hotkey", tr("Горячая клавиша…")},
                                        {"clear", tr("Очистить историю")}})
      m.addAction(pair.second, this, [this, k = pair.first] { action(k); });
    m.exec(QCursor::pos());
    return;
  }
  if (a == "clear") {
    prefs.remove("online/downloads");
    jobs.removeIf([](Task t) {
      if (t->done) {
        delete t->item;
        return true;
      }
      return false;
    });
    pump();
    return;
  }
  int i = list->indexOfTopLevelItem(list->currentItem());
  if (i < 0)
    return;
  auto t = jobs.at(i);
  if (a == "cancel")
    cancel(i);
  else if (a == "retry" && t->done && !t->error.isEmpty())
    enqueue(t->row);
  else if (a == "pause" && !t->done) {
    if (t->paused) {
      t->redirects = 0;
      t->paused = false;
      t->started = false;
      pump();
    } else if (t->reply && !t->etag.isEmpty() &&
               t->reply->rawHeader("Accept-Ranges") == "bytes") {
      t->paused = true;
      t->reply->disconnect(this);
      t->reply->abort();
      t->reply->deleteLater();
      t->reply = nullptr;
      t->item->setText(2, tr("Пауза"));
      pump();
    } else
      t->item->setText(2, tr("Пауза недоступна"));
  } else if (!t->path.isEmpty()) {
    if (a == "folder")
      QDesktopServices::openUrl(
          QUrl::fromLocalFile(QFileInfo(t->path).absolutePath()));
    else if (a == "go" || a == "edit" || a == "hotkey")
      navigate(t->path, a);
  }
}
void Transfers::cancel(int i) {
  auto t = jobs.value(i);
  if (t && !t->done)
    finish(t, tr("Отменено"));
}
void Transfers::stop() {
  auto t = audition;
  if (t)
    t->stream.reset();
  audition.reset();
  player.stop();
  player.setSource({});
  if (t) {
    if (!t->done)
      finish(t, tr("Отменено"));
    catalog->setPreview({}, 0, false);
  }
}
void Transfers::enqueue(Row r, bool preview) {
  if (preview)
    stop();
  if (r.isEmpty())
    return;
  auto t = std::make_shared<Job>();
  t->row = r;
  t->preview = preview;
  t->display = r["title"].toString();
  QUrl url(r[preview ? "preview" : "download"].toString(), QUrl::StrictMode);
  if (!Online::allowedMedia(url)) {
    notice(tr("Недопустимый адрес аудио"));
    return;
  }
  t->cached = cache + "/" + hash(url.toEncoded()) + ".preview";
  QFileInfo cached(t->cached);
  if (!cached.isFile() || cached.isSymLink() || cached.size() <= 0 ||
      cached.size() > maxBytes ||
      cached.lastModified().secsTo(QDateTime::currentDateTime()) >=
          3600LL * prefs.value("online/cacheHours", 24).toInt())
    cached = QFileInfo();
  if (preview) {
    audition = t;
    catalog->setPreview(r, 0, false);
    // Reuse a validated download if the provider serves the exact same bytes.
    for (const auto &item : library()) {
      auto meta = item["online"].toObject();
      if (key(meta) != key(r) || meta["download"] != r["preview"])
        continue;
      auto path = item["path"].toString();
      if (!QFileInfo(path).isFile() || item["sha256"].toString().isEmpty())
        continue;
      checkPreview(t, path, item["sha256"].toString());
      return;
    }
    if (cached.isFile()) {
      checkPreview(t, t->cached, {});
      return;
    }
  } else if (!cached.isFile() || r["preview"] != r["download"]) {
    t->cached.clear();
  }
  if (!prefs.value("online/network", true).toBool()) {
    if (preview)
      stop();
    notice(tr("Сеть отключена"));
    return;
  }
  if (!preview) {
    for (auto j : jobs)
      if (!j->done && key(j->row) == key(r)) {
        showManager();
        return;
      }
    if (!r["saveOnly"].toBool())
      for (auto item : library())
        if (key(item["online"].toObject()) == key(r) &&
            QFileInfo::exists(item["path"].toString())) {
          notice(tr("Уже в библиотеке"));
          return;
        }
    if (r["rename"].toBool()) {
      bool ok = false;
      t->display =
          QInputDialog::getText(catalog, tr("Переименовать"), tr("Название"),
                                QLineEdit::Normal, t->display, &ok)
              .trimmed();
      if (!ok || t->display.isEmpty())
        return;
    }
    t->category = category->currentText().trimmed();
    if (t->category.startsWith('@')) {
      notice(tr("Недопустимая категория"));
      return;
    }
    t->folder = location->text();
    jobs << t;
    t->item = new QTreeWidgetItem(
        list, {t->display, r["source"].toString(), tr("В очереди")});
    list->scrollToItem(t->item);
    catalog->setDownload(r, 0);
    pump();
  } else {
    t->folder = cache;

    start(t, url);
  }
}
void Transfers::checkPreview(Task t, QString path, QString expected) {
  auto watch = new QFutureWatcher<AudioInfo>(this);
  connect(watch, &QFutureWatcherBase::finished, this,
          [this, t, watch, path, expected] {
            auto info = watch->result();
            watch->deleteLater();
            if (t != audition)
              return;
            if (!info.sha.isEmpty() &&
                (expected.isEmpty() || expected == info.sha)) {
              catalog->setWaveform(info.peaks);
              playFile(t, path);
            } else if (prefs.value("online/network", true).toBool()) {
              t->folder = cache;
              start(t, QUrl(t->row["preview"].toString()));
            } else
              finish(t, tr("Сеть отключена"));
          });
  watch->setFuture(
      QtConcurrent::run([path] { return inspect(path, {}, true); }));
}
void Transfers::pump() {
  if (closing)
    return;
  int active = 0, progress = 0, total = 0;
  for (auto t : jobs)
    if (!t->done) {
      active += t->started && !t->paused;
      progress += t->percent;
      ++total;
    }
  overall->setVisible(total > 0);
  overall->setValue(total ? progress / total : 0);
  if (active >= limit->value() || !prefs.value("online/network", true).toBool())
    return;
  for (auto t : jobs)
    if (!t->done && !t->started && !t->paused) {
      start(t, QUrl(t->row["download"].toString()));
      if (++active >= limit->value())
        break;
    }
}
void Transfers::start(Task t, QUrl url) {
  t->started = true;
  if (!Online::allowedMedia(url) || ++t->redirects > 6) {
    finish(t, tr("Недопустимый адрес аудио"));
    return;
  }
  if (!t->file) {
    QDir dir(t->folder);
    if (!dir.isAbsolute() || !dir.mkpath(".") ||
        dir.canonicalPath().isEmpty()) {
      finish(t, tr("Нет доступа к папке загрузок"));
      return;
    }
    t->folder = dir.canonicalPath();
    t->file = std::make_shared<QTemporaryFile>(t->folder + "/.pulswyn-XXXXXX");
    if (!t->file->open()) {
      finish(t, t->file->errorString());
      return;
    }
    if (!t->preview && !t->cached.isEmpty()) {
      // Copy on a worker, then validate the exact bytes before committing.
      auto watch = new QFutureWatcher<bool>(this);
      connect(watch, &QFutureWatcherBase::finished, this,
              [this, t, watch, url] {
                watch->deleteLater();
                if (t->done)
                  return;
                if (watch->result())
                  validate(t);
                else {
                  t->file.reset();
                  t->cached.clear();
                  start(t, url);
                }
              });
      watch->setFuture(QtConcurrent::run([file = t->file, path = t->cached] {
        QFile src(path);
        if (!src.open(QIODevice::ReadOnly))
          return false;
        while (!src.atEnd()) {
          auto chunk = src.read(65536);
          if (chunk.isEmpty() || file->size() + chunk.size() > maxBytes ||
              file->write(chunk) != chunk.size())
            return false;
        }
        bool ok = file->flush();
        file->close();
        return ok;
      }));
      return;
    }
  }
  QNetworkRequest request(url);
  request.setTransferTimeout(35000);
  request.setHeader(QNetworkRequest::UserAgentHeader,
                    "Pulswyn/1.4 (Linux Qt soundboard)");
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::ManualRedirectPolicy);
  request.setRawHeader("Accept-Encoding", "identity");
  auto offset = t->received;
  if (offset) {
    request.setRawHeader("Range", "bytes=" + QByteArray::number(offset) + "-");
    request.setRawHeader("If-Range", t->etag);
  }
  auto reply = net->get(request);
  t->reply = reply;
  reply->setReadBufferSize(256 * 1024);
  t->clock.start();
  auto drain = [this, t, reply, offset] {
    int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status != 200 && status != 206) {
      reply->readAll();
      return;
    }
    if (t->received == offset) {
      if (status == 206 &&
          (!offset ||
           !reply->rawHeader("Content-Range")
                .startsWith("bytes " + QByteArray::number(offset) + "-"))) {
        finish(t, tr("Ошибка диапазона"));
        return;
      }
      if (status == 200 && offset) {
        if (!t->file->resize(0) || !t->file->seek(0)) {
          finish(t, t->file->errorString());
          return;
        }
        t->received = 0;
      }
      auto type = reply->header(QNetworkRequest::ContentTypeHeader)
                      .toString()
                      .section(';', 0, 0)
                      .trimmed()
                      .toLower();
      if (type.startsWith("text/") || type.startsWith("image/") ||
          type.contains("json") || type.contains("xml")) {
        finish(t, tr("Ответ не содержит аудио"));
        return;
      }
      t->etag = reply->rawHeader("ETag");
      auto len = reply->header(QNetworkRequest::ContentLengthHeader);
      t->total = len.isValid() ? len.toLongLong() + t->received : -1;
    }
    auto bytes = reply->readAll();
    if (t->total > maxBytes || t->received + bytes.size() > maxBytes) {
      finish(t, tr("Превышен лимит 64 МиБ"));
      return;
    }
    if (t->file->write(bytes) != bytes.size()) {
      finish(t, t->file->errorString());
      return;
    }
    if (t == audition && !t->received && !bytes.isEmpty() &&
        !reply->isFinished() && !QMediaDevices::defaultAudioOutput().isNull()) {
      t->stream = std::make_unique<Job::Stream>();
      auto &st = *t->stream;
      st.decoder.setStandardErrorFile(QProcess::nullDevice());
      st.decoder.start("ffmpeg", {"-v",
                                  "error",
                                  "-protocol_whitelist",
                                  "pipe",
                                  "-format_whitelist",
                                  "mp3,wav,ogg,flac,aac",
                                  "-probesize",
                                  "8192",
                                  "-analyzeduration",
                                  "100000",
                                  "-readrate",
                                  "1.2",
                                  "-i",
                                  "pipe:0",
                                  "-vn",
                                  "-t",
                                  "690",
                                  "-ac",
                                  "2",
                                  "-ar",
                                  "48000",
                                  "-f",
                                  "s16le",
                                  "pipe:1"});
      connect(&st.tick, &QTimer::timeout, this, [this, job = t.get()] {
        if (audition.get() != job || job->paused)
          return;
        auto &st = *job->stream;
        if (!st.sink && st.decoder.bytesAvailable() >= 8192) {
          QAudioFormat f;
          f.setSampleRate(48000);
          f.setChannelCount(2);
          f.setSampleFormat(QAudioFormat::Int16);
          st.sink = std::make_unique<QAudioSink>(
              QMediaDevices::defaultAudioOutput(), f);
          st.sink->setVolume(output.volume());
          st.device = st.sink->start();
        }
        if (!st.device)
          return;
        const auto n =
            qMin<qint64>(st.sink->bytesFree(), st.decoder.bytesAvailable()) &
            ~3LL;
        if (n > 0) {
          auto chunk = st.decoder.peek(n);
          auto used = st.device->write(chunk);
          if (used > 0) {
            st.decoder.skip(used);
            st.written += used;
          }
        }
        if (st.written) {
          double duration = job->row["duration"].toDouble();
          catalog->setPreview(
              job->row,
              duration > 0 ? qMin(999, int(st.position() / duration)) : 0,
              true);
        }
      });
      st.tick.start(20);
    }
    if (t->stream && t->stream->decoder.state() != QProcess::NotRunning)
      t->stream->decoder.write(bytes);
    t->received += bytes.size();
    updateProgress(t);
  };
  connect(reply, &QIODevice::readyRead, this, drain);
  connect(reply, &QNetworkReply::finished, this, [this, t, reply, drain] {
    reply->deleteLater();
    if (t->done)
      return;
    int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status >= 300 && status < 400) {
      auto target =
          reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
      if (!target.isEmpty()) {
        start(t, reply->url().resolved(target));
        return;
      }
    }
    if (reply->error() || !(status == 200 || status == 206)) {
      auto error =
          status ? "HTTP " + QString::number(status) : reply->errorString();
      if (status == 429)
        error += " · Retry-After " +
                 QString::fromLatin1(reply->rawHeader("Retry-After").left(64));
      finish(t, error);
      return;
    }
    if (reply->bytesAvailable())
      drain();
    if (t->done)
      return;
    if (t->received <= 0 || (t->total >= 0 && t->received != t->total) ||
        !t->file->flush()) {
      finish(t, tr("Загрузка прервана"));
      return;
    }
    if (t->stream)
      t->stream->decoder.closeWriteChannel();
    t->file->close();
    t->reply = nullptr;
    validate(t);
  });
}
void Transfers::updateProgress(Task t) {
  if (!t->item)
    return;
  int percent =
      t->total > 0 ? qMin<qint64>(99, 100 * t->received / t->total) : 0;
  if (percent == t->percent && t->received > 262144 && t->total > 0)
    return;
  t->percent = percent;
  auto rate = 1000 * t->received / qMax<qint64>(1, t->clock.elapsed());
  QString msg = QLocale().formattedDataSize(t->received) + " · " +
                QLocale().formattedDataSize(rate) + tr("/с");
  if (t->total > 0)
    msg = QString::number(percent) + "% · " + msg +
          tr(" · %1 с").arg((t->total - t->received) / qMax<qint64>(rate, 1));
  t->item->setText(2, msg);
  catalog->setDownload(t->row, percent);
  pump();
}
void Transfers::validate(Task t) {
  if (t->item)
    t->item->setText(2, tr("Проверка аудио…"));
  auto watcher = new QFutureWatcher<AudioInfo>(this);
  connect(watcher, &QFutureWatcherBase::finished, this, [this, t, watcher] {
    auto info = watcher->result();
    watcher->deleteLater();
    if (t->done)
      return;
    if (info.sha.isEmpty() && !t->preview && !t->cached.isEmpty()) {
      t->file.reset();
      t->cached.clear();
      start(t, QUrl(t->row["download"].toString()));
      return;
    }
    if (info.sha.isEmpty()) {
      finish(t, tr("Не удалось декодировать аудио или превышен лимит 690 с"));
      return;
    }
    if (t->preview) {
      QDir dir(cache);
      qint64 used = t->received,
             limit = prefs.value("online/cacheMB", 32).toLongLong() * 1048576;
      for (auto f : dir.entryInfoList(
               {"*.preview"}, QDir::Files | QDir::NoSymLinks, QDir::Time)) {
        if (!QRegularExpression("^[a-f0-9]{64}\\.preview$")
                 .match(f.fileName())
                 .hasMatch())
          continue;
        if (f.filePath() == t->cached || used + f.size() > limit)
          QFile::remove(f.filePath());
        else
          used += f.size();
      }
      if (t->received <= limit && t->file->rename(t->cached))
        t->file->setAutoRemove(false);
      catalog->setWaveform(info.peaks);
      playFile(t, t->file->fileName());
      return;
    }
    auto r = t->row;
    if (!r["saveOnly"].toBool()) {
      for (auto local : library())
        if ((!info.duplicate.isEmpty() && local["path"] == info.duplicate) ||
            local["sha256"] == info.sha ||
            key(local["online"].toObject()) == key(r)) {
          if (QFileInfo::exists(local["path"].toString())) {
            finish(t, tr("Уже в библиотеке"));
            return;
          }
        }
    }
    QString base =
        t->folder + "/" + clean(t->display) + "-" + info.sha.left(10);
    QString target = base + "." + info.extension;
    for (int n = 2; QFileInfo::exists(target) && n < 10000; ++n)
      target = base + "-" + QString::number(n) + "." + info.extension;
    if (!t->file->rename(target)) {
      finish(t, t->file->errorString());
      return;
    }
    t->file->setAutoRemove(false);
    t->path = target;
    if (!r["saveOnly"].toBool()) {
      Row meta = r;
      meta.remove("rename");
      meta.remove("saveOnly");
      append({{"name", t->display},
              {"path", target},
              {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
              {"artist", r["author"]},
              {"cat", t->category},
              {"seconds", info.seconds},
              {"gain", 100},
              {"added", QDateTime::currentDateTime().toString(Qt::ISODate)},
              {"sha256", info.sha},
              {"tag", r["tags"].toVariant().toStringList().join(' ')},
              {"online", meta}});
    }
    if (prefs.value("online/history", true).toBool()) {
      auto a =
          QJsonDocument::fromJson(prefs.value("online/downloads").toByteArray())
              .array();
      r["path"] = target;
      a.prepend(r);
      while (a.size() > 200)
        a.removeLast();
      prefs.setValue("online/downloads",
                     QJsonDocument(a).toJson(QJsonDocument::Compact));
    }
    finish(t);
  });
  auto copy =
      t->preview || t->row["saveOnly"].toBool() ? QList<Row>() : library();
  auto path = t->file->fileName();
  watcher->setFuture(
      QtConcurrent::run([file = t->file, path, copy, preview = t->preview] {
        return inspect(path, copy, preview);
      }));
}
void Transfers::playFile(Task t, QString path) {
  if (t != audition)
    return;
  if (QMediaDevices::defaultAudioOutput().isNull()) {
    finish(t, tr("Нет устройства вывода"));
    return;
  }
  t->done = true;
  output.setDevice(QMediaDevices::defaultAudioOutput());
  auto resume = t->stream ? t->stream->position() : 0;
  t->stream.reset();
  player.setSource(QUrl::fromLocalFile(path));
  if (t->pendingSeek >= 0 || resume > 0) {
    auto link = std::make_shared<QMetaObject::Connection>();
    *link = connect(
        &player, &QMediaPlayer::mediaStatusChanged, this,
        [this, link, resume, job = t.get()](auto state) {
          if (audition.get() != job || state == QMediaPlayer::NoMedia ||
              state == QMediaPlayer::InvalidMedia) {
            disconnect(*link);
            return;
          }
          if (state != QMediaPlayer::LoadedMedia)
            return;
          disconnect(*link);
          player.setPosition(job->pendingSeek >= 0
                                 ? player.duration() * job->pendingSeek / 1000
                                 : resume);
        });
  }
  if (!t->paused)
    player.play();
}
void Transfers::finish(Task t, QString error) {
  t->done = true;
  t->error = error;
  if (t->reply) {
    t->reply->disconnect(this);
    t->reply->abort();
    t->reply->deleteLater();
    t->reply = nullptr;
  }
  t->file.reset();
  if (t->preview) {
    if (t == audition) {
      stop();
      notice(error);
    }
    return;
  }
  t->item->setText(2, error.isEmpty() ? t->path : error);
  t->item->setToolTip(2, Qt::convertFromPlainText(t->item->text(2)));
  bool added = error.isEmpty() && !t->row["saveOnly"].toBool();
  catalog->setDownload(t->row, added ? 100 : -1, added ? t->path : QString());
  notice(error.isEmpty() ? (added ? tr("Звук добавлен") : tr("Файл сохранён")) +
                               " · " + t->display
                         : error);
  QTimer::singleShot(0, this, &Transfers::pump);
}
