#pragma once
#include <QObject>
#include <memory>
class QWidget;
class Integrations : public QObject {
  struct Impl;
  std::unique_ptr<Impl> d;

public:
  Integrations();
  ~Integrations() override;
  void reload();
  QWidget *settingsPage();
  void playback(bool active, int mode, bool byHotkey);
  int preRoll(int mode, bool byHotkey) const;
  QString status() const;
};
