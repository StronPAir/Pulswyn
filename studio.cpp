#include "studio.h"
#include "design.h"
#include "translations/i18n.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QtWidgets>
#include <cmath>
namespace {
using Add = std::function<void(QString)>;
constexpr int Rate = 48000, Bps = 4 * Rate;
QStringList format = {"-f", "s16le", "-ar", "48000", "-ac", "2"};
QString stamp(qint64 bytes) {
  double sec = bytes / double(Bps);
  return QString("%1:%2").arg(int(sec / 60)).arg(fmod(sec, 60), 6, 'f', 3, '0');
}
struct Clip {
  QByteArray raw;
  QList<int> peaks;
  QString error, attributes;
  QSet<int> marks;
  void analyze() {
    constexpr int block = 192;
    for (qsizetype i = 0; i < raw.size(); i += block) {
      int peak = 0;
      for (auto j = i; j + 1 < qMin(raw.size(), i + block); j += 2)
        peak = qMax(peak,
                    qAbs(int(qFromLittleEndian<qint16>(raw.constData() + j))));
      peaks.append(peak);
    }
  }
};
Clip renderClip(QString path, QByteArray raw, int a, int b, QString filter) {
  Clip c;
  if (filter == "cut")
    c.raw = raw.mid(a, b - a);
  else if (filter == "erase") {
    raw.remove(a, b - a);
    c.raw = raw;
  } else {
    QProcess p;
    QStringList args = {"-nostdin", "-loglevel", "error", "-protocol_whitelist",
                        "file,pipe"};
    if (!path.isEmpty())
      args << "-i" << path;
    else {
      if (filter == "normalize") {
        int peak = 1;
        for (int i = a; i < b; i += 2)
          peak = qMax(
              peak, qAbs(int(qFromLittleEndian<qint16>(raw.constData() + i))));
        filter = "volume=" + QString::number(29500. / peak);
      }
      args << format << "-i" << "pipe:0" << "-af" << filter;
    }
    args << "-map" << "0:a:0" << format << "-fs" << "268435456" << "pipe:1";
    p.start("ffmpeg", args);
    if (path.isEmpty())
      p.write(raw.constData() + a, b - a);
    p.closeWriteChannel();
    if (!p.waitForFinished(-1) || p.exitCode() != 0) {
      c.error = L("Не удалось обработать звук. ") +
                QString::fromUtf8(p.readAllStandardError()).left(500);
      return c;
    }
    c.raw = p.readAllStandardOutput();
    if (c.raw.size() >= 268435456) {
      c.error = L("Слишком длинная запись для редактора (до 23 минут).");
      return c;
    }
    if (path.isEmpty()) {
      raw.replace(a, b - a, c.raw);
      c.raw = raw;
    }
  }
  if (!path.isEmpty() && !c.raw.isEmpty()) {
    QProcess probe;
    probe.start("ffprobe", {"-v", "error", "-protocol_whitelist", "file",
                            "-select_streams", "a:0", "-show_entries",
                            "stream=sample_rate,channels,codec_name", "-of",
                            "json", path});
    if (probe.waitForFinished(8000)) {
      auto m = QJsonDocument::fromJson(probe.readAllStandardOutput())["streams"]
                   .toArray()
                   .at(0)
                   .toObject();
      c.attributes =
          QString(L("Исходник   %1  ·  %2 Гц  ·  Каналов %3  ·  %4  ·  %5"))
              .arg(m["codec_name"].toString().toUpper(),
                   m["sample_rate"].toString(),
                   QString::number(m["channels"].toInt()), stamp(c.raw.size()),
                   QLocale().formattedDataSize(QFileInfo(path).size()));
    }
  }
  if (c.raw.isEmpty())
    c.error = L("Нет звуковых данных.");
  else
    c.analyze();
  if (!c.attributes.isEmpty()) {
    int peak = *std::max_element(c.peaks.cbegin(), c.peaks.cend());
    c.attributes += QString(L("  ·  Пик %1 дБ"))
                        .arg(20 * log10(qMax(1, peak) / 32768.), 0, 'f', 1);
  }
  return c;
}
struct Wave : QWidget {
  Clip clip;
  int a = 0, b = 0, start = 0, cursor = 0, playhead = -1;
  bool rulers = true;
  void moveTo(int pos, bool extend = false) {
    cursor = qBound(0, pos, int(clip.raw.size()));
    if (!extend)
      start = cursor;
    a = qMin(start, cursor);
    b = qMax(start, cursor);
    changed();
    update();
  }
  std::function<void()> changed;
  Wave() {
    setMinimumHeight(190);
    setCursor(Qt::CrossCursor);
    setMouseTracking(true);
    setToolTip(
        L("Ctrl + колесо — масштаб • Shift + щелчок — расширить выделение"));
  }
  int at(QMouseEvent *e) {
    return 4 * qBound(0,
                      int(e->position().x() / width() * (clip.raw.size() / 4)),
                      int(clip.raw.size() / 4));
  }
  void mousePressEvent(QMouseEvent *e) override {
    if (e->button() == Qt::LeftButton)
      moveTo(at(e), e->modifiers().testFlag(Qt::ShiftModifier));
  }
  std::function<void(int, int)> scaleAt;
  void wheelEvent(QWheelEvent *e) override {
    if (e->modifiers().testFlag(Qt::ControlModifier) && e->angleDelta().y()) {
      scaleAt(e->position().x(), e->angleDelta().y());
      e->accept();
    } else
      e->ignore();
  }
  void mouseMoveEvent(QMouseEvent *e) override {
    if (e->buttons() & Qt::LeftButton)
      moveTo(at(e), true);
    else
      QToolTip::showText(e->globalPosition().toPoint(), stamp(at(e)), this);
  }
  void mouseReleaseEvent(QMouseEvent *e) override {
    if (e->button() == Qt::LeftButton)
      moveTo(at(e), true);
  }
  void paintEvent(QPaintEvent *e) override {
    QPainter p(this);
    p.fillRect(rect(), QColor("#101218"));
    if (clip.peaks.isEmpty())
      return;
    double n = clip.raw.size();
    int h = height() / 2;
    p.fillRect(QRectF(double(a) * width() / n, 0, double(b - a) * width() / n,
                      height()),
               QColor::fromRgbF(Design::secondary.redF(),
                                Design::secondary.greenF(),
                                Design::secondary.blueF(), .28));
    p.setPen(QColor("#252b37"));
    for (int y = 1; y < 6; ++y)
      p.drawLine(0, y * height() / 6, width(), y * height() / 6);
    for (int x = 100 * (e->rect().left() / 100); x <= e->rect().right();
         x += 100)
      p.drawLine(x, 0, x, height());
    QLinearGradient signal(0, 0, 0, height());
    signal.setColorAt(0, Design::secondary);
    signal.setColorAt(.5, Design::primary);
    signal.setColorAt(1, QColor("#718adc"));
    p.setPen(QPen(QBrush(signal), 1));
    double step = double(clip.peaks.size()) / width();
    for (int x = e->rect().left(); x <= e->rect().right(); ++x) {
      int peak = 0;
      for (int i = int(x * step);
           i < qMin(int(clip.peaks.size()), int(ceil((x + 1) * step))); i++)
        peak = qMax(peak, clip.peaks[i]);
      int y = qMax(1, (h - 24) * peak / 32768);
      p.drawLine(x, h - y, x, h + y);
    }

    if (rulers) {
      p.setPen(QColor("#bbc6e3"));
      p.fillRect(e->rect().intersected(QRect(0, 0, width(), 22)),
                 QColor("#191d2b"));
      for (int x = 100 * (e->rect().left() / 100); x <= e->rect().right();
           x += 100)
        p.drawText(x + 3, 16, stamp(n * x / width()));
    }
    auto line = [&](int pos, QColor color) {
      p.setPen(color);
      int x = qMin(width() - 1, int(double(pos) * width() / n));
      p.drawLine(x, 0, x, height());
    };
    for (int pos : clip.marks) {
      line(pos, QColor("#ffb454"));
      int x = qRound(double(pos) * width() / n);
      p.setBrush(QColor("#ffb454"));
      p.drawPolygon(QPolygon{{x - 4, 0}, {x + 4, 0}, {x, 8}});
    }
    if (a != b) {
      line(a, Design::secondary);
      line(b, Design::secondary);
    }
    line(cursor, Qt::white);
    if (playhead >= 0)
      line(playhead, Design::primary);
  }
};
struct Editor : QDialog {
  Wave *wave = new Wave;
  QScrollArea *area = new QScrollArea;
  QLabel *info = new QLabel;
  QPushButton *undo, *redo, *preview;
  QList<Clip> past, future;
  QProcess player;
  QFutureWatcher<Clip> watcher;
  QString source;
  Add add;
  int zoom = 1, playStart = 0, playEnd = 0;
  bool dirty = false;
  QElapsedTimer clock;
  QTimer tick;
  QLabel *attrs = new QLabel;
  QCheckBox *loop = new QCheckBox(L("Повтор"));
  QCheckBox *scroll = new QCheckBox(L("Прокрутка"));
  ~Editor() override {
    player.disconnect(this);
    if (player.state() != QProcess::NotRunning) {
      player.kill();
      player.waitForFinished(500);
    }
  }
  void follow(int pos) {
    area->ensureVisible(int(double(pos) * wave->width() /
                            qMax<qsizetype>(1, wave->clip.raw.size())),
                        5, 40, 0);
  }
  void playRange(bool all) {
    if (player.state() != QProcess::NotRunning) {
      player.kill();
      return;
    }
    playStart = all || wave->a == wave->b ? 0 : wave->a;
    playEnd = all || wave->a == wave->b ? int(wave->clip.raw.size()) : wave->b;
    player.start("pw-cat", {"-p", "--raw", "--format", "s16", "--rate", "48000",
                            "--channels", "2", "--latency", "30ms", "-"});
    player.write(wave->clip.raw.constData() + playStart, playEnd - playStart);
    player.closeWriteChannel();
    preview->setIcon(Design::glyph("stop"));
    preview->setText(L("Стоп"));
  }
  void reject() override {
    if (!isEnabled())
      return;
    if (dirty && QMessageBox::question(this, L("Редактор"),
                                       L("Закрыть без сохранения изменений?"),
                                       QMessageBox::Yes | QMessageBox::No,
                                       QMessageBox::No) != QMessageBox::Yes)
      return;
    QDialog::reject();
  }
  void sizeWave() {
    wave->resize(zoom * area->viewport()->width(), area->viewport()->height());
  }
  void resizeEvent(QResizeEvent *e) override {
    QDialog::resizeEvent(e);
    QTimer::singleShot(0, this, [this] { sizeWave(); });
  }
  void refresh() {
    info->setText((wave->a == wave->b
                       ? stamp(wave->cursor)
                       : stamp(wave->a) + " — " + stamp(wave->b)) +
                  "   /   " + stamp(wave->clip.raw.size()));
    undo->setEnabled(!past.isEmpty());
    redo->setEnabled(!future.isEmpty());
  }
  void showClip(Clip c) {
    player.kill();
    wave->clip = std::move(c);
    wave->cursor = wave->start = wave->a = wave->b = 0;
    if (!wave->clip.attributes.isEmpty())
      attrs->setText(wave->clip.attributes);
    if (!past.isEmpty() || !future.isEmpty())
      dirty = true;
    wave->update();
    refresh();
  }
  void apply(QString filter) {
    player.kill();
    int a = wave->a, b = wave->b;
    if (a == b) {
      a = 0;
      b = wave->clip.raw.size();
    }
    if (filter == "erase" && b - a == wave->clip.raw.size()) {
      QMessageBox::information(this, L("Выделение"),
                               L("Выделите часть звука мышью."));
      return;
    }
    setEnabled(false);
    info->setText(L("Обработка…"));
    watcher.setFuture(
        QtConcurrent::run([path = filter.isEmpty() ? source : QString(),
                           clip = wave->clip, a, b, filter] {
          auto c = renderClip(path, clip.raw, a, b, filter);
          if (!clip.raw.isEmpty()) {
            int diff = int(c.raw.size() - clip.raw.size());
            for (int pos : clip.marks) {
              if (filter == "cut") {
                if (pos >= a && pos <= b)
                  c.marks.insert(pos - a);
              } else if (pos <= a)
                c.marks.insert(pos);
              else if (pos >= b)
                c.marks.insert(pos + diff);
              else if (filter != "erase")
                c.marks.insert(a + 4 * int(double(pos - a) * (b - a + diff) /
                                           (b - a) / 4));
            }
          }
          return c;
        }));
  }

