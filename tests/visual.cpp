#define main nativeMain
#include "../main.cpp"
#undef main
int main(int argc, char **argv) {
  QTemporaryDir tmp;
  if (!tmp.isValid())
    return 1;
  for (auto var : {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_CACHE_HOME"})
    qputenv(var, tmp.path().toUtf8());
  qputenv("SPN_SOURCE", "no-device");
  qputenv("SPN_TARGET", "no-stream");
  qputenv("SPN_SINK", "no-device");
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QApplication app(argc, argv);
  app.setQuitOnLastWindowClosed(false);
  Design::install(app);
  Language language; if(qEnvironmentVariableIsSet("PULSWYN_EN_TEST")){QSettings().setValue("ui/language","en");language.apply();}
  QTranslator tr;
  if (!qEnvironmentVariableIsSet("PULSWYN_EN_TEST") && tr.load("qtbase_ru", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
    app.installTranslator(&tr);
  Window w;
  w.show();
  auto wait = [](int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
  };
  auto snap = [&](QWidget *widget, QString file) {
    wait(300);
    if (!widget || !widget->grab().save("build/" + file + ".png"))
      qFatal("Screenshot failed");
  };
  for (int n = 0; n < 100 && !w.loaded; n++)
    wait(100);
  if (!w.loaded)
    return 2;
  wait(450);
#include "discover.inc"
  for (auto size : {QSize(600, 400), QSize(600, 860), QSize(934, 514), QSize(800, 600), QSize(960, 540), QSize(1280,720), QSize(1920,1080),
                    QSize(1140, 720), QSize(2560, 1440), QSize(600, 400)}) {
    w.resize(size);
    wait(90);
    qInfo() << size << w.size() << w.devicePixelRatioF();
    if (w.size() != size)
      qFatal("layout minimum regression");
    if (size.width() == 600 || !qEnvironmentVariableIsSet("SIZE_ONLY"))
      snap(&w, QString("adaptive%1x%2-%3")
                   .arg(size.width()).arg(size.height())
                   .arg(w.devicePixelRatioF()));
  }
  if (w.rows.size()!=6 || w.pads[0]->text().isEmpty()) qFatal("Missing initial track");
  w.command("local");
  for(int n=0; n<150 && w.audio.position()<=0; ++n)wait(100);
  if(w.audio.position()<=0 || !w.audio.active())qFatal("Playback failed");
  auto scale=QString::number(w.devicePixelRatioF());
  snap(&w, "playing-small-"+scale);
  w.resize(1280,720);
  snap(&w,"playing-"+scale);
  w.audio.setPaused(true);
  snap(&w,"paused-"+scale);
  w.command("stop");
  if (qEnvironmentVariableIsSet("SIZE_ONLY"))
    return 0;
  w.showFullScreen();
  snap(&w,"fullscreen");
  w.showNormal();
  w.resize(1140, 720);
  snap(&w, "main");
  auto intro = new Motion::Intro(&w);
  intro->show();
  for (int n = 0; n <= 63; n++) {
    intro->frame(n / 63.);
    if (!w.grab().save(QString("build/frame%1.png").arg(n, 3, 10, QChar('0'))))
      return 4;
  }
  delete intro;
  for (int i = 0; i < 12; i++) {
    w.canvasTheme->apply({{"preset", i}});
    snap(&w, QString("preset%1").arg(i));
  }
  for (auto f : {"dusk.png", "demo.mp4"}) {
    auto path = QFileInfo(QString("build/") + f);
    w.canvasTheme->apply(
        {{"wall", 7}, {"file", path.absoluteFilePath()}, {"opacity", 54}});
    auto media = w.findChild<QMediaPlayer *>();
    if (path.suffix() == "mp4" && !media)
      return 5;
    for (int n = 0; media && n < 100 && media->position() <= 0; n++)
      wait(100);
    wait(250);
    snap(&w, "wall-" + path.baseName());
    if (auto player = w.findChild<QMediaPlayer *>()) {
      qInfo() << "Video playback" << player->position()
              << player->errorString();
      if (player->position() <= 0)
        return 6;
      w.hide();
      wait(80);
      if (player->playbackState() == QMediaPlayer::PlayingState)
        return 7;
      w.show();
    }
  }
  w.canvasTheme->apply({});
  w.resize(1904, 1064);
  snap(&w, "large");
  w.resize(934, 514);
  snap(&w, "small");
  w.compact(true);
  snap(&w, "compact");
  w.compact(false);
  w.resize(1100, 700);
  w.edit();
  wait(300);
  for (auto d : app.topLevelWidgets())
    if (d->isVisible() && d != &w && d->windowTitle().startsWith("Редактор")) {
      for (int n = 0; n < 600 && !d->isEnabled(); ++n)
        wait(100);
      if (!d->isEnabled())
        return 3;
      snap(d, "editor");
    }
  w.showMixer();
  snap(w.mixer, "mixer");
  w.mixer->hide();
  w.floatPads();
  snap(w.floating, "pads");
  w.floating->hide();
  w.tts();
  snap(w.speechDialog, "speech");
  w.speechDialog->hide();
  w.recorder(false);
  wait(400);
  snap(w.rec, "record");
  w.rec->hide();
  for (int i = 0; i < 12; i++) {
    QTimer::singleShot(100, [&] {
      auto d = app.activeModalWidget();
      snap(d, "settings" + QString::number(i));
      d->close();
    });
    w.settings(i);
  }
  QTimer::singleShot(100, [&] {
    auto d = app.activeModalWidget();
    snap(d, "properties");
    d->close();
  });
  w.properties();
  QTimer::singleShot(100, [&] {
    auto m = app.activePopupWidget();
    snap(m, "context");
    m->close();
  });
  w.context();
}
