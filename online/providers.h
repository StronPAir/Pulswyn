#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <functional>

namespace Online {
using Callback = std::function<void(QJsonArray rows, QString error, bool more)>;
bool allowedMedia(QUrl url);
QStringList providers();
void setFreesoundKey(QString key);
// One manager per search generation. Destroy it to cancel all its subqueries.
void search(QNetworkAccessManager *net, QString source, QString query, int page,
            Callback done);
} // namespace Online
