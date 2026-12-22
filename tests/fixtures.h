#pragma once
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
class FixtureReply final : public QNetworkReply {
  QByteArray body;

public:
  FixtureReply(QObject *owner, const QNetworkRequest &req, int status,
               QByteArray bytes, bool slow)
      : QNetworkReply(owner), body(bytes) {
    setRequest(req);
    setUrl(req.url());
    setOperation(QNetworkAccessManager::GetOperation);
    setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
    if (status == 429)
      setRawHeader("Retry-After", "30");
    open(QIODevice::ReadOnly);
    QTimer::singleShot(0, this, [this, slow] {
      if (slow) {
        auto tail = body.right(4096);
        body.chop(4096);
        emit readyRead();
        QTimer::singleShot(1800, this, [this, tail] {
          if (isFinished()) return;
          body = tail;
          emit readyRead();
          setFinished(true);
          emit finished();
        });
        return;
      }
      emit readyRead();
      if (!isFinished()) {
        setFinished(true);
        emit finished();
      }
    });
  }
  void abort() override {
    setError(OperationCanceledError, "Canceled");
    setFinished(true);
    emit finished();
  }
  qint64 bytesAvailable() const override {
    return body.size() + QNetworkReply::bytesAvailable();
  }
  qint64 readData(char *dest, qint64 count) override {
    if (body.isEmpty())
      return -1;
    auto n = qMin<qint64>(count, body.size());
    memcpy(dest, body.constData(), n);
    body.remove(0, n);
    return n;
  }
};
struct Fixtures final : QNetworkAccessManager {
  int status = 200;
  bool slow = false;
  int calls = 0;
  QByteArray body;
  QUrl url;
  QNetworkReply *createRequest(Operation, const QNetworkRequest &req,
                               QIODevice *) override {
    ++calls;
    url = req.url();
    return new FixtureReply(this, req, status, body, slow);
  }
};
