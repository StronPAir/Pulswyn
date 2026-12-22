// Offline tests by default. Pass --live QUERY to check real providers.
// c++ -fPIC -std=c++20 tests/providers.cpp $(pkg-config --cflags --libs Qt6Network) -o /tmp/providers
#include "../online/providers.cpp"
#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <cassert>
using namespace Online;
#include "fixtures.h"
void freesoundChecks() {
  Fixtures net;
  auto previous = token;
  setFreesoundKey({});
  bool rejected = false;
  search(&net, "Freesound", "rain", 1, [&](Rows, QString error, bool) {
    rejected = error == "FREESOUND_API_KEY";
  });
  assert(rejected && net.calls == 0);
  setFreesoundKey("fixture-only");
  net.body = R"({"next":"https://freesound.org/apiv2/search/?page=2","results":[
    {"id":43, "name":"Thunder", "license":"https://creativecommons.org/licenses/by/4.0/",
     "previews":{"preview-hq-mp3":"https://archive.org/no.mp3",
                 "preview-hq-ogg":"https://cdn.freesound.org/yes.ogg"},
     "images":{"waveform_m":"https://cdn.freesound.org/m.png",
               "waveform_l":"https://cdn.freesound.org/l.png"}},
    {"name":"Missing ID", "previews":{"preview-hq-mp3":"https://cdn.freesound.org/bad.mp3"}}
  ]})";
  auto run = [&](QString term) {
    bool called = false;
    search(&net, "Freesound", term, 1, [&](Rows rows, QString err, bool more) {
      assert(!called && err.isEmpty() && more && rows.size() == 1);
      auto row = rows.first().toObject();
      assert(row["preview"] == "https://cdn.freesound.org/yes.ogg");
      assert(row["waveform"] == "https://cdn.freesound.org/l.png");
      assert(row["thumbnail"] == "https://cdn.freesound.org/m.png");
      assert(!row.contains("download"));
      called = true;
    });
    QCoreApplication::processEvents();
    assert(called && !net.url.toString().contains("fixture-only"));
    return QUrlQuery(net.url);
  };
  auto related = run("similar:42");
  assert(related.queryItemValue("similar_to") == "42");
  assert(related.queryItemValue("query").isEmpty());
  assert(!run("similar:42 rain").hasQueryItem("similar_to"));
  assert(run({}).queryItemValue("sort") == "created_desc");
  net.setProperty("collection", "downloads");
  auto popular = run({});
  assert(popular.queryItemValue("sort") == "downloads_desc");
  assert(popular.queryItemValue("group_by_pack") == "1");
  setFreesoundKey(previous);
}
void transportChecks() {
  Fixtures net;
  auto check = [&](QString expected, bool next = false) {
    bool called = false;
    search(&net, "Openverse", "смех & +", 2,
           [&](Rows rows, QString error, bool more) {
             assert(!called && rows.isEmpty() && error == expected &&
                    more == next);
             called = true;
           });
    QCoreApplication::processEvents();
    assert(called);
  };
  net.body = R"({"page_count":4,"results":[]})";
  check({}, true);
  assert(QUrlQuery(net.url).queryItemValue("q", QUrl::FullyDecoded) ==
         "смех & +");
  assert(QUrlQuery(net.url).queryItemValue("page") == "2");
  net.body = "not JSON";
  check("JSON");
  for (int code : {302, 401, 403, 404, 429}) {
    net.status = code;
    check("HTTP " + QString::number(code));
  }
  int before = net.calls;
  check("HTTP 429");
  assert(before == net.calls);
  cooldown.clear();
  bool stale = false;
  {
    Fixtures obsolete;
    search(&obsolete, "Openverse", "old", 1,
           [&](Rows, QString, bool) { stale = true; });
  }
  QCoreApplication::processEvents();
  assert(!stale);
}
int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  transportChecks();
  freesoundChecks();
  auto parse = [](QByteArray data) {
    return QJsonDocument::fromJson(data).object();
  };
  assert(!allowedMedia(QUrl("https://archive.org.evil.test/f")));
  assert(!allowedMedia(QUrl("https://evil@upload.wikimedia.org/f")));
  assert(!allowedMedia(QUrl("http://archive.org/f")));
  assert(!allowedMedia(QUrl("https://archive.org:8080/f")));
  auto wm = commonsRows(parse(
      R"({"query":{"pages":[{"pageid":1,"title":"File:смех.ogg","imageinfo":[{"url":"https://upload.wikimedia.org/1.ogg","extmetadata":{"Artist":{"value":"<b>Bob</b>"}}}]}]}})"));
  assert(wm.size() == 1 && wm.first().toObject()["author"] == "Bob" &&
         !wm.first().toObject().contains("download"));
  auto split = parse(R"json({"query":{"pages":[{"pageid":8008533,"title":"File:El Noi de la Mare (guitar).ogg","revisions":[{"slots":{"main":{"content":"===Composition===\n{{PD-old-100-expired}}\n===Recording and Performance===\n{{self|cc-by-sa-3.0|GFDL}}"}}}],"imageinfo":[{"url":"https://upload.wikimedia.org/file.ogg","extmetadata":{"LicenseShortName":{"value":"Public domain"}}}]}]}})json");
  auto recording = commonsRows(split).first().toObject();
  assert(recording["license"] == "CC BY-SA 3.0");
  assert(recording["licenseUrl"] == "https://creativecommons.org/licenses/by-sa/3.0/");
  auto unknown = QJsonDocument(split).toJson().replace("cc-by-sa-3.0", "unknown");
  assert(!commonsRows(QJsonDocument::fromJson(unknown).object()).first().toObject().contains("download"));
  auto ov = openverseRows(parse(
      R"({"results":[{"id":"a","title":"Hey","url":"https://cdn.freesound.org/a.mp3","license_url":"https://creativecommons.org/publicdomain/zero/1.0/","duration":2100,"tags":[{"name":"wow"}]},{"id":"b","title":"Bad","url":"file:///tmp/foo"}]})"));
  assert(ov.size() == 1 &&
         ov.first().toObject()["duration"].toDouble() == 2.1 &&
         ov.first().toObject()["license"] == "CC0 1.0");
  auto fs = freesoundRows(parse(
      R"({"results":[{"id":42,"name":"Rain","previews":{"preview-hq-mp3":"https://cdn.freesound.org/rain.mp3"}}]})"));
  assert(fs.size() == 1 && !fs.first().toObject().contains("download"));
  auto ia = archiveRow(
      parse(
          R"({"identifier":"item","title":"Test","licenseurl":"http://creativecommons.org/licenses/by/4.0/"})"),
      parse(
          R"({"files":[{"name":"../foo.mp3"},{"name":"1 2.wav","size":"256","length":"5.4","source":"original"}]})"));
  assert(ia["download"] == "https://archive.org/download/item/1%202.wav" &&
         ia["duration"].toDouble() == 5.4);
  assert(!validItem("../x"));
  assert(openverseRows({}).isEmpty() && commonsRows({}).isEmpty());
  qDebug() << "Parser checks OK";
  if (!app.arguments().contains("--live"))
    return 0;
  auto sources = providers();
  if (token.isEmpty())
    sources.removeAll("Freesound");
  auto collection = app.arguments().value(3);
  if (!collection.isEmpty())
    sources = {"Internet Archive"};
  int pending = sources.size();
  QNetworkAccessManager net;
  net.setProperty("collection", collection);
  QTimer::singleShot(0, &app, [&] {
    for (auto source : sources)
      search(&net, source, app.arguments().value(2), 1,
             [&, source](Rows rows, QString err, bool more) {
               qDebug() << source << collection << rows.size() << err << more;
               if (!rows.isEmpty())
                 qDebug() << rows.first().toObject()["title"]
                          << rows.first().toObject()["download"] << rows.first().toObject()["license"] << rows.first().toObject()[collection];
               if (!--pending)
                 app.quit();
             });
  });
  return app.exec();
}
