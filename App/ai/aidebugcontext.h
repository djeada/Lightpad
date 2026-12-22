#ifndef AIDEBUGCONTEXT_H
#define AIDEBUGCONTEXT_H

#include "../dap/dapclient.h"
#include "aicontext.h"

#include <QPointer>

// What the debugger shows at one stop. Built from what the adapter has
// already reported plus the variables of one frame. No expression is ever
// evaluated and the program is never resumed.
struct AiDebugSnapshot {
  struct Variable {
    QString scope;
    QString name;
    QString type;
    QString value;
    bool sensitive = false;
  };
  int generation = 0;
  QDateTime taken;
  QString session;
  QString reason;
  QString exception;
  int threadId = 0;
  QList<DapStackFrame> frames;
  int frameId = 0;
  QList<Variable> variables;
  QList<Variable> watches;
  QStringList omitted; // What was left out, and why.

  // Values of sensitive-looking variables are only written out on request.
  QString text(bool current, bool includeSensitive,
               const AiPathPolicy &policy) const;
  int sensitiveCount() const;
};

class AiDebugCollector : public QObject {
  Q_OBJECT
public:
  using Done =
      std::function<void(const AiDebugSnapshot &, const QString &error)>;
  explicit AiDebugCollector(QObject *parent = nullptr);

  // Follows this client's stops; null when there is no session.
  void setClient(DapClient *client, const QString &sessionName);
  bool isStopped() const { return m_stopped && m_client; }
  // `frameId` is the frame the user is looking at, or 0 for the top one.
  void collect(int frameId, Done done);
  // Whether the program has not moved since the snapshot.
  bool isCurrent(const AiDebugSnapshot &snapshot) const {
    return isStopped() && snapshot.generation == m_generation;
  }

  static constexpr int MaxFrames = 20;
  static constexpr int MaxVariables = 80;
  static constexpr int MaxValueLength = 200;

signals:
  void stoppedChanged();

private:
  void moved(bool stopped);
  void requestScopes();
  void requestVariables();
  void finish(const QString &error = QString());

  QPointer<DapClient> m_client;
  QString m_session;
  bool m_stopped = false;
  int m_generation = 0;
  DapStoppedEvent m_event;

  Done m_done;
  AiDebugSnapshot m_snapshot;
  QList<DapScope> m_scopes;
  int m_request = 0;
};

#endif
