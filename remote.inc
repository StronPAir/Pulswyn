// Remote Control 1.1.2 command vocabulary. UTF-8 lines over a user-only Unix
// socket.
QStringList rcLog;
QString remote(const QString &request) {
  static QRegularExpression call(R"(^([a-zA-Z]+)\s*\((.*)\)$)");
  auto match = call.match(request.trimmed());
  if (!match.hasMatch())
    return "R-400";
  QString op = match.captured(1).toLower(), raw = match.captured(2).trimmed();
  QJsonParseError err;
  auto args = QJsonDocument::fromJson(("[" + raw + "]").toUtf8(), &err).array();
  if (err.error != QJsonParseError::NoError)
    return "R-400";
  if (s.value("rclog", false).toBool()) {
    rcLog.prepend(QTime::currentTime().toString() + "  " + match.captured(1));
    while (rcLog.size() > 150)
      rcLog.removeLast();
  }
  auto val = [&](int i) {
    return i >= 0 && i < args.size() ? QJsonValue(args.at(i)) : QJsonValue();
  };
  auto num = [&](int i, int def = -999999) { return val(i).toInt(def); };
  auto boolean = [&](int i, bool def = false) {
    return val(i).isBool() ? val(i).toBool() : num(i, def) != 0;
  };
  int n = num(0), count = list->topLevelItemCount();
  const QString good = "R-200", bad = "R-400", missing = "R-404";
  if (op == "isalive")
    return good;
  if (op == "istrial")
    return "0";
  if (op == "getversion")
    return "Soundpad Native 1.4";
  if (op == "getremotecontrolversion")
    return "1.1.2";
  if (!loaded)
    return "R-503";
  if (op == "gettitletext")
    return windowTitle();
  if (op == "getstatusbartext")
    return info->text();
  if (op == "getplaystatus")
    return audio.active() ? (audio.paused() ? "PAUSED" : "PLAYING") : "STOPPED";
  if (op == "getplaybackpositioninms")
    return QString::number(qRound64(audio.position() * 1000));
  if (op == "getplaybackdurationinms")
    return QString::number(qRound64(audio.duration() * 1000));
  if (op == "getrecordingpositioninms")
    return QString::number(rec ? recordingPosition(rec) : -1);
  if (op == "getrecordingpeak")
    return QString::number(rec ? recordingPeak(rec) : 0);
  if (op == "getsoundfilecount")
    return QString::number(rows.size());
  if (op == "getvolume")
    return QString::number(volume[2]->value());
  if (op == "ismuted")
    return mute->isChecked() ? "1" : "0";
  if (op == "setvolume") {
    if (n < 0 || n > 200)
      return bad;
    volume[2]->setValue(n);
    return good;
  }
  if (op == "doseekms" || op == "dojumpms") {
    if (!audio.active() || !val(0).isDouble())
      return bad;
    audio.seek(n / 1000. + (op == "dojumpms" ? audio.position() : 0));
    return good;
  }
  if (op == "dosearch" || op == "doresetsearch") {
    search->setText(val(0).toString());
    return good;
  }
  if (op == "doselectnexthit" || op == "doselectprevioushit" ||
      op == "doselectindex" || op == "doscrollto" || op == "doscrollby") {
    if (!count)
      return missing;
    int pos = list->indexOfTopLevelItem(list->currentItem());
    if (op == "doscrollby") {
      if (!val(0).isDouble())
        return bad;
      auto sb = list->verticalScrollBar();
      sb->setValue(
          int(std::clamp<qint64>(0, qint64(sb->value()) + n, sb->maximum())));
      return good;
    }
    if (op.endsWith("hit"))
      n = (pos + (op.contains("next") ? 1 : -1) + count) % count + 1;
    if (n < 1 || n > count)
      return missing;
    auto item = list->topLevelItem(n - 1);
    if (op == "doscrollto")
      list->scrollToItem(item, QAbstractItemView::PositionAtTop);
    else
      list->setCurrentItem(item);
    return good;
  }
  auto group = [&](int idx) {
    return idx == -1 ? section : idx == 0 ? QString() : cats.value(idx - 1);
  };
  auto valid = [&](int idx) { return idx >= -1 && idx <= cats.size(); };
  auto member = [&](const Obj &o, QString c) {
    return c.isEmpty() || cat(o) == c || cat(o).startsWith(c + "/") ||
           (c == "@fav" && o["fav"].toBool()) ||
           (c == "@history" && history.contains(uid(o)));
  };
  if (op == "getsoundlist" || op == "getcategories" || op == "getcategory") {
    bool one = op == "getcategory";
    if (one && !valid(n))
      return missing;
    QString out;
    QXmlStreamWriter xml(&out);
    auto attr = [&](QString k, QString v) { xml.writeAttribute(k, v); };
    auto sound = [&](int i) {
      auto &o = rows.at(i);
      xml.writeStartElement("Sound");
      attr("index", QString::number(i + 1));
      attr("url", path(o));
      attr("title", title(o));
      attr("artist", field(o, "artist"));
      attr("duration", stamp(o["seconds"].toDouble()));
      attr("durationMS",
           QString::number(qRound64(o["seconds"].toDouble() * 1000)));
      attr("playCount", QString::number(o["count"].toInt()));
      attr("tag", field(o, "tag"));
      attr("hotkey", field(o, "key"));
      xml.writeEndElement();
    };
    if (op == "getsoundlist") {
      int from = num(0, 1), to = num(1, rows.size());
      if (from < 1 || to < 0)
        return bad;
      xml.writeStartElement("Soundlist");
      for (int i = from - 1; i < qMin<qsizetype>(to, rows.size()); ++i)
        sound(i);
      xml.writeEndElement();
    } else {
      xml.writeStartElement("Categories");
      for (int i = one ? n : 0; i <= (one ? n : cats.size()); ++i) {
        auto c = group(i);
        xml.writeStartElement("Category");
        attr("index", QString::number(i));
        attr("name", c.isEmpty() ? L("Все звуки") : c);
        attr("selected", c == section ? "true" : "false");
        if (boolean(one ? 2 : 1)) {
          auto ic = categoryIcon(c).pixmap(32, 32);
          QByteArray bytes;
          QBuffer buf(&bytes);
          buf.open(QIODevice::WriteOnly);
          ic.save(&buf, "PNG");
          attr("icon", QString::fromLatin1(bytes.toBase64()));
        }
        if (boolean(one ? 1 : 0))
          for (int j = 0; j < rows.size(); j++)
            if (member(rows.at(j), c))
              sound(j);
        xml.writeEndElement();
      }
      xml.writeEndElement();
    }
    return out;
  }
  if (op == "doselectcategory" || op == "doselectpreviouscategory" ||
      op == "doselectnextcategory") {
    if (op != "doselectcategory")
      n = (cats.indexOf(section) + 1 + (op.contains("next") ? 1 : -1) +
           cats.size() + 1) %
          (cats.size() + 1);
    if (!valid(n))
      return missing;
    section = group(n);
    search->clear();
    rebuild();
    return good;
  }
  if (op == "doaddcategory") {
    int parent = num(1, -1);
    auto name = val(0).toString().trimmed();
    if (!valid(parent) || name.isEmpty() || name.startsWith("@"))
      return bad;
    if (parent > 0)
      name = group(parent) + "/" + name;
    if (cats.contains(name))
      return bad;
    checkpoint();
    cats << name;
    rebuild();
    return good;
  }
  if (op == "doremovecategory") {
    if (n < 1 || !valid(n))
      return missing;
    auto c = group(n);
    checkpoint();
    for (auto &o : rows)
      if (member(o, c))
        o["cat"] = "";
    cats.removeIf([=](QString k) { return k == c || k.startsWith(c + "/"); });
    section.clear();
    rebuild();
    return good;
  }
  if (op == "doaddsound") {
    int ix = args.size() > 2 ? num(1) : -1;
    QString f = val(0).toString();
    if (!valid(ix) || !QFileInfo(f).isFile())
      return missing;
    auto dst = ix == -1 ? folder() : group(ix);
    int insertion = args.size() >= 2 ? num(args.size() - 1, -1) : -1;
    importFiles({QFileInfo(f).absoluteFilePath()}, dst, insertion);
    return good;
  }
  if (op == "doremoveselectedentries") {
    if (list->selectedItems().empty())
      return missing;
    if (boolean(0)) {
      QTimer::singleShot(0, this, [this] { trashSelection(); });
      return "R-202";
    }
    QSet<QString> ids;
    for (auto i : list->selectedItems())
      ids << id(i);
    checkpoint();
    rows.removeIf([&](const Obj &o) { return ids.contains(uid(o)); });
    rebuild();
    return good;
  }
  if (op == "doundo" || op == "doredo") {
    restoreList(op == "doredo");
    return good;
  }
  if (op == "dosavesoundlist") {
    save();
    return good;
  }
  if (op == "dostoprecording") {
    if (rec)
      stopRecording(rec);
    return good;
  }
  if (op == "dostartrecording" || op == "dostartrecordingspeakers" ||
      op == "dostartrecordingmicrophone") {
    if (rec && recordingPosition(rec) >= 0)
      return bad;
    if (op == "dostartrecording")
      recorder(true);
    else {
      recorder(false);
      recordFrom(rec, op.endsWith("microphone"));
    }
    return good;
  }
  if (op == "doplaysound" || op == "doplayrandomsound" ||
      op == "doplaysoundfromcategory" ||
      op == "doplayrandomsoundfromcategory") {
    bool byCat = op.endsWith("category"), random = op.contains("random");
    if (byCat && !valid(n))
      return missing;
    int p = byCat ? 1 : 0, ix = random ? 0 : num(p++);
    int dest = 0;
    if (args.size() > p) {
      if (args.size() != p + 2 || !val(p).isBool() || !val(p + 1).isBool())
        return bad;
      dest = boolean(p) + 2 * boolean(p + 1);
      if (!dest)
        return bad;
    }
    QStringList pool;
    if (byCat && n == -1) {
      for (int i = 0; i < count; i++)
        pool << id(list->topLevelItem(i));
    } else
      for (auto &o : rows)
        if (!byCat || member(o, group(n)))
          pool << uid(o);
    if (random && !pool.isEmpty())
      ix = 1 + QRandomGenerator::global()->bounded(int(pool.size()));
    if (ix < 1 || ix > pool.size())
      return missing;
    if (!QFileInfo::exists(path(get(pool[ix - 1]))))
      return missing;
    play(pool[ix - 1], dest);
    return good;
  }
  if (op == "doplayselectedsound") {
    if (selected().isEmpty())
      return missing;
    play(selected());
    return good;
  }
  static const QMap<QString, QString> map = {
      {"dostopsound", "stop"},
      {"dotogglepause", "pause"},
      {"doplaynextsound", "next"},
      {"doplayprevioussound", "prev"},
      {"dotogglemute", "mute"},
      {"doplaycurrentsoundagain", "again"},
      {"doplaypreviouslyplayedsound", "previous"}};
  if (map.contains(op)) {
    if (op == "doplaypreviouslyplayedsound" && history.size() < 2)
      return missing;
    command(map[op]);
    return good;
  }
  return "R-404";
}
void serve(QLocalSocket *client, bool plain) {
  client->setReadBufferSize(65537);
  connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
  auto read = [this, client, plain] {
    if (client->bytesAvailable() > 65536) {
      client->disconnectFromServer();
      return;
    }
    while (client->canReadLine()) {
      auto line = client->readLine().trimmed();
      auto cmd = QString::fromUtf8(plain ? line : QByteArray::fromBase64(line));
      QString result = "ok";
      if (plain || cmd.startsWith("-rc "))
        result = remote(plain ? cmd : cmd.mid(4));
      else
        command(cmd);
      if (client->bytesToWrite() > 8000000) {
        client->disconnectFromServer();
        return;
      }
      client->write(
          result.replace("\n", "&#10;").replace("\r", "&#13;").toUtf8() + "\n");
      if (!plain) {
        client->disconnectFromServer();
        return;
      }
    }
  };
  connect(client, &QLocalSocket::readyRead, client, read);
  read();
}
