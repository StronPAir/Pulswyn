#include "integrations.h"
#include <QApplication>
#include <QDebug>
#include <QSettings>
#include <QTimer>
#include <QWidget>
#include <fcntl.h>
#include <linux/uinput.h>
#include <unistd.h>
int fd = -1;
int presses = 0, releases = 0;
extern "C" int __wrap_open(const char *path, int flags, ...) {
  assert(strcmp(path, "/dev/uinput") == 0);
  return fd = openat(AT_FDCWD, "/dev/null", flags);
}
extern "C" int __wrap_ioctl(int device, unsigned long, ...) {
  assert(device == fd);
  return 0;
}
extern "C" ssize_t __wrap_write(int device, const void *ptr, size_t n) {
  assert(device == fd);
  auto e = (input_event *)ptr;
  assert(e->code == KEY_F13);
  if (e->value)
    presses++;
  else
    releases++;
  return n;
}
int main(int argc, char **argv) {
  QApplication a(argc, argv);
  a.setOrganizationName("spn-unit");
  a.setApplicationName("test");
  QSettings s;
  s.beginGroup("integration");
  s.setValue("enabled", true);
  s.setValue("duck", true);
  s.setValue("percent", 25);
  s.sync();
  {
    Integrations i;
    auto widget = i.settingsPage();
    delete widget;
    i.playback(true, 1, true);
    assert(!presses);
    i.playback(true, 3, false);
    assert(!presses);
    i.playback(false, 3, false);
    i.playback(true, 3, true);
    assert(presses == 1);
    QTimer::singleShot(2000, &a, [&] {
      qInfo() << i.status();
      i.playback(false, 3, true);
    });
    QTimer::singleShot(2400, &a, [&] {
      assert(releases == 1);
      i.playback(true, 3, true);
      a.quit();
    });
    a.exec();
  }
  assert(presses == 2 && releases == 2);
  qInfo() << "PTT mock OK";
}
