#pragma once
#include "design.h"
#include "motion.h"
#ifdef QT_MULTIMEDIA_LIB
#include <QMediaPlayer>
#include <QVideoFrame>
#include <QVideoSink>
#endif

namespace Theme {
struct Preset {
  QString name;
  QColor bg, panel, accent, secondary, ink = "#eef0f6";
};
inline const Preset themes[] = {
    {"Signature", "#101116", "#171920", "#65ebca", "#b195ff"},
    {"Midnight", "#090f20", "#111c36", "#75bfff", "#a697ff"},
    {"OLED Black", "#000000", "#080808", "#fafafa", "#ccccec"},
    {"Graphite", "#19191b", "#242426", "#e8bc83", "#aebccd"},
    {"Nord", "#242934", "#2e3440", "#88c0d0", "#b48ead", "#eceff4"},
    {"Catppuccin Mocha", "#181825", "#1e1e2e", "#cba6f7", "#f5c2e7", "#cdd6f4"},
    {"Tokyo Night", "#16161e", "#1a1b26", "#7aa2f7", "#bb9af7", "#c0caf5"},
    {"Gruvbox", "#1d2021", "#282828", "#fabd2f", "#b8bb26", "#ebdbb2"},
    {"Rosé Pine", "#191724", "#1f1d2e", "#ebbcba", "#c4a7e7", "#e0def4"},
    {"Forest", "#0d1916", "#142720", "#92e9aa", "#ffd295"},
    {"Frosted Glass", "#101426", "#1b2335", "#9ce5ff", "#f9a2c6"},
    {"Daylight", "#f4f6fb", "#e8ecf5", "#086a69", "#62449a", "#182135"}};
inline QColor mix(QColor a, QColor b, double t) {
  return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t,
                          a.greenF() * (1 - t) + b.greenF() * t,
                          a.blueF() * (1 - t) + b.blueF() * t);
}
inline QColor contrast(QColor fg, QColor bg) {
  if (qAbs(qGray(fg.rgb()) - qGray(bg.rgb())) < 105)
    return qGray(bg.rgb()) > 128 ? QColor("#101320") : QColor("#f9faff");
  return fg;
}
class Canvas : public QWidget {
  QTimer timer;
  QElapsedTimer clock;
  bool frameRequested = false;
  int minInterval = 0;
  double averageCost = 0;

