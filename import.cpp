#include "import.h"
#include <QDateTime>
#include <QDirIterator>
#include <QDomDocument>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QSet>
#include <QUrl>
#include <QUuid>
#include <QtEndian>
extern "C" {
#include <libavformat/avformat.h>
}
namespace {
double durationOf(const QString &path) {
  QFile input(path);
  if (input.open(QIODevice::ReadOnly)) {
    auto h = input.read(44);
    if (h.size() == 44 && h.startsWith("RIFF") && h.mid(8, 8) == "WAVEfmt " &&
        h.mid(36, 4) == "data" &&
        qFromLittleEndian<quint16>(h.constData() + 20) == 1) {
      quint32 rate = qFromLittleEndian<quint32>(h.constData() + 28);
      if (rate &&
          input.size() - 44 == qFromLittleEndian<quint32>(h.constData() + 40))
        return (input.size() - 44) / double(rate);
    }
  }
  // Load FFmpeg only for formats that need probing, keeping CLI startup small.
  static QLibrary library("avformat", LIBAVFORMAT_VERSION_MAJOR);
  static auto resolve = [](const char *symbol) {
    return library.resolve(symbol);
  };
  static auto av_dict_set =
      reinterpret_cast<decltype(&::av_dict_set)>(resolve("av_dict_set"));
  if (!av_dict_set)
    return -1;
  static auto av_dict_free =
      reinterpret_cast<decltype(&::av_dict_free)>(resolve("av_dict_free"));
  if (!av_dict_free)
    return -1;
  static auto avformat_open_input =
      reinterpret_cast<decltype(&::avformat_open_input)>(
          resolve("avformat_open_input"));
  if (!avformat_open_input)
    return -1;
  static auto avformat_find_stream_info =
      reinterpret_cast<decltype(&::avformat_find_stream_info)>(
          resolve("avformat_find_stream_info"));
  if (!avformat_find_stream_info)
    return -1;
  static auto av_find_best_stream =
      reinterpret_cast<decltype(&::av_find_best_stream)>(
          resolve("av_find_best_stream"));
  if (!av_find_best_stream)
    return -1;
  static auto avformat_close_input =
      reinterpret_cast<decltype(&::avformat_close_input)>(
          resolve("avformat_close_input"));
  if (!avformat_close_input)
    return -1;
  AVFormatContext *ctx = nullptr;
  AVDictionary *opts = nullptr;
  av_dict_set(&opts, "protocol_whitelist", "file", 0);
  av_dict_set(&opts, "format_whitelist",
              "wav,mp3,ogg,flac,aac,mov,mp4,m4a,3gp,3g2,mj2,matroska,webm,avi,"
              "asf,ac3,mpeg,mpegts,flv,aiff,ape,wv,caf,au,opus,amr",
              0);
  int rc = avformat_open_input(&ctx, QFile::encodeName(path).constData(),
                               nullptr, &opts);
  av_dict_free(&opts);
  if (rc < 0)
    return -1;
  double seconds = -1;
  if (avformat_find_stream_info(ctx, nullptr) >= 0) {
    int i = av_find_best_stream(ctx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (i >= 0) {
      auto s = ctx->streams[i];
      seconds = s->duration > 0
                    ? s->duration * av_q2d(s->time_base)
                    : qMax<qint64>(0, ctx->duration) / double(AV_TIME_BASE);
    }
  }
  avformat_close_input(&ctx);
  return seconds;
}
QString join(QString base, QString suffix) {
  return base.isEmpty()     ? suffix
         : suffix.isEmpty() ? base
                            : base + "/" + suffix;
}
QString resolve(QString path, const QFileInfo &base) {
  if (path.startsWith("file:", Qt::CaseInsensitive))
    path = QUrl(path).toLocalFile();
  path.replace('\\', '/');
  if (path.startsWith("X:/", Qt::CaseInsensitive))
    path.replace(0, 2, QDir::homePath());
  if (path.startsWith("Z:/", Qt::CaseInsensitive))
    path.remove(0, 2);
  if (path.startsWith("C:/", Qt::CaseInsensitive)) {
    QString root = base.absolutePath().section("/drive_c/", 0, 0);
    if (root != base.absolutePath())
      path.replace(0, 2, root + "/drive_c");
  }
  return base.dir().absoluteFilePath(path);
}
} // namespace
QJsonArray scanFiles(QStringList paths, QString category) {
  QJsonArray results;
  QSet<QString> seen;
  auto append = [&](QString path, QString cat, QString name,
                    QJsonObject old = {}) {
    QFileInfo f(path);
    if (!f.isFile() || !f.isReadable() || !f.size())
      return;
    auto full = f.canonicalFilePath();
    auto identity = full + QChar(0) + cat;
    if (full.isEmpty() || seen.contains(identity))
      return;
    double seconds = durationOf(full);
    if (seconds < 0)
      return;
    seen.insert(identity);
    QJsonObject row{{"path", full},
                    {"name", name.isEmpty() ? f.completeBaseName() : name},
                    {"cat", cat},
                    {"id", QUuid::createUuid().toString(QUuid::WithoutBraces)},
                    {"seconds", seconds}};
    row["gain"] = qBound(0, old["gain"].toInt(100), 300);
    row["added"] = old["added"].toString(
        QDateTime::currentDateTime().toString(Qt::ISODate));
    for (auto k : {"artist", "last", "color", "code"})
      row[k] = old[k].toString();
    row["tag"] = old["tag"].toString();
    row["fav"] = old["fav"].toBool();
    row["count"] = qBound(0, old["count"].toInt(), 1000000000);
    results.append(row);
  };
  for (QString path : paths) {
    QFileInfo f(path);
    if (f.isDir()) {
      QDirIterator it(path, QDir::Files | QDir::Readable,
                      QDirIterator::Subdirectories);
      while (it.hasNext()) {
        auto entry = it.nextFileInfo();
        auto ext = entry.suffix().toLower();
        if (!QString("mp3 wav wave ogg oga flac m4a aac opus mp4 mkv webm avi "
                     "wma mov mpeg mpg m4v ts flv aiff aif wv ac3 amr caf ape")
                 .split(' ')
                 .contains(ext))
          continue;
        QString sub = QDir(path).relativeFilePath(entry.absolutePath());
        append(
            entry.filePath(),
            join(category, sub == "." ? f.fileName() : join(f.fileName(), sub)),
            {});
      }
      continue;
    }
    auto ext = f.suffix().toLower();
    if (ext != "spl" && ext != "json") {
      append(path, category, {});
      continue;
    }
    QFile input(path);
    if (!f.isFile() || f.size() > 64 * 1024 * 1024 ||
        !input.open(QIODevice::ReadOnly))
      continue;
    if (ext == "json") {
      for (QJsonValue v : QJsonDocument::fromJson(input.readAll()).array()) {
        auto obj = v.toObject();
        append(resolve(obj["path"].toString(), f),
               obj["cat"].toString(category), obj["name"].toString(), obj);
      }
      continue;
    }
    QDomDocument xml;
    if (!xml.setContent(&input))
      continue;
    QList<QDomElement> sounds;
    auto root = xml.documentElement();
    for (auto s = root.firstChildElement("Sound"); !s.isNull();
         s = s.nextSiblingElement("Sound"))
      sounds << s;
    auto load = [&](QDomElement s, QString cat) {
      append(resolve(s.attribute("url"), f), cat, s.attribute("title"),
             {{"artist", s.attribute("artist")},
              {"tag", s.attribute("tag")},
              {"added", s.attribute("addedOn")}});
    };
    QSet<int> assigned;
    auto visit = [&](auto &&self, QDomElement el, QString parent,
                     int level) -> void {
      if (level > 64)
        return;
      for (auto c = el.firstChildElement("Category"); !c.isNull();
           c = c.nextSiblingElement("Category")) {
        if (c.attribute("name").isEmpty() || c.attribute("hidden") == "true")
          continue;
        QString cat = join(parent, c.attribute("name"));
        for (auto s = c.firstChildElement("Sound"); !s.isNull();
             s = s.nextSiblingElement("Sound")) {
          bool ok;
          int id = s.attribute("id").toInt(&ok);
          if (ok && id >= 0 && id < sounds.size()) {
            assigned.insert(id);
            load(sounds[id], cat);
          }
        }
        self(self, c, cat, level + 1);
      }
    };
    visit(visit, root.firstChildElement("Categories"), category, 0);
    for (int i = 0; i < sounds.size(); ++i)
      if (!assigned.contains(i))
        load(sounds[i], category);
  }
  return results;
}
