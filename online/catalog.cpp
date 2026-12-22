#include "catalog.h"
#include "waveform.h"
#include "../design.h"
#include "providers.h"

namespace {
using Row = QJsonObject;
QString key(const Row &r) {
  return r["source"].toString() + ":" + r["id"].toVariant().toString();
}
QString timeText(double n) {
  if (n > 0 && n < 1)
    return QString::number(qRound(n * 1000)) + " ms";
  if (n < 0 || n > 864000)
    return {};
  return QString("%1:%2").arg(int(n) / 60).arg(int(n) % 60, 2, 10, QChar('0'));
}
QString tags(const Row &r) {
  return r["tags"].toVariant().toStringList().join(", ");
}
QString joined(QStringList x) {
  x.removeAll("");
  return x.join("  ·  ");
}
// We only rank public search results locally. Never include a history
// value in the network query, even when the user has chosen "For you".
QSet<QString> traits(const Row &r) {
  static const QRegularExpression word(R"([\p{L}\p{N}]{3,})");
  QSet<QString> out;
  auto author = r["author"].toString().trimmed().toCaseFolded();
  if (!author.isEmpty())
    out << "@" + author;
  auto words =
      word.globalMatch((r["title"].toString() + " " + tags(r)).toCaseFolded());
  while (words.hasNext() && out.size() < 48) {
    auto token = words.next().captured();
    if (token != "wav" && token != "mp3" && token != "ogg" && token != "flac")
      out << token;
  }
  return out;
}
QString cachePath(QString sub) {
  return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + "/" +
         sub;
}
qint64 prune(QString sub, bool clear = false) {
  QDir dir(cachePath(sub));
  if (!dir.exists() || QFileInfo(dir.absolutePath()).isSymLink())
    return 0;
  qint64 size = 0,
         limit = QSettings().value("online/cacheMB", 32).toLongLong() * 1048576;
  QRegularExpression allowed(sub == "search" ? "^[a-f0-9]{64}\\.json$"
                                             : "^[a-f0-9]{64}\\.preview$");
  auto cutoff = QDateTime::currentDateTimeUtc().addSecs(
      -3600LL * QSettings().value("online/cacheHours", 24).toInt());
  for (auto &file :
       dir.entryInfoList(QDir::Files | QDir::NoSymLinks, QDir::Time)) {
    if (!allowed.match(file.fileName()).hasMatch())
      continue;
    if (clear || size + file.size() > limit || file.lastModified() < cutoff) {
      if (QFile::remove(file.filePath()))
        continue;
    }
    size += file.size();
  }
  return size;
}
void openLink(QString url) {
  QUrl u(url, QUrl::StrictMode);
  if (u.isValid() && u.scheme() == "https" && !u.host().isEmpty() &&
      u.userInfo().isEmpty())
    QDesktopServices::openUrl(u);
}
QJsonArray history(QString name) {
  return QJsonDocument::fromJson(
             QSettings().value("online/" + name).toByteArray())
      .array();
}
void remember(QString name, QJsonArray a) {
  QSettings().setValue("online/" + name,
                       QJsonDocument(a).toJson(QJsonDocument::Compact));
}
QPushButton *button(QBoxLayout *bar, QString name, QString tip,
                    std::function<void()> cb) {
  auto b = new Design::ActionButton(Design::glyph(name), {});
  b->setAccessibleName(tip);
  b->setToolTip(tip);
  b->setFixedSize(34, 34);
  b->setStyleSheet("padding:1px");
  bar->addWidget(b);
  QObject::connect(b, &QPushButton::clicked, b, cb);
  return b;
}
struct Tile : QStyledItemDelegate {
  using QStyledItemDelegate::QStyledItemDelegate;
  bool grid = false;
  QSet<QString> stars, added;
  QHash<QString, int> progress;
  QString current;
  bool playing = false;
  int position = 0;
  enum { Play, Star, Add, Menu, Body };
  static QRect target(QRect r, int action) {
    auto center = QPoint(action == Play ? r.left() + 24
                                        : r.right() - 19 - (Menu - action) * 32,
                         r.center().y());
    return QRect(center - QPoint(16, 16), QSize(32, 32));
  }
  static int hit(QRect r, QPoint pt) {
    for (int a = Play; a <= Menu; ++a)
      if (target(r, a).contains(pt))
        return a;
    return Body;
  }
  QSize sizeHint(const QStyleOptionViewItem &,
                 const QModelIndex &) const override {
    return static_cast<QListWidget *>(parent())->gridSize();
  }
  void paint(QPainter *p, const QStyleOptionViewItem &opt,
             const QModelIndex &i) const override {
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    int inset = Design::setting("onlinePadding", 6, 1, 14) / 2;
    QRect r = opt.rect, frame = r.adjusted(3, inset, -3, -inset);
    auto row = i.data(Qt::UserRole).toJsonObject();
    QString id = key(row);
    bool active = current == id, selected = opt.state & QStyle::State_Selected,
         hover = opt.state & QStyle::State_MouseOver;
    QColor accent = Design::primary, ink = Design::ink, muted = ink;
    muted.setAlpha(175);
    QColor bg = (selected || hover || active) ? accent : ink, edge = bg;
    bg.setAlpha(selected ? 42 : hover || active ? 27 : 10);
    edge.setAlpha(selected ? 154 : hover ? 90 : 22);
    p->setPen(edge);
    p->setBrush(bg);
    p->drawRoundedRect(frame, Design::radius, Design::radius);
    if (row.isEmpty()) {
      p->setPen(Qt::NoPen);
      p->setBrush(edge);
      for (int y : {-10, 6})
        p->drawRoundedRect(QRect(frame.left() + 20, frame.center().y() + y,
                                 frame.width() / (y < 0 ? 2 : 3), 8),
                           4, 4);
      p->restore();
      return;
    }
    int w = r.width() - 158;
    if (grid) {
      auto colors = QStringList{"Wikimedia Commons", "Openverse",
                                "Internet Archive", "Freesound"};
      QColor stripe =
          Design::accent(qMax(0, colors.indexOf(row["source"].toString())));
      stripe.setAlpha(170);
      p->setPen(Qt::NoPen);
      p->setBrush(stripe);
      p->drawRoundedRect(
          QRect(frame.left() + 1, frame.center().y() - 14, 3, 28), 1.5, 1.5);
    }
    auto line = [&](QString text, int y, bool title) {
      QFont f = opt.font;
      if (!title)
        f.setPixelSize(11);
      else
        f.setWeight(QFont::DemiBold);
      p->setFont(f);
      p->setPen(title ? ink : muted);
      p->drawText(QRect(r.left() + 45, r.center().y() + y - 10, w, 20),
                  Qt::AlignVCenter | Qt::TextSingleLine,
                  p->fontMetrics().elidedText(text, Qt::ElideRight, w));
    };
    QString duration = timeText(row["duration"].toDouble(-1)),
            author = row["author"].toString(),
            license = row["license"].toString();
    line(row["title"].toString(), grid ? -21 : -10, true);
    line(joined({row["source"].toString(), duration, grid ? QString() : license,
                 author}),
         grid ? 0 : 10, false);
    if (grid) {
      auto format = row["previewCopy"].toBool()
                        ? Catalog::tr("MP3-копия")
                        : row["format"].toString().toUpper();
      line(joined({format, license}), 21, false);
    }
    for (int a = Play; a <= Menu; ++a) {
      auto box = target(r, a);
      bool filled = a == Play || (a == Star && stars.contains(id)) ||
                    (a == Add && added.contains(id));
      QColor c = accent;
      c.setAlpha(42);
      if (filled) {
        p->setPen(Qt::NoPen);
        p->setBrush(c);
        p->drawEllipse(box.adjusted(2, 2, -2, -2));
      }
      p->setPen(filled ? accent : ink);
      QFont f = opt.font;
      f.setPixelSize(a == Star ? 19 : 16);
      QString glyph;
      if (a == Play)
        glyph = active && playing ? "■" : "▶";
      if (a == Star)
        glyph = filled ? "★" : "☆";
      if (a == Add) {
        glyph = filled ? "✓" : "+";
        if (progress.contains(id)) {
          glyph = QString::number(progress.value(id)) + "%";
          f.setPixelSize(10);
        }
      }
      if (a == Menu)
        glyph = "⋯";
      if ((a == Add && row["download"].toString().isEmpty()) ||
          (a == Play && row["preview"].toString().isEmpty()))
        p->setOpacity(.3);
      p->setFont(f);
      p->drawText(box, Qt::AlignCenter, glyph);
      p->setOpacity(1);
    }
    if (active)
      p->fillRect(frame.left() + 10, frame.bottom() - 2,
                  (frame.width() - 20) * position / 1000, 2, accent);
    p->restore();
  }
};
} // namespace
struct Catalog::State {
  Catalog *q;
  QLineEdit *query = new QLineEdit;
  QStringListModel *suggestions;
  struct Results : QListWidget {
    QPoint click;
    void mouseReleaseEvent(QMouseEvent *e) override {
      click = e->position().toPoint();
      QListWidget::mouseReleaseEvent(e);
    }
  };
  Results *list = new Results;
  QWidget *topics = new QWidget;
  QComboBox *feed = new QComboBox;
  QString collection;
  QHash<QString, int> interests;
  QSet<QString> familiar;
  void profile() {
    interests.clear();
    familiar.clear();
    for (auto category : {"favorites", "downloads", "recent"}) {
      int n = 0;
      for (auto v : history(category)) {
        auto row = v.toObject();
        if (++n > 100)
          break;
        if (row.isEmpty() || familiar.contains(key(row)))
          continue;
        familiar.insert(key(row));
        for (auto tag : traits(row))
          interests[tag] += QString(category) == "favorites" ? 3 : 1;
      }
    }
  }
  QString sourceFilter;
  QPushButton *sourceButton = nullptr;
  Tile *tile = new Tile(list);
  QComboBox *section = new QComboBox, *sort = new QComboBox;
  Design::ElidedLabel *status = new Design::ElidedLabel,
                      *now = new Design::ElidedLabel;
  QWidget *player = new QWidget;
  QSlider *volume = new QSlider(Qt::Horizontal);
  PreviewTimeline *timeline = new PreviewTimeline;
  QLabel *clock = new QLabel;
  QPushButton *pause, *more, *filters, *random, *batch;
  QTimer delay;
  QNetworkAccessManager *net = nullptr;
  QHash<QString, QList<Row>> rows;
  QHash<QString, QString> errors;
  QHash<QString, int> pages;
  QSet<QString> pending;
  QStringList order;
  Row options;
  QDateTime lastSearch;
  int cached = 0;
  bool network = true, grid = false;
  bool hasToken = !qEnvironmentVariableIsEmpty("FREESOUND_API_KEY");
  explicit State(Catalog *owner);
  void start(bool refresh = false);
  void cancel();
  void load(bool fresh = false);
  void display();
  void resize();
  void info(Row row);
  void menu(Row row, QPoint where);
  void filterDialog();
  void settings();
  void secret(QString command, QString value = {});
  int serial = 0;
  void favorite(Row row);
  void add(Row row, bool save = false, bool rename = false);
  void play(Row row);
  void selected(bool save = false);
  bool matches(const Row &r) const;
  void local();
};
Catalog::Catalog(QWidget *parent)
    : QWidget(parent), d(std::make_unique<State>(this)) {
  setObjectName("catalog");
}
Catalog::~Catalog() { d->cancel(); }
void Catalog::showEvent(QShowEvent *e) {
  QWidget::showEvent(e);
  if (d->section->currentIndex())
    d->local();
  else if (!d->lastSearch.isValid() ||
           d->lastSearch.secsTo(QDateTime::currentDateTimeUtc()) >=
               60 * QSettings().value("online/refresh", 5).toInt())
    d->start();
}
void Catalog::resizeEvent(QResizeEvent *e) {
  QWidget::resizeEvent(e);
  d->resize();
}
void Catalog::State::resize() {
  int room = q->width() - 22 - feed->width() - 8;
  if (topics->layout())
    for (auto b : topics->findChildren<QPushButton *>()) {
      room -= b->sizeHint().width() + topics->layout()->spacing();
      b->setVisible(room > 0);
    }
  int w = qMax(1, list->viewport()->width() - 2);
  int cols = grid ? qMax(1, w / 330) : 1;
  QSize size{w / cols, grid ? 90 : 64};
  if (list->gridSize() != size)
    list->setGridSize(size);
}
Catalog::State::State(Catalog *owner) : q(owner) {
  QSettings s;
  network = s.value("online/network", true).toBool();
  if (s.value("online/secret").toBool())
    QTimer::singleShot(0, q, [this] { secret("lookup"); });
  grid = s.value("online/grid", true).toBool();
  options =
      QJsonDocument::fromJson(s.value("online/filters").toByteArray()).object();
  for (auto v : history("favorites"))
    tile->stars.insert(key(v.toObject()));
  auto layout = new QVBoxLayout(q);
  layout->setContentsMargins(6, 5, 6, 5);
  auto bar = new QHBoxLayout;
  layout->addLayout(bar);
  query->setObjectName("onlineQuery");
  query->setPlaceholderText(tr("Поиск звуков"));
  query->setClearButtonEnabled(true);
  query->setMaxLength(160);
  query->addAction(Design::glyph("search"), QLineEdit::LeadingPosition);
  suggestions =
      new QStringListModel(s.value("online/queries").toStringList(), q);
  auto completer = new QCompleter(suggestions, q);
  completer->setCaseSensitivity(Qt::CaseInsensitive);
  query->setCompleter(completer);
  bar->addWidget(query, 1);
  button(bar, "history", tr("История поиска"), [this] {
    QMenu menu(q);
    for (auto t : suggestions->stringList())
      menu.addAction(QString(t).replace("&", "&&"),
                     [this, t] { query->setText(t); });
    menu.addSeparator();
    menu.addAction(tr("Очистить"), [this] {
      suggestions->setStringList({});
      QSettings().remove("online/queries");
    });
    menu.exec(QCursor::pos());
  });
  sourceFilter = s.value("online/only").toString();
  sourceButton = button(bar, "folder", tr("Источники"), [this] {
    QMenu m(q);
    auto choices = Online::providers();
    choices.prepend("");
    for (auto src : choices) {
      auto a =
          m.addAction(src.isEmpty() ? tr("Все источники") : src, [this, src] {
            sourceFilter = src;
            QSettings().setValue("online/only", src);
            QSignalBlocker block(section);
            section->setCurrentIndex(0);
            start();
          });
      a->setCheckable(true);
      a->setChecked(sourceFilter == src);
      if (!src.isEmpty())
        a->setEnabled(
            QSettings()
                .value("online/source/" + src, src != "Freesound" || hasToken)
                .toBool());
    }
    m.addSeparator();
    m.addAction(tr("UwUpad · Поиск в браузере"), [this] {
      const auto term = query->text().trimmed();
      openLink(term.isEmpty() ? QStringLiteral("https://uwupad.me/")
          : "https://uwupad.me/search?q=" + QString::fromLatin1(QUrl::toPercentEncoding(term)));
    })->setEnabled(network);
    m.addAction(tr("Добавить скачанные звуки…"), [this] {
      const auto files = QFileDialog::getOpenFileNames(q, tr("Добавить скачанные звуки…"),
          QStandardPaths::writableLocation(QStandardPaths::DownloadLocation),
          "Audio (*.mp3 *.ogg *.wav *.flac *.opus *.aac *.m4a *.webm)");
      if (!files.isEmpty()) emit q->importLocal(files);
    });
    m.exec(sourceButton->mapToGlobal(QPoint(0, sourceButton->height())));
  });
  sourceButton->setCheckable(true);
  button(bar, "redo", tr("Обновить"), [this] { start(true); });
  button(bar, "save", tr("Загрузки"), [this] { emit q->showDownloads(); });
  button(bar, "settings", tr("Источники и кэш"), [this] { settings(); });
  auto second = new QHBoxLayout;
  layout->addLayout(second);
  section->addItems(
      {tr("Обзор"), tr("Избранное"), tr("Прослушано"), tr("Загрузки")});
  sort->addItems({tr("Релевантность"), tr("Сначала новые"),
                  tr("Сначала старые"), tr("Сначала короткие"),
                  tr("Сначала длинные"), tr("Название"), tr("Скачивания"),
                  tr("Рейтинг")});
  for (auto c : {section, sort}) {
    c->setMinimumWidth(55);
    c->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    second->addWidget(c, 1);
  }
  sort->setCurrentIndex(s.value("online/sort", 0).toInt());
  filters = button(second, "mix", tr("Фильтры и категории"),
                   [this] { filterDialog(); });
  filters->setCheckable(true);
  auto mode = button(second, "all", tr("Сетка / список"), [this] {
    grid = !grid;
    QSettings().setValue("online/grid", grid);
    tile->grid = grid;
    resize();
    list->viewport()->update();
  });
  mode->setCheckable(true);
  mode->setChecked(grid);
  tile->grid = grid;
  random = button(second, "random", tr("Случайный звук"), [this] {
    QList<QListWidgetItem *> choices;
    for (int i = 0; i < list->count(); ++i)
      if (!list->item(i)
               ->data(Qt::UserRole)
               .toJsonObject()["preview"]
               .toString()
               .isEmpty())
        choices << list->item(i);
    if (!choices.empty()) {
      auto it =
          choices.at(QRandomGenerator::global()->bounded(int(choices.size())));
      list->setCurrentItem(it);
      list->scrollToItem(it);
      play(it->data(Qt::UserRole).toJsonObject());
    }
  });
  batch =
      button(second, "add", tr("Добавить выделенные"), [this] { selected(); });
  batch->setEnabled(false);
  auto topicsLayout = new QHBoxLayout(topics);
  topicsLayout->setContentsMargins(2, 1, 2, 2);
  feed->setObjectName("onlineCollection");
  feed->addItem(tr("Все звуки"), "");
  feed->addItem(tr("Для вас"), "personal");
  feed->addItem(tr("Новинки"), "new");
  feed->addItem(tr("Популярное"), "downloads");
  feed->addItem(tr("Топ за неделю"), "week");
  feed->addItem(tr("Топ за месяц"), "month");
  feed->setFixedWidth(qBound(125, feed->sizeHint().width() + 10, 205));
  feed->setToolTip(tr("Рекомендации рассчитываются на устройстве. Топ за "
                      "неделю и месяц доступен в Internet Archive."));
  topicsLayout->addWidget(feed);
  QObject::connect(feed, &QComboBox::currentIndexChanged, q,
                   [this] { start(); });
  for (auto pair :
       QList<QPair<QString, QString>>{{tr("Мемы"), "meme"},
                                      {tr("Смех"), "laugh"},
                                      {tr("Игры"), "game"},
                                      {tr("Природа"), "nature"},
                                      {tr("Фразы"), "фраза"},
                                      {tr("Реакции"), "reaction"},
                                      {tr("Атмосфера"), "ambience"},
                                      {tr("Животные"), "animal"},
                                      {tr("Аплодисменты"), "applause"}}) {
    auto b = new QPushButton(pair.first);
    topicsLayout->addWidget(b);
    QObject::connect(b, &QPushButton::clicked, q, [this, term = pair.second] {
      query->setText(term);
      start();
    });
  }
  topicsLayout->addStretch();
  layout->addWidget(topics);
  list->setObjectName("onlineResults");
  list->setItemDelegate(tile);
  list->setMouseTracking(true);
  list->setFlow(QListView::LeftToRight);
  list->setWrapping(true);
  list->setResizeMode(QListView::Adjust);
  list->setUniformItemSizes(true);
  list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
  list->setSelectionMode(QAbstractItemView::ExtendedSelection);
  list->setContextMenuPolicy(Qt::CustomContextMenu);
  list->setStyleSheet(
      "QListWidget{padding:0;border:0;background:transparent;outline:0}");
  layout->addWidget(list, 1);
  auto footer = new QHBoxLayout;
  layout->addLayout(footer);
  status->setObjectName("meta");
  footer->addWidget(status, 1);
  more = new QPushButton(tr("Ещё"));
  footer->addWidget(more);
  QObject::connect(more, &QPushButton::clicked, q, [this] { load(); });
  auto controls = new QHBoxLayout(player);
  controls->setContentsMargins(0, 0, 0, 0);
  pause = button(controls, "pause", tr("Пауза / продолжить"),
                 [this] { emit q->pausePreview(); });
  button(controls, "stop", tr("Стоп"), [this] { emit q->stopPreview(); });
  controls->addWidget(now, 1);
  timeline->setRange(0, 1000);
  controls->addWidget(timeline, 2);
  controls->addWidget(clock);
  volume->setRange(0, 100);
  volume->setValue(s.value("online/volume", 70).toInt());
  volume->setFixedWidth(64);
  auto mute = button(controls, "mute", tr("Без звука"), [this] {
    volume->setValue(
        volume->value()
            ? 0
            : qMax(1, QSettings().value("online/unmute", 70).toInt()));
  });
  mute->setCheckable(true);
  mute->setChecked(!volume->value());
  controls->addWidget(volume);
  QObject::connect(volume, &QSlider::valueChanged, q, [this, mute](int value) {
    QSettings s;
    s.setValue("online/volume", value);
    if (value)
      s.setValue("online/unmute", value);
    mute->setChecked(!value);
    emit q->volumeChanged(value);
  });
  QObject::connect(timeline, &QSlider::valueChanged, q,
                   [this](int value) { emit q->seek(value); });
  layout->addWidget(player);
  player->hide();
  delay.setSingleShot(true);
  QObject::connect(&delay, &QTimer::timeout, q, [this] { start(); });
  QObject::connect(query, &QLineEdit::textChanged, q, [this] {
    cancel();
    delay.start(500);
  });
  QObject::connect(query, &QLineEdit::returnPressed, q, [this] { start(); });
  QObject::connect(section, &QComboBox::currentIndexChanged, q,
                   [this] { start(); });
  QObject::connect(sort, &QComboBox::currentIndexChanged, q, [this](int i) {
    QSettings().setValue("online/sort", i);
    display();
  });
  QObject::connect(list, &QListWidget::itemSelectionChanged, q, [this] {
    batch->setEnabled(network && !list->selectedItems().isEmpty());
  });
  QObject::connect(list, &QListWidget::itemClicked, q,
                   [this](QListWidgetItem *i) {
                     auto row = i->data(Qt::UserRole).toJsonObject();
                     if (row.isEmpty())
                       return;
                     switch (Tile::hit(list->visualItemRect(i), list->click)) {
                     case Tile::Play:
                       play(row);
                       break;
                     case Tile::Star:
                       favorite(row);
                       break;
                     case Tile::Add:
                       add(row);
                       break;
                     case Tile::Menu:
                       menu(row, QCursor::pos());
                       break;
                     }
                   });
  QObject::connect(list, &QListWidget::itemActivated, q,
                   [this](QListWidgetItem *i) {
                     auto row = i->data(Qt::UserRole).toJsonObject();
                     if (!row.isEmpty())
                       play(row);
                   });
  QObject::connect(list, &QWidget::customContextMenuRequested, q,
                   [this](QPoint p) {
                     if (auto i = list->itemAt(p)) {
                       auto r = i->data(Qt::UserRole).toJsonObject();
                       if (!r.isEmpty())
                         menu(r, list->viewport()->mapToGlobal(p));
                     }
                   });
  QObject::connect(list->verticalScrollBar(), &QScrollBar::rangeChanged, q,
                   [this] { resize(); });
}
void Catalog::State::cancel() {
  delay.stop();
  if (net) {
    net->deleteLater();
    net = nullptr;
  }
  pending.clear();
}
void Catalog::State::start(bool refresh) {
  cancel();
  bool home = !section->currentIndex() && query->text().trimmed().isEmpty();
  topics->setVisible(home);
  collection = home ? feed->currentData().toString() : QString();
  sort->setEnabled(collection.isEmpty());
  if (!collection.isEmpty()) {
    QSignalBlocker block(sort);
    sort->setCurrentIndex(collection == "new"         ? 1
                          : collection == "downloads" ? 6
                                                      : 0);
  } else {
    QSignalBlocker block(sort);
    sort->setCurrentIndex(QSettings().value("online/sort", 0).toInt());
  }
  if (collection == "personal")
    profile();
  resize();
  sourceButton->setChecked(!sourceFilter.isEmpty() && !section->currentIndex());
  rows.clear();
  pages.clear();
  errors.clear();
  cached = 0;
  list->clear();
  lastSearch = QDateTime::currentDateTimeUtc();
  if (section->currentIndex()) {
    local();
    return;
  }
  auto term = query->text().simplified();
  QSettings s;
  if (!term.isEmpty() && s.value("online/history", true).toBool()) {
    auto a = suggestions->stringList();
    a.removeAll(term);
    a.prepend(term);
    a = a.mid(0, 40);
    suggestions->setStringList(a);
    s.setValue("online/queries", a);
  }
  bool similar = term.startsWith("similar:") && term.mid(8).toLongLong() > 0;
  order = s.value("online/order").toStringList();
  auto providers = Online::providers();
  for (auto src : providers)
    if (!order.contains(src))
      order << src;
  for (auto src : order)
    if (((collection != "week" && collection != "month") ||
         src == "Internet Archive") &&
        (collection != "downloads" || src == "Internet Archive" ||
         src == "Freesound") &&
        (similar ? src == "Freesound"
                 : sourceFilter.isEmpty() || sourceFilter == src) &&
        providers.contains(src) &&
        s.value("online/source/" + src, src != "Freesound" || hasToken)
            .toBool())
      pages[src] = 1;
  load(refresh);
}
void Catalog::State::local() {
  order = {"local"};
  rows.clear();
  auto h = history(QStringList{"", "favorites", "recent", "downloads"}.at(
      section->currentIndex()));
  for (auto v : h)
    if (v.isObject() &&
        QString::fromUtf8(QJsonDocument(v.toObject()).toJson())
            .contains(query->text().trimmed(), Qt::CaseInsensitive))
    {
      auto row = v.toObject();
      if (row["source"] == "Wikimedia Commons" && row["rightsVersion"].toInt() < 2 &&
          row["license"].toString().compare("Public domain", Qt::CaseInsensitive) == 0) {
        row.remove("license");
        row.remove("licenseUrl");
        row.remove("download");
      }
      rows["local"] << row;
    }
  display();
}
void Catalog::State::load(bool fresh) {
  if (!pending.isEmpty())
    return;
  auto term = query->text().simplified();
  if (!net)
    net = new QNetworkAccessManager(q);
  auto serverFeed =
      collection == "personal" || collection == "new" ? QString() : collection;
  net->setProperty("collection", serverFeed);
  QDir().mkpath(cachePath("search"));
  prune("search");
  auto todo = pages;
  pages.clear();
  for (auto src : todo.keys())
    pending.insert(src);
  display();
  for (auto src : todo.keys()) {
    int page = todo[src];
    auto hash = QCryptographicHash::hash(
        ((src == "Wikimedia Commons" ? "rights2|" : "") + serverFeed + src + "|" + QString::number(page) + "|" + term).toUtf8(),
        QCryptographicHash::Sha256);
    QString path = cachePath("search/") + hash.toHex() + ".json";
    Row cache;
    QFile file(path);
    if (file.size() <= 4194304 && file.open(QIODevice::ReadOnly)) {
      cache = QJsonDocument::fromJson(file.readAll()).object();
      file.close();
    }
    auto finish = [this, src, page, path, cache, manager = net](
                      QJsonArray results, QString error, bool more, bool live) {
      if (manager != net)
        return;
      if (!error.isEmpty())
        errors[src] = error;
      if (!live || !error.isEmpty()) {
        if (!cache.isEmpty()) {
          results = cache["results"].toArray();
          more = cache["more"].toBool();
          ++cached;
        }
      } else if (QSettings().value("online/history", true).toBool()) {
        QSaveFile out(path);
        if (out.open(QIODevice::WriteOnly)) {
          out.write(QJsonDocument(Row{{"results", results}, {"more", more}})
                        .toJson(QJsonDocument::Compact));
          out.commit();
        }
      }
      if (more)
        pages[src] = page + 1;
      for (auto r : results)
        if (r.isObject())
          rows[src] << r.toObject();
      pending.remove(src);
      if (pending.empty())
        prune("search");
      display();
      if (live && !results.isEmpty() && page == 1)
        Motion::fade(list->viewport(), "online");
    };
    if (!network || (!fresh && !cache.isEmpty() &&
                     QFileInfo(path).lastModified().secsTo(
                         QDateTime::currentDateTimeUtc()) <
                         60 * QSettings().value("online/refresh", 5).toInt())) {
      finish({}, {}, false, false);
      continue;
    }
    Online::search(
        net, src, term, page,
        [finish](QJsonArray a, QString e, bool m) { finish(a, e, m, true); });
  }
}
bool Catalog::State::matches(const Row &r) const {
  if (collection == "new" && r["date"].toString().isEmpty())
    return false;
  if ((collection == "week" || collection == "month" ||
       collection == "downloads") &&
      r[collection].toDouble() <= 0)
    return false;
  for (auto f : {"author", "license", "format", "language", "date"})
    if (!r[f].toString().contains(options[f].toString(), Qt::CaseInsensitive))
      return false;
  auto d = r["duration"].toDouble(-1);
  if (options["min"].toInt() && d < options["min"].toInt())
    return false;
  if (options["max"].toInt() && (d < 0 || d > options["max"].toInt()))
    return false;
  if (options["size"].toInt() &&
      (!r["size"].isDouble() ||
       r["size"].toDouble() > options["size"].toDouble() * 1048576))
    return false;
  for (auto f : {"rate", "channels", "downloads", "rating"})
    if (options[f].toInt() && r[f].toDouble() < options[f].toDouble())
      return false;
  if (options["channels"].toInt() && r["channels"] != options["channels"])
    return false;
  for (auto f : {"preview", "download", "license"})
    if (options[QString("has") + f].toBool() && r[f].toString().isEmpty())
      return false;
  if (options["original"].toBool() && r["previewCopy"].toBool())
    return false;
  if (options["commercial"].toBool() &&
      !r["license"].toString().trimmed().contains(
          QRegularExpression("^(?:cc[ -]?)?(?:0|by(?:[- "
                             "](?:sa|nd))?|pdm|public domain)(?: [0-9.]+)?$",
                             QRegularExpression::CaseInsensitiveOption)))
    return false;
  if (options["new"].toBool() && tile->added.contains(key(r)))
    return false;
  if (options["star"].toBool() && !tile->stars.contains(key(r)))
    return false;
  return true;
}
void Catalog::State::display() {
  int pos = list->verticalScrollBar()->value();
  QSet<QString> selected, seen;
  for (auto i : list->selectedItems())
    selected << key(i->data(Qt::UserRole).toJsonObject());
  list->clear();
  int mode = sort->currentIndex();
  auto grouped = rows;
  if (mode >= 6) {
    grouped.clear();
    for (auto src : order)
      for (auto r : rows.value(src))
        grouped[r["source"].toString()] << r;
    for (auto &group : grouped)
      std::stable_sort(group.begin(), group.end(), [mode](Row a, Row b) {
        QString f = mode == 6 ? "downloads" : "rating";
        return a[f].toDouble(-1) > b[f].toDouble(-1);
      });
  }
  auto sources = order;
  if (mode >= 6)
    for (auto s : grouped.keys())
      if (!sources.contains(s))
        sources << s;
  QList<Row> output;
  for (int i = 0;; ++i) {
    bool any = false;
    for (auto s : sources) {
      if (i >= grouped[s].size())
        continue;
      any = true;
      auto r = grouped[s].at(i);
      if (!matches(r))
        continue;
      QString id = key(r),
              url = r["download"].toString(r["preview"].toString());
      if (url.startsWith("https://upload.wikimedia.org/"))
        url = url.section('?', 0, 0);
      if (seen.contains(id) || (!url.isEmpty() && seen.contains(url)))
        continue;
      seen << id << url;
      output << r;
    }
    if (!any)
      break;
  }
  if (mode > 0 && mode < 6)
    std::stable_sort(output.begin(), output.end(), [mode](Row a, Row b) {
      QString f = mode <= 2 ? "date" : mode <= 4 ? "duration" : "title";
      if (!a.contains(f) || !b.contains(f))
        return a.contains(f) && !b.contains(f);
      if (mode == 1 || mode == 4)
        a.swap(b);
      if (f == "duration")
        return a[f].toDouble() < b[f].toDouble();
      return a[f].toString().localeAwareCompare(b[f].toString()) < 0;
    });
  bool personalized = false;
  if (collection == "personal" && !interests.isEmpty()) {
    QHash<QString, int> scores;
    for (const auto &row : output) {
      auto id = key(row);
      int score = 0;
      if (!familiar.contains(id))
        for (const auto &tag : traits(row))
          score += interests.value(tag);
      scores[id] = score;
      personalized |= score > 0;
    }
    std::stable_sort(output.begin(), output.end(),
                     [&scores](const Row &a, const Row &b) {
                       return scores.value(key(a)) > scores.value(key(b));
                     });
  }
  for (auto r : output) {
    auto item = new QListWidgetItem;
    item->setData(Qt::UserRole, r);
    item->setData(Qt::AccessibleTextRole, r["title"].toString());
    item->setToolTip(Qt::convertFromPlainText(
        joined({r["title"].toString(), r["author"].toString(),
                r["license"].toString(),
                r["previewCopy"].toBool() ? tr("MP3-копия") : QString()}) +
        "\n" + tr("Прослушать · Избранное · Добавить · Меню")));
    list->addItem(item);
    if (selected.contains(key(r)))
      item->setSelected(true);
  }
  if (output.isEmpty() && !pending.isEmpty())
    for (int i = 0; i < 6; ++i)
      (new QListWidgetItem(list))->setFlags(Qt::NoItemFlags);
  list->doItemsLayout();
  list->verticalScrollBar()->setValue(pos);
  QStringList parts;
  if (collection == "personal")
    parts << (personalized ? tr("По вашим интересам")
                           : tr("Пока нет совпадений, показаны все звуки"));
  if (collection == "week" || collection == "month")
    parts << tr("Топ Internet Archive");
  if (order.size() && pages.isEmpty() && pending.isEmpty() && rows.isEmpty() &&
      !collection.isEmpty() && !sourceFilter.isEmpty())
    parts << tr("Попробуйте выбрать все источники");
  if (!section->currentIndex() && !sourceFilter.isEmpty())
    parts << sourceFilter;
  if (!network)
    parts << tr("Без сети");
  if (!output.isEmpty())
    parts << tr("Найдено %1").arg(output.size());
  else if (pending.empty())
    parts << tr("Нет результатов");
  if (!pending.empty())
    parts << tr("Поиск…");
  if (cached)
    parts << tr("Из кэша");
  if (options.size())
    parts << tr("Фильтры (%1)").arg(options.size());
  for (auto src : errors.keys())
    parts << src + " — " + errors[src];
  status->setText(joined(parts));
  status->setToolTip(Qt::convertFromPlainText(parts.join("\n")));
  filters->setChecked(!options.isEmpty());
  more->setVisible(!pages.empty());
  more->setEnabled(pending.isEmpty());
  random->setEnabled(network &&
                     std::any_of(output.cbegin(), output.cend(), [](Row r) {
                       return !r["preview"].toString().isEmpty();
                     }));
}
void Catalog::State::favorite(Row row) {
  QString id = key(row);
  auto stars = history("favorites");
  if (tile->stars.remove(id)) {
    for (int i = stars.size() - 1; i >= 0; --i)
      if (key(stars[i].toObject()) == id)
        stars.removeAt(i);
  } else {
    tile->stars.insert(id);
    stars.prepend(row);
  }
  remember("favorites", stars);
  if (collection == "personal")
    profile();
  if (section->currentIndex() == 1)
    local();
  else
    display();
}
void Catalog::State::play(Row row) {
  if (key(row) == tile->current) {
    emit q->stopPreview();
    return;
  }
  if (!row["preview"].toString().isEmpty())
    emit q->preview(row);
}
void Catalog::State::add(Row row, bool save, bool rename) {
  if (!network || row["download"].toString().isEmpty() ||
      (!save && tile->added.contains(key(row))) ||
      tile->progress.contains(key(row)))
    return;
  if (save)
    row["saveOnly"] = true;
  if (rename)
    row["rename"] = true;
  emit q->download(row);
}
void Catalog::State::selected(bool save) {
  QList<Row> items;
  for (auto i : list->selectedItems())
    items << i->data(Qt::UserRole).toJsonObject();
  for (auto r : items)
    add(r, save);
}
void Catalog::State::menu(Row row, QPoint where) {
  QMenu m(q);
  m.addAction(tr("Подробнее"), [this, row] { info(row); });
  m.addAction(tr("Прослушать / остановить"), [this, row] {
     play(row);
   })->setEnabled(network && !row["preview"].toString().isEmpty());
  m.addAction(tile->stars.contains(key(row)) ? tr("Убрать из избранного")
                                             : tr("В избранное"),
              [this, row] { favorite(row); });
  if (network && !row["download"].toString().isEmpty()) {
    m.addAction(tr("Скачать файл"), [this, row] { add(row, true); });
    if (!tile->added.contains(key(row)))
      m.addAction(tr("Переименовать и добавить"),
                  [this, row] { add(row, false, true); });
  }
  if (network && list->selectedItems().size() > 1) {
    m.addAction(tr("Добавить выделенные"), [this] { selected(); });
    m.addAction(tr("Скачать выделенные"), [this] { selected(true); });
  }
  m.exec(where);
}
void Catalog::State::info(Row r) {
  QDialog dialog(q);
  dialog.setWindowTitle(tr("Подробнее"));
  auto box = new QVBoxLayout(&dialog);
  dialog.setFixedWidth(qBound(340, q->width() - 32, 460));
  auto line = [&](QString value) {
    auto label = new QLabel;
    label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setToolTip(Qt::convertFromPlainText(value));
    label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    label->setText(label->fontMetrics().elidedText(value, Qt::ElideRight, dialog.width()-52));
    box->addWidget(label);
    return label;
  };
  auto title = line(r["title"].toString());
  title->setStyleSheet("font-weight:600");
  line(joined({r["author"].toString(), r["source"].toString()}));
  line(joined({r["format"].toString().toUpper(),
               r["duration"].toDouble()>0 ? timeText(r["duration"].toDouble()) : QString(),
               r["size"].toInteger()>0 ? QLocale().formattedDataSize(r["size"].toInteger()) : QString(),
               r["previewCopy"].toBool() ? tr("MP3-копия") : QString()}));
  line(r["license"].toString(tr("Лицензия записи не подтверждена")));
  auto expand = new QToolButton;
  expand->setText(tr("Сведения о файле"));
  expand->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  expand->setArrowType(Qt::RightArrow);
  expand->setCheckable(true);
  box->addWidget(expand);
  auto text = new QPlainTextEdit;
  text->setReadOnly(true);
  text->setFixedHeight(135);
  text->hide();
  box->addWidget(text);
  QObject::connect(expand, &QToolButton::toggled, &dialog, [&, expand, text](bool on) {
    expand->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
    text->setVisible(on);
    dialog.adjustSize();
  });
  auto attribution =
      joined({r["title"].toString(), r["author"].toString(),
              r["source"].toString(), r["page"].toString(),
              r["license"].toString(), r["licenseUrl"].toString()});
  text->setPlainText(joined({r["description"].toString(), tags(r), r["page"].toString()}));
  const QMap<QString, QString> labels = {
      {"format", tr("Формат")},         {"size", tr("Размер")},
      {"duration", tr("Длительность")}, {"rate", tr("Частота, Гц")},
      {"channels", tr("Каналы")},       {"date", tr("Дата")},
      {"downloads", tr("Скачивания")},  {"rating", tr("Рейтинг")},
      {"week", tr("За неделю")}, {"month", tr("За месяц")},
      {"language", tr("Язык")},         {"download", tr("Файл")}};
  for (auto it = labels.cbegin(); it != labels.cend(); ++it)
    if (r.contains(it.key())) {
      auto value = r[it.key()].toVariant().toString();
      if (it.key() == "duration")
        value = timeText(r["duration"].toDouble());
      if (it.key() == "size")
        value = QLocale().formattedDataSize(r["size"].toInteger());
      text->appendPlainText(it.value() + " — " + value);
    }
  if (r["source"] == "Freesound" && hasToken && network) {
    auto similar = new QPushButton(tr("Похожие на Freesound"));
    box->addWidget(similar);
    QObject::connect(similar, &QPushButton::clicked, &dialog,
                     [this, &dialog, r] {
                       dialog.accept();
                       QSignalBlocker block(section);
                       section->setCurrentIndex(0);
                       query->setText("similar:" + r["id"].toString());
                       start();
                     });
  }
  if (!tags(r).isEmpty()) {
    auto similar = new QPushButton(tr("Похожие звуки"));
    box->addWidget(similar);
    QObject::connect(similar, &QPushButton::clicked, &dialog,
                     [this, &dialog, r] {
                       dialog.accept();
                       QSignalBlocker block(section);
                       section->setCurrentIndex(0);
                       query->setText(r["tags"].toArray().first().toString());
                       start();
                     });
  }
  auto controls = new QHBoxLayout;
  box->addLayout(controls);
  auto copy = new QPushButton(tr("Копировать атрибуцию"));
  copy->setEnabled(!r["license"].toString().isEmpty());
  controls->addWidget(copy);
  QObject::connect(copy, &QPushButton::clicked, &dialog, [attribution] {
    QApplication::clipboard()->setText(attribution);
  });
  for (auto field : {"page", "licenseUrl"})
    if (network && !r[field].toString().isEmpty()) {
      auto b = new QPushButton(QString(field) == "page" ? tr("Оригинал")
                                                        : tr("Лицензия"));
      controls->addWidget(b);
      QObject::connect(b, &QPushButton::clicked, &dialog,
                       [r, field] { openLink(r[field].toString()); });
    }
  dialog.adjustSize();
  dialog.exec();
}
void Catalog::setWaveform(QByteArray peaks) { d->timeline->setPeaks(peaks); }
void Catalog::setPreview(QJsonObject item, int permille, bool playing) {
  auto id = item.isEmpty() ? QString() : key(item);
  if (playing && !id.isEmpty() &&
      (!d->tile->playing || id != d->tile->current) &&
      QSettings().value("online/history", true).toBool()) {
    auto a = history("recent");
    for (int i = a.size() - 1; i >= 0; --i)
      if (key(a[i].toObject()) == id)
        a.removeAt(i);
    a.prepend(item);
    while (a.size() > 100)
      a.removeLast();
    remember("recent", a);
  }
  bool changed = playing != d->tile->playing || id != d->tile->current;
  d->tile->current = id;
  d->tile->playing = playing;
  d->tile->position = permille;
  if (changed)
    d->list->viewport()->update();
  else if (!id.isEmpty()) {
    for (int i=0;i<d->list->count();++i) {
      auto row=d->list->item(i);
      if (key(row->data(Qt::UserRole).toJsonObject())==id) {
        d->list->viewport()->update(d->list->visualItemRect(row));
        break;
      }
    }
  }
  if (id.isEmpty())
    setWaveform({});
  d->player->setVisible(!id.isEmpty());
  if (id.isEmpty())
    return;
  if (changed)
    d->pause->setIcon(Design::glyph(playing ? "pause" : "play"));
  d->now->setText(item["title"].toString());
  auto duration = item["duration"].toDouble(-1);
  d->clock->setText(duration > 0 ? timeText(duration * permille / 1000.) +
                                       " / " + timeText(duration)
                                 : QString::number(permille / 10) + "%");
  QSignalBlocker block(d->timeline);
  if (!d->timeline->isSliderDown())
    d->timeline->setValue(permille);
}
void Catalog::setDownload(QJsonObject item, int percent, QString path) {
  auto id = key(item);
  if (percent < 0 || percent >= 100 || !path.isEmpty())
    d->tile->progress.remove(id);
  else
    d->tile->progress.insert(id, percent);
  if (!path.isEmpty() && !item["saveOnly"].toBool())
    d->tile->added.insert(id);
  d->list->viewport()->update();
}
void Catalog::resetAdded() {
  d->tile->added.clear();
  d->list->viewport()->update();
}
void Catalog::showNotice(QString message) {
  d->status->setText(message);
  d->status->setToolTip(Qt::convertFromPlainText(message));
}
void Catalog::State::secret(QString command, QString value) {
  auto tool = QStandardPaths::findExecutable("secret-tool");
  if (tool.isEmpty()) {
    q->showNotice(tr("Установите libsecret для сохранения ключа"));
    return;
  }
  auto proc = new QProcess(q);
  QStringList args{command};
  if (command == "store")
    args << "--label=Pulswyn Freesound";
  args << "application" << "Pulswyn" << "service" << "Freesound";
  proc->setStandardErrorFile(QProcess::nullDevice());
  QObject::connect(
      proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), q,
      [this, proc, command,
       generation = ++serial](int code, QProcess::ExitStatus status) {
        proc->deleteLater();
        if (generation != serial)
          return;
        if (code || status != QProcess::NormalExit) {
          q->showNotice(tr("Хранилище ключей недоступно"));
          return;
        }
        if (command == "lookup") {
          hasToken = true;
          Online::setFreesoundKey(
              QString::fromUtf8(proc->readAllStandardOutput()).trimmed());
          if (q->isVisible())
            start();
        } else {
          QSettings().setValue("online/secret", command == "store");
          q->showNotice(tr("Хранилище обновлено"));
        }
      });
  proc->start(tool, args);
  if (command == "store")
    proc->write(value.toUtf8());
  proc->closeWriteChannel();
  QTimer::singleShot(30000, proc, [proc] {
    if (proc->state() != QProcess::NotRunning)
      proc->kill();
  });
}
void Catalog::State::settings() {
  QSettings s;
  QDialog dlg(q);
  dlg.setWindowTitle(tr("Источники и кэш"));
  auto box = new QVBoxLayout(&dlg);
  auto tabs = new QTabWidget;
  box->addWidget(tabs);
  auto source = new QWidget;
  tabs->addTab(source, tr("Источники"));
  auto layout = new QVBoxLayout(source);
  auto online = new QCheckBox(tr("Сетевые функции"));
  online->setChecked(network);
  layout->addWidget(online);
  auto names = new QListWidget;
  layout->addWidget(names);
  names->setDragDropMode(QAbstractItemView::InternalMove);
  names->setDefaultDropAction(Qt::MoveAction);
  QStringList all = order;
  for (auto src : Online::providers())
    if (!all.contains(src))
      all << src;
  if (!all.contains("Freesound"))
    all << "Freesound";
  for (auto src : all) {
    if (src == "local")
      continue;
    auto it = new QListWidgetItem(src, names);
    it->setCheckState(
        s.value("online/source/" + src, src != "Freesound" || hasToken).toBool()
            ? Qt::Checked
            : Qt::Unchecked);
  }
  auto detail = new QLabel;
  detail->setTextFormat(Qt::PlainText);
  detail->setWordWrap(true);
  auto urls = QMap<QString, QString>{
      {"Freesound", "https://freesound.org/apiv2/apply/"},
      {"Wikimedia Commons", "https://commons.wikimedia.org/"},
      {"Openverse", "https://openverse.org/"},
      {"Internet Archive", "https://archive.org/"}};
  auto description = QMap<QString, QString>{
      {"Freesound", tr("Записи сообщества · Поиск и превью по ключу. Оригиналы "
                       "требуют OAuth.")},
      {"Wikimedia Commons", tr("Медиатека · Поиск, превью и скачивание без "
                               "ключа. Условия зависят от файла.")},
      {"Openverse", tr("Открытые лицензии · Поиск, превью и скачивание без "
                       "ключа. Возможны MP3-копии и лимиты запросов.")},
      {"Internet Archive", tr("Архив аудио · Поиск, превью и скачивание без "
                              "ключа. Только открытые лицензии.")}};
  auto actions = new QHBoxLayout;
  layout->addLayout(actions);
  for (bool enabled : {true, false})
    button(actions, enabled ? "check" : "stop",
           enabled ? tr("Включить все") : tr("Отключить все"),
           [names, enabled] {
             for (int i = 0; i < names->count(); ++i)
               names->item(i)->setCheckState(enabled ? Qt::Checked
                                                     : Qt::Unchecked);
           });
  for (int n : {-1, 1})
    button(actions, n < 0 ? "up" : "down",
           n < 0 ? tr("Повысить приоритет") : tr("Понизить приоритет"),
           [names, n] {
             int ix = names->currentRow();
             if (ix < 0 || ix + n < 0 || ix + n >= names->count())
               return;
             names->insertItem(ix + n, names->takeItem(ix));
             names->setCurrentRow(ix + n);
           });
  auto site =
      button(actions, "screen", tr("Сайт / получить ключ"), [names, urls] {
        openLink(urls.value(names->currentItem()->text()));
      });
  auto test = new QPushButton(tr("Проверить"));
  actions->addWidget(test);
  QObject::connect(
      names, &QListWidget::currentTextChanged, &dlg, [=, this](QString src) {
        detail->setText(description.value(src) + " " + errors.value(src));
        site->setEnabled(network && urls.contains(src));
        test->setEnabled(network && Online::providers().contains(src));
      });
  QObject::connect(test, &QPushButton::clicked, &dlg, [=, &dlg] {
    auto src = names->currentItem()->text();
    auto nm = new QNetworkAccessManager(&dlg);
    test->setEnabled(false);
    detail->setText(tr("Поиск…"));
    Online::search(nm, src, "laugh", 1, [=](QJsonArray, QString err, bool) {
      nm->deleteLater();
      if (names->currentItem() && names->currentItem()->text() == src) {
        test->setEnabled(true);
        detail->setText(err.isEmpty() ? tr("Подключено") : err);
      }
    });
  });
  names->setCurrentRow(0);
  layout->addWidget(detail);
  auto credentials = new QWidget;
  tabs->addTab(credentials, "Freesound");
  auto auth = new QVBoxLayout(credentials);
  auto hint = new QLabel(
      tr("Получите ключ на сайте Freesound. Можно задать FREESOUND_API_KEY до "
         "запуска. Сохранение доступно через secret-tool."));
  hint->setWordWrap(true);
  auth->addWidget(hint);
  auto token = new QLineEdit;
  token->setPlaceholderText(tr("Ключ API"));
  token->setEchoMode(QLineEdit::Password);
  token->setMaxLength(256);
  auth->addWidget(token);
  auto keep = new QCheckBox(tr("Сохранить новый ключ в системном хранилище"));
  auth->addWidget(keep);
  keep->setEnabled(!QStandardPaths::findExecutable("secret-tool").isEmpty());
  auto erase = new QCheckBox(tr("Удалить сохранённый ключ"));
  auth->addWidget(erase);
  auth->addStretch();
  auto data = new QWidget;
  tabs->addTab(data, tr("Данные"));
  auto form = new QFormLayout(data);
  auto log = new QCheckBox(tr("Записывать историю и кэшировать поиск"));
  log->setChecked(s.value("online/history", true).toBool());
  form->addRow(log);
  for (auto h : QStringList{"queries", "recent", "downloads"}) {
    auto b = new QPushButton(tr("Очистить"));
    form->addRow(h == "queries"  ? tr("История поиска")
                 : h == "recent" ? tr("Прослушано")
                                 : tr("Загрузки"),
                 b);
    QObject::connect(b, &QPushButton::clicked, &dlg, [this, h, b] {
      QSettings().remove("online/" + h);
      if (h == "downloads")
        emit q->clearDownloads();
      if (h == "queries")
        suggestions->setStringList({});
      if (section->currentIndex())
        local();
      b->setEnabled(false);
    });
  }
  auto limit = new QSpinBox;
  limit->setRange(1, 2048);
  limit->setValue(s.value("online/cacheMB", 32).toInt());
  form->addRow(tr("МБ на раздел кэша"), limit);
  auto hours = new QSpinBox;
  hours->setRange(1, 720);
  hours->setValue(s.value("online/cacheHours", 24).toInt());
  form->addRow(tr("Срок хранения, ч"), hours);
  auto interval = new QSpinBox;
  interval->setRange(0, 1440);
  interval->setSpecialValueText(tr("Всегда"));
  interval->setValue(s.value("online/refresh", 5).toInt());
  form->addRow(tr("Обновлять при открытии через, мин"), interval);
  auto clean = new QPushButton(tr("Очистить"));
  auto used = new QLabel(
      QLocale().formattedDataSize(prune("search") + prune("previews")));
  form->addRow(used, clean);
  QObject::connect(clean, &QPushButton::clicked, &dlg, [used] {
    used->setText(QLocale().formattedDataSize(prune("search", true) +
                                              prune("previews", true)));
  });
  auto buttons =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  box->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg,
                   &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg,
                   &QDialog::reject);
  dlg.resize(490, 410);
  if (!dlg.exec())
    return;
  auto value = token->text().trimmed();
  if (erase->isChecked()) {
    hasToken = false;
    Online::setFreesoundKey({});
    secret("clear");
  } else if (!value.isEmpty()) {
    ++serial;
    hasToken = true;
    Online::setFreesoundKey(value);
    for (auto it : names->findItems("Freesound", Qt::MatchExactly))
      it->setCheckState(Qt::Checked);
    if (keep->isChecked())
      secret("store", value);
  }
  QStringList priority;
  for (int i = 0; i < names->count(); ++i) {
    auto it = names->item(i);
    priority << it->text();
    s.setValue("online/source/" + it->text(), it->checkState() == Qt::Checked);
  }
  if (!sourceFilter.isEmpty() &&
      !s.value("online/source/" + sourceFilter).toBool()) {
    sourceFilter.clear();
    s.remove("online/only");
  }
  s.setValue("online/order", priority);
  s.setValue("online/history", log->isChecked());
  s.setValue("online/refresh", interval->value());
  s.setValue("online/cacheHours", hours->value());
  s.setValue("online/cacheMB", limit->value());
  network = online->isChecked();
  s.setValue("online/network", network);
  emit q->networkEnabled(network);
  start();
}
void Catalog::State::filterDialog() {
  QDialog dlg(q);
  dlg.setWindowTitle(tr("Фильтры и категории"));
  auto box = new QVBoxLayout(&dlg);
  auto area = new QScrollArea;
  area->setWidgetResizable(true);
  box->addWidget(area);
  auto content = new QWidget;
  area->setWidget(content);
  auto form = new QFormLayout(content);
  auto category = new QComboBox;
  category->addItem(tr("Без изменения запроса"));
  for (auto name : QStringList{
           tr("Мемы"), tr("Смех"), tr("Реакции"), tr("Игры"), tr("Музыка"),
           tr("Животные"), tr("Природа"), tr("Взрывы"), tr("Транспорт"),
           tr("Интерфейс"), tr("Хоррор"), tr("Атмосфера"), tr("Аплодисменты")})
    category->addItem(name,
                      QStringList{"meme", "laugh", "reaction", "game", "music",
                                  "animal", "nature", "explosion", "transport",
                                  "interface", "horror", "ambience", "applause"}
                          .at(category->count() - 1));
  form->addRow(tr("Новый поиск"), category);
  QMap<QString, QLineEdit *> strings;
  QMap<QString, QSpinBox *> numbers;
  QMap<QString, QCheckBox *> flags;
  auto field = [&](QString k, QString name) {
    auto f = strings[k] = new QLineEdit(options[k].toString());
    form->addRow(name, f);
  };
  auto number = [&](QString k, QString name, int max) {
    auto f = numbers[k] = new QSpinBox;
    f->setRange(0, max);
    f->setSpecialValueText("—");
    f->setValue(options[k].toInt());
    form->addRow(name, f);
  };
  auto flag = [&](QString k, QString name) {
    auto f = flags[k] = new QCheckBox(name);
    f->setChecked(options[k].toBool());
    form->addRow(f);
  };
  auto preset = new QComboBox;
  preset->addItems(
      {tr("Вручную"), "0 – 3 s", "3 – 10 s", "10 – 30 s", "30 – 60 s"});
  form->addRow(tr("Длительность"), preset);
  number("min", tr("От, с"), 86400);
  number("max", tr("До, с"), 86400);
  QObject::connect(
      preset, &QComboBox::currentIndexChanged, &dlg, [numbers](int n) {
        if (n) {
          numbers["min"]->setValue(QList<int>{0, 3, 10, 30}[n - 1]);
          numbers["max"]->setValue(QList<int>{3, 10, 30, 60}[n - 1]);
        }
      });
  field("author", tr("Автор"));
  field("format", tr("Формат"));
  field("license", tr("Лицензия"));
  field("date", tr("Дата (YYYY-MM-DD)"));
  number("size", tr("До, МБ"), 2048);
  number("rate", tr("Частота от, Гц"), 384000);
  number("channels", tr("Каналы"), 2);
  number("downloads", tr("Минимум загрузок"), 10000000);
  number("rating", tr("Рейтинг от"), 5);
  flag("haspreview", tr("С превью"));
  flag("original", tr("Исключить MP3-копии превью"));
  flag("hasdownload", tr("Доступно скачивание"));
  flag("haslicense", tr("Известная лицензия"));
  flag("commercial", tr("Коммерческое использование по лицензии CC"));
  flag("new", tr("Ещё не добавлены"));
  flag("star", tr("Только избранные"));
  auto buttons =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Reset |
                           QDialogButtonBox::Cancel);
  box->addWidget(buttons);
  QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg,
                   &QDialog::accept);
  QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg,
                   &QDialog::reject);
  QObject::connect(buttons->button(QDialogButtonBox::Reset),
                   &QPushButton::clicked, &dlg, [&dlg] { dlg.done(2); });
  dlg.resize(430, 390);
  int result = dlg.exec();
  if (!result)
    return;
  options = {};
  if (result == 1) {
    for (auto k : strings.keys())
      if (!strings[k]->text().trimmed().isEmpty())
        options[k] = strings[k]->text().trimmed();
    for (auto k : numbers.keys())
      if (numbers[k]->value())
        options[k] = numbers[k]->value();
    for (auto k : flags.keys())
      if (flags[k]->isChecked())
        options[k] = true;
  }
  QSettings().setValue("online/filters",
                       QJsonDocument(options).toJson(QJsonDocument::Compact));
  if (result == 1 && category->currentIndex()) {
    QSignalBlocker block(section);
    section->setCurrentIndex(0);
    query->setText(category->currentData().toString());
    start();
  } else
    display();
}
