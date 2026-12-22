#include "translations/i18n.h"
#include "keys.h"
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocalSocket>
#include <QMessageBox>
#include <QMouseEvent>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <xkbcommon/xkbcommon.h>

namespace {
const QString cleanup = "for _,b in ipairs(spnative_hotkeys or {}) do "
                        "b:remove() end spnative_hotkeys={} ";
const QString marker = "Soundpad Native • ";
QByteArray ctl(QStringList args) {
  QProcess p;
  p.start("/usr/bin/hyprctl", args);
  if (!p.waitForFinished(1500)) {
    p.kill();
    p.waitForFinished(200);
    return {};
  }
  return p.exitCode() == 0 ? p.readAllStandardOutput().trimmed() : QByteArray();
}
QString modifierString(int mask) {
  QString key;
  if (mask & 4)
    key += "CTRL+";
  if (mask & 8)
    key += "ALT+";
  if (mask & 1)
    key += "SHIFT+";
  if (mask & 64)
    key += "SUPER+";
  return key;
}
QString canonical(QString raw) {
  QStringList parts = raw.simplified().remove(' ').split('+');
  auto name = parts.takeLast();
  int mask = 0;
  for (auto mod : parts) {
    mod = mod.toUpper();
    if (mod == "CTRL")
      mask |= 4;
    else if (mod == "ALT")
      mask |= 8;
    else if (mod == "SHIFT")
      mask |= 1;
    else if (mod == "SUPER" || mod == "META")
      mask |= 64;
    else
      return {};
  }
  if (name.contains(QRegularExpression(
          "^(mouse:(27[2-9]|28[0-7])|mouse_up|mouse_down)$")))
    return modifierString(mask) + name;
  if (!name.contains(QRegularExpression("^[A-Za-z0-9_]+$")))
    return {};
  auto sym = xkb_keysym_from_name(name.toLatin1().constData(),
                                  XKB_KEYSYM_CASE_INSENSITIVE);
  char buf[128];
  if (!sym ||
      xkb_keysym_get_name(xkb_keysym_to_lower(sym), buf, sizeof buf) <= 0)
    return {};
  return modifierString(mask) + QString::fromLatin1(buf);
}
QSet<QString> occupied(bool &ok) {
  auto json = QJsonDocument::fromJson(ctl({"-j", "binds"}));
  ok = json.isArray();
  QSet<QString> taken;
  for (auto value : json.array()) {
    auto b = value.toObject();
    if (!b["description"].toString().startsWith(marker))
      taken.insert(canonical(modifierString(b["modmask"].toInt()) +
                             b["key"].toString()));
  }
  return taken;
}
class Capture : public QLineEdit {
public:
  using QLineEdit::QLineEdit;
  void mousePressEvent(QMouseEvent *e) override {
    if (!isReadOnly() || e->button() == Qt::LeftButton) {
      QLineEdit::mousePressEvent(e);
      return;
    }
    int code = e->button() == Qt::RightButton     ? 273
               : e->button() == Qt::MiddleButton  ? 274
               : e->button() == Qt::BackButton    ? 275
               : e->button() == Qt::ForwardButton ? 276
                                                  : -1;
    if (code > 0)
      setText(modifiers(e->modifiers()) + "mouse:" + QString::number(code));
  }
  QString modifiers(Qt::KeyboardModifiers m) {
    return modifierString((m.testFlag(Qt::ControlModifier) ? 4 : 0) |
                          (m.testFlag(Qt::AltModifier) ? 8 : 0) |
                          (m.testFlag(Qt::ShiftModifier) ? 1 : 0) |
                          (m.testFlag(Qt::MetaModifier) ? 64 : 0));
  }
  void wheelEvent(QWheelEvent *e) override {
    if (isReadOnly()) {
      setText(modifiers(e->modifiers()) +
              (e->angleDelta().y() > 0 ? "mouse_up" : "mouse_down"));
      e->accept();
    }
  }
  void keyPressEvent(QKeyEvent *e) override {
    if (!isReadOnly()) {
      QLineEdit::keyPressEvent(e);
      return;
    }
    if (e->key() == Qt::Key_Escape) {
      e->ignore();
      return;
    }
    if (e->key() == Qt::Key_Control || e->key() == Qt::Key_Shift ||
        e->key() == Qt::Key_Alt || e->key() == Qt::Key_Meta ||
        e->isAutoRepeat())
      return;
    const auto mods = e->modifiers();
    int mask = (mods.testFlag(Qt::ControlModifier) ? 4 : 0) |
               (mods.testFlag(Qt::AltModifier) ? 8 : 0) |
               (mods.testFlag(Qt::ShiftModifier) ? 1 : 0) |
               (mods.testFlag(Qt::MetaModifier) ? 64 : 0);
    char buf[128];
    if (xkb_keysym_get_name(e->nativeVirtualKey(), buf, sizeof buf) <= 0)
      return;
    QString key(buf);
    if (e->key() >= Qt::Key_A && e->key() <= Qt::Key_Z)
      key = QChar(e->key());
    auto result = canonical(modifierString(mask) + key);
    if (!result.isEmpty())
      setText(result);
  }
};
} // namespace
Keys::Keys() : events(new QLocalSocket(this)) {
  connect(events, &QLocalSocket::readyRead, this, [this] {
    while (events->canReadLine()) {
      if (events->readLine().startsWith("configreloaded>>")) {
        changed = false;
        QTimer::singleShot(200, this, [this] { sync(current); });
      }
    }
  });
  if (qEnvironmentVariableIsSet("HYPRLAND_INSTANCE_SIGNATURE"))
    events->connectToServer(
        qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/" +
        qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE") + "/.socket2.sock");
}
Keys::~Keys() {
  if (changed)
    ctl({"eval", cleanup});
}

void Keys::sync(QMap<QString, QString> commands) {
  bool pass = QSettings().value("passkeys").toBool();
  if (current == commands && property("pass").toBool() == pass && changed &&
      info.startsWith("Hyprland •"))
    return;
  setProperty("pass", pass);
  current = commands;
  bool ok;
  auto taken = occupied(ok);
  if (!ok) {
    info = L("Hyprland недоступен");
    return;
  }
  QStringList failed;
  QString script = cleanup;
  int count = 0;
  const QRegularExpression commandPattern(
      "^(recsource|recsink|recstop|recordtoggle|recordpause|floatpads|"
      "randommic|randomlocal|randomall|seekback|seekforward|catnext|catprev|"
      "disablekeys|autokeys|ttsplay|ttslocal|ttsmic|num(index|code|group)[0-9]|"
      "numdone(index|code|group)|stop|random|mode|up|down|mute|block|speaker|"
      "mic|both|padprev|padnext|"
      "local|send|tts|show|pad[1-6]|row(10|[1-9])|previous|again|pause|prev|"
      "next|(play|category) [A-Za-z0-9_{}-]+)$");
  for (auto i = commands.cbegin(); i != commands.cend(); ++i) {
    if (i.value().isEmpty())
      continue;
    const auto key = canonical(i.value());
    if (key.isEmpty() || taken.contains(key) ||
        !commandPattern.match(i.key()).hasMatch()) {
      failed.append(i.value());
      continue;
    }
    taken.insert(key);
    script +=
        QString(
            "table.insert(spnative_hotkeys,hl.bind('%1',hl.dsp.exec_"
            "cmd('~/.local/bin/soundpad-native hot "
            "%2'),{description='%3%2',dont_inhibit=true,non_consuming=%4})) ")
            .arg(QString(key).replace("+", " + "), i.key(), marker,
                 pass ? "true" : "false");
    ++count;
  }
  changed = true;
  if (ctl({"eval", script}) != "ok") {
    info = L("Не удалось применить сочетания Hyprland");
    return;
  }
  info = QString(L("Hyprland • назначено %1")).arg(count);
  if (!failed.isEmpty())
    info += L(" • конфликт или ошибка — ") + failed.join(", ");
}

QString Keys::capture(QWidget *parent, QString existing) {
  QDialog d(parent);
  d.setWindowTitle(L("Глобальная клавиша"));
  QVBoxLayout box(&d);
  box.addWidget(new QLabel(L("Нажмите сочетание или введите его вручную")));
  auto field = new Capture(existing);
  field->setReadOnly(true);
  field->setPlaceholderText("CTRL+ALT+KP_1");
  box.addWidget(field);
  auto manual = new QCheckBox(L("Ввести вручную"));
  box.addWidget(manual);
  connect(manual, &QCheckBox::toggled, &d, [field](bool on) {
    field->setReadOnly(!on);
    field->setFocus();
    field->selectAll();
  });
  auto buttons = new QDialogButtonBox;
  auto accept = buttons->addButton(L("Применить"), QDialogButtonBox::AcceptRole);
  auto clear = buttons->addButton(L("Снять"), QDialogButtonBox::ResetRole);
  buttons->addButton(L("Отмена"), QDialogButtonBox::RejectRole);
  box.addWidget(buttons);
  QString result;
  connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  connect(clear, &QPushButton::clicked, &d, [&] {
    result = QStringLiteral("");
    d.accept();
  });
  connect(accept, &QPushButton::clicked, &d, [&] {
    auto value = canonical(field->text());
    bool ok;
    auto used = occupied(ok);
    for (auto item : std::as_const(current))
      if (canonical(item) != canonical(existing))
        used.insert(canonical(item));
    if (value.startsWith("mouse:") || value.startsWith("mouse_")) {
      QMessageBox::warning(
          &d, L("Мышь"),
          L("Используйте кнопку мыши или колесо вместе с модификатором."));
      return;
    }
    if (value.isEmpty() || used.contains(value)) {
      QMessageBox::warning(&d, L("Горячие клавиши"),
                           value.isEmpty() ? L("Неизвестное сочетание")
                                           : L("Сочетание уже занято"));
      return;
    }
    result = value;
    d.accept();
  });
  d.exec();
  return result;
}
