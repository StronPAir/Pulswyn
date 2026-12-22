#include "../motion.h"
int main(int argc, char **argv) {
  QApplication a(argc, argv);
  QWidget w;
  w.resize(800, 500);
  w.setWindowIcon(QIcon("soundpad-native.svg"));
  w.show();
  QTemporaryDir tmp;
  QSettings s(tmp.filePath("test.ini"), QSettings::IniFormat);
  Motion::load(s);
  auto intro = new Motion::Intro(&w);
  intro->show();
  for (int n = 0; n < 11; n++) {
    intro->frame(n * .1);
    if (w.grab().isNull())
      return 2;
  }
  intro->start();
  QKeyEvent e(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
  QApplication::sendEvent(intro, &e);
  if (intro->isVisible())
    return 3;
  QDialog d(&w);
  Motion::settings(new QFormLayout(&d), s);
  d.show();
  QTimer::singleShot(100, &a, &QApplication::quit);
  return a.exec();
}
