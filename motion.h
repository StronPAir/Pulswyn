#include "translations/i18n.h"
#pragma once
#include <QtWidgets>
#include <cmath>

namespace Motion {
inline QVariantMap options;
inline void load(QSettings &s) {
  options.clear();
  s.beginGroup("motion");
  for (auto k : s.childKeys())
    options[k] = s.value(k);
  s.endGroup();
}
inline bool enabled(QString key = "ui") {
  return options.value("enabled", true).toBool() &&
         !options.value("reduce", false).toBool() &&
         options.value(key, true).toBool();
}
inline int number(QString key, int def = 100) {
  return options.value(key, def).toInt();
}
inline int duration(int ms) {
  return ms * 100 / qBound(25, number("speed"), 300);
}
inline int interval(QWidget *w) {
  int fps = number("fps", 0);
  if (!fps)
    fps = qRound(w->screen()->refreshRate());
  if (number("eco", 0))
    fps = qMin(fps, 30);
  return qRound(1000. / qBound(15, fps, 240));
}
inline QEasingCurve curve() {
  const QEasingCurve::Type easings[]{
      QEasingCurve::OutCubic, QEasingCurve::InOutSine, QEasingCurve::OutExpo,
      QEasingCurve::Linear, QEasingCurve::OutBack};
  QEasingCurve c(
      easings[qBound(0, number("curve", number("smooth", 1) ? 0 : 3), 4)]);
  c.setOvershoot(number("bounce", 55) * .018);
  return c;
}
inline double strength() { return qBound(0, number("amount", 75), 100) / 100.; }
inline void hover(QVariantAnimation &a, QString group, int ms, bool enter) {
  if (!enabled(group) || !enabled("hover")) {
    a.stop();
    a.setCurrentTime(0);
    return;
  }
  a.setDuration(duration(ms));
  a.setEasingCurve(curve());
  a.setDirection(enter ? QAbstractAnimation::Forward
                       : QAbstractAnimation::Backward);
  if (a.state() != QAbstractAnimation::Running)
    a.start();
}
inline double smooth(double t, double a, double b) {
  auto u = qBound(0., (t - a) / (b - a), 1.);
  return u * u * (3 - 2 * u);
}
class Intro : public QWidget {
  QIcon logo;
  QTimer timer;
  QElapsedTimer clock;
  double time = 0;
  bool preview;
  int length = 2000;

public:
  explicit Intro(QWidget *parent, bool demo = false)
      : QWidget(parent), logo(parent->window()->windowIcon()), preview(demo) {
    timer.setTimerType(Qt::PreciseTimer);
    connect(&timer, &QTimer::timeout, this, [this] {
      const double u = double(clock.elapsed()) / length;
      if (!enabled("intro") || u >= 1) {
        finish();
        return;
      }
      frame(u);
    });
    if (!preview) {
      parent->installEventFilter(this);
      setGeometry(parent->rect());
      setFocusPolicy(Qt::StrongFocus);
      setAttribute(Qt::WA_NoMousePropagation);
    } else {
      setFixedHeight(132);
      setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
      time = .69;
    }
  }
  void finish() {
    timer.stop();
    if (preview) {
      frame(.69);
      return;
    }
    hide();
    deleteLater();
  }
  void frame(double t) {
    time = t;
    update();
  }
  void start() {
    if (!enabled("intro")) {
      finish();
      return;
    }
    if (!preview) {
      show();
      raise();
      setFocus();
    }
    length = duration(number("style", 0) == 1
                          ? 800
                          : qBound(500, number("length", 2100), 5000));
    clock.start();
    frame(0);
    timer.start(interval(this));
  }
  bool eventFilter(QObject *o, QEvent *e) override {
    if (o == parentWidget() && e->type() == QEvent::Resize)
      setGeometry(parentWidget()->rect());
    return false;
  }
  bool event(QEvent *e) override {
    if (e->type() == QEvent::ShortcutOverride &&
        static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
      e->accept();
      return true;
    }
    return QWidget::event(e);
  }
  void keyPressEvent(QKeyEvent *e) override {
    if (e->key() == Qt::Key_Escape)
      finish();
    else
      QWidget::keyPressEvent(e);
  }
  void mousePressEvent(QMouseEvent *) override {
    if (preview)
      start();
    else
      finish();
  }
  void hideEvent(QHideEvent *) override {
    timer.stop();
    if (!preview)
      deleteLater();
  }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const auto t = time;
    auto phase = [t](double a, double b) { return smooth(t, a, b); };
    const auto reveal = preview ? 0. : phase(.74, 1);
    QColor bg("#0c0e15"), mint("#66efcf"), lilac("#ae99ff");
    QLinearGradient veil(0, 0, 0, height());
    bg.setAlphaF(preview ? 1. : 1. - phase(.74, .94));
    veil.setColorAt(0, bg);
    bg.setAlphaF(preview ? 1. : 1. - phase(.81, 1));
    veil.setColorAt(1, bg);
    p.fillRect(rect(), veil);
    double unit = qMin(1.35, qMin(width() / 550., height() / 310.));
    QPointF center(width() * .5, height() * .5 - unit * 21 * phase(.43, .62));
    double size = 104 * unit;
    if (reveal > 0) {
      auto target = parentWidget()->findChild<QLabel *>("brandLogo");
      if (target && target->isVisible()) {
        QPointF dest = target->mapTo(parentWidget(), target->rect().center());
        center += (dest - center) * reveal;
        size += (qMin(target->width(), target->height()) - size) * reveal;
      }
    }
    p.translate(center);
    p.scale(size / 104, size / 104);
    const auto strength = qBound(0, number("amount", 75), 100) / 100.;
    if (number("glow", 60) > 0) {
      QRadialGradient halo(0, 0, 190);
      halo.setColorAt(0, mint);
      halo.setColorAt(1, QColor(75, 133, 215, 0));
      p.setOpacity(.18 * qBound(0, number("glow", 60), 100) / 100. *
                   phase(0, .35) * (1 - reveal));
      p.fillRect(QRectF(-190, -190, 380, 380), halo);
    }
    if (t < .56) {
      QPainterPath signal;
      const double power = phase(.08, .26) * (1 - phase(.27, .53));
      const double bend = phase(.27, .5);
      const double extent = 1 + 190 * phase(.01, .21);
      const bool orbit = number("style", 0) == 2;
      for (int i = 0; i <= 200; ++i) {
        double u = i * .01 - 1, a = (u + 1) * M_PI;
        QPointF point(extent * u, 60 * power * strength * std::exp(-5 * u * u) *
                                      std::sin(15 * u - 28 * t));
        QPointF loop(-27 + 54 * std::sin(a / 2), -43 + 84 * i / 200.);
        if (orbit)
          loop = {43 * std::sin(a), 43 * std::cos(a)};
        else if (i < 65)
          loop = {-27, 43 - 86 * i / 65.};
        else {
          double theta = (i - 65) * M_PI / 135;
          loop = {-27 + 57 * std::sin(theta), -15 - 28 * std::cos(theta)};
        }
        point += (loop - point) * bend;
        if (!i)
          signal.moveTo(point);
        else
          signal.lineTo(point);
      }
      p.setOpacity(phase(0, .05) * (1 - phase(.44, .56)));
      QLinearGradient g(-100, 0, 110, 0);
      g.setColorAt(0, mint);
      g.setColorAt(1, lilac);
      p.setPen(
          QPen(g, 2 + 6 * bend, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p.drawPath(signal);
      if (number("particles", 1) && !number("eco", 0)) {
        for (int i = 0; i < 16; ++i) {
          p.setOpacity(strength * power * .55);
          p.drawPoint(QPointF(130 * std::sin(2.4 * i),
                              (20 + 65 * phase(.12, .56)) * std::cos(i * 3.1)));
        }
      }
    }
    if (t >= .4) {
      p.save();
      const auto appear = phase(.4, .55);
      double scale = .8 + .2 * appear;
      if (number("spring", 1))
        scale += .09 * number("bounce", 55) / 55. * strength *
                 std::sin(phase(.45, .64) * M_PI);
      p.scale(scale, scale);
      const double opacity = appear * (1 - phase(.9, 1));
      p.setOpacity(opacity);
      auto pixels = qMax(16, qCeil(size * devicePixelRatioF()));
      auto mark = logo.pixmap(pixels, pixels);
      if (t > .51 && t < .73 && !mark.isNull()) {
        QPainter shine(&mark);
        shine.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        double x = mark.width() * (phase(.51, .73) * 1.6 - .4);
        QLinearGradient g(x, 0, x + mark.width() * .27, mark.height() * .06);
        g.setColorAt(0, Qt::transparent);
        g.setColorAt(.5, QColor(255, 255, 255, 110));
        g.setColorAt(1, Qt::transparent);
        shine.fillRect(mark.rect(), g);
      }
      p.drawPixmap(QRect(-52, -52, 104, 104), mark);
      p.restore();
      double label = phase(.52, .67);
      p.setOpacity(label * (1 - phase(.725, .82)));
      QFont f = font();
      f.setPixelSize(36);
      f.setWeight(QFont::DemiBold);
      f.setLetterSpacing(QFont::AbsoluteSpacing, 5 - 6 * label);
      p.setFont(f);
      p.setPen(QColor("#f4f6ff"));
      p.drawText(QRectF(-200, 63 + 12 * (1 - label), 400, 50), Qt::AlignCenter,
                 "Pulswyn");
    }
  }
};
inline void launch(QWidget *w, QSettings &s) {
  auto mode = number("frequency", 0);
  if (mode == 2 || !enabled("intro") ||
      (mode == 1 && s.value("introSeen").toBool()))
    return;
  s.setValue("introSeen", true);
  (new Intro(w))->start();
}
// A short-lived child overlay leaves the original widget and all input routing
// intact. Avoid nested graphics effects and never capture the screen.
class Layer final : public QWidget {
  QVariantAnimation animation;
  QPixmap snapshot;
  QString key;
  int mode;
  double step = 0;

public:
  Layer(QWidget *w, QString group, bool page)
      : QWidget(w), key(group),
        mode(page ? qBound(0, number("transition", 2), 5) : -1) {
    setObjectName("_motionLayer");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setGeometry(w->rect());
    if (page && mode && !number("eco", 0) && w->isVisible() &&
        width() * height() * qPow(devicePixelRatioF(), 2) < 3000000)
      snapshot = w->grab();
    animation.setDuration(
        duration(page             ? qBound(70, number("duration", 225), 800)
                 : key == "press" ? 220
                                  : 155));
    auto easing = curve();
    if (mode == 5) {
      easing = QEasingCurve(QEasingCurve::OutBack);
      easing.setOvershoot(number("bounce", 55) * .027);
    }
    animation.setEasingCurve(easing);
    animation.setStartValue(0.);
    animation.setEndValue(1.);
    connect(&animation, &QVariantAnimation::valueChanged, this,
            [this](QVariant value) {
              step = value.toDouble();
              update();
            });
    connect(&animation, &QVariantAnimation::finished, this, [this] {
      hide();
      deleteLater();
    });
    show();
    animation.start();
  }
  void paintEvent(QPaintEvent *) override {
    if (!enabled(key))
      return;
    QPainter p(this);
    auto a = strength();
    auto t = qBound(0., step, 1.);
    QColor color = palette().link().color();
    if (mode < 0) {
      p.setRenderHint(QPainter::Antialiasing);
      p.setOpacity((1 - t) * a);
      color.setAlpha(number("glow", 60) * 2);
      p.setPen(QPen(color, 1.5));
      color.setAlpha(key == "press" ? number("pressure", 65) : 30);
      p.setBrush(color);
      QRectF area = rect().adjusted(1, 1, -1, -1);
      if (key == "press") {
        auto d = (1 - t) * number("scale", 60) * .035;
        area.adjust(d, d, -d, -d);
      }
      p.drawRoundedRect(area, 7, 7);
      return;
    }
    if (snapshot.isNull()) {
      p.setOpacity((1. - t) * a * .52);
      p.fillRect(rect(), palette().window());
      return;
    }
    // Keep a solid backing during the movement. Crossfade only as the
    // snapshot settles, avoiding doubled text on top of the live widget.
    const double reveal = smooth(t, .58, 1.);
    p.setOpacity(1. - reveal);
    p.fillRect(rect(), palette().window());
    const double appear = mode == 1 ? 1. : 1. - a * (1. - smooth(t, 0., .62));
    p.setOpacity(appear * (1. - reveal));
    if (mode <= 2) {
      QPoint vectors[] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
      p.translate(vectors[qBound(0, number("direction", 0), 3)] *
                  (a * 32 * (1 - step)));
    } else {
      auto scale = 1 + (mode == 4 ? 1 : -1) * .001 * number("scale", 60) * a *
                           (1 - step);
      p.translate(rect().center());
      p.scale(scale, scale);
      p.translate(-rect().center());
    }
    p.drawPixmap(0, 0, snapshot);
  }
};
inline void fade(QWidget *w, QString key, bool page = true) {
  if (!w || !w->isVisible() || w->window()->isMinimized() || !enabled(key) ||
      !strength())
    return;
  if (auto old =
          w->findChild<QWidget *>("_motionLayer", Qt::FindDirectChildrenOnly)) {
    old->setObjectName({});
    old->hide();
    old->deleteLater();
  }
  new Layer(w, key, page);
}
class Interactions final : public QObject {
public:
  explicit Interactions(QApplication &app) : QObject(&app) {
    app.installEventFilter(this);
  }
  bool eventFilter(QObject *obj, QEvent *e) override {
    switch (e->type()) {
    case QEvent::Show:
    case QEvent::Enter:
    case QEvent::MouseButtonPress:
    case QEvent::FocusIn:
    case QEvent::Polish:
      break;
    default:
      return false;
    }
    auto w = qobject_cast<QWidget *>(obj);
    if (!w || w->objectName() == "_motionLayer")
      return false;
    if (e->type() == QEvent::Polish) {
      if (w->property("_motionReady").toBool())
        return false;
      if (auto s = qobject_cast<QSlider *>(w)) {
        w->setProperty("_motionReady", true);
        connect(s, &QSlider::valueChanged, w,
                [w] { fade(w, "sliders", false); });
      } else if (auto b = qobject_cast<QAbstractButton *>(w)) {
        w->setProperty("_motionReady", true);
        connect(b, &QAbstractButton::toggled, w,
                [w] { fade(w, "switches", false); });
      } else if (auto tabs = qobject_cast<QTabWidget *>(w)) {
        w->setProperty("_motionReady", true);
        connect(tabs, &QTabWidget::currentChanged, w,
                [tabs] { fade(tabs->currentWidget(), "pages"); });
      }
    } else if (e->type() == QEvent::Show && w->isWindow()) {
      QString group;
      if (w->windowType() == Qt::Popup)
        group = "menus";
      else if (w->windowType() == Qt::ToolTip || qobject_cast<QMessageBox *>(w))
        group = "notices";
      else if (qobject_cast<QDialog *>(w))
        group = "dialogs";
      if (!group.isEmpty() && enabled(group))
        QTimer::singleShot(0, w, [w, group] { fade(w, group); });
    } else if (e->type() == QEvent::FocusIn &&
               (qobject_cast<QLineEdit *>(w) || qobject_cast<QComboBox *>(w) ||
                qobject_cast<QAbstractSpinBox *>(w))) {
      fade(w, "ui", false);
    } else if (qobject_cast<QAbstractButton *>(w) && enabled("ui") &&
               !w->property("_pad").toBool()) {
      if (e->type() == QEvent::Enter)
        fade(w, "hover", false);
      if (e->type() == QEvent::MouseButtonPress)
        fade(w, "press", false);
    }
    return false;
  }
};
inline QFormLayout *section(QFormLayout *parent, QString name,
                            bool expanded = false) {
  auto button = new QPushButton(name);
  button->setObjectName("disclosure");
  button->setCheckable(true);
  button->setChecked(expanded);
  parent->addRow(button);
  auto body = new QWidget;
  auto form = new QFormLayout(body);
  form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  form->setVerticalSpacing(9);
  parent->addRow(body);
  body->setVisible(expanded);
  QObject::connect(button, &QPushButton::toggled, body, [body](bool show) {
    body->setVisible(show);
    if (show)
      QTimer::singleShot(0, body, [body] { fade(body, "ui"); });
  });
  return form;
}
inline void settings(QFormLayout *root, QSettings &s,
                     std::function<void()> changed = {}) {
  auto page = root->parentWidget();
  auto preview = new Intro(page, true);
  root->addRow(preview);
  auto actions = new QHBoxLayout;
  auto replay = new QPushButton(L("Повторить заставку"));
  auto demo = new QPushButton(L("Переход"));
  auto reset = new QPushButton(L("Сбросить"));
  for (auto b : {demo, replay, reset})
    actions->addWidget(b);
  root->addRow(actions);
  QObject::connect(replay, &QPushButton::clicked, page,
                   [page] { (new Intro(page->window()))->start(); });
  QObject::connect(demo, &QPushButton::clicked, page,
                   [preview] { fade(preview, "pages"); });
  auto presets = new QComboBox;
  presets->addItems({L("Выключено"), L("Экономичный"), L("Минималистичный"),
                     L("Быстрый"), L("Сбалансированный"), L("Плавный"),
                     L("Максимальный"), L("Пользовательский")});
  presets->setCurrentIndex(number("profile", options.isEmpty() ? 4 : 7));
  root->addRow(L("Профиль"), presets);
  auto save = [=, &s](QString key, QVariant v) {
    options[key] = v;
    options["profile"] = 7;
    s.setValue("motion/" + key, v);
    s.setValue("motion/profile", 7);
    presets->setCurrentIndex(7);
    if (changed)
      changed();
    if (QStringList{"length", "style", "intro", "particles", "spring"}.contains(
            key))
      preview->start();
    else
      fade(preview, "pages");
  };
  auto f = root;
  QList<std::function<void()>> reload;
  auto toggle = [&](QString k, QString name, bool def = true) {
    auto b = new QCheckBox(name);
    f->addRow(b);
    reload << [=] { b->setChecked(options.value(k, def).toBool()); };
    QObject::connect(b, &QCheckBox::clicked, page, [=](bool v) { save(k, v); });
  };
  auto choice = [&](QString k, QString name, QStringList labels, int def = 0) {
    auto b = new QComboBox;
    b->addItems(labels);
    f->addRow(name, b);
    reload << [=] { b->setCurrentIndex(number(k, def)); };
    QObject::connect(b, &QComboBox::activated, page,
                     [=](int v) { save(k, v); });
  };
  auto slider = [&](QString k, QString name, int def, int lo = 0, int hi = 100,
                    QString unit = " %") {
    auto b = new QSpinBox;
    b->setRange(lo, hi);
    b->setSuffix(unit);
    b->setKeyboardTracking(false);
    b->setSingleStep(lo >= 500 ? 100 : 5);
    f->addRow(name, b);
    reload << [=] {
      QSignalBlocker block(b);
      b->setValue(number(k, def));
    };
    QObject::connect(b, &QSpinBox::valueChanged, page,
                     [=](int v) { save(k, v); });
    return b;
  };
  toggle("enabled", L("Анимации включены"));
  slider("speed", L("Скорость"), 100, 25, 300);
  slider("amount", L("Интенсивность"), 75);
  f = section(root, L("Переходы и отклик"), true);
  choice("transition", L("Эффект"),
         {L("Затухание"), L("Сдвиг"), L("Сдвиг и затухание"), L("Масштаб"),
          L("Приближение"), L("Пружина")},
         2);
  choice("direction", L("Откуда"),
         {L("Справа"), L("Слева"), L("Снизу"), L("Сверху")});
  choice("curve", L("Плавность"),
         {L("Замедление"), L("Синусоида"), L("Экспонента"), L("Линейная"),
          L("С отскоком")});
  slider("duration", L("Длительность"), 225, 70, 800, L(" мс"));
  slider("bounce", L("Упругость"), 55);
  slider("scale", L("Масштабирование"), 60);
  slider("glow", L("Подсветка"), 60);
  slider("pressure", L("Сила нажатия"), 65);
  f = section(root, L("Элементы управления"));
  toggle("ui", L("Кнопки и поля ввода"));
  toggle("hover", L("Наведение"));
  toggle("press", L("Нажатие"));
  toggle("switches", L("Переключатели"));
  toggle("sliders", L("Ползунки"));
  toggle("pages", L("Вкладки"));
  toggle("menus", L("Меню и списки"));
  toggle("dialogs", L("Диалоги"));
  toggle("notices", L("Подсказки и уведомления"));
  f = section(root, L("Библиотека и оформление"));
  toggle("pads", L("Карточки"));
  toggle("library", L("Выбор в библиотеке"));
  toggle("online", L("Онлайн-поиск"));
  toggle("player", L("Плавный прогресс плеера"));
  toggle("signal", L("Уровни аудиосигнала"));
  toggle("theme", L("Смена темы"));
  toggle("background", L("Анимация фона"));
  f = section(root, L("Заставка и энергосбережение"));
  toggle("intro", L("Показывать заставку"));
  choice(
      "frequency", L("Заставка"),
      {L("При каждом запуске"), L("Только при первом запуске"), L("Никогда")});
  choice("style", L("Стиль"),
         {L("Импульс"), L("Короткий · 800 мс"), L("Орбита")});
  slider("length", L("Длительность"), 2100, 500, 5000, L(" мс"));
  slider("fps", L("Кадры/с · интро"), 0, 0, 240, "")
      ->setSpecialValueText(L("Частота экрана"));
  toggle("particles", L("Частицы"));
  toggle("spring", L("Упругое движение"));
  toggle("reduce", L("Уменьшить движение"), false);
  toggle("eco", L("Экономия энергии"), false);
  for (auto fn : reload)
    fn();
  auto apply = [=, &s](int i) {
    struct Profile {
      int speed, amount, glow, length, transition, curve;
    };
    static const Profile values[] = {
        {100, 0, 0, 800, 0, 0},    {150, 35, 0, 800, 0, 0},
        {140, 18, 0, 900, 0, 0},   {170, 60, 55, 1350, 1, 0},
        {100, 75, 60, 2100, 2, 0}, {85, 70, 55, 2250, 3, 1},
        {95, 100, 95, 2600, 5, 0}};
    if (i >= 0 && i < 7) {
      auto p = values[i];
      s.remove("motion");
      options = {{"enabled", i != 0},    {"speed", p.speed},
                 {"amount", p.amount},   {"glow", p.glow},
                 {"length", p.length},   {"transition", p.transition},
                 {"curve", p.curve},     {"eco", i == 1},
                 {"particles", i > 2},   {"spring", i > 2},
                 {"background", i != 1}, {"hover", i > 2},
                 {"intro", i != 2}};
    }
    presets->setCurrentIndex(i);
    options["profile"] = i;
    for (auto it = options.cbegin(); it != options.cend(); ++it)
      s.setValue("motion/" + it.key(), it.value());
    for (auto fn : reload)
      fn();
    if (changed)
      changed();
    fade(preview, "pages");
  };
  QObject::connect(presets, &QComboBox::activated, page, apply);
  QObject::connect(reset, &QPushButton::clicked, page, [=] { apply(4); });
}
} // namespace Motion
