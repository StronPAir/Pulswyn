#include <QTcpServer>
#include <QTcpSocket>
#define main nativeMain
#include "../main.cpp"
#undef main
#include <cassert>
void waitFor(std::function<bool()> done) {
  QElapsedTimer time;
  time.start();
  while (!done()) {
    qApp->processEvents();
    QThread::msleep(12);
    if (time.elapsed() > 50000)
      qFatal("timeout");
  }
}
int main(int argc, char **argv) {
  QTemporaryDir tmp;
  assert(tmp.isValid());
  for (auto key : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"})
    qputenv(key, tmp.path().toUtf8());
  qputenv("SPN_SOURCE", "no-device");
  qputenv("SPN_SINK", "no-device");
  qputenv("SPN_TARGET", "no-stream");
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication a(argc, argv);
  a.setApplicationName("SoundpadValidation");
  a.setOrganizationName("Local");
  a.setStyle("Fusion");
  Window w;
  w.resize(934, 514);
  w.show();
  waitFor([&] { return w.loaded; });
  assert(w.rows.size() == 6 && w.rows.first()["cat"].toString().isEmpty() && w.actions.size() == w.labels.size());
  assert(w.pads[0]->text().contains("Bloom",Qt::CaseInsensitive));
  w.rows.resize(1);
  w.refresh();
  w.padPage(1);
  w.pads[0]->click();
  assert(w.pads[0]->text().contains("Bloom",Qt::CaseInsensitive));
  w.padPage(-1);
  w.command("volume fx 175");
  assert(w.volume[1]->value() == 175);
  w.showMixer();
  w.boost->setValue(6);
  assert(w.s.value("boost").toInt() == 6);
  w.block->toggle();
  assert(w.s.value("voiceblock").toBool());
  w.delayMs->setValue(100);
  w.normalization->setCurrentIndex(2);
  assert(w.s.value("adjust").toInt() == 2);
  w.mixer->close();
  w.rows[0]["tag"] = "test-tag";
  w.refresh();
  w.search->setText("test-tag");
  assert(w.list->topLevelItemCount() == 1);
  w.search->clear();
  w.command("mode 3");
  w.command("local");
  waitFor([&] { return w.audio.position() > 0; });
  assert(w.mode == 3);
  w.command("stop");
  fprintf(stderr, "Hotbar, tags, volume, normalization, block, delay and route "
                  "override OK\n");
  w.tts();
  auto input = w.findChild<QPlainTextEdit *>();
  assert(input);
  input->setPlainText("Проверка синтеза речи");
  for (auto b : w.findChildren<QPushButton *>())
    if (b->text() == "В библиотеку")
      b->click();
  waitFor([&] { return w.rows.size() == 2; });
  assert(w.rows.last()["seconds"].toDouble() > 0.3);
  fprintf(stderr, "Russian TTS imported %.2f sec\n",
          w.rows.last()["seconds"].toDouble());
  for (int i = 0; i < 12; i++) {
    QTimer::singleShot(100, [] {
      auto d = qobject_cast<QDialog *>(QApplication::activeModalWidget());
      assert(d);
      d->accept();
    });
    w.settings(i);
  }
  fprintf(stderr, "All settings pages opened OK\n");
  w.checkpoint();
  w.rows.clear();
  w.restoreList(false);
  assert(w.rows.size() == 2);
  w.restoreList(true);
  assert(w.rows.empty());
  w.restoreList(false);
  assert(w.rows.size() == 2);
  assert(w.writeList(w.listDirectory() + "/sample.json"));
  QTimer::singleShot(100, [] {
    auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    assert(box);
    box->button(QMessageBox::Yes)->click();
  });
  w.replaceList({});
  assert(w.rows.empty());
  QTimer::singleShot(100, [] {
    auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    assert(box);
    box->button(QMessageBox::Yes)->click();
  });
  w.replaceList(w.listDirectory() + "/sample.json");
  assert(w.rows.size() == 2);
  fprintf(stderr, "List backup, restore, undo and redo OK\n");
  w.floatPads();
  assert(w.tiles->count() == 6);
  w.s.setValue("gridCols", 5);
  w.renderTiles();
  assert(w.tiles->count() == 10);
  w.floating->close();
  auto duplicate = w.rows.first();
  duplicate["cat"] = "Test/Nested";
  duplicate["id"] = "duplicate";
  w.rows.append(duplicate);
  w.rebuild();
  auto target = tmp.filePath("test.spl");
  w.saveSpl(target);
  auto reloaded = scanFiles({target}, "");
  assert(reloaded.size() == 3);
  bool found = false;
  for (auto o : reloaded)
    if (cat(o.toObject()) == "Test/Nested")
      found = true;
  assert(found);
  fprintf(stderr, "Floating grid and SPL round-trip with shared file OK\n");
  w.s.setValue("code/" + hashKey("Test/Nested"), "27");
  w.command("hot numgroup2");
  w.command("hot numgroup7");
  w.command("hot numdonegroup");
  assert(w.section == "Test/Nested");
  fprintf(stderr, "Numeric category code passed\n");
  QTcpServer fixture;
  assert(fixture.listen(QHostAddress::LocalHost, 0));
  QObject::connect(&fixture, &QTcpServer::newConnection, &fixture, [&] {
    auto c = fixture.nextPendingConnection();
    QObject::connect(c, &QTcpSocket::readyRead, c, [c] {
      if (!c->canReadLine())
        return;
      c->readAll();
      QFile wav("sounds/Bloom.mp3");
      assert(wav.open(QIODevice::ReadOnly));
      QByteArray body = wav.readAll();
      c->write(
          "HTTP/1.1 200 OK\r\nContent-Type: audio/mpeg\r\nContent-Disposition: "
          "attachment; "
          "filename*=UTF-8''%D0%A2%D0%B5%D1%81%D1%82.mp3\r\nContent-Length: " +
          QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" +
          body);
      c->disconnectFromHost();
    });
  });
  QTimer::singleShot(100, [] {
    auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
    assert(box && box->windowTitle() == "Импорт по ссылке");
    box->button(QMessageBox::Yes)->click();
  });
  w.command(QString("soundpad://sound/url/http://127.0.0.1:%1/test")
                .arg(fixture.serverPort()));
  waitFor([&] {
    return w.rows.size() == 4 || !w.info->text().startsWith("Загрузка");
  });
  assert(w.rows.size() == 4 && path(w.rows.last()).endsWith("-Тест.mp3"));
  fprintf(stderr, "Web import, prompt and UTF-8 download name passed\n");
  w.save();
}
