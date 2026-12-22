#include "../online/transfers.h"
#include "../online/catalog.h"
#include "fixtures.h"
#include <cassert>
int main(int argc, char **argv) {
  QTemporaryDir tmp;
  assert(tmp.isValid());
  for (auto var :
       {"HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"})
    qputenv(var, tmp.path().toUtf8());
  QApplication app(argc, argv);
  QSettings().setValue("online/path", tmp.filePath("downloads"));
  Fixtures transport;
  Catalog c;
  Transfers manager(&c, &transport);
  QList<QJsonObject> rows;
  manager.library = [&] { return rows; };
  manager.categories = [] { return QStringList{}; };
  manager.append = [&](QJsonObject row) { rows << row; };
  manager.notice = [](QString message) { qInfo() << message; };
  auto wait = [&] {
    QElapsedTimer clock;
    clock.start();
    while (manager.busy() && clock.elapsed() < 40000) {
      app.processEvents();
      QThread::msleep(10);
    }
    assert(!manager.busy());
  };
  QJsonObject row{{"source", "Wikimedia Commons"},
                  {"id", "a"},
                  {"title", "../../sample"},
                  {"download", "https://upload.wikimedia.org/file.mp3"},
                  {"license", "CC0"}};
  transport.body = "corrupt";
  manager.enqueue(row);
  wait();
  assert(rows.empty());
  QFile input("sounds/Bloom.mp3");
  assert(input.open(QIODevice::ReadOnly));
  transport.body = input.readAll();
  manager.enqueue(row);
  manager.cancel(1);
  wait();
  assert(rows.empty());
  manager.enqueue(row);
  row["id"] = "b";
  manager.enqueue(row);
  wait();
  assert(rows.size() == 1);
  QFile saved(rows.first()["path"].toString());
  assert(QFileInfo(saved).absolutePath() == tmp.filePath("downloads"));
  assert(saved.open(QIODevice::ReadOnly) && saved.readAll() == transport.body);
  assert(rows.first()["online"].toObject()["license"] == "CC0");
  assert(QDir(tmp.filePath("downloads"))
             .entryList(QDir::Files | QDir::Hidden)
             .size() == 1);
  row["saveOnly"] = true;
  manager.enqueue(row);
  wait();
  assert(rows.size() == 1);
  assert(QDir(tmp.filePath("downloads")).entryList(QDir::Files).size() == 2);
  // An exact preview URL can be reused. Corruption must cause a fresh request.
  row["preview"] = row["download"];
  auto dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
             "/previews";
  assert(QDir().mkpath(dir));
  QFile cache(
      dir + "/" +
      QCryptographicHash::hash(QUrl(row["download"].toString()).toEncoded(),
                               QCryptographicHash::Sha256)
          .toHex() +
      ".preview");
  assert(cache.open(QIODevice::WriteOnly));
  assert(cache.write(transport.body) == transport.body.size());
  cache.close();
  int calls = transport.calls;
  manager.enqueue(row);
  wait();
  assert(transport.calls == calls);
  assert(QDir(tmp.filePath("downloads")).entryList(QDir::Files).size() == 3);
  assert(cache.open(QIODevice::WriteOnly | QIODevice::Truncate));
  cache.write("invalid");
  cache.close();
  manager.enqueue(row);
  wait();
  assert(transport.calls == calls + 1);
  assert(QDir(tmp.filePath("downloads")).entryList(QDir::Files).size() == 4);
  if (qEnvironmentVariableIsSet("PULSWYN_STREAM_TEST")) {
    transport.slow = true;
    row["preview"] = "https://upload.wikimedia.org/slow.mp3";
    manager.enqueue(row, true);
    auto delay = [](int ms) {
      QEventLoop loop;
      QTimer::singleShot(ms, &loop, &QEventLoop::quit);
      loop.exec();
    };
    delay(1250);
    assert(!QSettings().value("online/recent").toByteArray().isEmpty());
    qInfo() << "Streaming started before final chunk";
    emit c.pausePreview();
    delay(100);
    emit c.pausePreview();
    delay(1300);
    manager.stop();
  }
  qInfo() << "Transfer checks passed";
}
