#pragma once
#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>

class Audio final : public QObject {
public:
  Audio();
  ~Audio();
  void play(QString path, float gain, bool overlap, bool loop, bool normalize,
            int route = 0, QString key = {});
  void options(float db, bool block, int delayMs, float rmsDb, bool dynamic);
  void setGain(QString key, float gain);
  void repeat(bool on);
  void beginMeasure();
  double endMeasure();
  bool limiting();
  void pause();
  bool paused();
  int outputMask();
  void setPaused(bool on);
  void stop();
  void seek(double seconds);
  void configure(int mode, float voice, float fx, float speakers);
  void devices(QString source, QString sink);
  void additionalSources(QStringList names);
  double position();
  double duration();
  float level(int index);
  QString status();
  bool active();

private:
  struct Impl;
  std::unique_ptr<Impl> d;
};
