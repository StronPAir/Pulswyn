#pragma once
#include <QObject>
#include <QMap>
class QWidget;
class QLocalSocket;
class Keys : public QObject {
    QMap<QString,QString> current;
    QString info;
    QLocalSocket *events;
    bool changed=false;
public:
    Keys();
    ~Keys() override;
    void sync(QMap<QString,QString> commandToShortcut);
    QString capture(QWidget *parent,QString existing);
    QString status() const {return info;}
};