  void save(bool replace = false) {
    QStringList formats = {"wav", "mp3", "m4a", "flac", "ogg", "opus", "aac"};
    QString name = source, backup;
    QString ext = QFileInfo(name).suffix().toLower();
    if (replace) {
      if (!formats.contains(ext) || QFileInfo(name).isSymLink()) {
        QMessageBox::warning(this, L("Оригинал"),
                             L("Для видео, ссылок и других форматов сохраните "
                               "отдельную копию."));
        return;
      }
      backup = name + "." +
               QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz") +
               ".bak";
      if (QMessageBox::warning(
              this, L("Замена оригинала"),
              L("Заменить файл ") + name +
                  L("? Будет сохранена только звуковая дорожка ") +
                  L("без тегов. Резервная копия: ") + backup,
              QMessageBox::Yes | QMessageBox::Cancel,
              QMessageBox::Cancel) != QMessageBox::Yes)
        return;
    } else {
      QStringList filters;
      QString pref = QSettings().value("record/format", "wav").toString();
      if (formats.contains(pref)) {
        formats.removeOne(pref);
        formats.prepend(pref);
      }
      for (auto f : formats)
        filters << f.toUpper() + " (*." + f + ")";
      QString selected = filters.first();
      name = QFileDialog::getSaveFileName(
          this, L("Сохранить копию"),
          QFileInfo(source).absolutePath() + "/" +
              QFileInfo(source).completeBaseName() + L(" — монтаж"),
          filters.join(";;"), &selected);
      if (name.isEmpty())
        return;
      ext = QFileInfo(name).suffix().toLower();
      if (!formats.contains(ext)) {
        ext = selected.section(" ", 0, 0).toLower();
        name += "." + ext;
      }
      if (QFileInfo::exists(name)) {
        QMessageBox::warning(this, L("Копия"), L("Укажите новое имя файла."));
        return;
      }
    }
    auto data = wave->clip.raw;
    auto job = new QFutureWatcher<bool>(this);
    setEnabled(false);
    info->setText(L("Сохранение…"));
    connect(job, &QFutureWatcher<bool>::finished, this,
            [this, job, name, replace] {
              setEnabled(true);
              refresh();
              if (job->result()) {
                dirty = false;
                add(name);
                info->setText(replace ? L("Оригинал заменён")
                                      : L("Копия сохранена"));
              } else
                QMessageBox::warning(this, L("Ошибка"),
                                     L("Файл не сохранён. Проверьте права "
                                       "доступа и свободное место."));
              job->deleteLater();
            });
    job->setFuture(QtConcurrent::run([data, name, ext, backup, replace] {
      QTemporaryDir tmp(QFileInfo(name).absolutePath() + "/.spn-XXXXXX");
      if (!tmp.isValid())
        return false;
      auto target = tmp.filePath("export." + ext);
      if (ext == "wav") {
        QFile f(target);
        if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly))
          return false;
        QDataStream s(&f);
        s.setByteOrder(QDataStream::LittleEndian);
        f.write("RIFF");
        s << quint32(data.size() + 36);
        f.write("WAVEfmt ");
        s << quint32(16) << quint16(1) << quint16(2) << quint32(Rate)
          << quint32(Bps) << quint16(4) << quint16(16);
        f.write("data");
        s << quint32(data.size());
        if (s.status() != QDataStream::Ok || f.write(data) != data.size() ||
            !f.flush())
          return false;
      } else {
        QProcess enc;
        QStringList args = {"-v", "error", "-nostdin", "-n"};
        args << format << "-i" << "pipe:0";
        if (ext != "flac")
          args << "-b:a" << "192k";
        enc.start("ffmpeg", args << target);
        enc.write(data);
        enc.closeWriteChannel();
        if (!enc.waitForFinished(-1) || enc.exitCode() ||
            enc.exitStatus() != QProcess::NormalExit ||
            QFileInfo(target).size() < 1)
          return false;
      }
      if (!replace)
        return QFile::rename(target, name);
      if (!QFile::copy(name, backup))
        return false;
      QFile in(target);
      QSaveFile out(name);
      if (!in.open(QIODevice::ReadOnly) || !out.open(QIODevice::WriteOnly))
        return false;
      while (!in.atEnd()) {
        auto b = in.read(65536);
        if (b.isEmpty() || out.write(b) != b.size())
          return false;
      }
      return out.commit();
    }));
  }
  Editor(QWidget *parent, QString path, Add cb)
      : QDialog(parent), source(path), add(cb) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(L("Редактор  ·  ") + QFileInfo(path).fileName());
    resize(920, 535);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);
    info->setObjectName("clock");
    attrs->setObjectName("meta");
    auto row = new QHBoxLayout;
    layout->addLayout(row);
    auto button = [&](QString title, auto fn) {
      auto p = new QPushButton(title);
      p->setAutoDefault(false);
      connect(p, &QPushButton::clicked, this, fn);
      row->addWidget(p);
      return p;
    };
    auto titleLabel = Design::heading(QFileInfo(path).fileName());
    titleLabel->setMinimumWidth(80);
    row->addWidget(titleLabel, 1);
    undo = button(L("Отменить"), [this] {
      future << wave->clip;
      showClip(past.takeLast());
    });
    redo = button(L("Вернуть"), [this] {
      past << wave->clip;
      showClip(future.takeLast());
    });
    undo->setShortcut(QKeySequence::Undo);
    redo->setShortcut(QKeySequence::Redo);
    undo->setIcon(Design::glyph("undo"));
    redo->setIcon(Design::glyph("redo"));
    row->addSpacing(12);
    row->addWidget(info);
    button("−", [this] {
      zoom = qMax(1, zoom / 2);
      sizeWave();
    });
    button("+", [this] {
      zoom = qMin(64, zoom * 2);
      sizeWave();
    });
    wave->scaleAt = [this](int x, int delta) {
      auto bar = area->horizontalScrollBar();
      int offset = x - bar->value();
      double anchor = double(x) / wave->width();
      zoom = delta > 0 ? qMin(64, zoom * 2) : qMax(1, zoom / 2);
      sizeWave();
      bar->setValue(qRound(anchor * wave->width()) - offset);
    };
    wave->changed = [this] { refresh(); };
    area->setWidget(wave);
    area->setMinimumHeight(215);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(area, 1);
    layout->addWidget(new QLabel(L("Выделите фрагмент мышью. Без выделения ") +
                                 L("изменения применяются ко всему звуку.")));
    row = new QHBoxLayout;
    layout->addLayout(row);
    button(L("Обрезать"), [this] {
      apply("cut");
    })->setIcon(Design::glyph("cut"));
    button(L("Удалить фрагмент"), [this] { apply("erase"); });
    button(L("Появление"), [this] {
      apply("afade=t=in:ns=" +
            QString::number(
                qMax(1, int((wave->a == wave->b ? wave->clip.raw.size()
                                                : wave->b - wave->a) /
                            4))));
    });
    button(L("Затухание"), [this] {
      apply("afade=t=out:ns=" +
            QString::number(
                qMax(1, int((wave->a == wave->b ? wave->clip.raw.size()
                                                : wave->b - wave->a) /
                            4))));
    });
    button(L("Нормализация"), [this] { apply("normalize"); });
    row = new QHBoxLayout;
    layout->addLayout(row);
    for (auto title : {QString(L("Громкость")), QString(L("Скорость")),
                       QString(L("Высота тона"))})
      button(title, [this, title] {
        bool ok = false;
        bool speed = title == L("Скорость"), pitch = title == L("Высота тона");
        double v = QInputDialog::getDouble(this, title,
                                           speed   ? L("Множитель")
                                           : pitch ? L("Полутоны")
                                                   : L("Изменение в дБ"),
                                           speed ? 1 : 0,
                                           speed   ? 0.5
                                           : pitch ? -12
                                                   : -40,
                                           speed   ? 2
                                           : pitch ? 12
                                                   : 20,
                                           2, &ok);
        if (ok)
          apply(speed   ? "rubberband=tempo=" + QString::number(v)
                : pitch ? "rubberband=pitch=" + QString::number(pow(2, v / 12))
                        : "volume=" + QString::number(v) + "dB");
      });
    row->addStretch();

    preview = button(L("Прослушать"), [this] { playRange(false); });
    connect(&player, &QProcess::started, this, [this] {
      clock.restart();
      tick.start(33);
    });
    connect(&tick, &QTimer::timeout, this, [this] {
      wave->playhead =
          qMin<qint64>(playEnd, playStart + clock.elapsed() * Bps / 1000);
      if (scroll->isChecked())
        follow(wave->playhead);
      wave->update();
    });
    connect(&player, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status) {
              tick.stop();
              wave->playhead = -1;
              wave->update();
              preview->setIcon(Design::glyph("play"));
              preview->setText(L("Прослушать"));
              if (!code && status == QProcess::NormalExit &&
                  loop->isChecked() && isEnabled())
                playRange(playStart == 0 && playEnd == wave->clip.raw.size());
            });
    connect(&player, &QProcess::errorOccurred, this, [this](auto error) {
      if (error == QProcess::FailedToStart)
        preview->setText(L("Ошибка pw-cat"));
    });
    auto saveButton = button(L("Сохранить копию"), [this] { save(); });
    saveButton->setIcon(Design::glyph("save"));
    preview->setObjectName("primary");
    preview->setIcon(Design::glyph("play"));
    connect(&watcher, &QFutureWatcher<Clip>::finished, this, [this] {
      setEnabled(true);
      auto c = watcher.result();
      if (!c.error.isEmpty()) {
        QMessageBox::warning(this, L("Редактор"), c.error);
        if (wave->clip.raw.isEmpty())
          close();
        else
          refresh();
        return;
      }
      if (!wave->clip.raw.isEmpty())
        past << wave->clip;
      future.clear();
      qint64 bytes = 0;
      for (auto &item : past)
        bytes += item.raw.size();
      while (past.size() > 1 && (past.size() > 32 || bytes > 128 * 1024 * 1024))
        bytes -= past.takeFirst().raw.size();
      showClip(c);
    });

    auto bar = new QMenuBar;
    layout->setMenuBar(bar);
    auto file = bar->addMenu(L("Файл")), edit = bar->addMenu(L("Правка")),
         fx = bar->addMenu(L("Эффекты")), marks = bar->addMenu(L("Маркеры")),
         view = bar->addMenu(L("Вид"));
    auto action = [this](QMenu *m, QString label, QString key, auto fn) {
      QAction *a = m->addAction(label);
      if (!key.isEmpty())
        a->setShortcut(QKeySequence(key));
      connect(a, &QAction::triggered, this, fn);
      return a;
    };
    action(file, L("Сохранить копию…"), "Ctrl+S", [this] { save(); });
    action(file, L("Заменить оригинал…"), "Ctrl+Shift+S",
           [this] { save(true); });
    action(file, L("Закрыть"), "Ctrl+W", [this] { reject(); });
    action(edit, L("Выделить всё"), "Ctrl+A", [this] {
      wave->moveTo(0);
      wave->moveTo(wave->clip.raw.size(), true);
    });
    action(edit, L("Снять выделение"), "Ctrl+D",
           [this] { wave->moveTo(wave->cursor); });
    action(edit, L("Обрезать"), "Ctrl+T", [this] { apply("cut"); });
    action(edit, L("Удалить фрагмент"), "Del", [this] { apply("erase"); });
    action(edit, L("Воспроизвести выделенное / стоп"), "Space",
           [this] { playRange(false); });
    action(edit, L("С начала / стоп"), "Ctrl+Space",
           [this] { playRange(true); });
    action(edit, L("Остановить"), "S", [this] { player.kill(); });
    for (QString key : {"Left", "Right", "Home", "End"})
      for (bool extend : {false, true}) {
        new QShortcut(
            QKeySequence((extend ? QString("Shift+") : QString()) + key), this,
            [this, key, extend] {
              int step = qMax(4, 4 * int(double(wave->clip.raw.size()) /
                                         wave->width() / 4));
              int pos = key == "Home" ? 0
                        : key == "End"
                            ? int(wave->clip.raw.size())
                            : wave->cursor + (key == "Left" ? -step : step);
              wave->moveTo(pos, extend);
              follow(wave->cursor);
            });
      }
    action(fx, L("Реверс"), "Ctrl+R", [this] { apply("areverse"); });
    action(fx, L("Заглушить"), "Ctrl+M", [this] { apply("volume=0"); });
    action(fx, L("Убрать тишину по краям"), "", [this] {
      QString trim = "silenceremove=start_periods=1:start_duration=0.01:start_"
                     "threshold=-48dB:start_silence=0.02";
      apply(trim + ",areverse," + trim + ",areverse");
    });
    action(fx, L("Моно"), "",
           [this] { apply("pan=stereo|c0=0.5*c0+0.5*c1|c1=0.5*c0+0.5*c1"); });
    action(fx, L("Эхо"), "",
           [this] { apply("aecho=0.75:0.80:160|320:0.35|0.20"); });
    action(fx, L("Компрессор"), "", [this] {
      apply(
          "acompressor=threshold=0.125:ratio=4:attack=10:release=100:makeup=2");
    });
    action(fx, L("Усилить бас"), "",
           [this] { apply("bass=g=5,alimiter=limit=0.95"); });
    action(marks, L("Поставить / удалить"), "M", [this] {
      auto &m = wave->clip.marks;
      if (!m.remove(wave->cursor))
        m.insert(wave->cursor);
      wave->update();
    });
    for (bool next : {false, true})
      action(marks, next ? L("Следующий") : L("Предыдущий"),
             next ? "F3" : "Shift+F3", [this, next] {
               auto m = wave->clip.marks.values();
               if (m.empty())
                 return;
               std::sort(m.begin(), m.end());
               int pos;
               if (next) {
                 auto it = std::upper_bound(m.begin(), m.end(), wave->cursor);
                 pos = it == m.end() ? m.first() : *it;
               } else {
                 auto it = std::lower_bound(m.begin(), m.end(), wave->cursor);
                 pos = it == m.begin() ? m.last() : *--it;
               }
               wave->moveTo(pos);
               follow(pos);
             });
    action(marks, L("Очистить все"), "", [this] {
      wave->clip.marks.clear();
      wave->update();
    });
    auto options = new QWidget;
    auto optionsLayout = new QHBoxLayout(options);
    optionsLayout->setContentsMargins(0, 0, 0, 0);
    optionsLayout->addWidget(loop);
    optionsLayout->addWidget(scroll);
    optionsLayout->addStretch();
    auto rulers = new QCheckBox(L("Шкала времени"));
    optionsLayout->addWidget(rulers);
    layout->addWidget(options);
    layout->addWidget(attrs);
    for (auto pair : {qMakePair(scroll, QString("editor/scroll")),
                      qMakePair(rulers, QString("editor/rulers"))}) {
      pair.first->setChecked(QSettings().value(pair.second, true).toBool());
      connect(pair.first, &QCheckBox::toggled, this,
              [this, pair, rulers](bool checked) {
                QSettings().setValue(pair.second, checked);
                wave->rulers = rulers->isChecked();
                wave->update();
              });
    }
    wave->rulers = rulers->isChecked();
    action(view, L("Показать / скрыть параметры"), "F4", [this, options] {
      options->setVisible(!options->isVisible());
      attrs->setVisible(options->isVisible());
    });
    action(view, L("Приблизить"), "Ctrl++", [this] {
      zoom = qMin(64, zoom * 2);
      sizeWave();
      follow(wave->cursor);
    });
    action(view, L("Отдалить"), "Ctrl+-", [this] {
      zoom = qMax(1, zoom / 2);
      sizeWave();
      follow(wave->cursor);
    });
    action(view, L("Весь файл"), "Ctrl+0", [this] {
      zoom = 1;
      sizeWave();
    });
    apply({});
  }
};
QJsonArray graph() {
  QProcess p;
  p.start("pw-dump", QStringList{});
  if (!p.waitForFinished(3000))
    return {};
  return QJsonDocument::fromJson(p.readAllStandardOutput()).array();
}
QJsonObject props(QJsonValue v) { return v["info"]["props"].toObject(); }
QString serial(QJsonObject p) {
  return p["object.serial"].toVariant().toString();
}
bool linkApp(QString target, QString name) {
  auto list = graph();
  int from = -1, to = -1;
  for (QJsonValue v : list) {
    auto p = props(v);
    if (serial(p) == target)
      from = v["id"].toInt();
    if (p["node.name"].toString() == name)
      to = v["id"].toInt();
  }
  if (from < 0 || to < 0)
    return false;
  QMap<QString, QString> out, in;
  for (QJsonValue v : list) {
    auto p = props(v);
    QString ch = p["audio.channel"].toString(),
            port = QString::number(v["id"].toInt());
    if (p["node.id"].toInt() == from && p["port.direction"].toString() == "out")
      out[ch] = port;
    if (p["node.id"].toInt() == to && p["port.direction"].toString() == "in")
      in[ch] = port;
  }
  if (out.empty() || in.empty())
    return false;
  for (auto i = in.begin(); i != in.end(); ++i)
    if (QProcess::execute("pw-link",
                          {out.value(i.key(), out.first()), i.value()}) != 0)
      return false;
  return true;
}
struct Recorder : QDialog {
  Add add;
  QComboBox *sources = new QComboBox;
  QProgressBar *meter = new QProgressBar;
  QLabel *timer = new QLabel("0:00.000");
  QPushButton *start = new QPushButton(L("Записать")),
              *hold = new QPushButton(L("Пауза")),
              *reload = new QPushButton(L("Обновить"));
  QCheckBox *edit = new QCheckBox(L("Открыть в редакторе"));
  QProcess capture;
  QFile file;
  QString node;
  bool failed = false;
  QSpinBox *gain = new QSpinBox;
  qint64 maxBytes = 0;
  bool processing = false;