  // A transparent canvas also repaints the widgets above it. Measure the
  // whole paint pass by sampling again after Qt returns to the event loop.
  void trackPaint() {
    if (!frameRequested || !timer.isActive())
      return;
    frameRequested = false;
    QElapsedTimer paint;
    paint.start();
    QTimer::singleShot(0, this, [this, paint] {
      if (!timer.isActive())
        return;
      const double cost = qMin(50., paint.nsecsElapsed() / 1e6);
      averageCost = averageCost ? .8 * averageCost + .2 * cost : cost;
      // Preserve the configured ceiling. Under contention yield time to audio
      // and user input. The maximum motion preset favours frame rate.
      const double budget = Motion::number("eco", 0)            ? .10
                            : Motion::number("profile", 4) == 6 ? .50
                                                                : .22;
      const int period = qBound(minInterval, qRound(averageCost / budget),
                                Motion::number("eco", 0) ? 200 : 100);
      if (qAbs(period - timer.interval()) >= 5)
        timer.setInterval(period);
    });
  }
  QImage still, haze, softened;
  qint64 softenedKey = 0;
  int blurAmount = 0;
  void renderHaze() {
    // Smooth gradients have no high-frequency detail. Cache one small opaque
    // field so exposing a child never recalculates the entire background.
    if (mode != 1 && mode != 2)
      return;
    if (haze.isNull())
      haze = QImage(160, 100, QImage::Format_RGB32);
    haze.fill(colors.bg);
    QPainter field(&haze);
    field.setOpacity(value("opacity", 23, 0, 65) / 100.);
    const double t = phase;
    for (int i = 0; i < 3; ++i) {
      double x = i * .45 + .17 * sin(t + i);
      double y = .5 + .45 * cos(t * .62 + i * 2);
      if (mode == 2) {
        x = .5 + .38 * cos(t * .32 + i * 2.094);
        y = .5 + .38 * sin(t * .32 + i * 2.094);
      }
      QRadialGradient g(160 * x, 100 * y, mode == 1 ? 96 : 78);
      g.setColorAt(0, i == 1 ? colors.accent : colors.secondary);
      g.setColorAt(1, Qt::transparent);
      field.fillRect(haze.rect(), g);
    }
  }
  QMovie movie;
  bool pendingMovie = false;
#ifdef QT_MULTIMEDIA_LIB
  QMediaPlayer *player = nullptr;
  QVideoSink *sink = nullptr;
  bool pendingFrame = false;
#endif
  int mode = 0;
  QString source, style;
  double phase = 0;
  bool active = false;

public:
  QJsonObject config;
  Preset colors = themes[0];
  std::function<float()> signalLevel;
  std::function<void()> relayout;
  int value(QString key, int fallback, int lo, int hi) const {
    return qBound(lo, config[key].toInt(fallback), hi);
  }
  Canvas() {
    // All modes paint the entire exposed area, including transparent media.
    setAttribute(Qt::WA_OpaquePaintEvent);
    connect(&timer, &QTimer::timeout, this, [this] {
      phase += qMin<qint64>(250, clock.restart()) * .00033 *
               value("speed", 100, 25, 200) / 100.;
      renderHaze();
      if (!movie.fileName().isEmpty()) {
        if (!pendingMovie)
          return;
        pendingMovie = false;
        still = movie.currentImage();
      }
#ifdef QT_MULTIMEDIA_LIB
      if (player && sink) {
        if (!pendingFrame)
          return;
        pendingFrame = false;
        auto frame = sink->videoFrame();
        if (!frame.isValid())
          return;
        still = frame.toImage();
      }
#endif
      frameRequested = true;
      update();
    });
    connect(&movie, &QMovie::frameChanged, this, [this] {
      if (timer.isActive())
        pendingMovie = true;
      else {
        still = movie.currentImage();
        update();
      }
    });
  }
  void apply(QJsonObject data) {
    bool switchTheme =
        config["preset"] != data["preset"] || config["wall"] != data["wall"];
    config = data;
    Design::visual = data;
    ++Design::visualRevision;
    int index = value("preset", 0, 0, 11);
    colors = themes[index];
    auto read = [&](QString key, QColor back) {
      QColor c(config[key].toString());
      return c.isValid() ? QColor(c.rgb()) : back;
    };
    auto &c = colors;
    c.bg = read("bg", c.bg);
    c.panel = read("panel", c.panel);
    c.ink = contrast(read("ink", c.ink), c.bg);
    if (qAbs(qGray(c.ink.rgb()) - qGray(c.panel.rgb())) < 100)
      c.panel = mix(c.bg, c.ink, .07);
    c.accent = contrast(read("accent", c.accent), c.bg);
    c.secondary = read("secondary", c.secondary);
    Design::panel = c.panel;
    Design::ink = c.ink;
    Design::primary = c.accent;
    Design::secondary = c.secondary;
    Design::radius = value("radius", 7, 0, 12);
    mode = value("wall", index == 10 ? 2 : 0, 0, 7);
    renderHaze();
    auto path = mode == 7 ? config["file"].toString() : QString();
    if (!QFileInfo(path).isFile() || !QFileInfo(path).isAbsolute())
      path.clear();
    if (source != path) {
      source = path;
      still = {};
      softened = {};
      softenedKey = 0;
      timer.stop();
      movie.stop();
      pendingMovie = false;
      movie.setFileName({});
#ifdef QT_MULTIMEDIA_LIB
      delete player;
      player = nullptr;
      sink = nullptr;
#endif
      if (!path.isEmpty()) {
        QImageReader rd(path);
        if (rd.supportsAnimation()) {
          movie.setFileName(path);
          movie.jumpToFrame(0);
        } else if (rd.canRead()) {
          rd.setAutoTransform(true);
          if (qMax(rd.size().width(), rd.size().height()) > 2560)
            rd.setScaledSize(rd.size().scaled(2560, 2560, Qt::KeepAspectRatio));
          still = rd.read();
        }
#ifdef QT_MULTIMEDIA_LIB
        else {
          player = new QMediaPlayer(this);
          sink = new QVideoSink(player);
          pendingFrame = false;
          connect(sink, &QVideoSink::videoFrameChanged, this,
                  [this] { pendingFrame = true; });
          player->setVideoSink(sink);
          player->setSource(QUrl::fromLocalFile(path));
          player->setLoops(QMediaPlayer::Infinite);
        }
#endif
      }
    }
    QFile file(Design::root() + "theme.qss");
    if (!file.open(QIODevice::ReadOnly))
      return;
    QString css = QString::fromUtf8(file.readAll());
    QMap<QString, QColor> tokens = {
        {"bg", c.bg},
        {"panel", c.panel},
        {"ink", c.ink},
        {"muted", mix(c.bg, c.ink, .69)},
        {"accent", c.accent},
        {"onAccent", contrast(c.bg, c.accent)},
        {"bright", mix(c.accent, c.ink, .26)},
        {"field", mix(c.panel, c.ink, .035)},
        {"button", mix(c.panel, c.ink, .075)},
        {"hover", mix(c.panel, c.ink, .14)},
        {"line", read("line", mix(c.panel, c.ink, .16))},
        {"selected", read("selected", mix(c.panel, c.accent, .19))}};
    for (auto i = tokens.begin(); i != tokens.end(); ++i)
      css.replace("@" + i.key(), i.value().name());
    css.replace("@size", QString::number(value("size", 13, 11, 16)) + "px")
        .replace("@radius", QString::number(Design::radius) + "px")
        .replace("@icons", Design::root() + "icons");
    int pad = value("density", 6, 2, 9);
    css.replace("@density", QString::number(pad) + "px");
    css.replace("@border", QString::number(value("border", 1, 0, 3)) + "px");
    css.replace("@iconSize",
                QString::number(value("icons", 16, 12, 22)) + "px");
    css.replace("@online",
                QString::number(value("onlinePadding", 6, 1, 14)) + "px");
    QString family = config["family"].toString();
    if (!family.isEmpty() && family.size() < 100 &&
        !family.contains(QRegularExpression("[^\\p{L}\\p{N} ._-]")) &&
        QFontDatabase::families().contains(family))
      css += "\nQWidget{font-family:\"" + family + "\"}";
    if (mode || config.contains("glass")) {
      css += "\n#canvas,QTreeView#library,QHeaderView {background:transparent; "
             "alternate-background-color:rgba(125,130,155,15)}";
      css += QString("#side,#dock{background:rgba(%1,%2,%3,%4)} "
                     "QTreeWidget#folders {background:transparent}")
                 .arg(c.panel.red())
                 .arg(c.panel.green())
                 .arg(c.panel.blue())
                 .arg(value("glass", 145, 0, 255));
    }
    if (style != css) {
      style = css;
      QPalette pal = qApp->palette();
      for (auto r : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText,
                     QPalette::HighlightedText})
        pal.setColor(r, c.ink);
      for (auto r : {QPalette::Window, QPalette::Base, QPalette::Button})
        pal.setColor(r, c.bg);
      pal.setColor(QPalette::Highlight, tokens["selected"]);
      pal.setColor(QPalette::Link, c.accent);
      qApp->setPalette(pal);
      qApp->setStyleSheet(css);
      if (auto list = findChild<QTreeWidget *>("library")) {
        QTreeWidgetItemIterator it(list);
        while (*it) {
          (*it)->setForeground(1, c.ink);
          ++it;
        }
      }
    }
    sync();
    if (relayout)
      relayout();
    update();
    if (switchTheme && isVisible())
      Motion::fade(this, "theme");
  }
  void sync(bool exposed = true) {
    active = exposed && isVisible() && !window()->isMinimized() && mode &&
             mode != 6 && value("opacity", mode == 7 ? 30 : 23, 0, 65) > 0;
#if __has_include("motion.h")
    active = active && Motion::enabled("background");
#endif
    bool timed = mode < 6 || !movie.fileName().isEmpty();
#ifdef QT_MULTIMEDIA_LIB
    if (player) {
      timed = true;
      player->setPlaybackRate(value("speed", 100, 25, 200) / 100.);
      if (active)
        player->play();
      else
        player->pause();
    }
#endif
    frameRequested = false;
    averageCost = 0;
    if (active && timed) {
      clock.start();
      int fps = value("fps", 24, 10, 60);
      if (mode == 1 || mode == 2)
        fps = qMin(15, fps);
      if (Motion::number("eco", 0))
        fps = qMin(10, fps);
      minInterval = qRound(1000. / fps);
      timer.start(minInterval);
    } else {
      timer.stop();
    }
    if (!movie.fileName().isEmpty()) {
      movie.setSpeed(value("speed", 100, 25, 200));
      if (active && movie.state() == QMovie::Paused)
        movie.setPaused(false);
      else if (active)
        movie.start();
      else
        movie.setPaused(true);
    }
  }
  void showEvent(QShowEvent *) override { sync(); }
  void hideEvent(QHideEvent *) override { sync(false); }
  void paintEvent(QPaintEvent *) override {
    trackPaint();
    QPainter p(this);
    if (mode == 1 || mode == 2) {
      p.setRenderHint(QPainter::SmoothPixmapTransform);
      p.drawImage(rect(), haze);
      return;
    }
    p.fillRect(rect(), colors.bg);
    if (!mode || !value("opacity", mode == 7 ? 30 : 23, 0, 65))
      return;
    double t = phase, w = width(), h = height();
    p.setOpacity(value("opacity", mode == 7 ? 30 : 23, 0, 65) / 100.);
    if (mode == 7) {
      if (still.isNull())
        return;
      QSizeF size = still.size();
      size.scale(this->size(), config["fit"].toBool()
                                   ? Qt::KeepAspectRatio
                                   : Qt::KeepAspectRatioByExpanding);
      p.setRenderHint(QPainter::SmoothPixmapTransform);
      size *= value("zoom", 100, 50, 250) / 100.;
      const QRectF target(
          (w - size.width()) * value("offsetX", 50, 0, 100) / 100.,
          (h - size.height()) * value("offsetY", 50, 0, 100) / 100.,
          size.width(), size.height());
      int blur = value("blur", 0, 0, 32);
      if (blur && (softenedKey != still.cacheKey() || blurAmount != blur)) {
        softenedKey = still.cacheKey();
        blurAmount = blur;
        softened = still.scaled(still.size() / (1. + blur), Qt::KeepAspectRatio,
                                Qt::SmoothTransformation);
      }
      p.drawImage(target, blur ? softened : still);
      int brightness = value("brightness", 100, 0, 200);
      if (brightness == 100)
        return;
      p.setOpacity(p.opacity() * qAbs(brightness - 100) / 100.);
      p.fillRect(target, brightness > 100 ? Qt::white : Qt::black);
    } else if (mode == 3 || mode == 5) {
      p.setRenderHint(QPainter::Antialiasing);
      double amp = mode == 5 && signalLevel ? .04 + .4 * signalLevel() : .15;
      for (int j = 0; j < 20; j++) {
        QPainterPath line;
        for (int x = 0; x <= width() + 5; x += 5) {
          double y = h * (.52 + amp * sin(x * 6 / w + t + j * .09) +
                          .09 * cos(x * 10 / w - t + j * .13));
          if (!x)
            line.moveTo(x, y);
          else
            line.lineTo(x, y);
        }
        p.setPen(mix(colors.accent, colors.secondary, j / 20.));
        p.drawPath(line);
      }
    } else if (mode == 4) {
      p.setPen(Qt::NoPen);
      p.setBrush(colors.accent);
      for (int i = 1; i <= 180; i++)
        p.drawEllipse(
            QPointF(w * fmod(i * .618, .999), h * fmod(i * .341 + t * .04, 1.)),
            1. + i % 3, 1. + i % 3);
    } else if (mode == 6) {
      QLinearGradient g(0, 0, w, h);
      g.setColorAt(0, colors.secondary);
      g.setColorAt(1, colors.accent);
      p.fillRect(rect(), g);
    }
  }
};
inline void settings(QFormLayout *form, Canvas *canvas, QSettings &store) {
  auto scope = form->parentWidget();
  auto previous = canvas->config;
  auto preset = new QComboBox;
  for (auto &theme : themes) {
    QPixmap badge(50, 20);
    badge.fill(theme.bg);
    QPainter p(&badge);
    p.fillRect(22, 0, 14, 20, theme.accent);
    p.fillRect(36, 0, 14, 20, theme.secondary);
    p.end();
    preset->addItem(QIcon(badge), theme.name);
  }
  preset->setIconSize({50, 20});
  form->addRow(L("Тема"), preset);
  auto top = form;
  auto sample = new Design::Pad(0);
  sample->setText("Pulswyn");
  sample->setProperty("time", "0:14");
  sample->setProperty("shortcutLabel", "Ctrl+1");
  sample->setFixedHeight(86);
  top->addRow(sample);
  form = Motion::section(top, L("Цвета"), true);
  auto swatches = new QGridLayout;
  swatches->setSpacing(6);
  QList<QPushButton *> buttons;
  for (auto pair : {std::pair<QString, QString>{"accent", L("Акцент")},
                    {"secondary", L("Пэды")},
                    {"bg", L("Фон")},
                    {"panel", L("Панели")},
                    {"ink", L("Текст")},
                    {"selected", L("Выбор")},
                    {"card", L("Карточки")},
                    {"playing", L("Активный трек")},
                    {"line", L("Границы")},
                    {"vizColor", L("Визуализатор")}}) {
    auto b = new QPushButton(pair.second);
    b->setProperty("token", pair.first);
    b->setToolTip(L("Выбрать цвет • Правая кнопка сбрасывает цвет"));
    b->setContextMenuPolicy(Qt::CustomContextMenu);
    swatches->addWidget(b, buttons.size() / 2, buttons.size() % 2);
    buttons << b;
  }
  form->addRow(swatches);
  form = Motion::section(top, L("Обои и прозрачность"));
  auto wall = new QComboBox;
  wall->addItems({L("Без обоев"), L("Аврора"), L("Сетка градиентов"),
                  L("Волны"), L("Частицы"), L("В ритме звука"), L("Градиент"),
                  L("Свой файл")});
  auto browse = new QPushButton(L("Выбрать файл…"));
  auto row = new QHBoxLayout;
  row->addWidget(wall, 1);
  row->addWidget(browse);
  form->addRow(L("Обои"), row);
  auto fit = new QCheckBox(L("Показать целиком без обрезки"));
  form->addRow(fit);
  QMap<QString, QSpinBox *> inputs;
  auto number = [&](QString key, QString label, int def, int lo, int hi,
                    QString suffix) {
    auto spin = new QSpinBox;
    inputs[key] = spin;
    spin->setProperty("default", def);
    spin->setRange(lo, hi);
    spin->setSuffix(suffix);
    spin->setKeyboardTracking(false);
    form->addRow(label, spin);
  };
  number("opacity", L("Видимость обоев"), 23, 0, 65, " %");
  number("glass", L("Плотность панелей"), 145, 0, 255, " / 255");
  number("fps", L("Частота отрисовки"), 24, 10, 60, " FPS");
  number("speed", L("Скорость фона"), 100, 25, 200, " %");
  number("brightness", L("Яркость"), 100, 0, 200, " %");
  number("blur", L("Размытие"), 0, 0, 32, " px");
  number("zoom", L("Масштаб"), 100, 50, 250, " %");
  number("offsetX", L("По горизонтали"), 50, 0, 100, " %");
  number("offsetY", L("По вертикали"), 50, 0, 100, " %");
  form = Motion::section(top, L("Интерфейс и шрифты"));
  auto family = new QFontComboBox;
  family->setMinimumWidth(80);
  form->addRow(L("Шрифт"), family);
  number("density", L("Отступы"), 6, 2, 9, " px");
  number("onlinePadding", L("Интервал онлайн-списка"), 6, 1, 14, " px");
  number("icons", L("Иконки кнопок"), 16, 12, 22, " px");
  number("border", L("Толщина границ"), 1, 0, 3, " px");
  number("radius", L("Скругление"), 7, 0, 12, " px");
  number("size", L("Размер текста"), 13, 11, 16, " px");
  form = Motion::section(top, L("Карточки"));
  auto cardStyle = new QComboBox;
  cardStyle->addItems({L("Градиент"), L("Матовый"), L("Цветная полоса")});
  form->addRow(L("Стиль"), cardStyle);
  number("cardHeight", L("Высота"), 0, 0, 144, " px");
  inputs["cardHeight"]->setSpecialValueText(L("Авто"));
  number("columns", L("Столбцы"), 0, 0, 6, "");
  inputs["columns"]->setSpecialValueText(L("Авто"));
  number("spacing", L("Интервал"), 6, 2, 16, " px");
  number("shadow", L("Тень"), 32, 0, 100, " %");
  number("gradient", L("Градиент"), 60, 0, 100, " %");
  number("cardOpacity", L("Непрозрачность"), 100, 25, 100, " %");
  QMap<QString, QCheckBox *> checks;
  for (auto pair : {std::pair<QString, QString>{"numbers", L("Номера")},
                    {"time", L("Длительность")},
                    {"hotkeys", L("Горячие клавиши")}}) {
    checks[pair.first] = new QCheckBox(pair.second);
    form->addRow(checks[pair.first]);
  }
  form = Motion::section(top, L("Визуализатор"));
  auto viz = new QComboBox;
  viz->addItems({L("Волна"), L("Полосы"), L("Зеркальные полосы"), L("Линия"),
                 L("Контур"), L("Выключено")});
  form->addRow(L("Рисунок"), viz);
  number("vizHeight", L("Высота"), 22, 0, 45, " %");
  number("vizOpacity", L("Непрозрачность"), 72, 0, 100, " %");
  number("sensitivity", L("Чувствительность"), 100, 10, 300, " %");
  number("rate", L("Скорость"), 100, 0, 300, " %");
  form = top;
  auto change = [=, &store](QJsonObject data) {
    canvas->apply(data);
    sample->update();
    store.setValue("visual/theme",
                   QJsonDocument(data).toJson(QJsonDocument::Compact));
  };
  auto refresh = [=] {
    auto data = canvas->config;
    auto c = canvas->colors;
    preset->setCurrentIndex(canvas->value("preset", 0, 0, 11));
    wall->setCurrentIndex(
        canvas->value("wall", preset->currentIndex() == 10 ? 2 : 0, 0, 7));
    cardStyle->setCurrentIndex(canvas->value("cardStyle", 0, 0, 2));
    viz->setCurrentIndex(canvas->value("viz", 0, 0, 5));
    family->setCurrentFont(
        QFont(data["family"].toString(qApp->font().family())));
    for (auto i = checks.cbegin(); i != checks.cend(); ++i)
      i.value()->setChecked(data[i.key()].toBool(true));
    fit->setChecked(data["fit"].toBool());
    browse->setToolTip(data["file"].toString());
    QList<QColor> values = {c.accent, c.secondary, c.bg,
                            c.panel,  c.ink,       mix(c.panel, c.accent, .19),
                            c.panel,  c.accent,    mix(c.panel, c.ink, .16),
                            c.accent};
    for (int i = 0; i < buttons.size(); ++i) {
      auto b = buttons[i];
      auto color = values[i];
      color = Design::token(b->property("token").toString(), color);
      b->setProperty("color", color);
      b->setStyleSheet(
          QString("QPushButton{background:%1;color:%2;border:1px solid "
                  "%3;padding:8px} QPushButton:hover{border-color:%2}")
              .arg(color.name(), contrast(color, color).name(),
                   mix(c.bg, c.ink, .27).name()));
    }
    for (auto i = inputs.begin(); i != inputs.end(); ++i) {
      auto s = i.value();
      QSignalBlocker block(s);
      s->setValue(data[i.key()].toInt(s->property("default").toInt()));
    }
  };
  refresh();
  for (auto b : buttons) {
    QObject::connect(b, &QPushButton::clicked, scope, [=] {
      auto color = QColorDialog::getColor(b->property("color").value<QColor>(),
                                          scope, b->text());
      if (color.isValid()) {
        auto data = canvas->config;
        data[b->property("token").toString()] = color.name();
        change(data);
        refresh();
      }
    });
    QObject::connect(b, &QPushButton::customContextMenuRequested, scope, [=] {
      auto data = canvas->config;
      data.remove(b->property("token").toString());
      change(data);
      refresh();
    });
  }
  QObject::connect(preset, &QComboBox::activated, scope, [=](int n) {
    auto data = canvas->config;
    data["preset"] = n;
    for (auto b : buttons)
      data.remove(b->property("token").toString());
    change(data);
    refresh();
  });
  QObject::connect(wall, &QComboBox::activated, scope, [=](int n) {
    if (n == 7 && canvas->config["file"].toString().isEmpty()) {
      browse->click();
      refresh();
      return;
    }
    auto data = canvas->config;
    data["wall"] = n;
    change(data);
  });
  QObject::connect(browse, &QPushButton::clicked, scope, [=] {
    auto file = QFileDialog::getOpenFileName(
        scope, L("Обои"), {},
        L("Обои (*.png *.apng *.jpg *.jpeg *.webp *.gif *.mp4 *.mkv *.webm ") +
            L("*.mov);;Все файлы (*)"));
    if (file.isEmpty())
      return;
    auto data = canvas->config;
    data["wall"] = 7;
    data["file"] = file;
    change(data);
    refresh();
  });
  QObject::connect(fit, &QCheckBox::clicked, scope, [=](bool enabled) {
    auto data = canvas->config;
    data["fit"] = enabled;
    change(data);
  });
  for (auto i = inputs.begin(); i != inputs.end(); ++i) {
    auto key = i.key();
    QObject::connect(i.value(), &QSpinBox::valueChanged, scope, [=](int value) {
      auto data = canvas->config;
      data[key] = value;
      change(data);
    });
  }
  auto set = [=](QString k, QJsonValue v) {
    auto data = canvas->config;
    data[k] = v;
    change(data);
  };
  QObject::connect(family, &QComboBox::activated, scope,
                   [=] { set("family", family->currentFont().family()); });
  QObject::connect(cardStyle, &QComboBox::activated, scope,
                   [=](int n) { set("cardStyle", n); });
  QObject::connect(viz, &QComboBox::activated, scope,
                   [=](int n) { set("viz", n); });
  for (auto it = checks.cbegin(); it != checks.cend(); ++it)
    QObject::connect(it.value(), &QCheckBox::clicked, scope,
                     [=, key = it.key()](bool on) { set(key, on); });
  for (auto it = inputs.cbegin(); it != inputs.cend(); ++it) {
    auto b = it.value();
    b->setToolTip(L("Правая кнопка сбрасывает параметр"));
    b->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(b, &QSpinBox::customContextMenuRequested, scope,
                     [=, key = it.key()] {
                       set(key, QJsonValue::Undefined);
                       refresh();
                     });
  }
  auto reset = new QComboBox;
  reset->addItems({L("Сбросить раздел…"), L("Цвета"), L("Обои"), L("Интерфейс"),
                   L("Карточки"), L("Визуализатор")});
  form->addRow(reset);
  QObject::connect(reset, &QComboBox::activated, scope, [=](int i) {
    QStringList groups = {
        "",
        "accent secondary bg panel ink selected card playing line vizColor",
        "wall file fit opacity glass fps zoom speed brightness blur offsetX "
        "offsetY",
        "density onlinePadding icons border family size radius",
        "cardStyle cardHeight columns spacing shadow gradient cardOpacity "
        "numbers time hotkeys",
        "viz vizHeight vizOpacity sensitivity rate"};
    auto data = canvas->config;
    for (auto k : groups.value(i).split(' '))
      data.remove(k);
    reset->setCurrentIndex(0);
    change(data);
    refresh();
  });
  form = Motion::section(top, L("Мои темы"));
  auto saved = new QComboBox;
  form->addRow(saved);
  auto themesMap = [&store] {
    return QJsonDocument::fromJson(store.value("visual/saved").toByteArray())
        .object();
  };
  auto populate = [=](QString selected) {
    saved->clear();
    saved->addItems(themesMap().keys());
    if (!selected.isEmpty())
      saved->setCurrentText(selected);
  };
  populate({});
  auto manage = [=, &store](QString label, int op) {
    auto b = new QPushButton(label);
    form->addRow(b);
    QObject::connect(b, &QPushButton::clicked, scope, [=, &store] {
      auto map = themesMap();
      auto name = saved->currentText();
      if (op && !map.contains(name))
        return;
      if (op == 1) {
        change(map[name].toObject());
        refresh();
        return;
      }
      if (op == 4) {
        if (QMessageBox::question(scope, L("Удалить тему"), name) !=
            QMessageBox::Yes)
          return;
        map.remove(name);
        name.clear();
      } else {
        auto target =
            QInputDialog::getText(scope, L("Мои темы"), L("Название"),
                                  QLineEdit::Normal, op == 2 ? name : QString())
                .trimmed()
                .left(80);
        if (target.isEmpty() || (op == 2 && target == name))
          return;
        if (map.contains(target) &&
            QMessageBox::question(scope, L("Заменить тему"), target) !=
                QMessageBox::Yes)
          return;
        map[target] = op ? map.value(name) : QJsonValue(canvas->config);
        if (op == 2)
          map.remove(name);
        name = target;
      }
      store.setValue("visual/saved",
                     QJsonDocument(map).toJson(QJsonDocument::Compact));
      populate(name);
    });
  };
  manage(L("Сохранить текущую"), 0);
  manage(L("Применить"), 1);
  manage(L("Переименовать"), 2);
  manage(L("Дублировать"), 3);
  manage(L("Удалить"), 4);
  form = top;
  auto actions = new QHBoxLayout;
  actions->setSpacing(6);
  form->addRow(actions);
  auto button = [&](QString title, auto fn) {
    auto b = new QPushButton(title);
    actions->addWidget(b);
    QObject::connect(b, &QPushButton::clicked, scope, fn);
  };
  button(L("Импорт"), [=] {
    auto file =
        QFileDialog::getOpenFileName(scope, L("Тема"), {}, "JSON (*.json)");
    if (file.isEmpty())
      return;
    QFile f(file);
    QJsonObject data;
    if (f.open(QIODevice::ReadOnly) && f.size() < 65536)
      data = QJsonDocument::fromJson(f.readAll()).object();
    if (data["format"] != "pulswyn/1") {
      QMessageBox::warning(scope, L("Тема"), L("Неверный формат темы"));
      return;
    }
    data.remove("file");
    change(data);
    refresh();
  });
  button(L("Экспорт"), [=] {
    auto path = QFileDialog::getSaveFileName(
        scope, L("Тема"), preset->currentText() + ".json", "JSON (*.json)");
    if (path.isEmpty())
      return;
    auto data = canvas->config;
    data["format"] = "pulswyn/1";
    data.remove("file");
    if (data["wall"] == 7)
      data["wall"] = 0;
    auto bytes = QJsonDocument(data).toJson();
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() ||
        !f.commit())
      QMessageBox::warning(scope, L("Тема"), f.errorString());
  });
  actions = new QHBoxLayout;
  form->addRow(actions);
  button(L("Вернуть прежнюю"), [=] {
    change(previous);
    refresh();
  });
  button(L("Сбросить"), [=] {
    change({});
    refresh();
  });
}
} // namespace Theme
