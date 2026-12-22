#pragma once
#include <QJsonObject>
#include <QWidget>
#include <memory>

class Catalog : public QWidget {
  Q_OBJECT
public:
  explicit Catalog(QWidget *parent = nullptr);
  ~Catalog() override;
  void setWaveform(QByteArray peaks);
  void setPreview(QJsonObject item, int permille, bool playing);
  void setDownload(QJsonObject item, int percent, QString path = {});
  void resetAdded();
  void showNotice(QString message);
signals:
  void importLocal(QStringList paths);
  void preview(QJsonObject item);
  void stopPreview();
  void pausePreview();
  void download(QJsonObject item);
  void showDownloads();
  void clearDownloads();
  void volumeChanged(int percent);
  void seek(int permille);
  void networkEnabled(bool enabled);

protected:
  void showEvent(QShowEvent *) override;
  void resizeEvent(QResizeEvent *) override;

private:
  struct State;
  std::unique_ptr<State> d;
};