  int pending = 0;
  bool hot = false;
  QProcess cue;
  void notify(bool begin) {
    if (!hot || !QSettings().value("record/notify", true).toBool())
      return;
    if (QStandardPaths::findExecutable("notify-send").isEmpty() ||
        QApplication::platformName() == "offscreen")
      return;
    QProcess::startDetached(
        "notify-send", {"-t", "2000", "Pulswyn",
                        begin ? L("Началась запись • ") + sources->currentText()
                              : L("Запись остановлена")});
  }
  ~Recorder() override {
    cue.disconnect(this);
    capture.disconnect(this);
    for (auto proc : {&capture, &cue})
      if (proc->state() != QProcess::NotRunning) {
        proc->kill();
        proc->waitForFinished(500);
      }
    // Finalize a valid WAV on application shutdown even if the dialog was not
    // explicitly closed.
    if (file.isOpen()) {
      read();
      auto size = (file.size() - 44) / 4 * 4;
      auto path = file.fileName();
      file.resize(size + 44);
      file.seek(0);
      QDataStream out(&file);
      out.setByteOrder(QDataStream::LittleEndian);
      file.write("RIFF");
      out << quint32(size + 36);
      file.write("WAVEfmt ");
      out << quint32(16) << quint16(1) << quint16(2) << quint32(Rate)
          << quint32(Bps) << quint16(4) << quint16(16);
      file.write("data");
      out << quint32(size);
      file.close();
      if (size <= 0)
        QFile::remove(path);
    }
  }
  void trigger(int mode) {
    if (processing)
      return;
    if (file.isOpen()) {
      capture.kill();
      return;
    }
    if (pending) {
      pending = 0;
      cue.kill();
      timer->setText(L("Запись отменена"));
      return;
    }
    pending = mode;
    hot = true;
    if (reload->isEnabled() && mode != 1)
      scan();
    else if (reload->isEnabled())
      ready();
  }
  void ready() {
    if (!pending)
      return;
    if (pending != 1) {
      QString type = pending == 2 ? L("Вход") : L("Система");
      int index = -1;
      QString wanted =
          QSettings().value(pending == 2 ? "source" : "sink").toString();
      if (wanted.isEmpty())
        wanted = pending == 2 ? defaultInput : defaultOutput;
      for (int i = 0; i < sources->count(); i++) {
        auto item = sources->itemText(i);
        if (item.startsWith(type) && !wanted.isEmpty() &&
            sources->itemData(i, Qt::UserRole + 1).toString() == wanted) {
          index = i;
          break;
        }
      }
      if (index < 0) {
        pending = 0;
        hot = false;
        timer->setText(L("Устройство недоступно. Выберите источник вручную."));
        return;
      }
      sources->setCurrentIndex(index);
    }
    if (!start->isEnabled()) {
      pending = 0;
      hot = false;
      timer->setText(L("Источник недоступен"));
      return;
    }
    QString sound = QSettings().value("record/cue").toString();
    if (!sound.isEmpty() && QFileInfo(sound).isFile() &&
        QApplication::platformName() != "offscreen") {
      timer->setText(L("Сигнал перед записью…"));
      sources->setEnabled(false);
      reload->setEnabled(false);
      cue.start("pw-play", {sound});
      return;
    }
    pending = 0;
    begin();
  }
  void endCue() {
    sources->setEnabled(true);
    reload->setEnabled(true);
    if (pending) {
      pending = 0;
      begin();
    }
  }
  void publish(QString path) {
    processing = false;
    setEnabled(true);
    add(path);
    if (edit->isChecked())
      editSound(parentWidget(), path, add);
  }
  QString defaultInput, defaultOutput;
  void scan() {
    sources->clear();
    start->setEnabled(false);
    reload->setEnabled(false);
    auto w = new QFutureWatcher<QJsonArray>(this);
    connect(w, &QFutureWatcher<QJsonArray>::finished, this, [this, w] {
      defaultInput.clear();
      defaultOutput.clear();
      for (QJsonValue v : w->result()) {
        if (v["props"]["metadata.name"] != "default")
          continue;
        for (QJsonValue entry : v["metadata"].toArray()) {
          auto val = entry["value"]["name"].toString();
          if (entry["key"] == "default.audio.source")
            defaultInput = val;
          if (entry["key"] == "default.audio.sink")
            defaultOutput = val;
        }
      }
      for (auto v : w->result()) {
        auto p = props(v);
        QString kind = p["media.class"].toString(),
                name = p["node.description"].toString(
                    p["application.name"].toString(p["node.name"].toString()));
        QString prefix;
        if (kind.startsWith("Audio/Source"))
          prefix = L("Вход");
        else if (kind.startsWith("Audio/Sink"))
          prefix = L("Система");
        else if (kind == "Stream/Output/Audio")
          prefix = L("Приложение");
        else
          continue;
        sources->addItem(prefix + "  ·  " + name + "  #" + serial(p),
                         serial(p));
        sources->setItemData(sources->count() - 1, p["node.name"].toString(),
                             Qt::UserRole + 1);
        if (kind == "Audio/Source" &&
            p["node.name"].toString() ==
                QSettings().value("source", defaultInput).toString())
          sources->setCurrentIndex(sources->count() - 1);
      }
      reload->setEnabled(true);
      start->setEnabled(sources->count() > 0);
      ready();
      w->deleteLater();
    });
    w->setFuture(QtConcurrent::run(graph));
  }
  void read() {
    auto bytes = capture.readAllStandardOutput();
    if (!file.isOpen() || hold->isChecked())
      return;
    if (maxBytes > 0)
      bytes.truncate(std::min<qint64>(
          bytes.size(), qMax<qint64>(0, maxBytes - (file.size() - 44))));
    if (gain->value() != 100)
      for (int i = 0; i + 1 < bytes.size(); i += 2) {
        int x = qFromLittleEndian<qint16>(bytes.constData() + i);
        qToLittleEndian<qint16>(qBound(-32768, x * gain->value() / 100, 32767),
                                bytes.data() + i);
      }
    if (file.write(bytes) != bytes.size()) {
      failed = true;
      capture.kill();
      return;
    }
    int peak = 0;
    for (int i = 0; i + 1 < bytes.size(); i += 2)
      peak = qMax(peak,
                  qAbs(int(qFromLittleEndian<qint16>(bytes.constData() + i))));
    meter->setValue(qMax(peak * 100 / 32768, meter->value() - 3));
    timer->setText(stamp(file.size() - 44));
    if ((maxBytes > 0 && file.size() - 44 >= maxBytes) ||
        file.size() > 4000000000LL)
      capture.terminate();
  }
  void finish() {
    if (!file.isOpen())
      return;
    read();
    auto path = file.fileName();
    auto n = (file.size() - 44) / 4 * 4;
    file.resize(n + 44);
    file.seek(0);
    QDataStream s(&file);
    s.setByteOrder(QDataStream::LittleEndian);
    file.write("RIFF");
    s << quint32(n + 36);
    file.write("WAVEfmt ");
    s << quint32(16) << quint16(1) << quint16(2) << quint32(Rate)
      << quint32(Bps) << quint16(4) << quint16(16);
    file.write("data");
    s << quint32(n);
    if (s.status() != QDataStream::Ok || !file.flush())
      failed = true;
    file.close();
    notify(false);
    hot = false;
    start->setText(L("Записать"));
    hold->setChecked(false);
    hold->setEnabled(false);
    reload->setEnabled(true);
    sources->setEnabled(true);
    meter->setValue(0);
    if (n <= 0)
      file.remove();
    if (n <= 0 || failed) {
      timer->setText(L("Ошибка записи. Проверьте источник и папку."));
      return;
    }
    auto ext = QSettings().value("record/format", "wav").toString();
    if (ext != "m4a" && ext != "mp3")
      ext = "wav";
    QStringList filters;
    if (QSettings().value("record/trim").toBool()) {
      const QString trim = "silenceremove=start_periods=1:start_duration=0.02:"
                           "start_threshold=-50dB:start_silence=0.03";
      filters << trim << "areverse" << trim << "areverse";
    }
    if (QSettings().value("record/norm").toBool())
      filters << "loudnorm=I=-18:TP=-1.5:LRA=11";
    if (ext == "wav" && filters.empty())
      return publish(path);
    if (n > 128 * 1024 * 1024 && filters.contains("areverse")) {
      timer->setText(
          L("Слишком длинная запись для обрезки тишины. Сохранён WAV."));
      return publish(path);
    }
    auto dest =
        path.chopped(4) + (ext == "wav" ? L(" — обработано.") : ".") + ext;
    if (QFileInfo::exists(dest))
      return publish(path);
    processing = true;
    setEnabled(false);
    timer->setText(L("Обработка записи…"));
    auto proc = new QProcess(this);
    auto finishEncoding = [this, proc, path, dest](bool ok) {
      if (!processing)
        return;
      proc->deleteLater();
      if (ok && QFileInfo(dest).size() > 1000) {
        QFile::remove(path);
        timer->setText(L("Готово • ") + QFileInfo(dest).fileName());
        publish(dest);
      } else {
        timer->setText(L("Ошибка обработки. Исходная запись сохранена в WAV."));
        publish(path);
      }
    };
    connect(proc, &QProcess::finished, this,
            [=](int code, QProcess::ExitStatus status) {
              finishEncoding(!code && status == QProcess::NormalExit);
            });
    connect(proc, &QProcess::errorOccurred, this,
            [=](QProcess::ProcessError e) {
              if (e == QProcess::FailedToStart)
                finishEncoding(false);
            });
    QStringList args = {"-v", "error", "-nostdin", "-n", "-i", path};
    if (!filters.isEmpty())
      args << "-af" << filters.join(",");
    if (ext != "wav")
      args << "-b:a" << "192k";
    args << "-ac" << "2" << "-ar" << "48000" << dest;
    proc->start("ffmpeg", args);
  }
  void begin() {
    QString dir = QSettings()
                      .value("record/path", QStandardPaths::writableLocation(
                                                QStandardPaths::MusicLocation) +
                                                "/Soundpad Native")
                      .toString();
    file.setFileName(
        dir + L("/Запись ") +
        QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss-zzz") +
        ".wav");
    if (dir.isEmpty() || !QDir().mkpath(dir) ||
        !file.open(QIODevice::NewOnly | QIODevice::WriteOnly)) {
      timer->setText(L("Не удалось создать файл"));
      return;
    }
    maxBytes = qint64(QSettings().value("record/seconds", 300).toInt()) * Bps;
    file.write(QByteArray(44, 0));
    failed = false;
    node = "soundpad_rec_" + QUuid::createUuid().toString(QUuid::Id128);
    bool app = sources->currentText().startsWith(L("Приложение"));
    QString target = sources->currentData().toString();
    QString settings = "{ node.name = " + node +
                       " node.dont-reconnect = true node.dont-fallback = true ";
    if (sources->currentText().startsWith(L("Система")))
      settings += " stream.capture.sink = true ";
    settings += " }";
    start->setText(L("Стоп и сохранить"));
    hold->setEnabled(true);
    reload->setEnabled(false);
    sources->setEnabled(false);
    timer->setText(L("Подключение…"));
    notify(true);
    capture.start("pw-cat",
                  {"-r", "--raw", "--format", "s16", "--rate", "48000",
                   "--channels", "2", "--latency", "30ms", "-P", settings,
                   "--target", app ? "0" : target, "-"});
    if (app)
      QTimer::singleShot(400, this, [this, target, id = node] {
        if (id != node || !file.isOpen())
          return;
        auto w = new QFutureWatcher<bool>(this);
        connect(w, &QFutureWatcher<bool>::finished, this, [this, w, id] {
          if (node == id && !w->result()) {
            failed = true;
            capture.kill();
          }
          w->deleteLater();
        });
        w->setFuture(QtConcurrent::run(linkApp, target, id));
      });
  }
  void reject() override {
    pending = 0;
    cue.kill();
    if (processing)
      return;
    if (file.isOpen()) {
      capture.kill();
      capture.waitForFinished(500);
      finish();
    }
    if (!processing)
      QDialog::reject();
  }
  Recorder(QWidget *parent, Add cb) : QDialog(parent), add(cb) {
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(L("Запись звука"));
    resize(565, 320);
    auto l = new QVBoxLayout(this);
    l->setContentsMargins(20, 18, 20, 18);
    l->setSpacing(12);
    l->addWidget(Design::heading(L("Запись звука")));
    start->setObjectName("record");
    start->setIcon(Design::glyph("mic"));
    hold->setIcon(Design::glyph("pause"));
    timer->setObjectName("clock");
    meter->setTextVisible(false);
    meter->setFixedHeight(8);
    auto top = new QHBoxLayout;
    l->addLayout(top);
    top->addWidget(sources, 1);
    top->addWidget(reload);
    sources->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    auto controls = new QHBoxLayout;
    controls->addWidget(new QLabel(L("Громкость записи")));
    gain->setRange(0, 300);
    gain->setSuffix(" %");
    gain->setValue(QSettings().value("record/gain", 100).toInt());
    connect(gain, &QSpinBox::valueChanged, this,
            [](int g) { QSettings().setValue("record/gain", g); });
    controls->addWidget(gain);
    controls->addStretch();
    controls->addWidget(timer);
    l->addLayout(controls);
    l->addWidget(meter);
    meter->setRange(0, 100);
    meter->setValue(0);

    l->addWidget(edit);
    auto preferences = new QPushButton(L("Параметры записи…"));
    l->addWidget(preferences);
    connect(preferences, &QPushButton::clicked, this, [this] {
      QDialog d(this);
      d.setWindowTitle(L("Параметры записи"));
      auto form = new QFormLayout(&d);
      form->setSpacing(11);
      form->addRow(Design::heading(L("Параметры записи")));
      QSettings s;
      QComboBox ext;
      ext.addItems({"wav", "mp3", "m4a"});
      ext.setCurrentText(s.value("record/format", "wav").toString());
      form->addRow(L("Формат"), &ext);
      QSpinBox limit;
      limit.setRange(0, 20000);
      limit.setValue(s.value("record/seconds", 300).toInt());
      limit.setSpecialValueText(L("Без таймера"));
      form->addRow(L("Лимит, сек."), &limit);
      QMap<QString, QCheckBox *> choices;
      auto option = [&](QString key, QString label, bool def = false) {
        auto c = new QCheckBox(label);
        choices[key] = c;
        c->setChecked(s.value("record/" + key, def).toBool());
        form->addRow(c);
      };
      option("first", L("В начало списка"));
      option("norm", L("Нормализация"));
      option("trim", L("Убрать тишину по краям"));
      option("notify", L("Уведомления при управлении клавишами"), true);
      QLineEdit sound(s.value("record/cue").toString());
      sound.setPlaceholderText(L("Без звукового сигнала"));
      QPushButton browse(L("Сигнал до записи…"));
      form->addRow(&browse, &sound);
      connect(&browse, &QPushButton::clicked, &d, [&] {
        auto path = QFileDialog::getOpenFileName(
            &d, L("Сигнал"), {}, L("Звук (*.wav *.flac *.ogg)"));
        if (!path.isEmpty())
          sound.setText(path);
      });
      QDialogButtonBox buttons(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
      form->addRow(&buttons);
      connect(&buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
      connect(&buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
      if (d.exec() != QDialog::Accepted)
        return;
      s.setValue("record/format", ext.currentText());
      s.setValue("record/seconds", limit.value());
      s.setValue("record/cue", sound.text());
      for (auto i = choices.begin(); i != choices.end(); ++i)
        s.setValue("record/" + i.key(), i.value()->isChecked());
    });
    connect(&cue, &QProcess::finished, this, [this] { endCue(); });
    connect(&cue, &QProcess::errorOccurred, this, [this](auto e) {
      if (e == QProcess::FailedToStart)
        endCue();
    });
    start->setShortcut(QKeySequence("Ctrl+R"));
    hold->setShortcut(QKeySequence("Ctrl+P"));
    start->setToolTip(L("Запись / стоп • Ctrl+R"));
    hold->setToolTip(L("Пауза / продолжить • Ctrl+P"));
    edit->setChecked(QSettings().value("record/edit", false).toBool());
    auto row = new QHBoxLayout;
    l->addLayout(row);
    row->addWidget(start);
    row->addWidget(hold);
    hold->setCheckable(true);
    hold->setEnabled(false);
    connect(reload, &QPushButton::clicked, this, [this] { scan(); });
    connect(hold, &QPushButton::toggled, this, [this](bool v) {
      hold->setText(v ? L("Продолжить") : L("Пауза"));
      meter->setValue(0);
    });
    connect(start, &QPushButton::clicked, this, [this] {
      if (pending) {
        pending = 0;
        cue.kill();
        timer->setText(L("Запись отменена"));
        return;
      }
      if (!file.isOpen()) {
        hot = false;
        begin();
      } else
        capture.kill();
    });
    connect(&capture, &QProcess::readyReadStandardOutput, this,
            [this] { read(); });
    connect(&capture, &QProcess::finished, this, [this] { finish(); });
    connect(&capture, &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError e) {
              if (e == QProcess::FailedToStart)
                finish();
            });
    scan();
  }
};
} // namespace
void editSound(QWidget *parent, QString path, Add add) {
  (new Editor(parent, path, add))->show();
}
QWidget *recordSound(QWidget *parent, Add add) {
  auto rec = new Recorder(parent, add);
  rec->show();
  return rec;
}

void recordAction(QWidget *widget, bool pause) {
  if (auto r = dynamic_cast<Recorder *>(widget)) {
    if (pause)
      r->hold->click();
    else
      r->trigger(r->reload->isEnabled() ? 1 : 2);
  }
}
void recordFrom(QWidget *widget, bool mic) {
  if (auto r = dynamic_cast<Recorder *>(widget))
    r->trigger(mic ? 2 : 3);
}
int recordingPeak(QWidget *widget) {
  auto r = dynamic_cast<Recorder *>(widget);
  return r && r->file.isOpen() ? r->meter->value() : -1;
}
int recordingPosition(QWidget *widget) {
  auto r = dynamic_cast<Recorder *>(widget);
  return r && r->file.isOpen() ? int((r->file.size() - 44) * 1000 / Bps) : -1;
}
void stopRecording(QWidget *widget) {
  if (auto r = dynamic_cast<Recorder *>(widget)) {
    if (r->pending) {
      r->pending = 0;
      r->cue.kill();
      r->timer->setText(L("Запись отменена"));
    }
    if (r->file.isOpen())
      r->capture.kill();
  }
}
