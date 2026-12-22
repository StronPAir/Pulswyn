#include "online/catalog.h"
#include "online/providers.h"
#include <QtTest/QTest>
#include <QtWidgets>

// In-process provider fixtures, no HTTP or real profile.
namespace Online {
QStringList providers() { return {"slow", "fast", "offline"}; }
void setFreesoundKey(QString) {}
void search(QNetworkAccessManager *net, QString source, QString query, int page,
            Callback done) {
  bool slow = source == "slow";
  QTimer::singleShot(slow ? 250 : 10, net, [=] {
    if (source == "offline") {
      done({}, "HTTP 429", false);
      return;
    }
    QJsonObject row{
        {"source", source},
        {"id", QString::number(page)},
        {"title", query + " " + source},
        {"duration", 1.4},
        {"license", "CC0"},
        {"author", "Author"},
        {"preview", "https://example.org/" + source + QString::number(page)},
        {"download", "https://example.org/" + source + QString::number(page)}};
    done({row, row}, {}, page == 1);
  });
}
} // namespace Online
#define CHECK(expr)                                                            \
  if (!(expr)) {                                                               \
    qCritical() << "Failed at line" << __LINE__ << #expr;                      \
    return 1;                                                                  \
  }
int main(int argc, char **argv) {
  qputenv("QT_QPA_PLATFORM", "offscreen");
  QTemporaryDir tmp;
  if (!tmp.isValid())
    return 2;
  for (auto var :
       {"HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"})
    qputenv(var, tmp.path().toUtf8());
  QApplication app(argc, argv);
  app.setOrganizationName("PulswynTest");
  app.setApplicationName("CatalogTest");
  Catalog catalog;
  catalog.resize(800, 600);
  catalog.show();
  auto list = catalog.findChild<QListWidget *>("onlineResults");
  auto query = catalog.findChild<QLineEdit *>("onlineQuery");
  CHECK(query && list);
  bool uwu = false, localImport = false;
  for (auto b : catalog.findChildren<QPushButton *>()) {
    if (b->accessibleName() != "Источники") continue;
    QTimer::singleShot(30, &catalog, [&] {
      auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
      if (!menu) { QApplication::closeAllWindows(); return; }
      for (auto action : menu->actions()) {
        if (action->text().startsWith("UwUpad")) uwu = action->isEnabled();
        if (action->text().startsWith("Добавить скачанные")) localImport = action->isEnabled();
      }
      menu->close();
    });
    b->click();
  }
  CHECK(uwu && localImport);
  query->setText("old");
  QTest::keyClick(query, Qt::Key_Return);
  query->setText("смех");
  QTest::keyClick(query, Qt::Key_Return);
  QTest::qWait(100);
  CHECK(list->count() == 1);
  CHECK(list->item(0)->data(Qt::UserRole).toJsonObject()["title"] ==
        "смех fast");
  QTest::qWait(250);
  CHECK(list->count() == 2);
  CHECK(list->item(0)->data(Qt::UserRole).toJsonObject()["title"] ==
        "смех slow");
  for (auto b : catalog.findChildren<QPushButton *>())
    if (b->text() == "Ещё")
      b->click();
  QTest::qWait(350);
  CHECK(list->count() == 4);
  for (auto size : {QSize(600, 400), QSize(800, 600), QSize(960, 540),
                    QSize(1280, 720), QSize(1920, 1080)}) {
    catalog.resize(size);
    QTest::qWait(40);
    auto r = list->visualItemRect(list->item(0));
    CHECK(r.width() >= 300 && r.height() >= 60);
    CHECK(list->viewport()->rect().contains(r.center()));
    CHECK(catalog.size() == size);
  }
  auto r = list->visualItemRect(list->item(0));
  bool compact = false;
  QTimer::singleShot(40, &catalog, [&] {
    auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    if (!menu) return;
    QTimer::singleShot(40, &catalog, [&] {
      auto dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget());
      if (!dlg) return;
      auto text = dlg->findChild<QPlainTextEdit *>();
      auto toggle = dlg->findChild<QToolButton *>();
      if (text && toggle && !text->isVisible()) {
        auto initial = dlg->height();
        toggle->click();
        compact = text->isVisible() && dlg->height() > initial;
        toggle->click();
        compact = compact && !text->isVisible() && dlg->height() == initial;
      }
      dlg->accept();
    });
    menu->actions().first()->trigger();
    menu->close();
  });
  emit list->customContextMenuRequested(r.center());
  CHECK(compact);
  bool played = false, added = false;
  QObject::connect(&catalog, &Catalog::preview, [&](QJsonObject row) {
    played = true;
    catalog.setPreview(row, 0, false);
    catalog.setPreview(row, 40, true);
  });
  QObject::connect(&catalog, &Catalog::download, [&](QJsonObject row) {
    added = true;
    catalog.setDownload(row, 100, "file");
  });
  auto click = [list](QPoint p) {
    QCursor::setPos(list->viewport()->mapToGlobal(p));
    QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, p);
  };
  click(QPoint(r.left() + 24, r.center().y()));
  CHECK(played);
  catalog.setWaveform(QByteArray(512, 64));
  app.processEvents();
  int seek = -1;
  QObject::connect(&catalog, &Catalog::seek, [&](int value) { seek = value; });
  for (auto slider : catalog.findChildren<QSlider *>())
    if (slider->maximum() == 1000)
      QTest::mouseClick(slider, Qt::LeftButton, {}, slider->rect().center());
  CHECK(seek >= 490 && seek <= 510);
  CHECK(!QSettings().value("online/recent").toByteArray().isEmpty());
  click(QPoint(r.right() - 51, r.center().y()));
  CHECK(added);
  click(QPoint(r.right() - 83, r.center().y()));
  CHECK(!QSettings().value("online/favorites").toByteArray().isEmpty());
  auto feed = catalog.findChild<QComboBox *>("onlineCollection");
  CHECK(feed && feed->findData("personal") > 0);
  query->clear();
  feed->setCurrentIndex(feed->findData("personal"));
  QTest::qWait(350);
  CHECK(list->count() == 2);
  // Both share the favorite's author, but only the fast result is unseen.
  CHECK(list->item(0)->data(Qt::UserRole).toJsonObject()["source"] == "fast");
  feed->setCurrentIndex(feed->findData("new"));
  QTest::qWait(350);
  CHECK(list->count() == 0); // Fixtures contain no publishing dates.
  QSettings().setValue("online/network", false);
  Catalog offline;
  offline.show();
  auto repeat = offline.findChild<QLineEdit *>("onlineQuery");
  repeat->setText("смех");
  QTest::keyClick(repeat, Qt::Key_Return);
  CHECK(offline.findChild<QListWidget *>("onlineResults")->count() == 2);
  qInfo() << "Catalog tests passed";
}
