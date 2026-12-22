#ifndef AIBENCHMARK_H
#define AIBENCHMARK_H

#include "aiservice.h"

#include <QElapsedTimer>

// One prompt run on one model.
struct AiMeasurement {
  QString connection;
  QString server; // Type and address.
  QString model;
  QString task;
  QDateTime time;
  AiSampling sampling;
  QString error;
  double firstTokenMs = -1;     // Measured here.
  double totalMs = -1;          // Measured here.
  int outputTokens = -1;        // Reported by the server.
  bool tokensEstimated = false; // Counted from the text instead.
  double tokensPerSecond = -1;
  bool speedMeasured = false; // From our clock rather than the server's.
  qint64 memoryBytes = -1;    // Reported by the server.
  bool checked = false;       // Whether the answer looked right.
  bool correct = false;

  QJsonObject toJson() const;
  static AiMeasurement fromJson(const QJsonObject &object);
};

// Compares models on small fixed prompts, one request at a time.
class AiBenchmark : public QObject {
  Q_OBJECT
public:
  struct Task {
    QString id;
    QString title;
    QString prompt;
    int maxTokens;
    std::function<bool(const QString &)> check;
  };
  struct Target {
    QString connectionId;
    QString model;
  };

  explicit AiBenchmark(AiService &service, QObject *parent = nullptr);
  static const QList<Task> &tasks();

  void run(const QList<Target> &targets, int repetitions);
  void cancel();
  bool isRunning() const { return m_running; }

  static QString resultsFile();
  static QList<AiMeasurement> loadResults(const QString &file = QString());
  static bool saveResults(const QList<AiMeasurement> &results,
                          const QString &file = QString());

signals:
  void progress(int done, int total, const QString &what);
  void measured(const AiMeasurement &measurement);
  void finished(bool cancelled);

private:
  void next();

  struct Job {
    Target target;
    int task;
  };
  AiService &m_service;
  QList<Job> m_jobs;
  int m_total = 0;
  bool m_running = false;
  int m_generation = 0;
  QPointer<AiReply> m_reply;
};

#endif
