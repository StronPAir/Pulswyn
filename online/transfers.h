#pragma once
#include <QAudioOutput>
#include <QMediaPlayer>
#include <QtNetwork>
#include <QtWidgets>
class Catalog;

// The preview path deliberately has no Audio or Integrations dependency.
class Transfers : public QDialog {
  Q_OBJECT
public:
  using Row = QJsonObject;
  explicit Transfers(Catalog *, QNetworkAccessManager *transport = nullptr);
  ~Transfers() override;
  std::function<QStringList()> categories;
  std::function<QList<Row>()> library;
  std::function<void(Row)> append;
  std::function<void(QString, QString)> navigate;
  std::function<void(QString)> notice;
  bool busy() const;
  void syncLibrary();
  void enqueue(Row row, bool preview = false);
  void stop();
  void cancel(int index);

private:
  struct Job;
  using Task = std::shared_ptr<Job>;
  Catalog *catalog;
  QNetworkAccessManager *net;
  QAudioOutput output;
  QMediaPlayer player;
  QSettings prefs;
  Task audition;
  QList<Task> jobs;
  QTreeWidget *list;
  QProgressBar *overall;
  QComboBox *category;
  QSpinBox *limit;
  QLineEdit *location;
  QString cache;
  bool closing = false;
  void checkPreview(Task, QString path, QString expected);
  void pump();
  void start(Task, QUrl);
  void validate(Task);
  void finish(Task, QString error = {});
  void updateProgress(Task);
  void playFile(Task, QString path);
  void showManager();
  void showEvent(QShowEvent *) override;
  void addHistory(Row);
  void action(QString name);
};
