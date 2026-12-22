#pragma once
#include "motion.h"
#include <QtWidgets>

namespace Design {
inline QString root() {
  static const QString dir = [] {
    auto local = QCoreApplication::applicationDirPath() + "/../";
    if (QFileInfo::exists(local + "theme.qss"))
      return local;
    return QDir::homePath() + "/.local/share/soundpad-native/";
  }();
  return dir;
}
inline QIcon glyph(QString key) {
  return QIcon(root() + "icons/" + key + ".svg");
}
inline QLabel *heading(QString text) {
  auto l = new QLabel(text);
  l->setObjectName("heading");
  l->setTextFormat(Qt::PlainText);
  return l;
}
inline void install(QApplication &app) {
  app.setStyle("Fusion");
  new Motion::Interactions(app);
  QFont font;
  font.setFamilies({"Inter", "Adwaita Sans", "Noto Sans"});
  font.setPixelSize(13);
  app.setFont(font);
  QPalette p;
  for (auto role : {QPalette::Window, QPalette::Button, QPalette::Base,
                    QPalette::AlternateBase})
    p.setColor(role, QColor("#15171e"));
  for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText,
                    QPalette::HighlightedText}) {
    p.setColor(role, QColor("#eef0f6"));
    p.setColor(QPalette::Disabled, role, QColor("#818595"));
  }
  p.setColor(QPalette::Highlight, QColor("#23574f"));
  p.setColor(QPalette::PlaceholderText, QColor("#9197a9"));
  p.setColor(QPalette::Link, QColor("#68ebcc"));
  app.setPalette(p);
}
inline QColor primary("#65ebca"), secondary("#b195ff"), ink("#eef0f6");
inline int radius = 7;
inline QColor accent(int i) {
  if (i % 6 == 0)
    return primary;
  if (i % 6 == 1)
    return secondary;
  static const QColor colors[] = {"#53edca", "#b195ff", "#ff8c9e",
                                  "#65baff", "#ffbd69", "#88dc87"};
  return colors[i % 6];
}
class ElidedLabel : public QLabel {
public:
  explicit ElidedLabel(const QString &s = {}) : QLabel(s) {
    setTextFormat(Qt::PlainText);
    setMinimumWidth(60);
  }
  void paintEvent(QPaintEvent *event) override {
    if (fontMetrics().horizontalAdvance(text()) <= contentsRect().width())
      return QLabel::paintEvent(event);
    QPainter painter(this);
    painter.drawText(contentsRect(), Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), Qt::ElideRight,
                                              contentsRect().width()));
  }
};

class ActionButton : public QPushButton {
  QVariantAnimation glow;

public:
  ActionButton(QIcon icon, QString text) : QPushButton(icon, text) {
    setCursor(Qt::PointingHandCursor);
    glow.setStartValue(0);
    glow.setEndValue(18);
    glow.setDuration(145);
    connect(&glow, &QVariantAnimation::valueChanged, this,
            [this] { update(); });
  }
  void enterEvent(QEnterEvent *e) override {
    Motion::hover(glow, "ui", 145, true);
    QPushButton::enterEvent(e);
  }
  void leaveEvent(QEvent *e) override {
    Motion::hover(glow, "ui", 145, false);
    QPushButton::leaveEvent(e);
  }
  void paintEvent(QPaintEvent *e) override {
    QPushButton::paintEvent(e);
    int a = glow.currentValue().toInt();
    if (!a || isDown())
      return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(220, 255, 248, a));
    int r = objectName() == "go" ? 19 : 7;
    p.drawRoundedRect(rect(), r, r);
  }
};

