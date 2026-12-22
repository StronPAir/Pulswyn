#pragma once
#include <QString>
#include <functional>
class QWidget;
void editSound(QWidget *parent, QString path, std::function<void(QString)> add);
QWidget *recordSound(QWidget *parent, std::function<void(QString)> add);

void recordAction(QWidget *widget, bool pause);
void recordFrom(QWidget *recorder, bool mic);
int recordingPeak(QWidget *recorder);
int recordingPosition(QWidget *recorder);
void stopRecording(QWidget *recorder);
