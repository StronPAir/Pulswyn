QDialog *floating = new QDialog(this, Qt::Window);
QGridLayout *tiles = nullptr;
QLabel *bankLabel = new QLabel;
int bank = 0;
QString bankKey(int i) {
  return i < 6 && bank < 5 ? "pads/" + QString::number(6 * bank + i)
                           : QString("otherPads/%1/%2").arg(bank).arg(i);
}
void renderTiles() {
  if (!tiles)
    return;
  while (auto child = tiles->takeAt(0)) {
    if (child->widget()) {
      child->widget()->hide();
      child->widget()->deleteLater();
    }
    delete child;
  }
  int pages = qBound(1, s.value("banks", 5).toInt(), 99);
  bank = qBound(0, bank, pages - 1);
  s.setValue("bank", bank);
  bankLabel->setText(QString("%1 / %2").arg(bank + 1).arg(pages));
  int cols = qBound(1, s.value("gridCols", 3).toInt(), 10),
      height = qBound(1, s.value("gridRows", 2).toInt(), 10);
  for (int i = 0; i < cols * height; ++i) {
    QString slot = bankKey(i), k = s.value(slot).toString();
    Obj o = get(k);
    auto b = new PadTile(i, slot, floating);
    tiles->addWidget(b, i / cols, i % cols);
    b->setProperty("clipId", uid(o));
    b->setProperty("time", o["seconds"].toDouble() > 0
                               ? stamp(o["seconds"].toDouble())
                               : QString());
    b->setProperty("shortcutLabel", field(o, "key"));
    b->setText(o.isEmpty() ? ""
                           : b->fontMetrics().elidedText(title(o),
                                                         Qt::ElideRight, 118));
    b->setToolTip(title(o) + "\n" + field(o, "key"));
    auto color = s.value("tileColor/" + slot).toString();
    auto img = s.value("tileIcon/" + slot).toString();
    if (QColor::isValidColorName(color))
      b->setStyleSheet("QPushButton{background:" + QColor(color).name() +
                       ";}QPushButton:hover{border:2px solid #63ebca;}");
    if (!img.isEmpty())
      b->setIcon(QIcon(img));
    bool locked = s.value("lockPads").toBool();
    connect(b, &QPushButton::clicked, this, [=, this] {
      if (!o.isEmpty())
        play(k);
      else if (!locked && !selected().isEmpty()) {
        s.setValue(slot, selected());
        showPads();
      }
    });
    if (locked)
      continue;
    b->dropped = [=, this](const QMimeData *data) {
      QString other =
          QString::fromUtf8(data->data("application/x-native-slot"));
      if (other.contains(QRegularExpression(
              "^(pads/[0-9]{1,2}|otherPads/[0-9]{1,2}/[0-9]{1,2})$"))) {
        for (QString prefix : {"", "tileColor/", "tileIcon/"}) {
          auto old = s.value(prefix + slot);
          s.setValue(prefix + slot, s.value(prefix + other));
          s.setValue(prefix + other, old);
        }
      } else if (data->hasUrls() && !data->urls().empty()) {
        QString f = data->urls().first().toLocalFile();
        if (!QFileInfo(f).isFile())
          return;
        if (!QImageReader::imageFormat(f).isEmpty())
          s.setValue("tileIcon/" + slot, f);
        else {
          auto job = new QFutureWatcher<QJsonArray>(this);
          connect(job, &QFutureWatcherBase::finished, this, [=, this] {
            auto arr = job->result();
            job->deleteLater();
            if (arr.isEmpty())
              return;
            auto newItem = arr.first().toObject();
            for (auto &item : rows)
              if (path(item) == path(newItem)) {
                s.setValue(slot, uid(item));
                showPads();
                return;
              }
            checkpoint();
            rows << newItem;
            s.setValue(slot, uid(newItem));
            rebuild();
          });
          job->setFuture(
              QtConcurrent::run(scanFiles, QStringList{f}, folder()));
          return;
        }
      } else {
        QString clip =
            QString::fromUtf8(data->data("application/x-native-clip"));
        if (get(clip).isEmpty())
          return;
        s.setValue(slot, clip);
      }
      QTimer::singleShot(0, this, [this] { showPads(); });
    };
    b->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(b, &QWidget::customContextMenuRequested, this, [=, this] {
      QMenu m;
      m.addAction(L("Назначить выбранный звук"), this, [=, this] {
        if (!selected().isEmpty())
          s.setValue(slot, selected());
      });
      m.addAction(L("Цвет…"), this, [=, this] {
        auto c = QColorDialog::getColor(QColor("#40547a"), floating);
        if (c.isValid())
          s.setValue("tileColor/" + slot, c.name());
      });
      m.addAction(L("Изображение…"), this, [=, this] {
        auto f = QFileDialog::getOpenFileName(
            floating, L("Иконка"), {},
            L("Изображения (*.png *.webp *.jpg *.svg)"));
        if (!f.isEmpty())
          s.setValue("tileIcon/" + slot, f);
      });
      m.addAction(L("Сбросить оформление"), this, [=, this] {
        s.remove("tileColor/" + slot);
        s.remove("tileIcon/" + slot);
      });
      m.addAction(L("Очистить"), this, [=, this] { s.remove(slot); });
      m.exec(QCursor::pos());
      showPads();
    });
  }
}
void floatPads() {
  if (!tiles) {
    floating->setWindowTitle(L("Быстрые звуки"));
    floating->resize(520, 260);
    bank = s.value("bank", 0).toInt();
    auto l = new QVBoxLayout(floating);
    auto h = new QHBoxLayout;
    l->addLayout(h);
    tiles = new QGridLayout;
    l->addLayout(tiles, 1);
    auto button = [&](QString label, std::function<void()> fn) {
      auto b = new QPushButton(label);
      h->addWidget(b);
      connect(b, &QPushButton::clicked, this, fn);
    };
    auto change = [this](int n) {
      int total = s.value("banks", 5).toInt();
      bank = (bank + n + total) % total;
      if (bank < 5)
        page = bank;
      showPads();
    };
    button("‹", [=] { change(-1); });
    h->addWidget(bankLabel);
    button("›", [=] { change(1); });
    button("＋", [this] {
      int n = s.value("banks", 5).toInt();
      if (n < 99) {
        s.setValue("banks", n + 1);
        bank = n;
        renderTiles();
      }
    });
    button("−", [this] {
      int n = s.value("banks", 5).toInt();
      if (n > 1 &&
          QMessageBox::question(
              floating, L("Страницы"),
              L("Убрать последнюю страницу? Её назначения сохранятся.")) ==
              QMessageBox::Yes) {
        s.setValue("banks", n - 1);
        renderTiles();
      }
    });
    h->addStretch();
    for (QString key : {"gridCols", "gridRows"}) {
      auto field = new QSpinBox;
      field->setRange(1, 10);
      field->setValue(s.value(key, key == "gridCols" ? 3 : 2).toInt());
      field->setToolTip(key == "gridCols" ? L("Столбцы") : L("Строки"));
      if (key == "gridRows")
        h->addWidget(new QLabel("×"));
      h->addWidget(field);
      connect(field, &QSpinBox::valueChanged, this, [=, this](int v) {
        s.setValue(key, v);
        renderTiles();
      });
    }
    auto lock = new QCheckBox(L("Замок"));
    lock->setChecked(s.value("lockPads").toBool());
    h->addWidget(lock);
    connect(lock, &QCheckBox::toggled, this, [this](bool on) {
      s.setValue("lockPads", on);
      renderTiles();
    });
    button(L("Стоп"), [this] { command("stop"); });
  }
  renderTiles();
  floating->show();
  floating->raise();
}
