#ifndef AISERVICE_H
#define AISERVICE_H

#include "aiprovider.h"
#include "aisettings.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <map>

// Owns the settings, the connections and the transport. Creating it, loading
// settings and opening a project contact no server; that only happens when
// the user checks a connection or sends something.
class AiService : public QObject {
  Q_OBJECT
public:
  enum class State { Unknown, Checking, Ready, Failed, Disconnected };
  struct Status {
    State state = State::Unknown;
    QString message;
    QList<AiModelInfo> models;
    QDateTime checked;
  };

  // Without a transport, the real network is used.
  explicit AiService(IAiTransport *transport = nullptr,
                     QObject *parent = nullptr);
  ~AiService() override;
  static AiService &instance();

  const AiSettings &settings() const { return m_settings; }
  // Applies, saves and announces new settings.
  void setSettings(const AiSettings &settings);
  void loadSettings();

  AiProviderRegistry &providers() { return m_registry; }
  // Drops provider objects, before a plugin that made them goes away.
  void resetProviders();

  Status status(const QString &connectionId) const {
    return m_status.value(connectionId);
  }
  // Asks the server for its models. The only automatic follow-up is reading
  // the details of the selected ones.
  void check(const QString &connectionId);
  // Stops everything in flight and refuses requests until check().
  void disconnectConnection(const QString &connectionId);
  // A one-off question to an address that is not saved, for the setup page.
  AiReply *probe(const AiConnection &connection);

  // Null when the task can be used, otherwise what to do about it.
  QString problem(AiTask task) const;
  bool isReady(AiTask task) const { return problem(task).isEmpty(); }
  AiSettings::TaskModel taskModel(AiTask task) const {
    return m_settings.tasks.value(task);
  }
  // "model on connection", for labels.
  QString describeTask(AiTask task) const;

  // What is known about the task's model; only the id when nothing is.
  AiModelInfo model(AiTask task) const;
  void ensureModelInfo(AiTask task, QObject *context,
                       std::function<void(const AiModelInfo &)> done);

  // Tokens left for the prompt once the answer has its share.
  int promptBudget(AiTask task) const;

  // The model and connection come from the task; empty limits are filled in.
  AiReply *chat(AiTask task, AiChatRequest request);
  AiReply *complete(AiCompletionRequest request);
  // A server may need minutes to load a model, longer than anybody waits for
  // a suggestion, and gives up when the request is cancelled. So the model is
  // loaded first, by a request without the user's text that is left to finish.
  bool isWarm(AiTask task) const;
  void warmUp(AiTask task, QObject *context,
              std::function<void(const AiResult &)> done);
  // For the workbench, which measures models that no task uses.
  IAiProvider *provider(const QString &connectionId);
  AiReply *track(const QString &connectionId, AiReply *reply);

  int activeRequests() const;
  AiNetworkTransport *network() const { return m_network; }

signals:
  void settingsChanged();
  void statusChanged(const QString &connectionId);
  void activityChanged();

private:
  int contextTokens(AiTask task) const;
  void noteAnswer(AiTask task, AiReply *reply);
  void setStatus(const QString &connectionId, State state,
                 const QString &message = QString());
  void cancelAll(const QString &connectionId);
  static QString modelKey(const QString &connectionId, const QString &model) {
    return connectionId + QLatin1Char('\n') + model;
  }

  AiSettings m_settings;
  AiProviderRegistry m_registry;
  AiNetworkTransport *m_network = nullptr;
  IAiTransport *m_transport;
  std::map<QString, std::unique_ptr<IAiProvider>> m_providers;
  QHash<QString, Status> m_status;
  QHash<QString, AiModelInfo> m_models;
  QMultiHash<QString, QPointer<AiReply>> m_active;
  QHash<QString, QElapsedTimer> m_lastAnswer;
  QHash<QString, QPointer<AiReply>> m_warming;
  int m_checkGeneration = 0;
  QHash<QString, int> m_checks;
};

#endif
