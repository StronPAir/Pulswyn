Integrations integrations;
int deferred = 0, generation = 0, lastMask = 0;
bool fromKeys = false, lastHot = false;
QTimer digitsTimeout;
QString digits, sequence;
QIcon categoryIcon(QString c) {
  QString file = s.value("categoryIcon/" + hashKey(c)).toString();
  return file.isEmpty() ? icon(c.isEmpty() ? "all" : "folder") : QIcon(file);
}
void syncPlayback() {
  if (deferred)
    return;
  int mask = audio.outputMask();
  if (!mask && audio.active() && !audio.paused())
    return;
  if (lastMask == mask)
    return;
  integrations.playback(mask != 0, mask ? mask : lastMask, lastHot);
  lastMask = mask;
}
void startTrack(QString file, float gain, bool overlap, bool repeat, bool norm,
                int route, QString key = {}) {
  int out = route ? route : mode;
  if (!overlap) {
    ++generation;
    deferred = 0;
    audio.stop();
  }
  int delay = integrations.preRoll(out, fromKeys);
  lastHot = fromKeys;
  lastMask = out | (overlap ? audio.outputMask() : 0);
  integrations.playback(true, lastMask, fromKeys);
  ++deferred;
  auto launch = [=, this, token = generation] {
    if (token != generation)
      return;
    --deferred;
    audio.play(file, gain, overlap, repeat, norm, route, key);
    tick.start(30);
  };
  if (delay > 0)
    QTimer::singleShot(delay, this, launch);
  else
    launch();
}
void handleDigits() {
  auto value = digits;
  digits.clear();
  digitsTimeout.stop();
  if (value.isEmpty())
    return;
  QScopedValueRollback<bool> mark(fromKeys, true);
  if (sequence == "index") {
    int index = value.toInt();
    if (index > 0 && index <= rows.size())
      play(uid(rows[index - 1]), 0, true);
  } else if (sequence == "code") {
    for (auto o : rows)
      if (field(o, "code") == value) {
        play(uid(o), 0, true);
        return;
      }
  } else if (sequence == "group") {
    for (auto c : cats)
      if (s.value("code/" + hashKey(c)).toString() == value) {
        section = c;
        search->clear();
        rebuild();
        return;
      }
  }
}
void numberOptions(QFormLayout *f) {
  for (QString key : {"index", "code", "group"}) {
    auto box = new QComboBox;
    box->addItems({L("Отключено"), "CTRL", "ALT", "SHIFT", "SUPER", "CTRL+ALT",
                   "CTRL+SHIFT", "SUPER+CTRL", "SUPER+ALT", "SUPER+SHIFT"});
    box->setCurrentText(s.value("numpad/" + key, L("Отключено")).toString());
    f->addRow(key == "index"  ? L("NumPad • номер звука")
              : key == "code" ? L("NumPad • персональный код")
                              : L("NumPad • категория"),
              box);
    connect(box, &QComboBox::activated, this, [=, this] {
      auto choice = box->currentText();
      if (box->currentIndex())
        for (QString other : {"index", "code", "group"})
          if (key != other && choice == s.value("numpad/" + other).toString()) {
            box->setCurrentText(
                s.value("numpad/" + key, L("Отключено")).toString());
            QMessageBox::warning(
                box, L("Конфликт"),
                L("Модификатор уже используется для другого вида кодов."));
            return;
          }
      s.setValue("numpad/" + key, choice);
      syncKeys();
    });
  }
  auto desc =
      new QLabel(L("Наберите цифры с модификатором. Подтвердите Enter на ") +
                 L("NumPad или дождитесь паузы 0,9 с. Коды задаются ") +
                 L("правой кнопкой на звуке и категории."));
  desc->setWordWrap(true);
  f->addRow(desc);
}
void numcode(bool group) {
  auto k = selected();
  auto c = folder();
  bool ok;
  auto code = QInputDialog::getText(
      this, "NumPad",
      group ? L("Две цифры от 01 до 99")
            : L("До 8 цифр. Пустое поле снимает код."),
      QLineEdit::Normal,
      group ? s.value("code/" + hashKey(c)).toString() : field(get(k), "code"),
      &ok);
  if (!ok)
    return;
  if (!code.isEmpty()) {
    bool conflict =
        !QRegularExpression(group ? "^(0[1-9]|[1-9][0-9])$" : "^[0-9]{1,8}$")
             .match(code)
             .hasMatch();
    if (group) {
      for (auto a : cats)
        if (a != c && s.value("code/" + hashKey(a)).toString() == code)
          conflict = true;
    } else
      for (auto &o : rows)
        if (uid(o) != k && field(o, "code") == code)
          conflict = true;
    if (conflict) {
      QMessageBox::warning(this, "NumPad",
                           L("Код занят или имеет неверный формат."));
      return;
    }
  }
  if (group)
    s.setValue("code/" + hashKey(c), code);
  else
    for (auto &o : rows)
      if (uid(o) == k) {
        o["code"] = code;
        break;
      }
  rebuild();
}
void properties() {
  auto k = selected();
  auto o = get(k);
  if (o.isEmpty())
    return;
  QDialog dialog(this);
  dialog.setWindowTitle(L("Свойства звука"));
  dialog.resize(560, 360);
  QFormLayout form(&dialog);
  form.setContentsMargins(18, 18, 18, 18);
  form.setSpacing(10);
  form.addRow(Design::heading(L("Свойства звука")));
  auto fieldEdit = [&](QString label, QString value) {
    auto b = new QLineEdit(value);
    form.addRow(label, b);
    return b;
  };
  auto nameEdit = fieldEdit(L("Название"), title(o)),
       artist = fieldEdit(L("Исполнитель"), field(o, "artist")),
       tag = fieldEdit(L("Теги"), field(o, "tag")),
       file = fieldEdit(L("Путь"), path(o));
  if (o.contains("online")) {
    auto m = o["online"].toObject();
    auto credit = QStringList{field(m, "title"),   field(m, "author"),
                              field(m, "source"),  field(m, "page"),
                              field(m, "license"), field(m, "licenseUrl")};
    credit.removeAll("");
    auto meta = new QPlainTextEdit(credit.join("\n"));
    meta->setReadOnly(true);
    meta->setMaximumHeight(100);
    form.addRow(L("Атрибуция"), meta);
    auto copy = new QPushButton(L("Копировать атрибуцию"));
    connect(copy, &QPushButton::clicked, &dialog, [meta] {
      QApplication::clipboard()->setText(meta->toPlainText());
    });
    form.addRow(copy);
  }
  auto choose = new QPushButton(L("Указать другой файл…"));
  form.addRow(choose);
  connect(choose, &QPushButton::clicked, &dialog, [=, &dialog] {
    auto v = QFileDialog::getOpenFileName(&dialog, L("Файл"));
    if (!v.isEmpty())
      file->setText(v);
  });
  auto details = new QLabel(
      QString(L("Размер %1 • %2 с"))
          .arg(QLocale().formattedDataSize(QFileInfo(path(o)).size()))
          .arg(o["seconds"].toDouble(), 0, 'f', 2));
  form.addRow(details);
  auto proc = new QProcess(&dialog);
  connect(proc, &QProcess::finished, &dialog, [=](int) {
    auto stream = QJsonDocument::fromJson(proc->readAllStandardOutput())
                      .object()["streams"]
                      .toArray();
    if (stream.isEmpty())
      return;
    auto data = stream.first().toObject();
    details->setText(
        details->text() +
        QString(L("\n%1 • %2 Гц • каналов %3 • %4 кбит/с"))
            .arg(data["codec_name"].toString(), data["sample_rate"].toString())
            .arg(data["channels"].toInt())
            .arg(data["bit_rate"].toString().toInt() / 1000));
  });
  if (QFileInfo::exists(path(o)))
    proc->start("ffprobe", {"-v", "error", "-protocol_whitelist", "file",
                            "-select_streams", "a:0", "-show_streams", "-of",
                            "json", path(o)});
  QDialogButtonBox buttons(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
  form.addRow(&buttons);
  connect(&buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(&buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  if (dialog.exec() != QDialog::Accepted || nameEdit->text().isEmpty())
    return;
  auto patch = Obj{{"name", nameEdit->text()},
                   {"tag", tag->text()},
                   {"artist", artist->text()}};
  auto apply = [this, k, patch](Obj meta) {
    checkpoint();
    for (auto &item : rows)
      if (uid(item) == k) {
        for (auto key : patch.keys())
          item[key] = patch[key];
        if (!meta.isEmpty()) {
          item["path"] = meta["path"];
          item["seconds"] = meta["seconds"];
        }
        break;
      }
    rebuild();
  };
  if (file->text() == path(o))
    apply({});
  else {
    auto job = new QFutureWatcher<QJsonArray>(this);
    connect(job, &QFutureWatcherBase::finished, this, [=, this] {
      auto arr = job->result();
      job->deleteLater();
      if (arr.size() == 1)
        apply(arr.first().toObject());
      else
        info->setText(L("Укажите один звуковой файл"));
    });
    job->setFuture(
        QtConcurrent::run(scanFiles, QStringList{file->text()}, cat(o)));
  }
}
void trashSelection() {
  QSet<QString> files;
  for (auto item : list->selectedItems())
    files << path(get(id(item)));
  files.remove("");
  if (files.empty())
    return;
  QMessageBox msg(
      QMessageBox::Warning, L("Переместить в корзину"),
      QString(L("Исходных файлов: %1. Они исчезнут из всех ") +
              L("категорий. Проверьте перечень перед продолжением."))
          .arg(files.size()),
      QMessageBox::Yes | QMessageBox::Cancel, this);
  msg.setDefaultButton(QMessageBox::Cancel);
  msg.setDetailedText(files.values().join("\n"));
  if (msg.exec() != QMessageBox::Yes)
    return;
  QSet<QString> moved;
  for (auto file : files)
    if (QFileInfo(file).isFile() && QFile::moveToTrash(file))
      moved << file;
  rows.removeIf([&](const Obj &o) { return moved.contains(path(o)); });
  rebuild();
  info->setText(QString(L("В корзину перемещено %1 из %2"))
                    .arg(moved.size())
                    .arg(files.size()));
}
void saveSpl(QString file) {
  if (file.isEmpty())
    return;
  QSaveFile out(file);
  if (!out.open(QIODevice::WriteOnly)) {
    info->setText(out.errorString());
    return;
  }
  QXmlStreamWriter x(&out);
  x.setAutoFormatting(true);
  x.writeStartDocument();
  x.writeStartElement("Soundlist");
  for (auto &o : rows) {
    x.writeEmptyElement("Sound");
    auto f = path(o);
    if (f.startsWith(home + "/"))
      f = "X:" + f.mid(home.size());
    else
      f = "Z:" + f;
    x.writeAttribute("url", f.replace('/', '\\'));
    x.writeAttribute("title", title(o));
    x.writeAttribute("artist", field(o, "artist"));
    x.writeAttribute("duration", stamp(o["seconds"].toDouble()));
    x.writeAttribute("tag", field(o, "tag"));
  }
  x.writeStartElement("Categories");
  std::function<void(QString)> walk = [&](QString parent) {
    for (auto c : cats) {
      if (c.isEmpty() || c.count('/') > 64 ||
          (c.contains('/') ? c.section('/', 0, -2) : QString()) != parent)
        continue;
      x.writeStartElement("Category");
      x.writeAttribute("name", c.section('/', -1));
      for (int i = 0; i < rows.size(); ++i)
        if (cat(rows[i]) == c) {
          x.writeEmptyElement("Sound");
          x.writeAttribute("id", QString::number(i));
        }
      walk(c);
      x.writeEndElement();
    }
  };
  walk("");
  x.writeEndElement();
  x.writeEndElement();
  x.writeEndDocument();
  info->setText(!x.hasError() && out.commit() ? L("Список SPL сохранён")
                                              : L("Ошибка экспорта SPL"));
}
void repairFiles(QStringList missing) {
  QString dir = QFileDialog::getExistingDirectory(
      this, L("Где искать перемещённые звуки?"));
  if (dir.isEmpty())
    return;
  auto job = new QFutureWatcher<QMap<QString, QString>>(this);
  connect(job, &QFutureWatcherBase::finished, this, [=, this] {
    auto found = job->result();
    job->deleteLater();
    QStringList changes;
    for (auto old : missing) {
      auto next = found.value(QFileInfo(old).fileName());
      if (!next.isEmpty())
        changes << old + " → " + next;
    }
    if (changes.isEmpty()) {
      QMessageBox::information(this, L("Поиск"),
                               L("Однозначных совпадений по имени нет."));
      return;
    }
    QMessageBox box(
        QMessageBox::Question, L("Обновить пути"),
        QString(L("Совпадений по имени файла — %1. Проверьте пути в ") +
                L("подробностях. Применить?"))
            .arg(changes.size()),
        QMessageBox::Yes | QMessageBox::Cancel, this);
    box.setDetailedText(changes.join("\n"));
    box.setDefaultButton(QMessageBox::Cancel);
    if (box.exec() != QMessageBox::Yes)
      return;
    checkpoint();
    for (auto &o : rows) {
      auto old = path(o), next = found.value(QFileInfo(old).fileName());
      if (missing.contains(old) && !QFileInfo(old).isReadable() &&
          QFileInfo(next).isFile())
        o["path"] = next;
    }
    rebuild();
  });
  job->setFuture(QtConcurrent::run([dir, missing] {
    QSet<QString> names;
    for (auto old : missing)
      names.insert(QFileInfo(old).fileName());
    QMap<QString, QString> found;
    QDirIterator it(dir, QDir::Files | QDir::Readable,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
      auto f = it.nextFileInfo();
      if (names.contains(f.fileName()))
        found[f.fileName()] =
            found.contains(f.fileName()) ? QString() : f.absoluteFilePath();
    }
    return found;
  }));
}
void extraMenu(QMenu *menu, QMenu *view, QMenu *file) {
  auto copy = menu->addAction(L("Копировать файлы"), this, [this] {
    QList<QUrl> urls;
    for (auto i : list->selectedItems())
      urls << QUrl::fromLocalFile(path(get(id(i))));
    if (urls.isEmpty())
      return;
    auto data = new QMimeData;
    data->setUrls(urls);
    QApplication::clipboard()->setMimeData(data);
  });
  auto paste = menu->addAction(L("Вставить файлы в категорию"), this, [this] {
    QStringList files;
    auto data = QApplication::clipboard()->mimeData();
    if (!data)
      return;
    for (auto u : data->urls())
      if (u.isLocalFile())
        files << u.toLocalFile();
    if (files.isEmpty())
      info->setText(
          L("Скопируйте файлы в файловом менеджере или списке звуков"));
    else
      importFiles(files, folder());
  });
  copy->setShortcut(QKeySequence::Copy);
  paste->setShortcut(QKeySequence::Paste);
  for (auto a : {copy, paste}) {
    list->addAction(a);
    a->setShortcutContext(Qt::WidgetWithChildrenShortcut);
  }
  file->addAction(L("Экспорт списка SPL…"), this, [this] {
    auto f = QFileDialog::getSaveFileName(this, L("Сохранить список"),
                                          "Soundpad.spl", "Soundpad (*.spl)");
    if (!f.isEmpty())
      saveSpl(f);
  });
  menu->addAction(L("Играть весь текущий список"), this, [this] {
    list->selectAll();
    playSelection();
  });
  menu->addAction(L("Перемешать строки списка"), this, [this] {
    checkpoint();
    std::shuffle(rows.begin(), rows.end(), *QRandomGenerator::global());
    list->sortByColumn(0, Qt::AscendingOrder);
    refresh();
    changed();
  });
  menu->addAction(L("Перейти ко времени…"), QKeySequence("Ctrl+G"), this,
                  [this] {
                    bool ok;
                    double v = QInputDialog::getDouble(
                        this, L("Перемотка"), L("Секунд от начала"),
                        audio.position(), 0, audio.duration(), 2, &ok);
                    if (ok)
                      audio.seek(v);
                  });
  menu->addAction(L("Свойства…"), QKeySequence("Alt+Return"), this,
                  [this] { properties(); });
  menu->addAction(L("Открыть во внешнем редакторе…"), this, [this] {
    auto file = path(get(selected()));
    if (file.isEmpty())
      return;
    auto editor = s.value("editor").toString();
    if (editor.isEmpty())
      editor = QFileDialog::getOpenFileName(
          this, L("Выберите исполняемый файл"), "/usr/bin");
    if (!editor.isEmpty() && QProcess::startDetached(editor, {file}))
      s.setValue("editor", editor);
  });
  view->addAction(L("Плавающая панель…"), QKeySequence("Ctrl+H"), this,
                  [this] { floatPads(); });
  auto cols = view->addMenu(L("Столбцы"));
  for (int i = 0; i < list->columnCount(); ++i) {
    if (i == 1)
      continue;
    auto a = cols->addAction(list->headerItem()->text(i));
    a->setCheckable(true);
    auto key = "column/" + QString::number(i);
    a->setChecked(s.value(key, i <= 6).toBool());
    list->setColumnHidden(i, !a->isChecked());
    connect(a, &QAction::toggled, this, [=, this](bool on) {
      s.setValue(key, on);
      adapt();
    });
  }
  auto treeToggle = view->addAction(L("Дерево категорий"));
  treeToggle->setCheckable(true);
  treeToggle->setChecked(s.value("tree", true).toBool());
  connect(treeToggle, &QAction::toggled, this, [this](bool on) {
    s.setValue("tree", on);
    adapt();
  });
  view->addAction(L("Развернуть категории"), tree, &QTreeWidget::expandAll);
  view->addAction(L("Свернуть категории"), tree, &QTreeWidget::collapseAll);
  view->addAction(L("Журнал удалённых команд"), this, [this] {
    QMessageBox::information(
        this, L("Команды"),
        rcLog.isEmpty() ? L("Нет записей. Журнал включается в диагностике.")
                        : rcLog.mid(0, 25).join("\n"));
  });
  auto help = menuBar()->addMenu(L("Справка"));
  help->addAction(L("Руководство"), this, [] {
    QDesktopServices::openUrl(QUrl::fromLocalFile(assets + "GUIDE.md"));
  });
  help->addAction(L("Сохранить отчёт о работе…"), this, [this] {
    auto f =
        QFileDialog::getSaveFileName(this, L("Диагностика"), "Soundpad.txt");
    if (f.isEmpty())
      return;
    QSaveFile out(f);
    if (out.open(QIODevice::WriteOnly)) {
      out.write((audio.status() + "\n" + keys.status() + "\n" +
                 integrations.status() + "\nQt " + qVersion() + "\n" +
                 qApp->platformName() + "\n" + rcLog.join("\n"))
                    .toUtf8());
      out.commit();
    }
  });
  help->addAction(L("О программе"), this, [this] {
    QMessageBox::about(this, "Pulswyn",
                       "Pulswyn 1.4\nQt " + QString(qVersion()) +
                           " • PipeWire • FFmpeg • eSpeak NG");
  });
}