class KeyBadge : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter *p, const QStyleOptionViewItem &opt,
             const QModelIndex &idx) const override {
    QStyleOptionViewItem o(opt);
    initStyleOption(&o, idx);
    auto label = o.text;
    o.text.clear();
    o.widget->style()->drawControl(QStyle::CE_ItemViewItem, &o, p, o.widget);
    p->save();
    p->setClipRect(opt.rect);
    p->setRenderHint(QPainter::Antialiasing);
    if (label.isEmpty()) {
      p->setPen(QColor("#53596a"));
      p->drawText(opt.rect.adjusted(6, 0, 0, 0), Qt::AlignVCenter, "—");
    } else {
      auto f = o.font;
      f.setPixelSize(11);
      p->setFont(f);
      auto fm = p->fontMetrics();
      QRect box(opt.rect.left() + 4, opt.rect.center().y() - 10,
                qMin(opt.rect.width() - 8, fm.horizontalAdvance(label) + 14),
                21);
      p->setBrush(QColor("#292e39"));
      p->setPen(QColor("#414858"));
      p->drawRoundedRect(box, 5, 5);
      p->setPen(QColor("#dce3f2"));
      p->drawText(box, Qt::AlignCenter,
                  fm.elidedText(label, Qt::ElideMiddle, box.width() - 8));
    }
    p->restore();
  }
};
inline QJsonObject visual;
inline quint64 visualRevision = 0;
inline int setting(QString k, int def, int low, int high) {
  return qBound(low, visual.value(k).toInt(def), high);
}
inline QColor token(QString k, QColor def) {
  QColor c(visual.value(k).toString());
  return c.isValid() ? c : def;
}
inline QColor panel("#171920");
class Pad : public QPushButton {
  // Animated wallpapers expose stationary pads every frame. Reuse their
  // transparent raster within Qt's bounded cache, never cache live meters.
  struct Face {
    quint64 revision;
    QSize size;
    qreal dpr;
    QString title, time, shortcut;
    QFont font;
    bool focused;
    bool operator==(const Face &) const = default;
  };
  Face cached{};
  QPixmapCache::Key faceKey;
  int slot;
  QVariantAnimation hover, signal;
  double level = 0, phase = 0;
  bool active = false, paused = false;

public:
  explicit Pad(int index, QWidget *parent = nullptr)
      : QPushButton(parent), slot(index) {
    setProperty("_pad", true);
    setCursor(Qt::PointingHandCursor);
    hover.setStartValue(0.);
    hover.setEndValue(1.);
    connect(&hover, &QVariantAnimation::valueChanged, this,
            [this] { update(); });
    connect(&signal, &QVariantAnimation::valueChanged, this,
            [this](QVariant v) {
              level = v.toDouble();
              update();
            });
  }
  void playback(bool playing, bool pause, double amplitude, double position) {
    const bool animate = Motion::enabled("pads") && Motion::enabled("signal") &&
                         isVisible() && !window()->isMinimized();
    const double target =
        playing && !pause && animate
            ? qBound(.12,
                     .12 + amplitude * setting("sensitivity", 100, 10, 300) /
                               100.,
                     1.)
            : 0.;
    const double next =
        target > 0 ? position * setting("rate", 100, 0, 300) * .022 : 0.;
    if (playing == active && paused == pause && level == target &&
        phase == next && signal.state() != QAbstractAnimation::Running)
      return;
    active = playing;
    paused = pause;
    phase = next;
    if (signal.endValue().toDouble() != target || !animate) {
      signal.stop();
      signal.setStartValue(level);
      signal.setEndValue(target);
      if (animate && target != level) {
        signal.setDuration(Motion::duration(target > level ? 48 : 125));
        signal.setEasingCurve(QEasingCurve::OutCubic);
        signal.start();
      } else
        level = target;
    }
    update();
  }
  void enterEvent(QEnterEvent *e) override {
    Motion::hover(hover, "pads", 170, true);
    QPushButton::enterEvent(e);
  }
  void leaveEvent(QEvent *e) override {
    Motion::hover(hover, "pads", 170, false);
    QPushButton::leaveEvent(e);
  }
  void paintEvent(QPaintEvent *e) override {
    if (!icon().isNull() || !styleSheet().isEmpty())
      return QPushButton::paintEvent(e);
    QPainter p(this);
    if (!active && !level && !phase && !isDown() &&
        !hover.currentValue().toDouble() &&
        visual.value("wall").toInt(visual.value("preset").toInt() == 10 ? 2
                                                                        : 0)) {
      Face face{visualRevision,
                size(),
                devicePixelRatioF(),
                text(),
                property("time").toString(),
                property("shortcutLabel").toString(),
                font(),
                hasFocus()};
      QPixmap image;
      if (!(cached == face) || !QPixmapCache::find(faceKey, &image)) {
        if (faceKey.isValid())
          QPixmapCache::remove(faceKey);
        image = QPixmap(size() * face.dpr);
        image.setDevicePixelRatio(face.dpr);
        image.fill(Qt::transparent);
        QPainter offscreen(&image);
        drawFace(offscreen);
        offscreen.end();
        faceKey = QPixmapCache::insert(image);
        cached = face;
      }
      p.drawPixmap(0, 0, image);
      return;
    }
    drawFace(p);
  }

private:
  void drawFace(QPainter &p) {
    p.setRenderHint(QPainter::Antialiasing);
    bool empty = text().isEmpty(), compact = height() < 56;
    double t = Motion::enabled("pads")
                   ? qBound(0., hover.currentValue().toDouble(), 1.) *
                         Motion::strength()
                   : 0;
    int style = setting("cardStyle", 0, 0, 2);
    int line = setting("border", 1, 0, 3);
    QColor c = empty ? ink : active ? token("playing", primary) : accent(slot);
    QColor base = token("card", panel);
    double press = isDown() && Motion::enabled("press")
                       ? Motion::number("pressure", 65) * .025
                       : 0.;
    auto box = QRectF(rect()).adjusted(2, 2 + press, -2, -2);
    QPainterPath shape;
    shape.addRoundedRect(box, radius + 2, radius + 2);
    QColor shade(0, 0, 0, setting("shadow", 32, 0, 100));
    p.fillPath(shape.translated(0, 2), shade);
    p.setOpacity(setting("cardOpacity", 100, 25, 100) / 100.);
    p.fillPath(shape, base);
    p.setClipPath(shape);
    if (!empty) {
      auto tint = c;
      tint.setAlpha(
          qBound(0, int((style == 1 ? 10 : 34) + 24 * t + 22 * level), 110));
      QLinearGradient g(0, 0, width(), height());
      g.setColorAt(0, tint);
      tint.setAlpha(tint.alpha() * (100 - setting("gradient", 60, 0, 100)) /
                    100);
      g.setColorAt(1, tint);
      p.fillPath(shape, g);
      if (style == 2)
        p.fillRect(1, 0, 5, height(), c);
      p.setOpacity(setting("vizOpacity", 72, 0, 100) / 100.);
      int kind = setting("viz", 0, 0, 5);
      QColor wave = token("vizColor", c);
      double h = qMin(height() * (compact ? .13 : .25),
                      height() * setting("vizHeight", 22, 0, 45) / 100.);
      if (h > 0 && kind != 5) {
        p.setClipRect(QRectF(0, height() - h - 2, width(), h),
                      Qt::IntersectClip);
        if (kind == 0 || kind == 3) {
          for (int j = 0; j < (kind == 3 ? 1 : 10); ++j) {
            QPainterPath path;
            for (int x = 0; x <= width() + 3; x += 3) {
              double u = x / double(width());
              double y =
                  height() -
                  h * (.53 +
                       .34 * sin(6 * u + slot * 1.7 + j * .16 + t + phase) +
                       .12 * sin(10 * u + slot - phase) + level * .15) +
                  j * .85 - 2;
              if (!x)
                path.moveTo(x, y);
              else
                path.lineTo(x, y);
            }
            wave.setAlpha(215 - 16 * j);
            p.setPen(QPen(wave, kind == 3 ? 1.7 : .9));
            p.drawPath(path);
          }
        } else if (kind != 4) {
          p.setPen(QPen(wave, 2., Qt::SolidLine, Qt::RoundCap));
          for (int x = 5; x < width() - 4; x += 5) {
            auto v = h * (.12 + (.45 + .42 * level) *
                                    qAbs(sin(x * .07 + slot + phase) *
                                         cos(x * .23 - phase)));
            double mid = height() - h * .5 - 2;
            if (kind == 2)
              p.drawLine(QPointF(x, mid - v * .5), QPointF(x, mid + v * .5));
            else
              p.drawLine(QPointF(x, height() - 3),
                         QPointF(x, height() - 3 - v));
          }
        }
      }
      if (kind == 4)
        c = wave;
    }
    p.setClipping(false);
    p.setOpacity(1.);
    QColor edge = token("line", c);
    edge.setAlpha(hasFocus() || active ? 225
                  : empty ? 45
                          : 62 + int(t * Motion::number("glow", 60)));
    if (line || hasFocus() || active)
      p.strokePath(shape, QPen(edge, qMax(1, line) + level,
                               empty ? Qt::DashLine : Qt::SolidLine));
    if (empty) {
      p.setPen(QPen(c, 1.5, Qt::SolidLine, Qt::RoundCap));
      auto mid = rect().center();
      p.drawLine(mid - QPoint(5, 0), mid + QPoint(5, 0));
      p.drawLine(mid - QPoint(0, 5), mid + QPoint(0, 5));
    }
    // Reserve the trailing 24 px for transport, another 24 for live levels.
    // The title and decorative trace occupy separate rows even in compact mode.
    int y = compact ? 11 : 15;
    int right = width() - 10;
    if (!empty) {
      p.setPen(Qt::NoPen);
      p.setBrush(c);
      if (active && paused) {
        for (int i : {-9, -4})
          p.drawRoundedRect(right + i, y - 5, 3, 10, 1, 1);
      } else
        p.drawPolygon(
            QPolygon({{right - 8, y - 5}, {right - 8, y + 5}, {right, y}}));
      right -= 15;
      if (width() >= 65 && (level > 0 || active)) {
        p.setPen(QPen(c, 2, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < 4; i++) {
          int x = right - 4 * i;
          int size = paused ? 1
                            : 1 + qRound(level * (i == 1   ? 10
                                                  : i == 2 ? 7
                                                           : 4));
          p.drawLine(x, y + 4, x, y + 4 - size);
        }
        right -= 19;
      }
    }
    auto f = font();
    f.setWeight(QFont::DemiBold);
    f.setPixelSize(compact ? 10 : 11);
    p.setFont(f);
    p.setPen(c);
    int left = 10;
    if (visual.value("numbers").toBool(true) && right - left >= 20 &&
        (!empty || !compact || width() > 82)) {
      p.drawText(QRect(left, y - 8, 20, 16), Qt::AlignVCenter,
                 QString("%1").arg(slot + 1, 2, 10, QChar('0')));
      left += 23;
    }
    if (empty)
      return;
    QStringList details;
    if (visual.value("time").toBool(true) &&
        !property("time").toString().isEmpty())
      details << property("time").toString();
    if (visual.value("hotkeys").toBool(true) &&
        !property("shortcutLabel").toString().isEmpty())
      details << property("shortcutLabel").toString();
    if (right - left > 24)
      p.drawText(QRect(left, y - 8, right - left, 16), Qt::AlignVCenter,
                 p.fontMetrics().elidedText(details.join("  ·  "),
                                            Qt::ElideRight, right - left));
    int top = compact ? 18 : 23,
        bottom = height() - qRound(height() * (compact ? .13 : .25)) - 2;
    f.setPixelSize(qMin(compact ? 11 : setting("size", 13, 11, 16),
                        qMax(10, int((bottom - top) * .8))));
    p.setFont(f);
    p.setPen(ink);
    p.drawText(
        QRect(10, top, width() - 19, bottom - top), Qt::AlignVCenter,
        p.fontMetrics().elidedText(text(), Qt::ElideRight, width() - 19));
  }
};
inline QIcon track(int index) {
  static QIcon icons[6];
  auto &ic = icons[index % 6];
  static QColor cached[6];
  if (ic.isNull() || cached[index % 6] != accent(index)) {
    cached[index % 6] = accent(index);
    QPixmap pm(52, 52);
    pm.fill(Qt::transparent);
    pm.setDevicePixelRatio(2);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    QColor c = accent(index);
    p.setBrush(c.darker(450));
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(0, 0, 26, 26, 7, 7);
    p.setPen(QPen(c, 1.7, Qt::SolidLine, Qt::RoundCap));
    for (int i = 0; i < 5; i++) {
      double a =
          1.5 + fabs(sin(i * 1.9 + index)) * ((i == 0 || i == 4) ? 1.5 : 5);
      p.drawLine(QPointF(7 + 3 * i, 13 - a), QPointF(7 + 3 * i, 13 + a));
    }
    p.end();
    ic = QIcon(pm);
  }
  return ic;
}
} // namespace Design
