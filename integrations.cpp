#include "translations/i18n.h"
#include "integrations.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFormLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QSpinBox>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <atomic>
#include <fcntl.h>
#include <linux/uinput.h>
#include <pulse/pulseaudio.h>
#include <unistd.h>

namespace {
QStringList splitNames(QString text) {
  QStringList out;
  for (auto s : text.split(','))
    if (!s.trimmed().isEmpty())
      out << s.trimmed().toLower();
  return out;
}

// Only the PulseAudio dispatch thread accesses stream records unless locked.
class Ducker {
  struct Record {
    pa_cvolume original;
    uint32_t client;
  };
  QHash<uint32_t, Record> records;
  QStringList apps;
  pa_threaded_mainloop *loop = nullptr;
  pa_context *ctx = nullptr;
  int percent = 100;
  bool active = false;

public:
  std::atomic_int count = 0;
  std::atomic_bool failed = false;

private:
  void submit(pa_operation *op) {
    if (op)
      pa_operation_unref(op);
    else
      failed = true;
  }
  void writeVolume(uint32_t index, const pa_cvolume &volume) {
    submit(pa_context_set_sink_input_volume(
        ctx, index, &volume,
        [](pa_context *, int ok, void *arg) {
          if (!ok)
            static_cast<Ducker *>(arg)->failed = true;
        },
        this));
  }
  static void inspect(pa_context *, const pa_sink_input_info *s, int,
                      void *arg) {
    auto d = static_cast<Ducker *>(arg);
    if (!s || s->sink == PA_INVALID_INDEX || !d->active || !s->has_volume ||
        !s->volume_writable || d->records.contains(s->index))
      return;
    auto prop = [s](const char *key) {
      return QString::fromUtf8(pa_proplist_gets(s->proplist, key)).toLower();
    };
    auto bin = prop(PA_PROP_APPLICATION_PROCESS_BINARY),
         name = prop(PA_PROP_APPLICATION_NAME);
    if (bin == "soundpad-native" || name.contains("pulswyn") || name.contains("soundpad native") ||
        name.contains("soundpadnative") ||
        prop(PA_PROP_APPLICATION_PROCESS_ID) == QString::number(getpid()) ||
        s->client == PA_INVALID_INDEX)
      return;
    if (!d->apps.isEmpty() && !d->apps.contains(name) &&
        !d->apps.contains(bin) && !d->apps.contains(prop("node.name")))
      return;
    auto v = s->volume;
    for (int k = 0; k < v.channels; ++k)
      v.values[k] = uint64_t(v.values[k]) * d->percent / 100;
    d->records.insert(s->index, {s->volume, s->client});
    d->count = d->records.size();
    d->writeVolume(s->index, v);
  }
  void refresh() {
    if (active)
      submit(pa_context_get_sink_input_info_list(ctx, inspect, this));
  }
  void restore() {
    for (auto i = records.cbegin(); i != records.cend(); ++i)
      writeVolume(i.key(), i.value().original);
    records.clear();
    count = 0;
  }
  static void event(pa_context *c, pa_subscription_event_type_t type,
                    uint32_t index, void *arg) {
    auto d = static_cast<Ducker *>(arg);
    if ((type & PA_SUBSCRIPTION_EVENT_FACILITY_MASK) !=
        PA_SUBSCRIPTION_EVENT_SINK_INPUT)
      return;
    if ((type & PA_SUBSCRIPTION_EVENT_TYPE_MASK) ==
        PA_SUBSCRIPTION_EVENT_REMOVE) {
      d->records.remove(index);
      d->count = d->records.size();
    } else if (d->active && !d->records.contains(index))
      d->submit(pa_context_get_sink_input_info(c, index, inspect, d));
  }
  static void state(pa_context *c, void *arg) {
    auto d = static_cast<Ducker *>(arg);
    auto st = pa_context_get_state(c);
    if (!PA_CONTEXT_IS_GOOD(st))
      d->failed = true;
    if (st != PA_CONTEXT_READY)
      return;
    pa_context_set_subscribe_callback(c, event, d);
    d->submit(pa_context_subscribe(c, PA_SUBSCRIPTION_MASK_SINK_INPUT, nullptr,
                                   nullptr));
    d->refresh();
  }
  void connect() {
    failed = false;
    loop = pa_threaded_mainloop_new();
    if (!loop || pa_threaded_mainloop_start(loop) < 0) {
      if (loop)
        pa_threaded_mainloop_free(loop);
      loop = nullptr;
      failed = true;
      return;
    }
    pa_threaded_mainloop_lock(loop);
    ctx = pa_context_new(pa_threaded_mainloop_get_api(loop), "Pulswyn");
    if (ctx) {
      pa_context_set_state_callback(ctx, state, this);
      if (pa_context_connect(ctx, nullptr, PA_CONTEXT_NOAUTOSPAWN, nullptr) < 0)
        failed = true;
    } else
      failed = true;
    pa_threaded_mainloop_unlock(loop);
  }
  void close() {
    if (!loop)
      return;
    pa_threaded_mainloop_lock(loop);
    active = false;
    if (ctx && pa_context_get_state(ctx) == PA_CONTEXT_READY) {
      restore();
      // Wait for a server round-trip after restoration, with a bounded timeout.
      auto op = pa_context_get_server_info(
          ctx, [](pa_context *, const pa_server_info *, void *) {}, nullptr);
      if (op) {
        for (int i = 0;
             i < 100 && pa_operation_get_state(op) == PA_OPERATION_RUNNING;
             i++) {
          pa_threaded_mainloop_unlock(loop);
          QThread::msleep(5);
          pa_threaded_mainloop_lock(loop);
        }
        pa_operation_cancel(op);
        pa_operation_unref(op);
      }
    }
    if (ctx) {
      pa_context_disconnect(ctx);
      pa_context_unref(ctx);
      ctx = nullptr;
    }
    records.clear();
    count = 0;
    pa_threaded_mainloop_unlock(loop);
    pa_threaded_mainloop_stop(loop);
    pa_threaded_mainloop_free(loop);
    loop = nullptr;
  }

public:
  ~Ducker() { close(); }
  void change(bool on, int amount, QStringList names) {
    if (on && failed)
      close();
    if (on && !loop)
      connect();
    if (!loop)
      return;
    pa_threaded_mainloop_lock(loop);
    if (active != on) {
      active = on;
      apps = names;
      percent = amount;
      if (ctx && pa_context_get_state(ctx) == PA_CONTEXT_READY) {
        if (on)
          refresh();
        else
          restore();
      }
    }
    pa_threaded_mainloop_unlock(loop);
  }
};

QList<QPair<QString, int>> keyList() {
  QList<QPair<QString, int>> list;
  for (int k = 0; k < 12; k++)
    list.append({QString("F%1").arg(13 + k), KEY_F13 + k});
  list.append({"Mouse4", BTN_SIDE});
  list.append({"Mouse5", BTN_EXTRA});
  for (int k = 0; k < 12; k++)
    list.append(
        {QString("F%1").arg(1 + k), k < 10 ? KEY_F1 + k : KEY_F11 + k - 10});
  int chars[] = {KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I,
                 KEY_J, KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R,
                 KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z};
  for (int k = 0; k < 26; k++)
    list.append({QString(QChar('A' + k)), chars[k]});
  int nums[] = {KEY_KP0, KEY_KP1, KEY_KP2, KEY_KP3, KEY_KP4,
                KEY_KP5, KEY_KP6, KEY_KP7, KEY_KP8, KEY_KP9};
  for (int k = 0; k < 10; k++) {
    list.append({QString("Num %1").arg(k), nums[k]});
    list.append({QString::number(k), k ? KEY_1 + k - 1 : KEY_0});
  }
  list.append({L("Пробел"), KEY_SPACE});
  list.append({L("Правый Ctrl"), KEY_RIGHTCTRL});
  list.append({L("Правый Shift"), KEY_RIGHTSHIFT});
  list.append({L("Правый Alt"), KEY_RIGHTALT});
  return list;
}
struct Keyboard {
  int fd = -1;
  QSet<int> pressed;
  bool openDevice() {
    if (fd >= 0)
      return true;
    fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
      return false;
    auto require = [this](int ret) {
      if (ret >= 0)
        return true;
      ::close(fd);
      fd = -1;
      return false;
    };
    if (!require(ioctl(fd, UI_SET_EVBIT, EV_KEY)))
      return false;
    for (auto item : keyList())
      if (!require(ioctl(fd, UI_SET_KEYBIT, item.second)))
        return false;
    if (!require(ioctl(fd, UI_SET_KEYBIT, BTN_LEFT)) ||
        !require(ioctl(fd, UI_SET_EVBIT, EV_REL)) ||
        !require(ioctl(fd, UI_SET_RELBIT, REL_X)) ||
        !require(ioctl(fd, UI_SET_RELBIT, REL_Y)))
      return false;
    uinput_setup setup{};
    setup.id.bustype = BUS_USB;
    setup.id.vendor = 0x5350;
    setup.id.product = 0x4e;
    strcpy(setup.name, "Pulswyn PTT");
    return require(ioctl(fd, UI_DEV_SETUP, &setup)) &&
           require(ioctl(fd, UI_DEV_CREATE));
  }
  bool send(int key, bool down) {
    if (fd < 0)
      return false;
    if (pressed.contains(key) == down)
      return true;
    input_event events[2]{};
    events[0].type = EV_KEY;
    events[0].code = key;
    events[0].value = down;
    events[1].type = EV_SYN;
    events[1].code = SYN_REPORT;
    if (::write(fd, events, sizeof events) != sizeof events) {
      destroy();
      return false;
    }
    if (down)
      pressed.insert(key);
    else
      pressed.remove(key);
    return true;
  }
  void destroy() {
    if (fd >= 0) {
      ioctl(fd, UI_DEV_DESTROY);
      ::close(fd);
      fd = -1;
    }
    pressed.clear();
  }
  ~Keyboard() { destroy(); }
};
struct Rule {
  int key, condition;
  bool hot, toggle;
  QStringList names;
};
bool allowed(const Rule &r) {
  if (!r.condition)
    return true;
  if (r.condition == 2) {
    for (auto pid :
         QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
      if (!pid.toUInt())
        continue;
      QFile file("/proc/" + pid + "/comm");
      if (file.open(QIODevice::ReadOnly) &&
          r.names.contains(
              QString::fromUtf8(file.readLine()).trimmed().toLower()))
        return true;
    }
    return false;
  }
  QProcess cmd;
  cmd.start("hyprctl", {"-j", "activewindow"});
  if (!cmd.waitForFinished(250)) {
    cmd.kill();
    cmd.waitForFinished(100);
    return false;
  }
  auto obj = QJsonDocument::fromJson(cmd.readAllStandardOutput()).object();
  if (r.condition == 1)
    return obj["fullscreen"].toInt() > 0;
  return !obj.isEmpty() && r.names.contains(obj["class"].toString().toLower());
}
} // namespace
struct Integrations::Impl : QObject {
  Ducker duck;
  Keyboard kb;
  bool enabled = false, reduce = false, active = false;
  int before = 100, after = 150, percent = 35;
  QList<Rule> rules;
  QStringList names;
  QHash<int, bool> live;
  QTimer tail;
  QString reason;
  Impl() {
    tail.setSingleShot(true);
    connect(&tail, &QTimer::timeout, this, [this] { finish(false); });
    load();
  }
  void load() {
    QSettings s;
    s.beginGroup("integration");
    bool safe = qEnvironmentVariableIsSet("SPN_TARGET") ||
                qEnvironmentVariableIsSet("SPN_INSTANCE");
    enabled = !safe && s.value("enabled", false).toBool();
    reduce = !safe && s.value("duck", false).toBool();
    before = qBound(0, s.value("before", 100).toInt(), 3000);
    after = qBound(0, s.value("after", 150).toInt(), 3000);
    percent = qBound(0, s.value("percent", 35).toInt(), 100);
    names = splitNames(s.value("names").toString());
    rules.clear();
    for (int i = 0; i < 4; i++) {
      s.beginGroup(QString::number(i));
      if (s.value("on", i == 0).toBool()) {
        int code = s.value("key", KEY_F13 + i).toInt();
        for (auto item : keyList())
          if (item.second == code)
            rules.append({code, s.value("condition", 0).toInt(),
                          s.value("hot", true).toBool(),
                          s.value("toggle", false).toBool(),
                          splitNames(s.value("apps").toString())});
      }
      s.endGroup();
    }
    reason.clear();
    if (enabled && !rules.empty()) {
      if (!kb.openDevice())
        reason = L("Нет доступа к /dev/uinput");
    } else
      kb.destroy();
  }
  void send(int code, bool down) {
    if (!kb.send(code, down))
      reason = L("Ошибка виртуальной клавиатуры");
  }
  QHash<int, int> taps;
  void tap(int code, bool sync) {
    if (kb.pressed.contains(code)) {
      send(code, false);
      QThread::msleep(15);
    }
    send(code, true);
    int seq = ++taps[code];
    if (sync) {
      QThread::msleep(45);
      send(code, false);
    } else
      QTimer::singleShot(45, this, [this, code, seq] {
        if (taps.value(code) == seq)
          send(code, false);
      });
  }
  void finish(bool sync) {
    tail.stop();
    for (auto it = live.cbegin(); it != live.cend(); ++it) {
      if (it.value())
        tap(it.key(), sync);
      else
        send(it.key(), false);
    }
    live.clear();
    if (sync) {
      for (auto key : kb.pressed.values()) {
        ++taps[key];
        send(key, false);
      }
    }
  }
  void shutdown() {
    active = false;
    finish(true);
    duck.change(false, percent, names);
  }
  ~Impl() override { shutdown(); }
  void playback(bool playing, int mode, bool hot) {
    if (reduce)
      duck.change(playing, percent, names);
    bool should = enabled && playing && (mode & 2);
    if (!should) {
      if (active) {
        active = false;
        if (after && mode & 2)
          tail.start(after);
        else
          finish(false);
      } else if (!(mode & 2) && tail.isActive())
        finish(false);
      return;
    }
    if (active)
      return;
    active = true;
    tail.stop();
    if (kb.fd < 0)
      return;
    reason.clear();
    QHash<int, bool> wanted;
    for (auto &r : rules)
      if ((!r.hot || hot) && allowed(r))
        wanted.insert(r.key, r.toggle);
    for (auto k : live.keys())
      if (!wanted.contains(k)) {
        if (live.take(k))
          tap(k, false);
        else
          send(k, false);
      }
    for (auto k : wanted.keys())
      if (!live.contains(k)) {
        if (wanted[k])
          tap(k, false);
        else
          send(k, true);
        live.insert(k, wanted[k]);
      }
    if (live.isEmpty())
      reason = L("Условия автоклавиш не выполнены");
  }
};
Integrations::Integrations() : d(new Impl) {
  connect(qApp, &QCoreApplication::aboutToQuit, this,
          [this] { d->shutdown(); });
}
Integrations::~Integrations() = default;
void Integrations::playback(bool active, int mode, bool byHotkey) {
  d->playback(active, mode, byHotkey);
}
int Integrations::preRoll(int mode, bool byHotkey) const {
  if (d->enabled && (mode & 2) && d->kb.fd >= 0)
    for (auto &r : d->rules)
      if (!r.hot || byHotkey)
        return d->before;
  return 0;
}
QString Integrations::status() const {
  QString text = L("Автоклавиши — ");
  text += !d->reason.isEmpty() ? d->reason
          : !d->enabled        ? L("выкл.")
                               : QString(L("активно %1 из %2"))
                                     .arg(d->live.size())
                                     .arg(d->rules.size());
  text += L(" · Приглушение — ");
  text += !d->reduce       ? L("выкл.")
          : d->duck.failed ? L("ошибка PulseAudio")
                           : QString(L("потоков %1")).arg(d->duck.count.load());
  return text;
}

