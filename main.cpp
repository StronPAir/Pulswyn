#include "audio.h"
#include "design.h"
#include "import.h"
#include "integrations.h"
#include "keys.h"
#include "online/catalog.h"
#include "online/transfers.h"
#include "pads.h"
#include "studio.h"
#include "theme.h"
#include "translations/i18n.h"
#include "translations/language.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QtConcurrent/QtConcurrentRun>
#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>
#include <QtWidgets>
using Obj = QJsonObject;
using Item = QTreeWidgetItem;
QString home = QDir::homePath(), prefix = home + "/.local/share/",
        assets = prefix + "soundpad-native/",
        desktop = prefix + "applications/soundpad-native.desktop",
        autostart = home + "/.config/autostart/soundpad-native.desktop";
QString stamp(double t) {
  return QString("%1:%2").arg(int(t) / 60).arg(int(t) % 60, 2, 10, QChar('0'));
}
QIcon icon(QString k) { return Design::glyph(k); }
QString hashKey(QString x) {
  return QCryptographicHash::hash(x.toUtf8(), QCryptographicHash::Sha256)
      .toHex();
}
QString field(Obj o, QString k) { return o[k].toString(); }
QString uid(Obj o) { return field(o, "id"); }
QString cat(Obj o) { return field(o, "cat"); }
QString path(Obj o) { return field(o, "path"); }
QString title(Obj o) { return field(o, "name"); }
QString id(Item *i) {
  return i ? i->data(0, Qt::UserRole).toString() : QString();
}
struct Row : Item {
  using Item::Item;
  bool operator<(const Item &o) const override {
    int c = treeWidget()->sortColumn();
    if (c == 1 || c == 3 || c >= 6)
      return text(c).localeAwareCompare(o.text(c)) < 0;
    return data(c, Qt::UserRole + 1).toDouble() <
           o.data(c, Qt::UserRole + 1).toDouble();
  }
};
struct Table : QTreeWidget {
  QMimeData *mimeData(const QList<Item *> &items) const override {
    auto m = QTreeWidget::mimeData(items);
    if (!items.empty())
      m->setData("application/x-native-clip", id(items.first()).toUtf8());
    return m;
  }
  std::function<void(QStringList)> files;
  std::function<void(QStringList, QString)> moveRows;
  void dragEnterEvent(QDragEnterEvent *e) override {
    if (e->mimeData()->hasUrls())
      e->acceptProposedAction();
    else
      QTreeWidget::dragEnterEvent(e);
  }
  void dragMoveEvent(QDragMoveEvent *e) override {
    if (e->mimeData()->hasUrls())
      e->acceptProposedAction();
    else
      QTreeWidget::dragMoveEvent(e);
  }
  void dropEvent(QDropEvent *e) override {
    QStringList a;
    if (e->mimeData()->hasUrls()) {
      for (auto u : e->mimeData()->urls())
        if (u.isLocalFile())
          a << u.toLocalFile();
      files(a);
      e->acceptProposedAction();
      return;
    }
    QString target = id(itemAt(e->position().toPoint()));
    for (int i = 0; i < topLevelItemCount(); ++i)
      if (topLevelItem(i)->isSelected())
        a << id(topLevelItem(i));
    e->ignore();
    if (!a.contains(target))
      QTimer::singleShot(0, this, [=, this] { moveRows(a, target); });
  }
};
struct Wave : QWidget {
  QByteArray samples;
  double frac = 0;
  std::function<void(double)> seek;
  void mousePressEvent(QMouseEvent *e) override {
    seek(e->position().x() / width());
  }
  void mouseMoveEvent(QMouseEvent *e) override { mousePressEvent(e); }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    int h = height() / 2;
    QLinearGradient spectrum(0, 0, width(), 0);
    spectrum.setColorAt(0, Design::primary.darker(125));
    spectrum.setColorAt(.55, QColor("#769aba"));
    spectrum.setColorAt(1, Design::secondary.darker(125));
    QPen pending(QBrush(spectrum), 2, Qt::SolidLine, Qt::RoundCap);
    QPen played(Design::primary, 2, Qt::SolidLine, Qt::RoundCap);
    p.setRenderHint(QPainter::Antialiasing);
    for (int x = 1; x < width(); x += 4) {
      int a = samples.size()
                  ? samples.at(x * samples.size() / width()) * (h - 2) / 127
                  : 0;
      p.setPen(x < width() * frac ? played : pending);
      p.drawLine(x, h - a, x, h + a + 1);
    }
  }
  void load(QString file) {
    samples.clear();
    update();
    auto w = new QFutureWatcher<QByteArray>(this);
    setProperty("file", file);
    connect(w, &QFutureWatcherBase::finished, this, [=, this] {
      if (property("file") == file) {
        samples = w->result();
        update();
      }
      w->deleteLater();
    });
    w->setFuture(QtConcurrent::run([file]() -> QByteArray {
      QString root =
          QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
      QDir().mkpath(root);
      QFile f(root + "/" +
              hashKey(file +
                      QString::number(
                          QFileInfo(file).lastModified().toMSecsSinceEpoch())));
      if (f.open(QIODevice::ReadOnly))
        return f.readAll();
      QByteArray raw;
      QFile source(file);
      if (source.open(QIODevice::ReadOnly) &&
          source.size() < 32 * 1024 * 1024) {
        auto header = source.read(44);
        if (header.size() == 44 && header.startsWith("RIFF") &&
            header.mid(8, 8) == "WAVEfmt " && header.mid(36, 4) == "data" &&
            header[20] == 1 && header[34] == 16)
          raw = source.readAll();
      }
      if (raw.isEmpty()) {
        QProcess p;
        p.start("ffmpeg", {"-v", "error", "-nostdin", "-protocol_whitelist",
                           "file", "-i", file, "-t", "700", "-map", "0:a:0",
                           "-ar", "8000", "-ac", "1", "-f", "s16le", "-"});
        if (!p.waitForFinished())
          return {};
        raw = p.readAllStandardOutput();
      }
      auto data = (const qint16 *)raw.constData();
      QByteArray bins(1024, 0);
      int n = raw.size() / 2;
      for (int i = 0; i < n; ++i) {
        auto &v = bins[qint64(i) * 1024 / n];
        v = std::max<int>(
            v, std::min(127,
                        int(std::sqrt(std::abs(int(data[i])) / 32768.) * 127)));
      }
      if (n && f.open(QIODevice::WriteOnly))
        f.write(bins);
      return bins;
    }));
  }
};
struct Window : QMainWindow {
  QSettings s;
  Audio audio;
#include "extras.inc"
#include "features.inc"
#include "floating.inc"
#include "remote.inc"
  Keys keys;
  QBoxLayout *toolGroup = new QBoxLayout(QBoxLayout::TopToBottom);
  QVBoxLayout *content = nullptr;
  bool shortLayout = false;
  QHBoxLayout *titleRow = nullptr, *toolsRow = nullptr;
  bool mini = false;
  QPushButton *browse = nullptr, *editButton = nullptr, *importButton = nullptr;
  QLabel *volumeTags[3]{};
  QVBoxLayout *dockLayout = nullptr;
  int padColumns = 6;
  void browseLibrary() {
    QMenu menu(this);
    auto view = new QTreeView(&menu);
    view->setModel(tree->model());
    view->setHeaderHidden(true);
    view->expandAll();
    view->setFixedSize(260, qBound(150, height() - 150, 440));
    view->setCurrentIndex(tree->currentIndex());
    auto widget = new QWidgetAction(&menu);
    widget->setDefaultWidget(view);
    menu.addAction(widget);
    auto select = [&](const QModelIndex &index) {
      tree->setCurrentIndex(index);
      menu.close();
    };
    connect(view, &QTreeView::clicked, &menu, select);
    connect(view, &QTreeView::activated, &menu, select);
    menu.exec(browse->mapToGlobal(QPoint(0, browse->height())));
  }
  void adapt() {
    if (!dockLayout || !volumeTags[2])
      return;
    bool tight = height() < 610 || mini;
    bool folded = mini || height() < 470;
    bool narrow = width() < 720;
    bool rail = width() >= 880 && !mini && s.value("tree", true).toBool();
    side->setMaximumWidth(qBound(196, width() - 660, 380));
    side->setVisible(rail);
    browse->setVisible(!rail);
    int room = width() - (rail ? side->width() + 1 : 0) - (tight ? 24 : 36);
    bool iconsOnly = room < 620 || folded;
    editButton->setText(iconsOnly ? "" : L("Редактор"));
    importButton->setText(iconsOnly ? "" : L("Добавить"));
    search->setPlaceholderText(iconsOnly ? L("Поиск   Ctrl+F")
                                         : L("Поиск по библиотеке     Ctrl+F"));
    dockLayout->setContentsMargins(narrow ? 10 : 18, tight ? 5 : 10,
                                   narrow ? 10 : 18, tight ? 5 : 10);
    dockLayout->setSpacing(tight ? 3 : 8);
    wave->setVisible(!mini);
    wave->setMinimumHeight(tight ? 24 : 36);
    for (int i = 0; i < 3; ++i) {
      modes[i]->setText(narrow
                            ? QStringList{L("Аудио"), L("Микр."), L("Оба")}[i]
                            : modes[i]->toolTip());
      volumeTags[i]->setText(width() < 780
                                 ? QStringList{L("Голос"), "FX", L("Аудио")}[i]
                                 : volumeTags[i]->toolTip());
      meters[i]->setFixedWidth(narrow ? 36 : 72);
    }
    // Preserve user preferences while reserving room for the stretch column.
    int budget = room - 225;
    for (int i : {0, 3, 2, 4, 5, 6, 7, 8, 9, 10, 11}) {
      bool requested = s.value("column/" + QString::number(i), i <= 6).toBool();
      int cost = list->columnWidth(i);
      if (!cost)
        cost = i == 0 ? 49 : i == 2 ? 80 : i == 5 ? 82 : i == 6 ? 72 : 100;
      bool show = requested && (!mini || i == 0 || i == 3) && budget >= cost;
      list->setColumnHidden(i, !show);
      if (show)
        budget -= list->columnWidth(i);
    }
    int columns = room < 695 && height() >= 580 && !mini ? 3 : 6;
    const int requested = Design::setting("columns", 0, 0, 6);
    if (requested && !tight)
      columns = qMax(requested, qCeil(6. / qMax(1, height() / 300)));
    bar->layout()->setSpacing(Design::setting("spacing", 6, 2, 16));
    if (columns != padColumns) {
      padColumns = columns;
      auto grid = static_cast<QGridLayout *>(bar->layout());
      for (int i = 0; i < 6; ++i) {
        grid->removeWidget(pads[i]);
        grid->addWidget(pads[i], i / columns, i % columns);
      }
    }
    if (shortLayout != tight) {
      shortLayout = tight;
      toolGroup->setDirection(tight ? QBoxLayout::LeftToRight
                                    : QBoxLayout::TopToBottom);
      for (int i = 0; i < toolGroup->count(); i++) {
        auto b = static_cast<QPushButton *>(toolGroup->itemAt(i)->widget());
        b->setText(tight ? QString() : "  " + b->toolTip());
      }
      list->setIconSize(tight ? QSize(19, 19) : QSize(26, 26));
    }
    int padHeight = Design::setting("cardHeight", 0, 0, 144);
    if (!padHeight)
      padHeight = tight ? 46 : columns == 3 ? 62 : width() > 1400 ? 96 : 74;
    for (auto pad : pads)
      pad->setFixedHeight(
          tight ? 46
                : qBound(46, padHeight,
                         height() / 4 / ((5 + columns) / columns)));
    content->setContentsMargins(tight ? 12 : 18, tight ? 6 : 14,
                                tight ? 12 : 18, 6);
    content->setSpacing(tight ? 4 : 10);
    if (folded != bool(toolsRow->indexOf(bankControls) >= 0)) {
      (folded ? toolsRow : titleRow)->addWidget(bankControls);
      caption->setVisible(!folded);
      total->setVisible(!folded);
    }
  }
  void resizeEvent(QResizeEvent *event) override {
    QMainWindow::resizeEvent(event);
    adapt();
  }
  QWidget *side = new QWidget;
  QLabel *caption = new Design::ElidedLabel, *total = new QLabel;
  QWidget *bankControls = new QWidget;
  QLabel *noResults = new QLabel(L("Здесь пока нет звуков"));
  Table *list = new Table;
  QTreeWidget *tree = new QTreeWidget;
  QLineEdit *search = new QLineEdit;
  QLabel *name = new Design::ElidedLabel(L("Выберите звук")),
         *clockLabel = new QLabel, *info = new Design::ElidedLabel;
  Wave *wave = new Wave;
  QSystemTrayIcon tray;
  QTimer tick, saveTimer;
  QList<Obj> rows;
  QStringList cats, history;
  QString current, section;
  bool loaded = false, quitting = false;
  QStringList pending;
  QProgressBar *meters[3];
  QSlider *volume[3];
  QPushButton *modes[3], *loop;
  int mode = 1;
  QString lib =
      QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
      "/library.json";
  QMap<QString, QString> shortcuts;
  QStringList actions = {"stop",    "random",  "mode",    "up",    "down",
                         "pause",   "prev",    "next",    "again", "previous",
                         "mute",    "block",   "speaker", "mic",   "both",
                         "padprev", "padnext", "tts",     "show",  "local",
                         "send"},
              labels = {L("Стоп"),
                        L("Случайный звук"),
                        L("Сменить режим"),
                        L("Эффекты громче"),
                        L("Эффекты тише"),
                        L("Пауза"),
                        L("Предыдущий"),
                        L("Следующий"),
                        L("Повторить последний"),
                        L("Назад по истории"),
                        L("Выключить динамики"),
                        L("Блокировка голоса"),
                        L("Режим «Динамики»"),
                        L("Режим «Микрофон»"),
                        L("Режим «Оба»"),
                        L("Страница назад"),
                        L("Страница вперёд"),
                        L("Синтез речи"),
                        L("Показать окно"),
                        L("Выбранный в динамики"),
                        L("Выбранный в микрофон")};
  Obj get(QString k) {
    for (auto &o : rows)
      if (uid(o) == k)
        return o;
    return {};
  }
  QString selected() { return id(list->currentItem()); }
  QString folder() { return section.startsWith("@") ? "" : section; }
  void save() {
    if (!loaded)
      return;
    QJsonArray a;
    for (auto &o : rows)
      a.append(o);
    QSaveFile f(lib);
    if (!f.open(QIODevice::WriteOnly) ||
        f.write(
            QJsonDocument(Obj{{"rows", a},
                              {"cats", QJsonArray::fromStringList(cats)},
                              {"history", QJsonArray::fromStringList(history)}})
                .toJson(QJsonDocument::Compact)) < 0 ||
        !f.commit())
      info->setText(L("Ошибка сохранения библиотеки"));
    s.setValue("current", current);
    s.setValue("section", section);
    s.setValue("geometry", saveGeometry());
    s.sync();
  }
  void changed() { saveTimer.start(450); }
  void syncKeys() {
    shortcuts.clear();
    for (auto k : actions)
      shortcuts[k] = s.value(k, k == "stop" ? "SUPER+CTRL+F10" : "").toString();
    for (auto c : cats)
      shortcuts["category " + hashKey(c)] =
          s.value("cat/" + hashKey(c)).toString();
    for (auto &o : rows)
      if (!field(o, "key").isEmpty())
        shortcuts["play " + uid(o)] = field(o, "key");
    for (QString type : {"index", "code", "group"}) {
      auto mod = s.value("numpad/" + type).toString();
      if (mod.isEmpty() || mod == "Off" ||
          mod == QString::fromUtf8(u8"Отключено") || mod == L("Отключено"))
        continue;
      for (int digit = 0; digit < 10; ++digit)
        shortcuts["num" + type + QString::number(digit)] =
            mod + "+KP_" + QString::number(digit);
      shortcuts["numdone" + type] = mod + "+KP_Enter";
    }
    if (!qEnvironmentVariableIsSet("SPN_TARGET") &&
        !qEnvironmentVariableIsSet("SPN_INSTANCE")) {
      QMap<QString, QString> disabled;
      if (!shortcuts["disablekeys"].isEmpty())
        disabled["disablekeys"] = shortcuts["disablekeys"];
      keys.sync(hotkeysOn ? shortcuts : disabled);
    }
  }
  void refresh() {
    QString sel = selected();
    QSet<QString> past(history.begin(), history.end());
    list->setUpdatesEnabled(false);
    list->setSortingEnabled(false);
    list->clear();
    int index = 0;
    for (auto &o : rows) {
      ++index;
      QString k = uid(o);
      if (!search->text().isEmpty()) {
        if (!(title(o) + " " + field(o, "tag") + " " + field(o, "code") + " " +
              field(o, "artist") + " " + cat(o) + " " + path(o))
                 .contains(search->text(), Qt::CaseInsensitive))
          continue;
      } else if (section == "@fav" ? !o["fav"].toBool()
                 : section == "@history"
                     ? !past.contains(k)
                     : !folder().isEmpty() && cat(o) != section &&
                           !cat(o).startsWith(section + "/"))
        continue;
      int num = section == "@history" ? history.indexOf(k) + 1 : index;
      int gain = o["gain"].toInt(100), count = o["count"].toInt();
      double sec = o["seconds"].toDouble();
      auto i =
          new Row(list, {QString::number(num), title(o),
                         stamp(sec) + "." + QString::number(int(sec * 10) % 10),
                         field(o, "key"), QString::number(gain) + " %",
                         QString::number(count), field(o, "tag"),
                         field(o, "artist"), field(o, "added"),
                         field(o, "last"), field(o, "code"), path(o)});
      if (QColor::isValidColorName(field(o, "color")))
        i->setBackground(1, QColor(field(o, "color")));
      i->setData(0, Qt::UserRole, k);
      i->setToolTip(1, path(o));
      if (o["fav"].toBool())
        i->setIcon(1, icon("star"));
      else
        i->setIcon(1, Design::track(index - 1));
      auto font = list->font();
      font.setWeight(QFont::DemiBold);
      i->setFont(1, font);
      i->setForeground(1, Design::ink);
      if (!field(o, "key").isEmpty())
        i->setToolTip(3, field(o, "key"));
      for (auto c : {0, 2, 4, 5}) {
        i->setTextAlignment(c, Qt::AlignCenter);
        i->setData(c, Qt::UserRole + 1,
                   c == 0   ? num
                   : c == 2 ? sec
                   : c == 4 ? gain
                            : count);
      }
      if (k == current)
        i->setForeground(1, Design::primary);
      if (sel == k)
        list->setCurrentItem(i);
    }
    caption->setText(search->text().isEmpty() && tree->currentItem()
                         ? tree->currentItem()->text(0)
                         : L("Результаты поиска"));
    total->setText(QString::number(list->topLevelItemCount()));
    noResults->setText(search->text().isEmpty() ? L("Здесь пока нет звуков")
                                                : L("Ничего не найдено"));
    noResults->setVisible(!list->topLevelItemCount());
    list->setSortingEnabled(true);
    list->setUpdatesEnabled(true);
    if (!list->currentItem() && list->topLevelItemCount())
      list->setCurrentItem(list->topLevelItem(0));
  }
  Catalog *catalog = nullptr;
  Transfers *transfers = nullptr;
  std::function<void()> reloadLanguage;
  void discover() {
    if (!loaded)
      return;
    if (!catalog) {
      catalog = new Catalog(this);
      catalog->setWindowFlags(Qt::Window);
      catalog->setWindowTitle("Pulswyn · " + L("Онлайн"));
      catalog->resize(size());
      connect(catalog, &Catalog::importLocal, this,
              [this](QStringList files) { importFiles(files, folder()); });
      transfers = new Transfers(catalog);
      transfers->categories = [this] { return cats; };
      transfers->library = [this] { return rows; };
      transfers->notice = [this](QString msg) {
        catalog->showNotice(msg);
        if (!catalog->isVisible())
          info->setText(msg);
      };
      transfers->append = [this](Obj clip) {
        checkpoint();
        rows.append(clip);
        rebuild();
        save();
      };
      transfers->navigate = [this](QString file, QString action) {
        if (action == "edit") {
          editSound(this, file,
                    [this](QString f) { importFiles({f}, folder()); });
          return;
        }
        for (const auto &row : std::as_const(rows))
          if (path(row) == file) {
            auto k = uid(row);
            section.clear();
            search->clear();
            rebuild();
            for (int i = 0; i < list->topLevelItemCount(); ++i)
              if (id(list->topLevelItem(i)) == k)
                list->setCurrentItem(list->topLevelItem(i));
            transfers->hide();
            catalog->hide();
            showWindow();
            if (action == "hotkey")
              assign("play " + k);
            return;
          }
        catalog->showNotice(L("Звук отсутствует в библиотеке"));
      };
      catalog->installEventFilter(this);
    }
    transfers->syncLibrary();
    catalog->show();
    catalog->raise();
    catalog->activateWindow();
    Motion::fade(catalog, "online");
  }
  bool eventFilter(QObject *obj, QEvent *event) override {
    if (obj == catalog && event->type() == QEvent::Close)
      transfers->stop();
    return QMainWindow::eventFilter(obj, event);
  }
  void rebuild() {
    if (transfers)
      transfers->syncLibrary();
    QSignalBlocker b(tree);
    tree->clear();
    QMap<QString, Item *> map;
    auto add = [&](QString k, QString text, QString ic, Item *parent) {
      Item *i = new Item(parent, {text});
      i->setIcon(0, icon(ic));
      i->setData(0, Qt::UserRole, k);
      map[k] = i;
    };
    auto root = tree->invisibleRootItem();
    add("", L("Все звуки"), "all", root);
    add("@fav", L("Избранное"), "star", root);
    add("@history", L("История"), "history", root);
    for (auto &o : rows)
      if (!cat(o).isEmpty() && !cats.contains(cat(o)))
        cats << cat(o);
    for (QString c : QStringList(cats)) {
      QString key;
      Item *parent = root;
      for (auto part : c.split('/', Qt::SkipEmptyParts)) {
        if (!key.isEmpty())
          key += "/";
        key += part;
        if (!map.contains(key))
          add(key, part, "folder", parent);
        if (!cats.contains(key))
          cats << key;
        parent = map[key];
        parent->setIcon(0, categoryIcon(key));
        parent->setHidden(s.value("hidden/" + hashKey(key)).toBool());
        parent->setToolTip(0, s.value("cat/" + hashKey(key)).toString());
      }
    }
    if (!map.contains(section))
      section.clear();
    tree->expandAll();
    tree->setCurrentItem(map[section]);
    syncKeys();
    showPads();
    refresh();
    changed();
  }
  void importFiles(QStringList paths, QString dest, int at = -1) {
    if (paths.isEmpty())
      return;
    info->setText(L("Чтение файлов…"));
    auto w = new QFutureWatcher<QJsonArray>(this);
    connect(w, &QFutureWatcherBase::finished, this, [=, this] {
      auto arr = w->result();
      w->deleteLater();
      int n = 0;
      if (!arr.isEmpty())
        checkpoint();
      QSet<QString> known;
      for (auto &o : rows)
        known.insert(path(o) + QChar(0) + cat(o));
      for (auto v : arr) {
        Obj o = v.toObject();
        QString k = path(o) + QChar(0) + cat(o);
        if (known.contains(k)) {
          for (auto &item : rows)
            if (path(item) == path(o))
              item["seconds"] = o["seconds"];
          refresh();
          previewSelection();
          changed();
          continue;
        }
        known.insert(k);
        if (at >= 1) {
          int matches = 0, pos = rows.size();
          for (int i = 0; i < rows.size(); ++i)
            if ((dest.isEmpty() || cat(rows[i]) == dest) &&
                ++matches == at + n) {
              pos = i;
              break;
            }
          rows.insert(pos, o);
        } else if (dest == L("Записи") && s.value("record/first").toBool())
          rows.prepend(o);
        else
          rows << o;
        n++;
      }
      info->setText(QString(L("Добавлено звуков: %1")).arg(n));
      if (n) {
        section = dest;
        search->clear();
        rebuild();
      }
    });
    w->setFuture(QtConcurrent::run(scanFiles, paths, dest));
  }
  void load() {
    QDir().mkpath(QFileInfo(lib).path());
    auto w = new QFutureWatcher<Obj>(this);
    connect(w, &QFutureWatcherBase::finished, this, [=, this] {
      Obj db = w->result();
      w->deleteLater();
      if (!db.contains("rows")) {
        QMessageBox::critical(this, L("Библиотека"),
                              L("Не удалось прочитать ") + lib +
                                  L("\nИсходный файл сохранён."));
        qApp->quit();
        return;
      }
      for (auto v : db["rows"].toArray())
        rows << v.toObject();
      cats = db["cats"].toVariant().toStringList();
      history = db["history"].toVariant().toStringList();
      section = s.value("section").toString();
      current = s.value("current").toString();
      loaded = true;
      if (!s.contains("padpage")) {
        for (int i = 0; i < qMin(6, rows.size()); ++i)
          s.setValue(padKey(i), uid(rows[i]));
        s.setValue("padpage", 0);
      }
      rebuild();
      for (int i = 0; i < list->topLevelItemCount(); ++i)
        if (id(list->topLevelItem(i)) == current)
          list->setCurrentItem(list->topLevelItem(i));
      for (auto cmd : pending)
        command(cmd);
      pending.clear();
    });
    w->setFuture(QtConcurrent::run([file = lib]() {
      QFile f(file);
      if (f.exists()) {
        if (!f.open(QIODevice::ReadOnly))
          return Obj{};
        return QJsonDocument::fromJson(f.readAll()).object();
      }
      QStringList starters;
      for (auto name : {"Bloom", "Impact", "Ricochet", "Bubbles", "Stumble", "Lift"})
        starters << Design::root() + "sounds/" + name + ".mp3";
      return Obj{{"rows", scanFiles(starters, {})}};
    }));
  }
  void configure(int m) {
    mode = std::clamp(m, 1, 3);
    s.setValue("output", mode);
    for (int i = 0; i < 3; i++) {
      modes[i]->setChecked(i + 1 == mode);
      s.setValue("vol" + QString::number(i), volume[i]->value());
    }
    audio.configure(mode, volume[0]->value() / 100.f,
                    volume[1]->value() / 100.f,
                    mute->isChecked() ? 0 : volume[2]->value() / 100.f);
  }
  double previewSeconds = 0;
  void previewSelection() {
    if (audio.active() || selected().isEmpty())
      return;
    auto o = get(selected());
    if (o.isEmpty())
      return;
    previewSeconds = o["seconds"].toDouble();
    name->setText(title(o));
    name->setToolTip(title(o));
    wave->frac = 0;
    wave->load(path(o));
  }
  void play(QString k, int route = 0, bool single = false,
            bool queued = false) {
    if (!queued)
      queue.clear();
    once = single || route || queued;
    for (auto &o : rows)
      if (uid(o) == k) {
        if (!QFileInfo::exists(path(o))) {
          info->setText(L("Файл не найден: ") + path(o));
          return;
        }
        startTrack(path(o), o["gain"].toInt(100) / 100.f,
                   s.value("overlap", false).toBool() && !queued,
                   loop->isChecked() && !once, s.value("norm", true).toBool(),
                   route, k);
        current = k;
        previewSeconds = o["seconds"].toDouble();
        name->setToolTip(title(o));
        history.removeAll(k);
        history.prepend(k);
        while (history.size() > 300)
          history.removeLast();
        o["count"] = o["count"].toInt() + 1;
        o["last"] = QDateTime::currentDateTime().toString(Qt::ISODate);
        s.setValue("total", s.value("total").toLongLong() + 1);
        name->setText(title(o));
        wave->load(path(o));
        changed();
        info->setText(audio.status());
        if (section == "@history")
          refresh();
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
          auto it = list->topLevelItem(i);
          bool match = id(it) == k;
          it->setForeground(1, match ? QBrush(Design::primary)
                                     : QBrush(Design::ink));
          if (match) {
            it->setText(5, QString::number(o["count"].toInt()));
            it->setData(5, Qt::UserRole + 1, o["count"].toInt());
            it->setText(9, field(o, "last"));
            if (s.value("selectOnPlay", true).toBool())
              list->setCurrentItem(it);
          }
        }
        return;
      }
  }
  void playSelection() {
    queue.clear();
    for (int i = 0; i < list->topLevelItemCount(); ++i)
      if (list->topLevelItem(i)->isSelected())
        queue << id(list->topLevelItem(i));
    if (queue.size())
      play(queue.takeFirst(), 0, true, true);
  }
  void step(int n) {
    int size = list->topLevelItemCount();
    if (!size)
      return;
    int i = list->indexOfTopLevelItem(list->currentItem());
    play(id(list->topLevelItem(n ? (i + n + size) % size
                                 : QRandomGenerator::global()->bounded(size))));
  }
  void showWindow() {
    showNormal();
    raise();
    activateWindow();
    if (qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE"))
      QProcess::startDetached(
          "hyprctl",
          {"dispatch", QString("hl.dsp.focus({window=\"pid:%1\"})")
                           .arg(QCoreApplication::applicationPid())});
  }
  void command(QString cmd) {
    if (!loaded) {
      pending << cmd;
      return;
    }
    if (cmd == "online") {
      discover();
      return;
    }
    if (cmd.startsWith("hot ")) {
      QScopedValueRollback<bool> mark(fromKeys, true);
      command(cmd.mid(4));
      return;
    }
    if (cmd.startsWith("soundpad://sound/url/", Qt::CaseInsensitive)) {
      auto str = cmd.mid(QString("soundpad://sound/url/").size());
      if (!str.contains("://"))
        str = QUrl::fromPercentEncoding(str.toUtf8());
      urlImport(QUrl(str));
      return;
    }
    if (cmd.startsWith("-rc ")) {
      auto reply = remote(cmd.mid(4));
      fprintf(stdout, "%s\n", qPrintable(reply));
      fflush(stdout);
      return;
    }
    auto arg = cmd.section(' ', 1);
    auto k = cmd.section(' ', 0, 0);
    if (k.startsWith("numdone")) {
      handleDigits();
      return;
    }
    if (k.startsWith("num") && k.back().isDigit()) {
      auto type = k.mid(3, k.size() - 4);
      if (sequence != type)
        digits.clear();
      sequence = type;
      if (digits.size() < 8)
        digits += k.back();
      digitsTimeout.start(900);
      return;
    }
    if (k == "disablekeys") {
      hotToggle->toggle();
      return;
    }
    if (k == "floatpads") {
      floatPads();
      return;
    }
    if (k == "autokeys") {
      auto q = "integration/enabled";
      s.setValue(q, !s.value(q, false).toBool());
      s.sync();
      integrations.reload();
      return;
    }
    if (k == "recsource" || k == "recsink") {
      recorder(false);
      if (recordingPosition(rec) < 0)
        recordFrom(rec, k == "recsource");
      return;
    }
    if (k == "recstop") {
      if (rec)
        stopRecording(rec);
      return;
    }
    if (k == "ttsplay" || k == "ttslocal" || k == "ttsmic") {
      if (!speechDialog || !speechInput || speechInput->toPlainText().isEmpty())
        tts();
      else
        speechButtons[k == "ttsplay" ? mode : k == "ttslocal" ? 1 : 2]->click();
      return;
    }
    if (k == "catprev" || k == "catnext") {
      remote(k == "catprev" ? "DoSelectPreviousCategory()"
                            : "DoSelectNextCategory()");
      return;
    }
    if (k == "seekforward" || k == "seekback") {
      audio.seek(audio.position() + (k == "seekback" ? -5 : 5));
      return;
    }
    if (k == "randomall" || k == "randommic" || k == "randomlocal") {
      if (rows.size())
        play(uid(rows[QRandomGenerator::global()->bounded(int(rows.size()))]),
             k == "randomall"   ? 0
             : k == "randommic" ? 2
                                : 1,
             true);
      return;
    }
    if (k == "play") {
      bool ok = false;
      int n = arg.toInt(&ok);
      if (ok && n > 0 && n <= rows.size())
        play(uid(rows[n - 1]), 0, s.value("autostop", true).toBool());
      else
        for (auto &o : rows)
          if (uid(o) == arg ||
              title(o).compare(arg, Qt::CaseInsensitive) == 0) {
            play(uid(o), 0, s.value("autostop", true).toBool());
            break;
          }
    } else if (k == "category") {
      QStringList pool;
      for (auto &o : rows)
        if (hashKey(cat(o)) == arg || cat(o) == arg)
          pool << uid(o);
      if (pool.size())
        play(pool.at(QRandomGenerator::global()->bounded(int(pool.size()))));
    } else if (k == "recordtoggle")
      recorder(true);
    else if (k == "recordpause") {
      if (rec)
        recordAction(rec, true);
    } else if (k == "mute")
      mute->toggle();
    else if (k == "block")
      block->toggle();
    else if (k == "tts")
      tts();
    else if (k == "speaker")
      configure(1);
    else if (k == "mic")
      configure(2);
    else if (k == "both")
      configure(3);
    else if (k == "local")
      play(selected(), 1);
    else if (k == "send")
      play(selected(), 2);
    else if (k == "again")
      play(current);
    else if (k == "previous" && history.size() > 1)
      play(history[1]);
    else if (k == "padprev")
      padPage(-1);
    else if (k == "padnext")
      padPage(1);
    else if (k.startsWith("pad") && k.mid(3).toInt() >= 1 &&
             k.mid(3).toInt() <= 6)
      play(s.value(padKey(k.mid(3).toInt() - 1)).toString(), 0, true);
    else if (k.startsWith("row") && k.mid(3).toInt() >= 1 &&
             k.mid(3).toInt() <= 10)
      play(id(list->topLevelItem(k.mid(3).toInt() - 1)), 0, true);
    else if (k == "volume" && QStringList{"voice", "fx", "monitor"}.contains(
                                  arg.section(' ', 0, 0))) {
      bool valid = false;
      int v = arg.section(' ', 1).toInt(&valid);
      if (valid)
        volume[QStringList{"voice", "fx", "monitor"}.indexOf(
                   arg.section(' ', 0, 0))]
            ->setValue(v);
    } else if (k == "stop") {
      ++generation;
      deferred = 0;
      queue.clear();
      audio.stop();
      syncPlayback();
    } else if (k == "pause") {
      audio.pause();
      syncPlayback();
    } else if (k == "next")
      step(1);
    else if (k == "prev")
      step(-1);
    else if (k == "random")
      step(0);
    else if (k == "mode") {
      int pair = s.value("cycle").toInt();
      configure(arg.isEmpty() ? (pair ? mode == 3 ? pair : 3 : mode % 3 + 1)
                              : arg.toInt());
    } else if (k == "up" || k == "down")
      volume[1]->setValue(volume[1]->value() + (k == "up" ? 5 : -5));
    else if (k == "quit") {
      quitting = true;
      qApp->quit();
    } else if (k == "import")
      importFiles({arg}, folder());
    else if (k != "hidden")
      showWindow();
  }
  void assign(QString command) {
    QString old = shortcuts[command], v = keys.capture(this, old);
    if (v.isNull() || old == v)
      return;
    if (!v.isEmpty() && shortcuts.values().contains(v)) {
      QMessageBox::warning(this, L("Конфликт"),
                           L("Сочетание уже назначено в Pulswyn"));
      return;
    }
    if (command.startsWith("play ")) {
      for (auto &o : rows)
        if (uid(o) == command.mid(5))
          o["key"] = v;
    } else
      s.setValue(command.startsWith("category ") ? "cat/" + command.mid(9)
                                                 : command,
                 v);
    rebuild();
    info->setText(keys.status());
  }
  void categoryMenu() {
    QMenu m;
    auto c = folder();
    m.addAction(L("Новая категория"), this, [=, this] {
      auto v =
          QInputDialog::getText(this, L("Категория"), L("Название"),
                                QLineEdit::Normal, c.isEmpty() ? "" : c + "/")
              .trimmed();
      if (!v.isEmpty() && !v.startsWith("@") && !cats.contains(v)) {
        checkpoint();
        cats << v;
        section = v;
        search->clear();
        rebuild();
      }
    });
    m.addAction(L("Показать скрытые категории"), this, [this] {
      s.remove("hidden");
      rebuild();
    });
    if (!c.isEmpty()) {
      m.addAction(L("Задать номер NumPad…"), this,
                  [=, this] { numcode(true); });
      m.addAction(L("Скрыть категорию"), this, [=, this] {
        s.setValue("hidden/" + hashKey(c), true);
        section.clear();
        rebuild();
      });
      m.addAction(L("Значок категории…"), this, [=, this] {
        auto file = QFileDialog::getOpenFileName(
            this, L("Выберите значок"), {},
            L("Изображения (*.jpg *.png *.svg *.webp)"));
        if (!file.isEmpty()) {
          s.setValue("categoryIcon/" + hashKey(c), file);
          rebuild();
        }
      });
      m.addAction(L("Случайный звук по клавише…"), this,
                  [=, this] { assign("category " + hashKey(c)); });
      auto change = [=, this](bool remove) {
        QString to;
        if (!remove) {
          to = QInputDialog::getText(this, L("Категория"), L("Название"),
                                     QLineEdit::Normal, c)
                   .trimmed();
          if (to.isEmpty() || to.startsWith("@") || cats.contains(to))
            return;
        } else if (QMessageBox::question(
                       this, L("Категория"),
                       L("Удалить категорию и подкатегории? ") +
                           L("Звуки останутся в библиотеке.")) !=
                   QMessageBox::Yes)
          return;
        auto rename = [&](QString k) {
          return k == c || k.startsWith(c + "/")
                     ? (remove ? QString() : to + k.mid(c.size()))
                     : k;
        };
        for (auto &o : rows)
          o["cat"] = rename(cat(o));
        for (auto &k : cats) {
          QString n = rename(k);
          if (n != k) {
            QString old = "cat/" + hashKey(k);
            if (!remove)
              s.setValue("cat/" + hashKey(n), s.value(old));
            s.remove(old);
            k = n;
          }
        }
        cats.removeAll("");
        section = to;
        rebuild();
      };
      m.addAction(L("Переименовать…"), this, [=] { change(false); });
      m.addAction(L("Удалить категорию"), this, [=] { change(true); });
    }
    m.exec(QCursor::pos());
  }
  void modify(QString what) {
    QSet<QString> ids;
    for (auto *i : list->selectedItems())
      ids << id(i);
    if (ids.isEmpty())
      return;
    Obj o = get(selected());
    QString v;
    bool ok = true;
    int g = 0;
    if (what == "name") {
      v = QInputDialog::getText(this, L("Переименовать"), L("Название"),
                                QLineEdit::Normal, title(o))
              .trimmed();
      if (v.isEmpty())
        return;
      ids = {uid(o)};
    }
    if (what == "tag")
      v = QInputDialog::getText(this, L("Теги"), L("Теги через пробел"),
                                QLineEdit::Normal, field(o, "tag"), &ok);
    if (what == "gain")
      g = QInputDialog::getInt(this, L("Громкость"), L("Проценты"),
                               o["gain"].toInt(100), 0, 300, 1, &ok);
    if (what == "cat") {
      QStringList options = cats;
      options.prepend(L("Без категории"));
      v = QInputDialog::getItem(this, L("Переместить"), L("Категория"), options,
                                0, false, &ok);
      if (v == options.first())
        v.clear();
    }
    if (what == "remove")
      ok = QMessageBox::question(
               this, L("Убрать из библиотеки"),
               L("Убрать выбранные звуки? Файлы останутся на диске.")) ==
           QMessageBox::Yes;
    if (!ok)
      return;
    checkpoint();
    for (int i = rows.size() - 1; i >= 0; --i)
      if (ids.contains(uid(rows[i]))) {
        if (what == "remove") {
          history.removeAll(uid(rows[i]));
          rows.removeAt(i);
        } else if (what == "gain") {
          rows[i][what] = g;
          audio.setGain(uid(rows[i]), g / 100.f);
        } else if (what == "reset")
          rows[i]["count"] = 0;
        else if (what == "fav")
          rows[i][what] = !o["fav"].toBool();
        else
          rows[i][what] = v;
      }
    rebuild();
  }
  QPointer<QWidget> rec;
  void recorder(bool toggle) {
    if (!rec)
      rec = recordSound(this,
                        [this](QString f) { importFiles({f}, L("Записи")); });
    if (toggle)
      recordAction(rec, false);
    else {
      rec->show();
      rec->raise();
      rec->activateWindow();
    }
  }
  void edit() {
    auto o = get(selected());
    if (!o.isEmpty())
      editSound(this, path(o),
                [=, this](QString f) { importFiles({f}, cat(o)); });
  }
  void context() {
    if (selected().isEmpty())
      return;
    QMenu m;
    m.addAction(icon("settings"), L("Свойства…"), this,
                [this] { properties(); });
    m.addAction(L("Код NumPad…"), this, [this] { numcode(false); });
    m.addAction(L("Цвет выделенных…"), this, [this] {
      auto color = QColorDialog::getColor(QColor("#40547a"), this);
      if (!color.isValid())
        return;
      checkpoint();
      QSet<QString> set;
      for (auto i : list->selectedItems())
        set << id(i);
      for (auto &o : rows)
        if (set.contains(uid(o)))
          o["color"] = color.name();
      rebuild();
    });
    m.addAction(L("Сбросить цвет"), this, [this] {
      checkpoint();
      for (auto &o : rows)
        if (uid(o) == selected())
          o.remove("color");
      rebuild();
    });
    m.addSeparator();
    m.addAction(icon("listen"), L("Воспроизвести"), this,
                [this] { play(selected()); });
    m.addAction(icon("speaker"), L("Только в динамики"), this,
                [this] { play(selected(), 1); });
    m.addAction(icon("mic"), L("Только в микрофон"), this,
                [this] { play(selected(), 2); });
    m.addAction(L("Играть выделенные по порядку"), this,
                [this] { playSelection(); });
    m.addSeparator();
    m.addAction(icon("edit"), L("Редактор…"), this, [this] { edit(); });
    m.addAction(icon("keys"), L("Горячая клавиша…"), this,
                [this] { assign("play " + selected()); });
    for (auto pair : QList<QPair<QString, QString>>{
             {L("Громкость…"), "gain"},
             {L("Изменить теги…"), "tag"},
             {L("Сбросить счётчик"), "reset"},
             {L("Избранное вкл. / выкл."), "fav"},
             {L("В категорию…"), "cat"},
             {L("Переименовать…"), "name"},
             {L("Убрать из библиотеки"), "remove"}}) {
      if (pair.second == "remove")
        m.addSeparator();
      auto a =
          m.addAction(pair.first, this, [=, this] { modify(pair.second); });
      if (pair.second == "fav")
        a->setIcon(icon("star"));
      if (pair.second == "cat")
        a->setIcon(icon("folder"));
      if (pair.second == "gain")
        a->setIcon(icon("mix"));
    }
    m.addAction(L("Переместить файлы в корзину…"), this,
                [this] { trashSelection(); });
    m.addAction(icon("folder"), L("Открыть папку"), this, [this] {
      QDesktopServices::openUrl(
          QUrl::fromLocalFile(QFileInfo(path(get(selected()))).absolutePath()));
    });
    m.exec(QCursor::pos());
  }
  Theme::Canvas *canvasTheme = nullptr;
  void settings(int page = 0) {
    QDialog d(this);
    d.setWindowTitle(L("Настройки Pulswyn"));
    d.resize(qMin(900, screen()->availableGeometry().width() - 24),
             qMin(690, screen()->availableGeometry().height() - 48));
    auto h = new QHBoxLayout(&d);
    auto nav = new QListWidget;
    nav->setFixedWidth(195);
    nav->setObjectName("nav");
    nav->setSpacing(2);
    nav->setIconSize({17, 17});
    h->setContentsMargins(12, 16, 16, 16);
    h->setSpacing(16);
    auto stack = new QStackedWidget;
    auto menu = new QVBoxLayout;
    auto filter = new QLineEdit;
    filter->setPlaceholderText(L("Поиск настроек"));
    filter->setClearButtonEnabled(true);
    filter->setFixedWidth(nav->width());
    menu->addWidget(filter);
    menu->addWidget(nav);
    h->addLayout(menu);
    connect(filter, &QLineEdit::textChanged, &d, [=](QString query) {
      query = query.trimmed();
      int first = -1;
      for (int i = 0; i < nav->count(); ++i) {
        auto item = nav->item(i);
        bool match = query.isEmpty() ||
                     item->text().contains(query, Qt::CaseInsensitive);
        for (auto child : stack->widget(i)->findChildren<QWidget *>()) {
          if (auto l = qobject_cast<QLabel *>(child))
            match |= l->text().contains(query, Qt::CaseInsensitive);
          if (auto b = qobject_cast<QAbstractButton *>(child))
            match |= b->text().contains(query, Qt::CaseInsensitive);
        }
        item->setHidden(!match);
        if (match && first < 0)
          first = i;
      }
      stack->setVisible(first >= 0);
      if (first >= 0 && (!nav->currentItem() || nav->currentItem()->isHidden()))
        nav->setCurrentRow(first);
    });
    h->addWidget(stack);
    connect(nav, &QListWidget::currentRowChanged, stack,
            &QStackedWidget::setCurrentIndex);
    auto tab = [&](QString t) {
      auto key =
          QStringList{"settings", "mix",    "speaker", "keys", "play",   "mic",
                      "screen",   "folder", "edit",    "keys", "screen", "play"}
              .value(nav->count());
      nav->addItem(new QListWidgetItem(icon(key == "play" ? "loop" : key), t));
      auto w = new QWidget;
      auto scroll = new QScrollArea;
      scroll->setWidgetResizable(true);
      scroll->setFrameShape(QFrame::NoFrame);
      scroll->setWidget(w);
      stack->addWidget(scroll);
      auto f = new QFormLayout(w);
      f->setVerticalSpacing(12);
      f->setHorizontalSpacing(16);
      f->setRowWrapPolicy(QFormLayout::WrapLongRows);
      auto label = Design::heading(t);
      label->setContentsMargins(0, 0, 0, 2);
      f->addRow(label);
      return f;
    };
    auto f = tab(L("Общие"));
    auto language = new QComboBox;
    language->addItem(L("Системный"), "system");
    language->addItem(QString::fromUtf8(u8"Русский"), "ru");
    language->addItem("English", "en");
    language->setCurrentIndex(
        qMax(0, language->findData(s.value("ui/language", "system"))));
    f->addRow(L("Язык интерфейса"), language);
    connect(language, &QComboBox::activated, &d, [this, language, &d] {
      if (language->currentData() == s.value("ui/language", "system"))
        return;
      s.setValue("ui/language", language->currentData());
      s.sync();
      bool busy = audio.active() || !loaded || deferred ||
                  !findChildren<QFutureWatcherBase *>().isEmpty() ||
                  (transfers && transfers->busy()) ||
                  (rec && recordingPosition(rec) >= 0);
      for (auto dialog : findChildren<QDialog *>())
        if (dialog != &d && dialog != mixer && dialog != floating &&
            dialog != transfers && dialog->isVisible())
          busy = true;
      if (busy) {
        QMessageBox::information(&d, L("Язык интерфейса"),
                                 L("Язык изменится при следующем запуске. "
                                   "Открытые сеансы сохранены."));
        return;
      }
      d.accept();
      if (reloadLanguage)
        QTimer::singleShot(0, this, reloadLanguage);
    });
    auto check = [&](QString key, QString t, bool def = false) {
      auto b = new QCheckBox(t);
      b->setChecked(s.value(key, def).toBool());
      connect(b, &QCheckBox::toggled, this,
              [=, this](bool v) { s.setValue(key, v); });
      f->addRow(b);
      return b;
    };
    auto start = new QCheckBox(L("Запускать при входе в систему"));
    start->setChecked(QFile::exists(autostart));
    f->addRow(start);
    connect(start, &QCheckBox::toggled, this, [=](bool b) {
      QDir().mkpath(QFileInfo(autostart).path());
      if (b)
        QFile::copy(desktop, autostart);
      else
        QFile::remove(autostart);
    });
    check("tray", L("Сворачивать в трей при закрытии"), true);
    f = tab(L("Аудио"));
    auto soundOptions =
        new QPushButton(L("Громкость, усиление до +200 дБ и нормализация…"));
    f->addRow(soundOptions);
    connect(soundOptions, &QPushButton::clicked, &d, [this, &d] {
      d.accept();
      showMixer();
    });
    auto text = [&](QString t) {
      auto l = new QLabel(t);
      l->setWordWrap(true);
      l->setObjectName("meta");
      l->setTextInteractionFlags(Qt::TextSelectableByMouse);
      f->addRow(l);
      return l;
    };
    text(L("Проверка микрофона • говорите в микрофон. Для проверки эффектов ") +
         L("запустите звук. В режимах с микрофоном его услышат все "
           "приложения, ") +
         L("подключённые к выбранному входу."));
    QTimer test;
    for (int i = 0; i < 3; i++) {
      auto b = new QProgressBar;
      b->setTextVisible(false);
      b->setFixedHeight(8);
      f->addRow(QStringList{L("Голос"), L("Эффекты"), L("Смесь")}[i], b);
      connect(&test, &QTimer::timeout, b, [=, this] {
        b->setValue(qBound(0, int(audio.level(i) * 100), 100));
      });
    }
    test.start(75);
    f = tab(L("Устройства"));
    QProcess p;
    p.start("pw-dump", QStringList{});
    p.waitForFinished(1800);
    auto nodes = QJsonDocument::fromJson(p.readAllStandardOutput()).array();
    for (int i = 0; i < 2; ++i) {
      QString key = i ? "sink" : "source";
      auto box = new QComboBox;
      box->setMinimumWidth(240);
      box->setSizeAdjustPolicy(
          QComboBox::AdjustToMinimumContentsLengthWithIcon);
      box->addItem(L("По умолчанию"), QString());
      for (QJsonValue node : nodes) {
        auto a = node["info"]["props"].toObject();
        QString n = field(a, "node.name");
        if (field(a, "media.class") != (i ? "Audio/Sink" : "Audio/Source") ||
            !n.startsWith("alsa_") && !n.startsWith("bluez_"))
          continue;
        box->addItem(a["node.description"].toString(n), n);
      }
      box->setCurrentIndex(qMax(0, box->findData(s.value(key).toString())));
      f->addRow(i ? L("Динамики") : L("Микрофон"), box);
      connect(box, &QComboBox::activated, this, [=, this] {
        s.setValue(key, box->currentData());
        audio.devices(s.value("source").toString(), s.value("sink").toString());
      });
    }
    text(L("Дополнительные входы • эффекты добавляются отдельно для каждого ") +
         L("микрофона."));
    QMap<QString, QString> available;
    for (QJsonValue v : nodes) {
      auto a = v["info"]["props"].toObject();
      auto n = field(a, "node.name");
      if (field(a, "media.class") == "Audio/Source" &&
          (n.startsWith("alsa_") || n.startsWith("bluez_")))
        available[n] = a["node.description"].toString(n);
    }
    for (auto n : s.value("extraInputs").toStringList())
      if (!available.contains(n))
        available[n] = n;
    for (auto n : available.keys()) {
      auto b = new QCheckBox(available[n]);
      b->setChecked(s.value("extraInputs").toStringList().contains(n));
      f->addRow(b);
      connect(b, &QCheckBox::toggled, this, [=, this](bool on) {
        auto a = s.value("extraInputs").toStringList();
        a.removeAll(n);
        if (on)
          a << n;
        s.setValue("extraInputs", a);
        audio.additionalSources(a);
      });
    }
    text(audio.status());
    f = tab(L("Горячие клавиши"));
    numberOptions(f);
    connect(check("passkeys", L("Передавать сочетания активному приложению")),
            &QCheckBox::toggled, this, [this] { syncKeys(); });
    for (int i = 0; i < actions.size(); i++) {
      auto b = new QPushButton;
      auto update = [=, this] {
        b->setText(shortcuts[actions[i]].isEmpty() ? L("Назначить…")
                                                   : shortcuts[actions[i]]);
      };
      update();
      f->addRow(labels[i], b);
      connect(b, &QPushButton::clicked, this, [=, this] {
        assign(actions[i]);
        update();
      });
    }
    text(L("Клавиши для звуков и категорий назначаются через правую кнопку "
           "мыши."));
    text(keys.status());
    f = tab(L("Воспроизведение"));
    auto cycle = new QComboBox;
    cycle->addItems(
        {L("Все три режима"), L("Оба и динамики"), L("Оба и микрофон")});
    cycle->setCurrentIndex(s.value("cycle").toInt());
    f->addRow(L("Переключение"), cycle);
    connect(cycle, &QComboBox::activated, this,
            [this](int i) { s.setValue("cycle", i); });
    check("selectOnPlay", L("Выделять звук при воспроизведении"), true);
    check("overlap", L("Разрешить одновременное воспроизведение"));
    check("auto", L("После окончания играть следующий"));
    check("repeatList", L("Повторять список после последнего звука"));
    check("shuffle", L("Случайный порядок при автовоспроизведении"));
    check("autostop", L("Один запуск по клавише звука, без повтора"), true);
    f = tab(L("Запись"));
    auto fmt = new QComboBox;
    fmt->addItems({"wav", "mp3", "m4a"});
    fmt->setCurrentText(s.value("record/format", "wav").toString());
    f->addRow(L("Формат"), fmt);
    connect(fmt, &QComboBox::currentTextChanged, this,
            [this](QString v) { s.setValue("record/format", v); });
    auto seconds = new QSpinBox;
    seconds->setRange(0, 20000);
    seconds->setSpecialValueText(L("Без таймера"));
    seconds->setValue(s.value("record/seconds", 300).toInt());
    f->addRow(L("Максимум, секунд"), seconds);
    connect(seconds, &QSpinBox::valueChanged, this,
            [this](int v) { s.setValue("record/seconds", v); });
    check("record/trim", L("Обрезать тишину в начале и конце"));
    check("record/norm", L("Нормализовать запись до −18 LUFS"));
    check("record/first", L("Добавлять запись в начало списка"));
    check("record/edit", L("Открывать запись в редакторе"));
    auto dir = text(s.value("record/path", QStandardPaths::writableLocation(
                                               QStandardPaths::MusicLocation) +
                                               "/Soundpad Native")
                        .toString());
    auto browse = new QPushButton(L("Папка записей…"));
    f->addRow(browse);
    connect(browse, &QPushButton::clicked, this, [=, this] {
      auto v = QFileDialog::getExistingDirectory(this, L("Папка"), dir->text());
      if (!v.isEmpty()) {
        s.setValue("record/path", v);
        dir->setText(v);
      }
    });
    f = tab(L("Интерфейс"));
    connect(check("alternating", L("Чередовать цвет строк"), true),
            &QCheckBox::toggled, list, &QTreeWidget::setAlternatingRowColors);
    check("startMin", L("Запускать в трее"));
    auto editor = new QPushButton(L("Сменить внешний редактор…"));
    f->addRow(editor);
    connect(editor, &QPushButton::clicked, this, [this] {
      auto p = QFileDialog::getOpenFileName(this, L("Редактор"), "/usr/bin");
      if (!p.isEmpty())
        s.setValue("editor", p);
    });
    connect(check("compact", L("Компактный режим")), &QCheckBox::toggled, this,
            [this](bool v) { compact(v); });
    f = tab(L("Библиотека"));
    text(QString(L("Звуков: %1\n%2")).arg(rows.size()).arg(lib));
    auto clear = new QPushButton(L("Очистить историю"));
    f->addRow(clear);
    connect(clear, &QPushButton::clicked, this, [this] {
      history.clear();
      refresh();
      changed();
    });
    f = tab(L("Диагностика"));
    check("rclog", L("Запоминать имена удалённых команд до выхода"));
    auto diag = text("");
    connect(&test, &QTimer::timeout, diag, [=, this] {
      diag->setText(audio.status() + "\n" + keys.status() + "\n" +
                    integrations.status() + "\nQt " + qVersion() + " • " +
                    qApp->platformName());
    });
    f = tab(L("Auto Keys и звук"));
    f->addRow(integrations.settingsPage());
    Theme::settings(tab(L("Персонализация")), canvasTheme, s);
    Motion::settings(tab(L("Анимации")), s, [this] { canvasTheme->sync(); });
    nav->item(nav->count() - 1)->setIcon(icon("loop"));
    nav->setCurrentRow(page);
    connect(stack, &QStackedWidget::currentChanged, stack,
            [stack] { Motion::fade(stack->currentWidget(), "pages"); });
    d.exec();
    canvasTheme->sync();
  }
  void compact(bool v) {
    mini = v;
    adapt();
    if (v) {
      centralWidget()->layout()->activate();
      layout()->activate();
      resize(700, 400);
    }
  }
  void closeEvent(QCloseEvent *e) override {
    if (!quitting && tray.isVisible() &&
        QSystemTrayIcon::isSystemTrayAvailable() &&
        s.value("tray", true).toBool()) {
      e->ignore();
      hide();
    } else
      qApp->quit();
  }
  QAction *hotToggle = nullptr;
  bool playing = false;
  Window() {
    Motion::load(s);
    setWindowTitle("Pulswyn");
    setWindowIcon(QIcon(Design::root() + "soundpad-native.svg"));
    // A wide layout's minimumSizeHint must not block a transition to narrow.
    setMinimumSize(560, 360);
    resize(1140, 720);
    restoreGeometry(s.value("geometry").toByteArray());
    actions << "recordtoggle" << "recordpause";
    labels << L("Запись • старт и стоп") << L("Запись • пауза");
    digitsTimeout.setSingleShot(true);
    connect(&digitsTimeout, &QTimer::timeout, this, [this] { handleDigits(); });
    actions << "recsource" << "recsink" << "recstop" << "floatpads"
            << "randommic" << "randomlocal" << "randomall" << "seekback"
            << "seekforward" << "catnext" << "catprev" << "disablekeys"
            << "autokeys" << "ttsplay" << "ttslocal" << "ttsmic";
    labels << L("Запись микрофона") << L("Запись выхода")
           << L("Завершить запись") << L("Плавающая панель")
           << L("Случайный в микрофон") << L("Случайный в динамики")
           << L("Случайный из всех") << L("Назад 5 секунд")
           << L("Вперёд 5 секунд") << L("Следующая категория")
           << L("Предыдущая категория") << L("Переключить клавиши")
           << L("Переключить Auto Keys") << L("Прочитать текст")
           << L("Прочитать в динамики") << L("Прочитать в микрофон");
    setupMixer();
    setupPads();
    for (int i = 1; i <= 6; ++i) {
      actions << QString("pad%1").arg(i);
      labels << QString(L("Панель • кнопка %1")).arg(i);
    }
    for (int i = 1; i <= 10; ++i) {
      actions << QString("row%1").arg(i);
      labels << QString(L("Строка списка %1")).arg(i);
    }
    auto panel = canvasTheme = new Theme::Canvas;
    canvasTheme->relayout = [this] { adapt(); };
    panel->signalLevel = [this] { return audio.level(1); };
    setCentralWidget(panel);
    panel->setObjectName("canvas");
    auto shell = new QVBoxLayout(panel);
    shell->setSpacing(0);
    shell->setContentsMargins(0, 0, 0, 0);
    auto split = new QSplitter;
    shell->addWidget(split, 1);
    split->setHandleWidth(1);
    split->setChildrenCollapsible(false);
    split->addWidget(side);
    side->setObjectName("side");
    side->setMinimumWidth(166);
    auto rail = new QVBoxLayout(side);
    rail->setContentsMargins(11, 14, 11, 10);
    rail->setSpacing(3);
    auto brand = new QHBoxLayout;
    auto logo = new QLabel;
    logo->setObjectName("brandLogo");
    logo->setFixedSize(32, 32);
    logo->setPixmap(windowIcon().pixmap(QSize(32, 32), devicePixelRatioF()));
    brand->addSpacing(6);
    brand->addWidget(logo);
    brand->addSpacing(4);
    auto word = new QLabel("Pulswyn");
    word->setObjectName("brand");
    brand->addWidget(word);
    brand->addStretch();
    rail->addLayout(brand);
    rail->addSpacing(17);
    auto kicker = new QLabel(L("  БИБЛИОТЕКА"));
    kicker->setObjectName("kicker");
    rail->addWidget(kicker);
    rail->addSpacing(5);
    tree->setObjectName("folders");
    rail->addWidget(tree, 1);
    auto body = new QWidget;
    split->addWidget(body);
    split->setSizes({195, width() - 195});
    split->setStretchFactor(1, 1);
    auto layout = new QVBoxLayout(body);
    layout->setSpacing(10);
    layout->setContentsMargins(18, 14, 18, 8);
    auto line = [&]() {
      auto row = new QHBoxLayout;
      row->setSpacing(7);
      layout->addLayout(row);
      return row;
    };
    auto h = line();
    auto button = [&](QString k, QString tip, std::function<void()> fn,
                      QString title = "") {
      auto b = new Design::ActionButton(icon(k), title);
      b->setToolTip(tip);
      b->setIconSize({18, 18});
      h->addWidget(b);
      connect(b, &QPushButton::clicked, this, fn);
      return b;
    };
    auto files = [this] {
      importFiles(
          QFileDialog::getOpenFileNames(this, L("Добавить звуки или список")),
          folder());
    };
    auto folders = [this] {
      auto v = QFileDialog::getExistingDirectory(this, L("Добавить папку"));
      if (!v.isEmpty())
        importFiles({v}, folder());
    };
    auto record = [this] { recorder(false); };
    auto file = menuBar()->addMenu(L("Файл"));
    listMenu(file);
    file->addAction(L("Добавить файлы…"), QKeySequence::Open, this, files);
    file->addAction(L("Добавить папку…"), this, folders);
    file->addAction(L("Импорт SPL или JSON…"), this, files);
    file->addAction(L("Экспорт библиотеки JSON…"), this, [this] {
      QString v =
          QFileDialog::getSaveFileName(this, L("Список с путями к файлам"),
                                       "Soundpad.json", "JSON (*.json)");
      if (v.isEmpty())
        return;
      QSaveFile f(v);
      QJsonArray a;
      for (auto &o : rows)
        a.append(o);
      if (!f.open(QIODevice::WriteOnly) ||
          f.write(QJsonDocument(a).toJson()) < 0 || !f.commit())
        QMessageBox::warning(this, L("Ошибка"), f.errorString());
    });
    file->addAction(L("Скачать файл по ссылке…"), this,
                    [this] { urlImport(); });
    file->addAction(L("Экспорт с копиями файлов…"), this,
                    [this] { exportFiles(); });
    file->addAction(L("Проверить файлы…"), this, [this] {
      auto job = new QFutureWatcher<QStringList>(this);
      connect(job, &QFutureWatcherBase::finished, this, [this, job] {
        auto missing = job->result();
        job->deleteLater();
        QMessageBox box(this);
        box.setWindowTitle(L("Проверка библиотеки"));
        box.setText(QString(L("Недоступных файлов: %1")).arg(missing.size()));
        box.setStandardButtons(QMessageBox::Close);
        if (missing.isEmpty()) {
          box.exec();
          return;
        }
        box.setDetailedText(missing.join("\n"));
        auto fix = box.addButton(L("Найти в папке…"), QMessageBox::ActionRole);
        auto remove =
            box.addButton(L("Убрать из списка"), QMessageBox::DestructiveRole);
        box.exec();
        if (box.clickedButton() == fix)
          repairFiles(missing);
        if (box.clickedButton() == remove &&
            QMessageBox::question(this, L("Библиотека"),
                                  L("Убрать все недоступные записи из списка?"),
                                  QMessageBox::Yes | QMessageBox::Cancel,
                                  QMessageBox::Cancel) == QMessageBox::Yes) {
          checkpoint();
          rows.removeIf([&](const Obj &o) {
            return missing.contains(path(o)) &&
                   !QFileInfo(path(o)).isReadable();
          });
          rebuild();
        }
      });
      job->setFuture(QtConcurrent::run([data = rows] {
        QStringList files;
        for (auto o : data)
          if (!QFileInfo(path(o)).isReadable())
            files << path(o);
        return files;
      }));
    });
    file->addAction(L("Выход"), QKeySequence::Quit, qApp, &QApplication::quit);
    auto menu = menuBar()->addMenu(L("Звук"));
    menu->addAction(icon("edit"), L("Редактор"), QKeySequence("Ctrl+E"), this,
                    [this] { edit(); });
    menu->addAction(icon("mic"), L("Запись…"), QKeySequence("Ctrl+R"), this,
                    record);
    menu->addAction(L("Повторить последний"), this, [this] { play(current); });
    menu->addAction(L("Переименовать"), QKeySequence("F2"), this,
                    [this] { modify("name"); });
    menu->addAction(L("Убрать из библиотеки"), QKeySequence("Delete"), this,
                    [this] { modify("remove"); });
    menu->addAction(L("Стоп"), QKeySequence("Esc"), this,
                    [this] { command("stop"); });
    menu->addAction(L("Воспроизвести выделенные"), this,
                    [this] { playSelection(); });
    menu->addAction(icon("speaker"), L("Только в динамики"), this,
                    [this] { play(selected(), 1); });
    menu->addAction(icon("mic"), L("Только в микрофон"), this,
                    [this] { play(selected(), 2); });
    menu->addAction(L("Предыдущий из истории"), this, [this] {
      if (history.size() > 1)
        play(history.at(1));
    });
    menu->addAction(L("Громкость выделенных…"), this,
                    [this] { modify("gain"); });
    menu->addAction(icon("speech"), L("Синтез речи…"), QKeySequence("Ctrl+T"),
                    this, [this] { tts(); });
    menu->addAction(icon("mix"), L("Микшер…"), this, [this] { showMixer(); });
    auto view = menuBar()->addMenu(L("Панель"));
    view->addAction(L("Обзор назначенных клавиш…"), this,
                    [this] { keyOverview(); });
    auto visible = view->addAction(L("Показывать быстрые звуки"));
    visible->setCheckable(true);
    visible->setChecked(s.value("showPads", true).toBool());
    connect(visible, &QAction::toggled, this, [this](bool on) {
      bar->setVisible(on);
      bankControls->setVisible(on);
      s.setValue("showPads", on);
    });
    auto enabled = view->addAction(L("Глобальные клавиши включены"));
    hotToggle = enabled;
    enabled->setCheckable(true);
    enabled->setChecked(true);
    connect(enabled, &QAction::toggled, this, [this](bool on) {
      hotkeysOn = on;
      syncKeys();
    });
    view->addAction(L("Назначения клавиш…"), this, [this] { settings(3); });
    view->addAction(L("Статистика…"), this, [this] {
      qint64 count = 0;
      double sec = 0;
      for (auto o : rows) {
        count += o["count"].toInt();
        sec += o["seconds"].toDouble();
      }
      QMessageBox::information(
          this, L("Статистика"),
          QString(L("Звуков: %1\nСуммарная длительность: ") +
                  L("%2\nЗапусков в библиотеке: %3"))
              .arg(rows.size())
              .arg(stamp(sec))
              .arg(count));
    });
    menuBar()->addAction(L("Категории"), this, [this] { categoryMenu(); });
    menuBar()
        ->addAction(L("Онлайн"), this, [this] { discover(); })
        ->setShortcut(QKeySequence("Ctrl+L"));
    view->addAction(L("Тест микрофона"), this, [this] { settings(1); });
    menuBar()->addAction(L("Настройки"), this, [this] { settings(); });
    toolsRow = h;
    browse = button("all", L("Библиотека"), [this] { browseLibrary(); });
    connect(split, &QSplitter::splitterMoved, this, [this] { adapt(); });
    search->setPlaceholderText(L("Поиск по библиотеке     Ctrl+F"));
    search->addAction(icon("search"), QLineEdit::LeadingPosition);
    search->setClearButtonEnabled(true);
    search->setMinimumWidth(90);
    h->addWidget(search, 1);
    button("folder", L("Добавить папку"), folders);
    editButton =
        button("edit", L("Редактор"), [this] { edit(); }, L("Редактор"));
    importButton = button("add", L("Добавить файлы"), files, L("Добавить"));
    importButton->setObjectName("primary");
    rail->addLayout(toolGroup);
    toolGroup->setSpacing(2);
    auto tool = [&](QString k, QString title, auto fn) {
      auto b = new Design::ActionButton(icon(k), "  " + title);
      b->setToolTip(title);
      b->setIconSize({18, 18});
      toolGroup->addWidget(b);
      connect(b, &QPushButton::clicked, this, fn);
    };
    tool("search", L("Онлайн"), [this] { discover(); });
    tool("mic", L("Запись"), record);
    tool("speech", L("Синтез речи"), [this] { tts(); });
    tool("mix", L("Микшер"), [this] { showMixer(); });
    tool("settings", L("Настройки"), [this] { settings(); });
    h = line();
    caption->setObjectName("heading");
    caption->setMinimumWidth(70);
    caption->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    total->setFixedHeight(21);
    total->setObjectName("count");
    h->addWidget(caption);
    h->addWidget(total);
    h->addStretch();
    h->addWidget(bankControls);
    titleRow = h;
    content = layout;
    new QShortcut(QKeySequence::Find, this, [this] {
      search->setFocus();
      search->selectAll();
    });
    layout->addWidget(bar);
    layout->addWidget(list, 1);
    auto overlay = new QVBoxLayout(list->viewport());
    overlay->addWidget(noResults, 0, Qt::AlignCenter);
    noResults->setObjectName("meta");
    tree->setMinimumHeight(52);
    tree->setHeaderHidden(true);
    tree->setIndentation(12);
    tree->setIconSize({17, 17});
    tree->setRootIsDecorated(false);
    list->setMinimumHeight(68);
    list->setObjectName("library");
    list->setIconSize({26, 26});
    list->header()->setMinimumSectionSize(35);
    tree->setContextMenuPolicy(Qt::CustomContextMenu);
    list->setHeaderLabels({"№", L("Название"), L("Время"), L("Клавиша"),
                           L("Громкость"), L("Запуски"), L("Теги"),
                           L("Исполнитель"), L("Добавлен"),
                           L("Последний запуск"), L("Код"), L("Файл")});
    for (int col : {0, 2, 4, 5})
      list->headerItem()->setTextAlignment(col, Qt::AlignCenter);
    extraMenu(menu, view, file);
    list->header()->setSectionsMovable(true);
    list->setRootIsDecorated(false);
    new QShortcut(QKeySequence("F3"), this,
                  [this] { remote("DoSelectNextHit()"); });
    new QShortcut(QKeySequence("Shift+F3"), this,
                  [this] { remote("DoSelectPreviousHit()"); });
    list->setAlternatingRowColors(s.value("alternating", true).toBool());
    list->setUniformRowHeights(true);
    list->setItemDelegateForColumn(3, new Design::KeyBadge(list));
    list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list->setContextMenuPolicy(Qt::CustomContextMenu);
    list->setDragDropMode(QAbstractItemView::DragDrop);
    list->setDefaultDropAction(Qt::MoveAction);
    list->setDragEnabled(true);
    list->setAcceptDrops(true);
    list->setDropIndicatorShown(true);
    list->header()->setStretchLastSection(false);
    list->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    list->setColumnWidth(0, 49);
    list->setColumnWidth(2, 80);
    list->setColumnWidth(3, 100);
    list->setColumnWidth(6, 72);
    list->setColumnWidth(4, 95);
    list->setColumnWidth(5, 82);
    list->sortByColumn(0, Qt::AscendingOrder);
    list->files = [this](QStringList a) { importFiles(a, folder()); };
    list->moveRows = [this](QStringList a, QString target) {
      QList<Obj> before, after, picked;
      bool found = false;
      for (auto &o : rows) {
        if (uid(o) == target)
          found = true;
        if (a.contains(uid(o)))
          picked << o;
        else
          (found ? after : before) << o;
      }
      checkpoint();
      rows = before + picked + after;
      list->sortByColumn(0, Qt::AscendingOrder);
      refresh();
      changed();
    };
    connect(tree, &QTreeWidget::currentItemChanged, this, [this](Item *i) {
      section = id(i);
      search->clear();
      refresh();
      Motion::fade(list->viewport(), "library");
      changed();
    });
    connect(tree, &QTreeWidget::customContextMenuRequested, this,
            [this] { categoryMenu(); });
    connect(list, &Table::customContextMenuRequested, this,
            [this] { context(); });
    connect(search, &QLineEdit::textChanged, this, [this] { refresh(); });
    connect(search, &QLineEdit::returnPressed, this,
            [this] { play(selected()); });
    auto selectionDelay = new QTimer(this);
    selectionDelay->setSingleShot(true);
    connect(selectionDelay, &QTimer::timeout, this,
            [this] { previewSelection(); });
    connect(list, &Table::currentItemChanged, this,
            [selectionDelay] { selectionDelay->start(125); });
    connect(list, &Table::itemActivated, this, [this](Item *i, int c) {
      if (c == 3)
        assign("play " + id(i));
      else if (c == 6)
        modify("tag");
      else if (c == 4)
        modify("gain");
      else
        play(id(i));
    });
    auto dock = new QWidget;
    dock->setObjectName("dock");
    shell->addWidget(dock);
    dockLayout = layout = new QVBoxLayout(dock);
    layout->setContentsMargins(18, 10, 18, 10);
    layout->setSpacing(8);
    h = line();
    name->setObjectName("track");
    name->setMinimumWidth(96);
    name->setMaximumWidth(195);
    name->setTextFormat(Qt::PlainText);
    clockLabel->setObjectName("clock");
    h->addWidget(name);
    h->addSpacing(10);
    h->addWidget(wave, 1);
    h->addSpacing(10);
    wave->setMinimumHeight(36);
    wave->setCursor(Qt::PointingHandCursor);
    wave->seek = [this](double v) {
      if (audio.active())
        audio.seek(v * audio.duration());
    };
    h->addWidget(clockLabel);
    h = line();
    auto transport = new QWidget;
    transport->setObjectName("transport");
    h->addWidget(transport);
    auto routes = h;
    h = new QHBoxLayout(transport);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(4);
    button("prev", L("Предыдущий"), [this] { step(-1); });
    auto go = button("play", L("Воспроизвести"), [this] { play(selected()); });
    go->setObjectName("go");
    go->setFixedSize(38, 38);
    go->setIconSize({21, 21});
    button("pause", L("Пауза / продолжить"), [this] { audio.pause(); });
    button("stop", L("Остановить все"), [this] { command("stop"); });
    button("next", L("Следующий"), [this] { step(1); });
    button("random", L("Случайный"), [this] { step(0); });
    loop = button("loop", L("Повторять звук"), [this] {
      s.setValue("loop", loop->isChecked());
      audio.repeat(loop->isChecked());
    });
    mute->setText("");
    mute->setIcon(icon("speaker"));
    mute->setCheckable(true);
    mute->setToolTip(L("Выключить только локальное воспроизведение"));
    h->addWidget(mute);
    connect(mute, &QPushButton::toggled, this, [this](bool on) {
      mute->setIcon(icon(on ? "mute" : "speaker"));
      mute->setToolTip(on ? L("Вернуть звук")
                          : L("Отключить звук в динамиках"));
      configure(mode);
    });
    loop->setCheckable(true);
    loop->setChecked(s.value("loop").toBool());
    h = routes;
    h->addStretch();
    for (int i = 0; i < 3; i++) {
      modes[i] = new QPushButton(
          QStringList{L("Динамики"), L("Микрофон"), L("Оба")}[i]);
      modes[i]->setToolTip(modes[i]->text());
      modes[i]->setCheckable(true);
      h->addWidget(modes[i]);
      connect(modes[i], &QPushButton::clicked, this,
              [=, this] { configure(i + 1); });
    }
    h = line();
    for (int i = 0; i < 3; i++) {
      if (i)
        h->addSpacing(16);
      auto tag = new QLabel(
          QStringList{L("Голос"), L("Звук в микрофон"), L("Динамики")}[i]);
      volumeTags[i] = tag;
      tag->setToolTip(tag->text());
      tag->setObjectName("meta");
      h->addWidget(tag);
      volume[i] = new QSlider(Qt::Horizontal);
      volume[i]->setRange(0, 200);
      volume[i]->setValue(
          s.value("vol" + QString::number(i), i == 0 ? 100 : 75).toInt());
      h->addWidget(volume[i], 1);
      auto l = new QSpinBox;
      l->setObjectName("level");
      l->setRange(0, 200);
      l->setSuffix(" %");
      l->setValue(volume[i]->value());
      l->setKeyboardTracking(false);
      h->addWidget(l);
      connect(l, &QSpinBox::valueChanged, volume[i], &QSlider::setValue);
      connect(volume[i], &QSlider::valueChanged, l, &QSpinBox::setValue);
      connect(volume[i], &QSlider::valueChanged, this,
              [this] { configure(mode); });
    }
    auto status = new QWidget;
    status->setObjectName("status");
    shell->addWidget(status);
    h = new QHBoxLayout(status);
    h->setContentsMargins(18, 6, 18, 6);
    h->addWidget(info, 1);
    h->addWidget(limiter);
    info->setTextFormat(Qt::PlainText);
    info->setMinimumWidth(0);
    info->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    for (int i = 0; i < 3; i++) {
      h->addWidget(new QLabel(QStringList{L("Голос"), "FX", L("Смесь")}[i]));
      meters[i] = new QProgressBar;
      meters[i]->setFixedSize(72, 6);
      meters[i]->setTextVisible(false);
      h->addWidget(meters[i]);
    }
    configure(s.value("output", 1).toInt());
    audio.devices(s.value("source").toString(), s.value("sink").toString());
    audio.additionalSources(s.value("extraInputs").toStringList());
    auto tm = new QMenu(this);
    tm->addAction(L("Открыть"), this, [this] { showWindow(); });
    tm->addAction(icon("all"), L("Быстрые звуки"), this,
                  [this] { floatPads(); });
    tm->addAction(icon("pause"), L("Пауза"), this,
                  [this] { command("pause"); });
    tm->addAction(icon("random"), L("Случайный звук"), this,
                  [this] { step(0); });
    tm->addAction(icon("stop"), L("Стоп"), this, [this] { command("stop"); });
    tm->addAction(L("Выход"), qApp, &QApplication::quit);
    tray.setContextMenu(tm);
    tray.setIcon(QIcon(Design::root() + "pulswyn-tray.svg").isNull()
                     ? windowIcon()
                     : QIcon(Design::root() + "pulswyn-tray.svg"));
    tray.setToolTip(windowTitle());
    connect(&tray, &QSystemTrayIcon::activated, this, [this](auto reason) {
      if (reason == QSystemTrayIcon::Trigger)
        showWindow();
    });
    if (!qEnvironmentVariableIsSet("SPN_TARGET"))
      tray.show();
    connect(&tick, &QTimer::timeout, this, [this] {
      syncPlayback();
      bool active = audio.active() || deferred;
      double pos = audio.position(), duration = audio.duration();
      if (playing && !active && duration > 0 && pos >= duration) {
        while (!queue.isEmpty() && get(queue.front()).isEmpty())
          queue.removeFirst();
        if (!queue.isEmpty())
          play(queue.takeFirst(), 0, true, true);
        else if (!once && s.value("auto").toBool()) {
          if (s.value("shuffle").toBool())
            step(0);
          else if (list->indexOfTopLevelItem(list->currentItem()) + 1 <
                       list->topLevelItemCount() ||
                   s.value("repeatList").toBool())
            step(1);
        }
      }
      limiter->setText(audio.limiting() ? L("Ограничитель")
                       : boost->value() != 0
                           ? QString(L("FX %1 дБ")).arg(boost->value())
                           : QString());
      limiter->setVisible(audio.limiting() || boost->value() != 0);
      if (playing && !active)
        previewSelection();
      playing = active;
      int interval = active ? 25 : isVisible() ? 160 : 500;
      if (tick.interval() != interval)
        tick.setInterval(interval);
      if (!isVisible() || isMinimized())
        return;
      if (active || (duration == 0 && wave->frac != 0)) {
        wave->frac =
            duration
                ? (Motion::enabled("player") ? pos : std::floor(pos)) / duration
                : 0;
        wave->update();
      }
      QString timeline = stamp(active ? pos : 0) + " / " +
                         stamp(active ? duration : previewSeconds);
      if (clockLabel->text() != timeline)
        clockLabel->setText(timeline);
      for (int i = 0; i < 3; i++)
        meters[i]->setValue(Motion::enabled("signal")
                                ? qBound(0, int(audio.level(i) * 100), 100)
                                : 0);
      const bool live = active && !current.isEmpty();
      const bool paused = live && audio.paused();
      const double amplitude = live ? audio.level(1) : 0.;
      auto updatePad = [&](Design::Pad *pad) {
        const bool match =
            live && pad->property("clipId").toString() == current;
        pad->playback(match, match && paused, amplitude, pos);
      };
      for (auto pad : pads)
        updatePad(static_cast<Design::Pad *>(pad));
      if (tiles && floating->isVisible())
        for (int i = 0; i < tiles->count(); ++i)
          updatePad(static_cast<PadTile *>(tiles->itemAt(i)->widget()));
      if (info->text() != audio.status() &&
          (info->text().isEmpty() || info->text().startsWith("PipeWire") ||
           !audio.status().startsWith("PipeWire")))
        info->setText(audio.status());
    });
    tick.start(100);
    saveTimer.setSingleShot(true);
    connect(&saveTimer, &QTimer::timeout, this, [this] { save(); });
    connect(qApp, &QApplication::aboutToQuit, this, [this] { save(); });
    canvasTheme->apply(
        QJsonDocument::fromJson(s.value("visual/theme").toByteArray())
            .object());
    compact(s.value("compact").toBool());
    load();
  }
};
int main(int argc, char **argv) {
  QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR") +
                    "/soundpad-native" + qEnvironmentVariable("SPN_INSTANCE");
  QStringList args;
  for (int i = 1; i < argc; ++i)
    args << QString::fromLocal8Bit(argv[i]);
  if (args.value(0) == "--web") {
    if (args.size() != 2 ||
        !args[1].startsWith("soundpad://sound/url/", Qt::CaseInsensitive))
      return 2;
    args.removeFirst();
  }
  QString cmd = args.isEmpty() ? "show" : args.join(' ');
  if (cmd == "--help") {
    puts("soundpad-native -rc 'GetSoundlist()' | -rc "
         "'DoPlaySound(1,true,false)'");
    puts("soundpad-native [show|hidden|online|play <number, name or "
         "UUID>|category "
         "<name>|mode "
         "[1-3]|stop|pause|prev|next|random|up|down|mute|block|tts|volume "
         "<voice|fx|monitor> <0-200>|import "
         "<path>|quit]");
    return 0;
  }
  QLocalSocket client;
  client.connectToServer(runtime);
  if (client.waitForConnected(150)) {
    client.write(cmd.toUtf8().toBase64() + "\n");
    client.waitForBytesWritten(500);
    if (cmd.startsWith("-rc ")) {
      QByteArray response;
      while (client.state() != QLocalSocket::UnconnectedState) {
        if (!client.bytesAvailable() && !client.waitForReadyRead(8000))
          break;
        response += client.readAll();
        if (response.endsWith('\n'))
          break;
      }
      response += client.readAll();
      if (response.isEmpty())
        return 2;
      fwrite(response.data(), 1, response.size(), stdout);
      return response.startsWith("R-4") || response.startsWith("R-5") ? 3 : 0;
    }
    client.waitForReadyRead(1500);
    return 0;
  }
  if (cmd.startsWith("-rc ")) {
    puts("R-503");
    return 3;
  }
  if (cmd == "quit" || cmd == "stop")
    return 0;
  QLockFile lock(runtime + ".lock");
  if (!lock.tryLock(500))
    return 1;
  QApplication app(argc, argv);
  app.setOrganizationName("SoundpadNative");
  app.setApplicationName("SoundpadNative");
  app.setApplicationDisplayName("Pulswyn");
  app.setDesktopFileName("soundpad-native");
  app.setQuitOnLastWindowClosed(false);
  Language language;
  language.apply();
  Design::install(app);
  QLocalServer server;
  QLocalServer::removeServer(runtime);
  server.setSocketOptions(QLocalServer::UserAccessOption);
  if (!server.listen(runtime))
    return 2;
  QLocalServer rc;
  QLocalServer::removeServer(runtime + ".rc");
  rc.setSocketOptions(QLocalServer::UserAccessOption);
  rc.listen(runtime + ".rc");
  constexpr int switchLanguage = 41;
  int result;
  do {
    Window win;
    win.reloadLanguage = [&] { app.exit(switchLanguage); };
    QObject::connect(&rc, &QLocalServer::newConnection, &win, [&] {
      while (auto c = rc.nextPendingConnection())
        win.serve(c, true);
    });
    QObject::connect(&server, &QLocalServer::newConnection, &win, [&] {
      while (auto c = server.nextPendingConnection())
        win.serve(c, false);
    });
    if (cmd != "hidden" &&
        !(cmd == "show" && win.s.value("startMin").toBool() &&
          QSystemTrayIcon::isSystemTrayAvailable()))
      win.show();
    if (args.isEmpty() && win.isVisible())
      Motion::launch(&win, win.s);
    if (cmd != "show")
      win.command(cmd);
    result = app.exec();
    if (result == switchLanguage) {
      args = {"show"};
      cmd = "show";
      language.apply();
    }
  } while (result == switchLanguage);
  return result;
}
