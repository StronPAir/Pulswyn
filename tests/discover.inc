// Opt-in end-to-end catalog check. Requires a private PipeWire server.
if (qEnvironmentVariableIsSet("PULSWYN_LIVE_TEST")) {
  if (!qEnvironmentVariable("PIPEWIRE_REMOTE").startsWith("spn-sandbox-"))
    return 81;
  w.resize(1140, 720);
  w.discover();
  auto c = w.catalog;
  auto input = c->findChild<QLineEdit *>("onlineQuery");
  auto results = c->findChild<QListWidget *>("onlineResults");
  auto until = [&](auto condition, int ms) {
    QElapsedTimer clock;
    clock.start();
    while (!condition() && clock.elapsed() < ms)
      wait(80);
    return condition();
  };
  auto search = [&](QString term) {
    input->setText(term);
    emit input->returnPressed();
    until(
        [&] {
          return results->count() > 0 &&
                 !results->item(0)->data(Qt::UserRole).toJsonObject().isEmpty();
        },
        45000);
    wait(3500);
    qInfo() << term << results->count();
  };
  wait(800);
  snap(c, "home");
  search("bruh");
  snap(c, "discover");
  c->resize(600, 400);
  snap(c, "discover-small");
  c->resize(1140, 720);
  QSet<QString> sources;
  auto collect = [&] {
    for (int i = 0; i < results->count(); ++i) {
      auto r = results->item(i)->data(Qt::UserRole).toJsonObject();
      auto source = r["source"].toString();
      if (r["download"].toString().isEmpty() || sources.contains(source) ||
          r["size"].toDouble() > 3000000 || r["duration"].toDouble() > 25)
        continue;
      qInfo() << "add" << source << r["title"];
      sources.insert(source);
      emit c->download(r);
    }
  };
  collect();
  search("смех");
  snap(c, "discover-ru");
  collect();
  search("vine boom");
  collect();
  until([&] { return w.rows.size() >= sources.size() + 6; }, 45000);
  w.transfers->show();
  snap(w.transfers, "downloads");
  w.transfers->hide();
  if (w.rows.size() < 7)
    return 82;
  auto n = w.rows.size();
  for (auto row : w.rows)
    if (row.contains("online")) {
      qInfo() << row["name"] << row["seconds"]
              << row["online"].toObject()["license"];
      if (!QFileInfo::exists(path(row)) || row["seconds"].toDouble() <= 0)
        return 83;
      emit c->download(row["online"].toObject());
    }
  auto r = w.rows.last()["online"].toObject();
  r["id"] = "content-check";
  emit c->download(r);
  w.play(uid(w.rows.first()), 1);
  emit c->preview(w.rows.last()["online"].toObject());
  auto recent = [&] {
    return !QSettings().value("online/recent").toByteArray().isEmpty();
  };
  bool heard = until(recent, 25000);
  qInfo() << "Preview started" << heard << "local playback" << w.audio.active();
  snap(c, "preview");
  QProcess::execute("pw-link", {"-l"});
  emit c->pausePreview();
  wait(150);
  emit c->seek(300);
  emit c->pausePreview();
  wait(200);
  emit c->stopPreview();
  w.command("stop");
  wait(2000);
  qInfo() << "After duplicates" << w.rows.size();
  if (w.rows.size() != n)
    return 84;
  w.save();
  QFile db(w.lib);
  if (!db.open(QIODevice::ReadOnly) ||
      QJsonDocument::fromJson(db.readAll())["rows"].toArray().size() != n)
    return 85;
  auto feed = c->findChild<QComboBox *>("onlineCollection");
  if (!feed)
    return 87;
  input->clear();
  feed->setCurrentIndex(feed->findData("week"));
  bool chart = until([&] {
    return results->count() && results->item(0)->data(Qt::UserRole)
       .toJsonObject()["week"].toDouble()>0;
  }, 30000);
  qInfo() << "Weekly chart" << chart;
  if (chart)
    snap(c, "weekly");
  c->hide();
  snap(&w, "library");
  return heard ? 0 : 86;
}