QWidget *Integrations::settingsPage() {
  auto area = new QScrollArea;
  auto page = new QWidget;
  area->setWidgetResizable(true);
  area->setWidget(page);
  auto layout = new QVBoxLayout(page);
  auto form = new QFormLayout;
  form->setRowWrapPolicy(QFormLayout::WrapLongRows);
  layout->addLayout(form);
  QSettings s;
  s.beginGroup("integration");
  auto enabled = new QCheckBox(L("Нажимать клавиши при передаче в микрофон"));
  enabled->setChecked(d->enabled);
  form->addRow(enabled);
  auto hint = new QLabel(L("Нажатия получает активное окно. Выберите отдельную ") + L("клавишу Push-to-Talk без конфликтов. Используйте ") + L("удержание, если приложение может терять фокус."));
  hint->setWordWrap(true);
  form->addRow(hint);
  auto spin = [](int value, int max, QString unit) {
    auto field = new QSpinBox;
    field->setRange(0, max);
    field->setSuffix(unit);
    field->setValue(value);
    return field;
  };
  auto before = spin(d->before, 3000, L(" мс")),
       after = spin(d->after, 3000, L(" мс"));
  form->addRow(L("До начала звука"), before);
  form->addRow(L("После окончания"), after);
  auto tabs = new QTabWidget;
  form->addRow(tabs);
  struct Fields {
    QCheckBox *on, *hot;
    QComboBox *key, *how, *condition;
    QLineEdit *apps;
  };
  QList<Fields> fields;
  for (int i = 0; i < 4; i++) {
    s.beginGroup(QString::number(i));
    auto panel = new QWidget;
    tabs->addTab(panel, QString("PTT %1").arg(i + 1));
    auto f = new QFormLayout(panel);
    f->setRowWrapPolicy(QFormLayout::WrapLongRows);
    Fields w{new QCheckBox(L("Правило включено")),
             new QCheckBox(L("Только при запуске горячей клавишей")),
             new QComboBox,
             new QComboBox,
             new QComboBox,
             new QLineEdit};
    w.on->setChecked(s.value("on", i == 0).toBool());
    w.hot->setChecked(s.value("hot", true).toBool());
    for (auto item : keyList())
      w.key->addItem(item.first, item.second);
    w.key->setCurrentIndex(
        qMax(0, w.key->findData(s.value("key", KEY_F13 + i).toInt())));
    w.how->addItems({L("Удерживать"), L("Нажать в начале и в конце")});
    w.how->setCurrentIndex(s.value("toggle", false).toBool());
    w.condition->addItems({L("Всегда"), L("Полноэкранное окно"), L("Запущен процесс"),
                           L("Активно окно Hyprland")});
    w.condition->setCurrentIndex(s.value("condition", 0).toInt());
    w.apps->setPlaceholderText(L("Имена процессов или классы через запятую"));
    w.apps->setText(s.value("apps").toString());
    w.apps->setEnabled(w.condition->currentIndex() >= 2);
    connect(w.condition, &QComboBox::currentIndexChanged, w.apps,
            [w](int i) { w.apps->setEnabled(i >= 2); });
    f->addRow(w.on);
    f->addRow(w.hot);
    f->addRow(L("Клавиша"), w.key);
    f->addRow(L("Действие"), w.how);
    f->addRow(L("Условие"), w.condition);
    f->addRow(L("Приложения"), w.apps);
    fields << w;
    s.endGroup();
  }
  auto reduce = new QCheckBox(L("Приглушать приложения на время звука"));
  reduce->setChecked(d->reduce);
  form->addRow(reduce);
  auto percent = spin(d->percent, 100, " %");
  form->addRow(L("Оставить громкость"), percent);
  auto names = new QLineEdit(s.value("names").toString());
  names->setPlaceholderText(L("Все потоки или список через запятую"));
  names->setToolTip(
      L("Точное имя приложения или программы, например vesktop, firefox"));
  form->addRow(L("Приложения"), names);
  auto save = new QPushButton(L("Применить"));
  layout->addWidget(save);
  auto label = new QLabel(status());
  label->setWordWrap(true);
  layout->addWidget(label);
  layout->addStretch();
  connect(save, &QPushButton::clicked, this, [=, this] {
    QSet<int> assigned;
    for (auto &w : fields)
      if (w.on->isChecked()) {
        int k = w.key->currentData().toInt();
        if (assigned.contains(k) || (w.condition->currentIndex() >= 2 &&
                                     splitNames(w.apps->text()).isEmpty())) {
          QMessageBox::warning(page, L("Правила PTT"),
                               L("Выберите разные клавиши и заполните список ") + L("приложений для выбранного условия."));
          return;
        }
        assigned.insert(k);
      }
    QSettings st;
    st.beginGroup("integration");
    st.setValue("enabled", enabled->isChecked());
    st.setValue("before", before->value());
    st.setValue("after", after->value());
    st.setValue("duck", reduce->isChecked());
    st.setValue("percent", percent->value());
    st.setValue("names", names->text());
    int i = 0;
    for (auto &w : fields) {
      st.beginGroup(QString::number(i++));
      st.setValue("on", w.on->isChecked());
      st.setValue("hot", w.hot->isChecked());
      st.setValue("key", w.key->currentData());
      st.setValue("condition", w.condition->currentIndex());
      st.setValue("toggle", w.how->currentIndex() == 1);
      st.setValue("apps", w.apps->text());
      st.endGroup();
    }
    st.sync();
    d->shutdown();
    d->load();
    label->setText(status());
  });
  return area;
}
void Integrations::reload(){ d->shutdown(); d->load(); }
