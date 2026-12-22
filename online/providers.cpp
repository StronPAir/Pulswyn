#include "providers.h"
#include <QDateTime>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QTimer>
#include <QUrlQuery>
#include <algorithm>
#include <memory>

namespace Online {
namespace {
using Json = QJsonObject;
using Rows = QJsonArray;
using Response = std::function<void(Json, QString)>;
using Params = QList<QPair<QString, QString>>;
QString token = qEnvironmentVariable("FREESOUND_API_KEY").trimmed();
constexpr int perPage = 12;
constexpr int maxBody = 2 * 1024 * 1024;

QString clean(QString s) {
  static const QRegularExpression html(
      "<[^>]*>|[\\x{0000}-\\x{001F}\\x{202A}-\\x{202E}\\x{2066}-\\x{2069}]");
  return s.left(4096)
      .replace(html, " ")
      .replace("&amp;", "&")
      .replace("&quot;", "\"")
      .simplified();
}
QString safeUrl(QString value) {
  QUrl u(value, QUrl::StrictMode);
  if (!u.isValid() || u.scheme() != "https" || u.host().isEmpty() ||
      !u.userInfo().isEmpty() || u.port(443) != 443)
    return {};
  return u.toString(QUrl::FullyEncoded);
}
QString ccLink(QString raw) {
  QUrl u(raw);
  if (u.host() != "creativecommons.org" ||
      (u.scheme() != "https" && u.scheme() != "http"))
    return {};
  u.setScheme("https");
  return safeUrl(u.toString());
}
QString ccName(QString link) {
  static const QRegularExpression cc(
      "^https://creativecommons\\.org/(?:licenses/"
      "(by(?:-nc)?(?:-sa|-nd)?)|publicdomain/(zero|mark))/(\\d\\.\\d)(?:/|$)");
  auto m = cc.match(link);
  if (!m.hasMatch())
    return {};
  auto name = m.captured(2) == "zero"   ? QString("CC0")
              : m.captured(2) == "mark" ? QString("Public Domain Mark")
                                        : "CC " + m.captured(1).toUpper();
  return name + " " + m.captured(3);
}
void append(Rows &rows, Json r) {
  for (auto key : {"title", "description", "author", "license", "attribution"})
    if (r.contains(key))
      r[key] = clean(r[key].toString());
  for (auto key :
       {"page", "preview", "download", "licenseUrl", "thumbnail", "waveform"})
    if (r.contains(key))
      r[key] = safeUrl(r[key].toString());
  if (!allowedMedia(QUrl(r["preview"].toString())))
    return;
  if (r["id"].toString().isEmpty() || r["title"].toString().isEmpty() ||
      r["preview"].toString().isEmpty())
    return;
  if (r["license"].toString().isEmpty())
    r.remove("download");
  Rows tags;
  for (const auto &item : r.value("tags").toArray()) {
    auto tag = clean(item.isString() ? item.toString()
                                     : item.toObject()["name"].toString());
    if (!tag.isEmpty())
      tags.append(tag.left(128));
    if (tags.size() >= 64)
      break;
  }
  r["tags"] = tags;
  for (auto key : r.keys())
    if (r[key].isNull() || (r[key].isString() && r[key].toString().isEmpty()))
      r.remove(key);
  rows.append(r);
}

QHash<QString, qint64> cooldown;
void request(QNetworkAccessManager *net, QString endpoint, Params params,
             Response finish, QString key = {}, int retry = 1) {
  QUrl u(endpoint);
  QUrlQuery q;
  for (auto [name, value] : params)
    q.addQueryItem(name, QUrl::toPercentEncoding(value));
  u.setQuery(q);
  if (cooldown.value(u.host()) > QDateTime::currentSecsSinceEpoch()) {
    finish({}, "HTTP 429");
    return;
  }
  QNetworkRequest req(u);
  req.setTransferTimeout(15000);
  req.setRawHeader("User-Agent",
                   "Pulswyn/1.0 (Linux; Qt; desktop sound library)");
  req.setRawHeader("Accept", "application/json");
  req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                   QNetworkRequest::ManualRedirectPolicy);
  if (!key.isEmpty())
    req.setRawHeader("Authorization", "Token " + key.toUtf8());
  auto reply = net->get(req);
  reply->setReadBufferSize(maxBody + 1);
  QObject::connect(reply, &QIODevice::readyRead, reply, [reply] {
    if (reply->bytesAvailable() > maxBody)
      reply->abort();
  });
  QTimer::singleShot(24000, reply, [reply] {
    if (!reply->isFinished())
      reply->abort();
  });
  QObject::connect(reply, &QNetworkReply::finished, net, [=] {
    reply->deleteLater();
    int status =
        reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    auto data = reply->error() == QNetworkReply::NoError
                    ? QJsonDocument::fromJson(reply->readAll()).object()
                    : Json{};
    QString error;
    if (status && status != 200)
      error = "HTTP " + QString::number(status);
    else if (reply->error() != QNetworkReply::NoError)
      error = reply->errorString();
    else if (data.contains("error"))
      error =
          "API " + clean(data["error"].toObject()["code"].toString()).left(80);
    else if (data.isEmpty())
      error = "JSON";
    const auto header = reply->rawHeader("Retry-After");
    if (status == 429 || (status == 503 && !header.isEmpty())) {
      auto now = QDateTime::currentSecsSinceEpoch();
      auto secs = header.toLongLong();
      if (secs <= 0)
        secs =
            QDateTime::fromString(QString::fromLatin1(header), Qt::RFC2822Date)
                .toSecsSinceEpoch() -
            now;
      cooldown[u.host()] = now + (secs > 0 ? qMin<qint64>(secs, 86400) : 60);
    } else if (retry &&
               (status == 503 || error == "API cirrussearch-too-busy-error")) {
      QTimer::singleShot(
          1400, net, [=] { request(net, endpoint, params, finish, key, 0); });
      return;
    }
    finish(data, error);
  });
}

Rows commonsRows(Json data) {
  Rows rows;
  auto pages = data["query"].toObject()["pages"].toArray().toVariantList();
  std::stable_sort(pages.begin(), pages.end(), [](auto a, auto b) {
    return a.toMap()["index"].toInt() < b.toMap()["index"].toInt();
  });
  for (auto &page : pages) {
    auto p = Json::fromVariantMap(page.toMap());
    auto info = p["imageinfo"].toArray();
    if (info.isEmpty())
      continue;
    auto f = info.first().toObject();
    auto meta = [&](QString k) {
      return f["extmetadata"].toObject()[k].toObject()["value"].toString();
    };
    auto title = p["title"].toString().section(':', 1);
    auto url = f["url"].toString();
    if (QUrl(url).host() != "upload.wikimedia.org")
      continue;
    auto license = meta("LicenseShortName");
    auto link = ccLink(meta("LicenseUrl"));
    auto revisions = p["revisions"].toArray();
    auto wiki = revisions.isEmpty() ? QString() :
        revisions.first().toObject()["slots"].toObject()["main"].toObject()["content"].toString();
    // Commons can report the composition's license first. Select a CC
    // option only from a separately labelled recording section.
    static const QRegularExpression recording(
        R"((?im)^={2,6}[ \t]*(?:sound recording|recording(?: and performance)?|performance and recording|звукозапись|запись)[ \t]*={2,6}[ \t]*$)");
    static const QRegularExpression heading(R"((?m)^==)");
    static const QRegularExpression option(
        R"((?i)\{\{\s*(?:self\s*\|\s*)?cc-(by(?:-nc)?(?:-sa|-nd)?)-(\d\.\d)\s*(?=\||\}\}))");
    const auto section = recording.match(wiki);
    if (section.hasMatch()) {
      const auto rest = wiki.mid(section.capturedEnd());
      const auto next = rest.indexOf(heading);
      auto match = option.match(next < 0 ? rest : rest.left(next));
      license.clear();
      link.clear();
      if (match.hasMatch()) {
        link = "https://creativecommons.org/licenses/" +
               match.captured(1).toLower() + "/" + match.captured(2) + "/";
        license = ccName(link);
      }
    } else if (license.compare("Public domain", Qt::CaseInsensitive) == 0 &&
               (wiki.isEmpty() || wiki.contains(option) ||
                wiki.contains(QRegularExpression(R"((?im)^==+\s*(composition|music|композиция)\s*==)")))) {
      license.clear();
      link.clear();
    }
    append(rows, {{"source", "Wikimedia Commons"},
                  {"rightsVersion", 2},
                  {"id", QString::number(p["pageid"].toInteger())},
                  {"title", title},
                  {"author", meta("Artist")},
                  {"format", title.section('.', -1).toLower()},
                  {"page", f["descriptionurl"]},
                  {"preview", url},
                  {"download", url},
                  {"duration", f["duration"]},
                  {"size", f["size"]},
                  {"license", license},
                  {"licenseUrl", link},
                  {"date", f["timestamp"]}});
  }
  return rows;
}
void commons(QNetworkAccessManager *net, QString term, int page,
             Callback done) {
  auto search = term.isEmpty() ? QString("filetype:audio")
                               : "intitle:" + term + " filetype:audio";
  request(net, "https://commons.wikimedia.org/w/api.php",
          {{"action", "query"},
           {"format", "json"},
           {"formatversion", "2"},
           {"generator", "search"},
           {"gsrnamespace", "6"},
           {"gsrsearch", search},
           {"gsroffset", QString::number((page - 1) * perPage)},
           {"gsrlimit", QString::number(perPage)},
           {"prop", "imageinfo|revisions"},
           {"rvprop", "content"}, {"rvslots", "main"},
           {"iiprop", "url|size|mime|extmetadata|timestamp"},
           {"iiextmetadatafilter", "Artist|LicenseShortName|LicenseUrl"}},
          [=](Json data, QString err) {
            if (err.isEmpty() && !data.contains("batchcomplete") &&
                !data.contains("query"))
              err = "JSON";
            done(commonsRows(data), err, data.contains("continue"));
          });
}
Rows openverseRows(Json data) {
  Rows rows;
  for (auto value : data["results"].toArray()) {
    auto f = value.toObject();
    if (f["mature"].toBool())
      continue;
    auto link = ccLink(f["license_url"].toString());
    Json row{{"source", "Openverse"},
             {"id", f["id"]},
             {"title", f["title"]},
             {"author", f["creator"]},
             {"format", f["filetype"]},
             {"size", f["filesize"]},
             {"rate", f["sample_rate"]},
             {"bitrate", f["bit_rate"]},
             {"page", f["foreign_landing_url"]},
             {"preview", f["url"]},
             {"download", f["url"]},
             {"tags", f["tags"]},
             {"license", ccName(link)},
             {"licenseUrl", link},
             {"attribution", f["attribution"]},
             {"thumbnail", f["thumbnail"]},
             {"waveform", f["waveform"]},
             {"category", f["category"]},
             {"provider", f["provider"]},
             {"previewCopy", f["provider"] == "freesound"}};
    if (f["duration"].isDouble())
      row["duration"] = f["duration"].toDouble() / 1000.;
    append(rows, row);
  }
  return rows;
}
void openverse(QNetworkAccessManager *net, QString term, int page,
               Callback done) {
  Params p{{"page", QString::number(page)},
           {"page_size", QString::number(perPage)},
           {"mature", "false"}};
  if (term.isEmpty())
    p.push_back({"category", "sound_effect"});
  else
    p.push_back({"q", term});
  request(net, "https://api.openverse.org/v1/audio/", p,
          [=](Json data, QString err) {
            if (err.isEmpty() && !data["results"].isArray())
              err = "JSON";
            done(openverseRows(data), err, data["page_count"].toInt() > page);
          });
}
// Use only Freesound-hosted assets. A missing or malformed high-quality
// rendition should not hide a sound if another preview is available.
QString freesoundAsset(const Json &assets,
                       std::initializer_list<const char *> keys) {
  for (auto key : keys) {
    auto link = safeUrl(assets[key].toString());
    auto host = QUrl(link).host();
    if (host == "freesound.org" || host.endsWith(".freesound.org"))
      return link;
  }
  return {};
}
Rows freesoundRows(Json data) {
  Rows rows;
  for (auto item : data["results"].toArray()) {
    auto f = item.toObject();
    if (f["id"].toInteger() <= 0)
      continue;
    auto link = ccLink(f["license"].toString());
    auto images = f["images"].toObject();
    auto preview = freesoundAsset(f["previews"].toObject(),
                                  {"preview-hq-mp3", "preview-hq-ogg",
                                   "preview-lq-mp3", "preview-lq-ogg"});
    append(
        rows,
        {{"source", "Freesound"},
         {"id", QString::number(f["id"].toInteger())},
         {"title", f["name"]},
         {"author", f["username"]},
         {"description", f["description"]},
         {"tags", f["tags"]},
         {"format", f["type"]},
         {"duration", f["duration"]},
         {"size", f["filesize"]},
         {"rate", f["samplerate"]},
         {"channels", f["channels"]},
         {"page", f["url"]},
         {"preview", preview},
         {"license", ccName(link)},
         {"licenseUrl", link},
         {"rating", f["avg_rating"]},
         {"downloads", f["num_downloads"]},
         {"date", f["created"]},
         {"thumbnail", freesoundAsset(images, {"waveform_m", "waveform_l"})},
         {"waveform", freesoundAsset(images, {"waveform_l", "waveform_m"})}});
  }
  return rows;
}
void freesound(QNetworkAccessManager *net, QString term, int page,
               Callback done) {
  static const QRegularExpression valid("^[A-Za-z0-9._~-]{1,256}$");
  if (!valid.match(token).hasMatch()) {
    done({}, "FREESOUND_API_KEY", false);
    return;
  }
  static const QRegularExpression similar("^similar:([1-9][0-9]{0,9})$");
  auto id = similar.match(term).captured(1);
  Params p{{"query", id.isEmpty() ? term : QStringLiteral("")},
           {"page", QString::number(page)},
           {"page_size", QString::number(perPage)},
           {"fields", "id,name,username,description,tags,type,duration,"
                      "filesize,samplerate,channels,url,previews,license,avg_"
                      "rating,num_downloads,created,images"}};
  if (!id.isEmpty())
    p.push_back({"similar_to", id});
  if (term.isEmpty()) {
    auto collection = net->property("collection").toString();
    bool popular = collection == "downloads";
    p.push_back({"sort", popular ? "downloads_desc" : "created_desc"});
    p.push_back({"group_by_pack", "1"});
  }
  request(
      net, "https://freesound.org/apiv2/search/", p,
      [=](Json data, QString err) {
        if (err.isEmpty() && !data["results"].isArray())
          err = "JSON";
        done(freesoundRows(data), err, data["next"].isString());
      },
      token);
}
QString first(QJsonValue v) {
  auto list = v.toArray();
  return list.isEmpty() ? v.toString() : list.first().toString();
}
bool validItem(QString id) {
  static const QRegularExpression allowed("^[A-Za-z0-9][A-Za-z0-9._-]{0,127}$");
  return allowed.match(id).hasMatch();
}
Json archiveRow(Json doc, Json data) {
  auto id = doc["identifier"].toString();
  auto license = ccLink(first(doc["licenseurl"]));
  if (!validItem(id) || ccName(license).isEmpty() || data["is_dark"].toBool() ||
      data["metadata"].toObject().contains("access-restricted-item"))
    return {};
  static const QStringList audio{"mp3", "ogg",  "wav", "flac",
                                 "m4a", "opus", "oga"};
  Json best;
  int score = 0;
  for (auto item : data["files"].toArray()) {
    auto f = item.toObject();
    auto name = f["name"].toString();
    auto ext = name.section('.', -1).toLower();
    if (!audio.contains(ext) || name.contains('/') || name.contains('\\') ||
        f.contains("private") || name.startsWith('.'))
      continue;
    int rank = (f["source"] == "original" ? 3 : 1) + (ext == "mp3");
    if (rank <= score)
      continue;
    score = rank;
    auto url = "https://archive.org/download/" + id + "/" +
               QString::fromLatin1(QUrl::toPercentEncoding(name));
    best = {{"source", "Internet Archive"},
            {"id", id},
            {"title", first(doc["title"])},
            {"author", first(doc["creator"])},
            {"tags", doc["subject"].isString()
                         ? QJsonValue(Rows{doc["subject"]})
                         : doc.value("subject")},
            {"format", ext},
            {"page", "https://archive.org/details/" + id},
            {"preview", url},
            {"download", url},
            {"date", doc["publicdate"]},
            {"license", ccName(license)},
            {"licenseUrl", license},
            {"week", doc["week"]},
            {"month", doc["month"]},
            {"downloads", doc["downloads"]}};
    auto length = f["length"].toVariant().toDouble();
    if (length > 0)
      best["duration"] = length;
    auto bytes = f["size"].toVariant().toLongLong();
    if (bytes > 0)
      best["size"] = bytes;
  }
  return best;
}
// Read at most two metadata records concurrently and restore the server
// ranking.
struct Batch {
  QNetworkAccessManager *net;
  Callback done;
  Rows docs;
  bool more;
  QList<Json> results;
  int next = 0, pending = 0;
  QString error;
};
void advance(std::shared_ptr<Batch> batch) {
  while (batch->next < batch->docs.size() && batch->pending < 2) {
    int i = batch->next++;
    auto doc = batch->docs.at(i).toObject();
    auto id = doc["identifier"].toString();
    if (!validItem(id) || ccName(ccLink(first(doc["licenseurl"]))).isEmpty())
      continue;
    ++batch->pending;
    QTimer::singleShot(i == 0 ? 0 : 400, batch->net, [=] {
      request(batch->net, "https://archive.org/metadata/" + id, {},
              [=](Json data, QString err) {
                if (!err.isEmpty())
                  batch->error = err;
                batch->results[i] = archiveRow(doc, data);
                --batch->pending;
                advance(batch);
              });
    });
  }
  if (batch->pending == 0) {
    Rows rows;
    for (auto row : batch->results)
      if (!row.isEmpty())
        append(rows, row);
    batch->done(rows, batch->error, batch->more);
  }
}
void archive(QNetworkAccessManager *net, QString term, int page,
             Callback done) {
  QString query =
      "mediatype:audio AND licenseurl:* AND item_size:[1000 TO 12000000]";
  if (!term.isEmpty()) {
    term.replace('"', ' ').replace('\\', ' ');
    query += " AND (title:\"" + term + "\" OR subject:\"" + term +
             "\" OR creator:\"" + term + "\")";
  }
  Params p{{"q", query},
           {"fl[]",
            "identifier,title,downloads,week,month,creator,licenseurl,subject,publicdate"},
           {"output", "json"},
           {"rows", "6"},
           {"page", QString::number(page)}};
  if (term.isEmpty()) {
    QString field = net->property("collection").toString();
    if (field != "week" && field != "month" && field != "downloads")
      field = "publicdate";
    p.push_back({"sort[]", field + " desc"});
  }
  request(net, "https://archive.org/advancedsearch.php", p,
          [=](Json data, QString err) {
            auto response = data["response"].toObject();
            if (!response["docs"].isArray()) {
              done({}, err.isEmpty() ? "JSON" : err, false);
              return;
            }
            auto docs = response["docs"].toArray();
            if (docs.size() > 6) {
              done({}, "JSON", false);
              return;
            }
            auto batch = std::make_shared<Batch>(
                Batch{net,
                      done,
                      docs,
                      response["numFound"].toInteger() > page * 6,
                      {},
                      0,
                      0,
                      {}});
            batch->results.resize(docs.size());
            advance(batch);
          });
}
struct Provider {
  QString name;
  void (*run)(QNetworkAccessManager *, QString, int, Callback);
};
const Provider sources[] = {{"Wikimedia Commons", commons},
                            {"Openverse", openverse},
                            {"Internet Archive", archive},
                            {"Freesound", freesound}};
} // namespace
bool allowedMedia(QUrl url) {
  if (!url.isValid() || safeUrl(url.toString(QUrl::FullyEncoded)).isEmpty())
    return false;
  auto host = url.host();
  return host == "upload.wikimedia.org" || host == "archive.org" ||
         host.endsWith(".archive.org") || host == "freesound.org" ||
         host.endsWith(".freesound.org") || host == "jamendo.com" ||
         host.endsWith(".jamendo.com");
}
QStringList providers() {
  QStringList names;
  for (auto &source : sources)
    names.append(source.name);
  return names;
}
void setFreesoundKey(QString key) { token = key.trimmed(); }
void search(QNetworkAccessManager *net, QString source, QString query, int page,
            Callback done) {
  for (auto &entry : sources)
    if (source == entry.name && page >= 1 && page <= 1000) {
      entry.run(net, query.simplified().left(160), page, done);
      return;
    }
  done({}, "API", false);
}
} // namespace Online
