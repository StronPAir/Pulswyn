QSpinBox *boost = new QSpinBox;
QDoubleSpinBox *target = new QDoubleSpinBox;
QSpinBox *delayMs = new QSpinBox;
QComboBox *normalization = new QComboBox;
QCheckBox *block = new QCheckBox(L("Убирать голос на время эффекта"));
QLabel *limiter = new QLabel;
QPushButton *mute = new QPushButton(L("Без звука"));
QWidget *bar = new QWidget;
QDialog *mixer = new QDialog(this);
QPushButton *pads[6];
QLabel *pageLabel = new QLabel;
int page = 0;
bool once = false;
bool hotkeysOn = true;
QStringList queue;
QString padKey(int i) { return "pads/" + QString::number(6 * page + i); }
void showPads() {
  if (tiles)
    renderTiles();
  pageLabel->setText(QString("%1 / 5").arg(page + 1));
  for (int i = 0; i < 6; i++) {
    auto o = get(s.value(padKey(i)).toString());
    QString n = title(o);
    pads[i]->setText(n);
    pads[i]->setProperty("clipId", uid(o));
    pads[i]->setProperty("time", o["seconds"].toDouble() > 0
                                     ? stamp(o["seconds"].toDouble())
                                     : QString());
    pads[i]->setProperty("shortcutLabel", field(o, "key"));
    pads[i]->setToolTip(n.isEmpty()
                            ? L("Закрепить выбранный звук")
                            : n + L("\nПравая кнопка — заменить или убрать"));
  }
}
void padPage(int change) {
  page = (page + change + 5) % 5;
  bank = page;
  s.setValue("padpage", page);
  showPads();
  Motion::fade(bar, "pads");
}
void setupPads() {
  page = qBound(0, s.value("padpage", 0).toInt(), 4);
  auto h = new QGridLayout(bar);
  h->setContentsMargins(0, 0, 0, 0);
  auto switcher = new QHBoxLayout(bankControls);
  bankControls->setObjectName("bank");
  switcher->setContentsMargins(0, 0, 0, 0);
  switcher->setSpacing(4);
  auto prev = new QPushButton(icon("left"), "");
  auto next = new QPushButton(icon("right"), "");
  prev->setToolTip(L("Предыдущая страница"));
  next->setToolTip(L("Следующая страница"));
  pageLabel->setObjectName("meta");
  auto floatButton = new QPushButton(icon("all"), "");
  floatButton->setToolTip(L("Плавающая панель"));
  connect(floatButton, &QPushButton::clicked, this, [this] { floatPads(); });
  switcher->addWidget(floatButton);
  switcher->addWidget(prev);
  switcher->addWidget(pageLabel);
  switcher->addWidget(next);
  if (!s.value("showPads", true).toBool())
    bankControls->hide();
  connect(prev, &QPushButton::clicked, this, [this] { padPage(-1); });
  connect(next, &QPushButton::clicked, this, [this] { padPage(1); });
  for (int i = 0; i < 6; i++) {
    auto b = pads[i] = new Design::Pad(i);
    b->setFixedHeight(72);
    b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    h->addWidget(b, 0, i);
    connect(b, &QPushButton::clicked, this, [=, this] {
      auto k = s.value(padKey(i)).toString();
      if (!get(k).isEmpty())
        play(k);
      else if (!selected().isEmpty()) {
        s.setValue(padKey(i), selected());
        showPads();
      }
    });
    b->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(b, &QPushButton::customContextMenuRequested, this, [=, this] {
      QMenu m;
      m.addAction(L("Закрепить выбранный звук"), this, [=, this] {
        if (!selected().isEmpty())
          s.setValue(padKey(i), selected());
        showPads();
      });
      m.addAction(L("Убрать с панели"), this, [=, this] {
        s.remove(padKey(i));
        showPads();
      });
      m.exec(QCursor::pos());
    });
  }
  if (!s.value("showPads", true).toBool())
    bar->hide();
}
void applyAudio() {
  audio.options(boost->value(), block->isChecked(), delayMs->value(),
                target->value(), normalization->currentIndex() == 2);
  s.setValue("norm", normalization->currentIndex() != 0);
  s.setValue("adjust", normalization->currentIndex());
  s.setValue("target", target->value());
  s.setValue("voiceblock", block->isChecked());
  s.setValue("delayms", delayMs->value());
}
void setupMixer() {
  mixer->setWindowTitle(L("Громкость и микширование"));
  mixer->resize(555, 500);
  auto f = new QFormLayout(mixer);
  f->setSpacing(13);
  f->setContentsMargins(20, 18, 20, 18);
  auto text = [&](QString t) {
    auto l = new QLabel(t);
    l->setWordWrap(true);
    l->setObjectName("meta");
    f->addRow(l);
    return l;
  };
  auto h = text(L("Громкость эффектов в микрофоне"));
  h->setObjectName("heading");
  boost->setRange(-60, 200);
  boost->setSuffix(L(" дБ"));
  boost->setKeyboardTracking(false);
  boost->setValue(qBound(-60, s.value("boost", 0).toInt(), 12));
  auto row = new QHBoxLayout;
  row->addWidget(boost);
  auto reset = new QPushButton(L("Сбросить на 0 дБ"));
  row->addWidget(reset);
  f->addRow(L("Усиление"), row);
  connect(reset, &QPushButton::clicked, this, [this] { boost->setValue(0); });
  text(
      L("От −60 до +200 дБ перед ограничителем. 0 дБ сохраняет уровень. При ") +
      L("сильном усилении звук искажается. Уровень в наушниках регулируется ") +
      L("отдельно."));
  connect(boost, &QSpinBox::valueChanged, this, [this](int v) {
    if (v > 12 && !boost->property("confirmed").toBool()) {
      if (QMessageBox::warning(
              mixer, L("Высокое усиление"),
              L("Эффект в голосовом чате может стать резким и сильно "
                "искажённым. ") +
                  L("Разрешить значения выше +12 дБ до закрытия окна?"),
              QMessageBox::Yes | QMessageBox::No,
              QMessageBox::No) != QMessageBox::Yes) {
        boost->setValue(s.value("boost", 0).toInt());
        return;
      }
      boost->setProperty("confirmed", true);
    }
    s.setValue("boost", v > 12 ? 0 : v);
    applyAudio();
    configure(mode);
  });
  connect(mixer, &QDialog::finished, this,
          [this] { boost->setProperty("confirmed", false); });
  normalization->addItems({L("Без нормализации"),
                           L("По средней мощности файла"), L("Динамическая")});
  normalization->setCurrentIndex(
      s.value("adjust", s.value("norm", true).toBool() ? 1 : 0).toInt());
  f->addRow(L("Нормализация"), normalization);
  target->setRange(-60, -3);
  target->setDecimals(1);
  target->setSuffix(L(" дБFS"));
  target->setValue(s.value("target", -17.1).toDouble());
  f->addRow(L("Цель RMS"), target);
  auto measure = new QPushButton(L("Измерить голос за 5 секунд"));
  f->addRow(measure);
  auto result = text(
      L("Говорите обычным голосом во время замера. Аудио не сохраняется."));
  auto timer = new QTimer(mixer);
  timer->setSingleShot(true);
  connect(measure, &QPushButton::clicked, this, [=, this] {
    measure->setEnabled(false);
    audio.beginMeasure();
    result->setText(L("Идёт измерение…"));
    timer->start(5000);
  });
  connect(mixer, &QDialog::finished, this, [=, this] {
    if (timer->isActive()) {
      timer->stop();
      audio.endMeasure();
      measure->setEnabled(true);
      result->setText(L("Измерение отменено."));
    }
  });
  connect(timer, &QTimer::timeout, this, [=, this] {
    measure->setEnabled(true);
    double db = audio.endMeasure();
    if (db < -60) {
      result->setText(L("Недостаточно сигнала. Проверьте микрофон."));
      return;
    }
    result->setText(QString(L("Голос %1 дБFS RMS")).arg(db, 0, 'f', 1));
    if (QMessageBox::question(
            mixer, L("Измерение"),
            result->text() + L(". Применить для нормализации эффектов?")) ==
        QMessageBox::Yes) {
      target->setValue(db);
      if (!normalization->currentIndex())
        normalization->setCurrentIndex(1);
    }
  });
  delayMs->setRange(0, 1000);
  delayMs->setSuffix(L(" мс"));
  delayMs->setValue(s.value("delayms", 0).toInt());
  f->addRow(L("Задержка в микрофоне"), delayMs);
  block->setChecked(s.value("voiceblock", false).toBool());
  f->addRow(block);
  text(
      L("Нормализация применяется к новым запускам. Усиление выше +12 дБ не ") +
      L("сохраняется при выходе."));
  connect(target, &QDoubleSpinBox::valueChanged, this,
          [this] { applyAudio(); });
  connect(normalization, &QComboBox::currentIndexChanged, this,
          [this] { applyAudio(); });
  connect(delayMs, &QSpinBox::valueChanged, this, [this] { applyAudio(); });
  connect(block, &QCheckBox::toggled, this, [this] { applyAudio(); });
  applyAudio();
}
void showMixer() {
  mixer->show();
  mixer->raise();
  mixer->activateWindow();
}
QPointer<QDialog> speechDialog;
QPointer<QPlainTextEdit> speechInput;
QPointer<QPushButton> speechButtons[4];
void tts() {
  if (speechDialog) {
    speechDialog->show();
    speechDialog->raise();
    return;
  }
  auto d = new QDialog(this);
  speechDialog = d;
  d->setAttribute(Qt::WA_DeleteOnClose);
  d->setWindowTitle(L("Синтез речи"));
  d->resize(550, 418);
  auto l = new QFormLayout(d);
  l->setContentsMargins(18, 18, 18, 18);
  l->setSpacing(10);
  l->addRow(Design::heading(L("Синтез речи")));
  auto input = new QPlainTextEdit;
  input->setPlaceholderText(L("Введите текст для озвучивания"));
  speechInput = input;
  l->addRow(input);
  auto openText = new QPushButton(L("Открыть текстовый файл…"));
  l->addRow(openText);
  connect(openText, &QPushButton::clicked, d, [d, input] {
    QFile f(
        QFileDialog::getOpenFileName(d, L("Текст"), {}, L("Текст (*.txt)")));
    if (f.open(QIODevice::ReadOnly))
      input->setPlainText(QString::fromUtf8(f.read(16000)).left(3000));
  });
  auto language = new QComboBox;
  language->addItems({L("Русский"), L("Английский"), L("Украинский"),
                      L("Немецкий"), L("Французский"), L("Испанский")});
  language->setCurrentIndex(qBound(0, s.value("tts/lang", 0).toInt(), 5));
  l->addRow(L("Язык"), language);
  auto speed = new QSpinBox;
  speed->setRange(80, 400);
  speed->setValue(s.value("tts/speed", 155).toInt());
  l->addRow(L("Слов в минуту"), speed);
  auto pitch = new QSpinBox;
  pitch->setRange(0, 99);
  pitch->setValue(s.value("tts/pitch", 45).toInt());
  l->addRow(L("Высота"), pitch);
  auto buttons = new QHBoxLayout;
  l->addRow(buttons);
  for (int route : {0, 1, 2, 3}) {
    auto b = new QPushButton(QStringList{L("В библиотеку"), L("Динамики"),
                                         L("Микрофон"), L("Оба")}[route]);
    if (!route)
      b->setObjectName("primary");
    speechButtons[route] = b;
    buttons->addWidget(b);
    connect(b, &QPushButton::clicked, d, [=, this] {
      auto str = input->toPlainText().trimmed();
      if (str.isEmpty() || str.size() > 3000) {
        QMessageBox::information(d, L("Текст"),
                                 L("Введите от 1 до 3000 символов."));
        return;
      }
      QString dir = QStandardPaths::writableLocation(
                        route ? QStandardPaths::CacheLocation
                              : QStandardPaths::AppDataLocation) +
                    "/speech";
      QDir().mkpath(dir);
      int idx = language->currentIndex();
      QString lang = QStringList{"ru", "en", "uk", "de", "fr", "es"}[idx];
      s.setValue("tts/lang", idx);
      s.setValue("tts/speed", speed->value());
      s.setValue("tts/pitch", pitch->value());
      auto file =
          dir + L("/Речь ") +
          QDateTime::currentDateTime().toString("yyyy-MM-dd hh-mm-ss-zzz") +
          ".wav";
      auto p = new QProcess(d);
      QString root = assets + "speech/";
      auto env = QProcessEnvironment::systemEnvironment();
      env.insert("ESPEAK_DATA_PATH", root + "share/espeak-ng-data");
      env.insert("LD_LIBRARY_PATH", root + "lib");
      if (QFileInfo::exists(root + "bin/espeak-ng"))
        p->setProcessEnvironment(env);
      d->setEnabled(false);
      connect(p, &QProcess::errorOccurred, d, [=](auto err) {
        if (err == QProcess::FailedToStart) {
          d->setEnabled(true);
          QMessageBox::warning(
              d, L("Ошибка"),
              L("Не установлен локальный синтезатор eSpeak NG."));
          p->deleteLater();
        }
      });
      connect(p, &QProcess::finished, d, [=, this](int code) {
        p->deleteLater();
        d->setEnabled(true);
        if (code || QFileInfo(file).size() < 48) {
          QMessageBox::warning(d, L("Ошибка"), L("Не удалось озвучить текст."));
          return;
        }
        if (route) {
          once = true;
          queue.clear();
          startTrack(file, 1, false, false, s.value("norm", true).toBool(),
                     route);
          name->setText(L("Синтез речи"));
          wave->load(file);
        } else
          importFiles({file}, L("Синтез речи"));
      });
      p->start(QFileInfo::exists(root + "bin/espeak-ng")
                   ? root + "bin/espeak-ng"
                   : "espeak-ng",
               {"-v", lang, "-s", QString::number(speed->value()), "-p",
                QString::number(pitch->value()), "-w", file, "--stdin"});
      p->write(str.toUtf8());
      p->closeWriteChannel();
    });
  }
  d->show();
}
void urlImport(QUrl url = {}) {
  bool external = !url.isEmpty();
  if (!external)
    url = QUrl(QInputDialog::getText(this, L("Скачать звук"),
                                     L("Прямая ссылка на аудио или видео")));
  if (url.isEmpty())
    return;
  if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http") ||
      url.host().isEmpty() || !url.userInfo().isEmpty()) {
    QMessageBox::warning(this, L("Ошибка"),
                         L("Нужна прямая HTTP- или HTTPS-ссылка."));
    return;
  }
  if (external || url.scheme() == "http") {
    QMessageBox question(QMessageBox::Question, L("Импорт по ссылке"),
                         L("Скачать файл в библиотеку?"),
                         QMessageBox::Yes | QMessageBox::Cancel, this);
    question.setTextFormat(Qt::PlainText);
    question.setInformativeText(url.toDisplayString());
    question.setDefaultButton(QMessageBox::Cancel);
    if (question.exec() != QMessageBox::Yes)
      return;
  }
  auto manager = new QNetworkAccessManager(this);
  auto dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
             "/downloads";
  QDir().mkpath(dir);
  auto tmp = new QTemporaryFile(dir + "/audio-XXXXXX", manager);
  if (!tmp->open()) {
    manager->deleteLater();
    info->setText(L("Нет доступа к папке загрузок"));
    return;
  }
  QNetworkRequest req(url);
  req.setTransferTimeout(30000);
  auto reply = manager->get(req);
  auto drain = [=] {
    auto data = reply->readAll();
    if (tmp->size() + data.size() > 128 * 1024 * 1024 ||
        tmp->write(data) != data.size()) {
      tmp->setProperty("failed", true);
      reply->abort();
    }
  };
  connect(reply, &QNetworkReply::readyRead, manager, drain);
  connect(reply, &QNetworkReply::finished, this, [=, this] {
    if (reply->isOpen())
      drain();
    tmp->close();
    if (reply->error() || tmp->property("failed").toBool()) {
      info->setText(L("Ошибка загрузки или превышен лимит 128 МиБ"));
      manager->deleteLater();
      return;
    }
    QString filename = reply->url().fileName();
    auto header = QString::fromUtf8(reply->rawHeader("Content-Disposition"));
    auto utf = QRegularExpression("filename[*]\\s*=\\s*UTF-8''([^;]+)",
                                  QRegularExpression::CaseInsensitiveOption)
                   .match(header);
    auto simple = QRegularExpression(R"regex(filename\s*=\s*"?([^";]+))regex",
                                     QRegularExpression::CaseInsensitiveOption)
                      .match(header);
    if (utf.hasMatch())
      filename = QUrl::fromPercentEncoding(utf.captured(1).toUtf8());
    else if (simple.hasMatch())
      filename = simple.captured(1).trimmed();
    if (filename.isEmpty() || filename.contains('/') ||
        filename.contains(QChar(92)) || filename.contains(QChar(0))) {
      manager->deleteLater();
      info->setText(L("Недопустимое имя файла"));
      return;
    }
    QString dest =
        dir + "/" + QUuid::createUuid().toString(QUuid::Id128).left(8) + "-" +
        filename.replace(QRegularExpression("[^а-яА-ЯёЁa-zA-Z0-9._ -]"), "_")
            .left(140);
    if (!tmp->rename(dest)) {
      manager->deleteLater();
      info->setText(L("Не удалось сохранить загрузку"));
      return;
    }
    tmp->setAutoRemove(false);
    manager->deleteLater();
    auto job = new QFutureWatcher<QJsonArray>(this);
    connect(job, &QFutureWatcherBase::finished, this, [=, this] {
      auto a = job->result();
      job->deleteLater();
      if (a.isEmpty()) {
        QFile::remove(dest);
        info->setText(L("В загрузке не найден звук"));
        return;
      }
      checkpoint();
      rows << a.first().toObject();
      section = L("Загрузки");
      search->clear();
      rebuild();
      info->setText(L("Звук добавлен"));
    });
    job->setFuture(QtConcurrent::run([dest] {
      if (!QString("mp3 wav flac ogg opus aac m4a mp4 webm mkv wma mov oga")
               .split(' ')
               .contains(QFileInfo(dest).suffix().toLower()))
        return QJsonArray{};
      return scanFiles({dest}, L("Загрузки"));
    }));
  });
  info->setText(L("Загрузка…"));
}
void exportFiles() {
  auto dir =
      QFileDialog::getExistingDirectory(this, L("Куда скопировать библиотеку"));
  if (dir.isEmpty())
    return;
  dir += "/Soundpad " +
         QDateTime::currentDateTime().toString("yyyy-MM-dd hh-mm-ss");
  if (!QDir().mkdir(dir)) {
    info->setText(L("Не удалось создать каталог"));
    return;
  }
  auto job = new QFutureWatcher<QString>(this);
  connect(job, &QFutureWatcherBase::finished, this, [=, this] {
    info->setText(job->result());
    job->deleteLater();
  });
  job->setFuture(QtConcurrent::run([data = rows, dir] {
    QJsonArray a;
    int i = 0;
    for (auto o : data) {
      auto file = QString::number(++i) + "-" + QFileInfo(path(o)).fileName();
      if (!QFile::copy(path(o), dir + "/" + file))
        continue;
      o["path"] = file;
      a.append(o);
    }
    QSaveFile out(dir + "/Soundpad.json");
    if (!out.open(QIODevice::WriteOnly) ||
        out.write(QJsonDocument(a).toJson()) < 0 || !out.commit())
      return QString(L("Ошибка сохранения списка"));
    return QString(L("Скопировано %1 из %2")).arg(a.size()).arg(data.size());
  }));
}
struct LibraryState {
  QList<Obj> sounds;
  QStringList categories, played;
  QString group;
};
QList<LibraryState> pastLists, futureLists;
LibraryState snapshot() { return {rows, cats, history, section}; }
void checkpoint() {
  pastLists.append(snapshot());
  if (pastLists.size() > 20)
    pastLists.removeFirst();
  futureLists.clear();
}
void restoreList(bool redo) {
  auto &from = redo ? futureLists : pastLists;
  if (from.isEmpty()) {
    info->setText(L("Нет изменений для восстановления"));
    return;
  }
  auto &to = redo ? pastLists : futureLists;
  to.append(snapshot());
  auto state = from.takeLast();
  rows = state.sounds;
  cats = state.categories;
  history = state.played;
  section = state.group;
  search->clear();
  rebuild();
  info->setText(redo ? L("Изменение повторено") : L("Изменение отменено"));
}
QString listDirectory() {
  auto dir = QFileInfo(lib).path() + "/lists";
  QDir().mkpath(dir);
  return dir;
}
bool writeList(QString file) {
  QJsonArray a;
  for (auto o : rows)
    a.append(o);
  auto bytes =
      QJsonDocument(Obj{{"rows", a},
                        {"categories", QJsonArray::fromStringList(cats)},
                        {"history", QJsonArray::fromStringList(history)}})
          .toJson();
  QSaveFile out(file);
  return out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() &&
         out.commit();
}
void replaceList(QString file) {
  Obj data;
  if (!file.isEmpty()) {
    QFile in(file);
    if (in.open(QIODevice::ReadOnly))
      data = QJsonDocument::fromJson(in.readAll()).object();
    if (!data["rows"].isArray()) {
      QMessageBox::warning(this, L("Ошибка"), L("Не удалось загрузить список"));
      return;
    }
  }
  if (QMessageBox::question(
          this, L("Сменить список"),
          L("Заменить текущий список? Перед заменой будет сохранена "
            "резервная ") +
              L("копия. Исходные звуки останутся на диске.")) !=
      QMessageBox::Yes)
    return;
  if (!writeList(
          listDirectory() + L("/Копия ") +
          QDateTime::currentDateTime().toString("yyyy-MM-dd hh-mm-ss-zzz") +
          ".json")) {
    QMessageBox::warning(this, L("Ошибка"),
                         L("Не удалось сохранить резервную копию."));
    return;
  }
  checkpoint();
  command("stop");
  rows.clear();
  section.clear();
  current.clear();
  history = data["history"].toVariant().toStringList();
  cats = data["categories"].toVariant().toStringList();
  for (auto item : data["rows"].toArray())
    rows << item.toObject();
  search->clear();
  name->setText(L("Выберите звук"));
  wave->samples.clear();
  wave->update();
  previewSeconds = 0;
  rebuild();
}
void listMenu(QMenu *file) {
  file->addAction(
      L("Сохранить список как…"), QKeySequence::SaveAs, this, [this] {
        auto n =
            QInputDialog::getText(this, L("Список"), L("Имя локальной копии"))
                .trimmed();
        if (n.isEmpty() || n.contains('/'))
          return;
        QString f = listDirectory() + "/" + n + ".json";
        if (QFileInfo::exists(f) &&
            QMessageBox::question(this, L("Список"),
                                  L("Заменить сохранённую копию?")) !=
                QMessageBox::Yes)
          return;
        info->setText(writeList(f) ? L("Список сохранён")
                                   : L("Ошибка сохранения списка"));
      });
  auto saved = file->addMenu(L("Открыть список или резервную копию"));
  connect(saved, &QMenu::aboutToShow, this, [=, this] {
    saved->clear();
    for (auto f : QDir(listDirectory())
                      .entryInfoList({"*.json"}, QDir::Files | QDir::NoSymLinks,
                                     QDir::Time))
      saved->addAction(f.completeBaseName(), this,
                       [=, this] { replaceList(f.absoluteFilePath()); });
    if (saved->isEmpty())
      saved->addAction(L("Нет сохранённых списков"))->setEnabled(false);
  });
  file->addAction(L("Новый пустой список…"), this, [this] { replaceList({}); });
  file->addSeparator();
  file->addAction(L("Отменить правку списка"), QKeySequence::Undo, this,
                  [this] { restoreList(false); });
  file->addAction(L("Повторить правку списка"), QKeySequence::Redo, this,
                  [this] { restoreList(true); });
  file->addSeparator();
}
void keyOverview() {
  QDialog d(this);
  d.setWindowTitle(L("Назначения клавиш"));
  d.resize(580, 450);
  auto l = new QVBoxLayout(&d);
  l->addWidget(Design::heading(L("Назначения клавиш")));
  auto view = new QTreeWidget;
  view->setHeaderLabels({L("Действие"), L("Клавиши")});
  view->setRootIsDecorated(false);
  view->setColumnWidth(0, 320);
  l->addWidget(view);
  auto add = [&](QString k, QString name) {
    auto item = new Item(view, {name, shortcuts[k]});
    item->setData(0, Qt::UserRole, k);
  };
  for (auto o : rows)
    if (!field(o, "key").isEmpty())
      add("play " + uid(o), title(o));
  for (auto c : cats)
    if (!shortcuts["category " + hashKey(c)].isEmpty())
      add("category " + hashKey(c), c);
  for (int i = 0; i < actions.size(); i++)
    if (!shortcuts[actions[i]].isEmpty())
      add(actions[i], labels[i]);
  l->addWidget(new QLabel(
      L("Двойной щелчок меняет сочетание. Новые команды — в настройках.")));
  connect(view, &QTreeWidget::itemActivated, &d, [this](Item *item) {
    auto k = id(item);
    assign(k);
    item->setText(1, shortcuts[k]);
  });
  d.exec();
}
