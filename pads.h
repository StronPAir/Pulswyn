#pragma once
#include "design.h"
class PadTile : public Design::Pad {
  QPoint press;

public:
  std::function<void(const QMimeData *)> dropped;
  QString key;
  PadTile(int index, QString k, QWidget *parent)
      : Design::Pad(index, parent), key(k) {
    setAcceptDrops(true);
    setMinimumSize(80, 68);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setIconSize({30, 30});
  }
  void mousePressEvent(QMouseEvent *e) override {
    press = e->pos();
    QPushButton::mousePressEvent(e);
  }
  void mouseMoveEvent(QMouseEvent *e) override {
    if (!(e->buttons() & Qt::LeftButton) || !dropped ||
        (e->pos() - press).manhattanLength() <
            QApplication::startDragDistance())
      return;
    setDown(false);
    auto drag = new QDrag(this);
    auto mime = new QMimeData;
    mime->setData("application/x-native-slot", key.toUtf8());
    drag->setMimeData(mime);
    drag->setPixmap(grab());
    drag->exec(Qt::CopyAction);
    drag->deleteLater();
  }
  void dragEnterEvent(QDragEnterEvent *e) override {
    if (dropped && (e->mimeData()->hasFormat("application/x-native-slot") ||
                    e->mimeData()->hasFormat("application/x-native-clip") ||
                    e->mimeData()->hasUrls()))
      e->acceptProposedAction();
  }
  void dropEvent(QDropEvent *e) override {
    if (dropped) {
      dropped(e->mimeData());
      e->setDropAction(Qt::CopyAction);
      e->accept();
    }
  }
};
