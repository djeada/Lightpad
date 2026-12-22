#include "aiservice.h"

#include "../core/logging/logger.h"

AiService::AiService(IAiTransport *transport, QObject *parent)
    : QObject(parent), m_transport(transport) {
  if (!m_transport) {
    m_network = new AiNetworkTransport(this);
    m_transport = m_network;
  }
}

AiService::~AiService() {
  for (const QPointer<AiReply> &reply : std::as_const(m_active)) {
    if (reply) {
      reply->disconnect();
      delete reply;
    }
  }
}

AiService &AiService::instance() {
  static AiService service;
  return service;
}

void AiService::loadSettings() {
  m_settings = AiSettings::load();
  if (m_network)
    m_network->setPolicy({m_settings.offlineOnly});
  resetProviders();
  emit settingsChanged();
}

void AiService::setSettings(const AiSettings &settings) {
  QStringList changed;
  for (const AiConnection &before : std::as_const(m_settings.connections)) {
    const AiConnection *now = settings.connection(before.id);
    if (!now || now->toJson() != before.toJson() ||
        now->sessionKey != before.sessionKey)
      changed << before.id;
  }
  const bool nowOffline = settings.offlineOnly && !m_settings.offlineOnly;
  m_settings = settings;
  if (m_network)
    m_network->setPolicy({m_settings.offlineOnly});
  for (const QString &id : std::as_const(changed)) {
    cancelAll(id);
    m_providers.erase(id);
    m_status.remove(id);
    m_models.removeIf([&id](QHash<QString, AiModelInfo>::iterator entry) {
      return entry.key().startsWith(id + QLatin1Char('\n'));
    });
  }
  if (nowOffline) {
    // Requests already on their way to a remote server must stop too.
    for (const AiConnection &connection :
         std::as_const(m_settings.connections)) {
      if (!connection.isLoopback())
        cancelAll(connection.id);
    }
  }
  m_settings.save();
  emit settingsChanged();
  for (const QString &id : std::as_const(changed))
    emit statusChanged(id);
}

void AiService::resetProviders() {
  for (const QString &id : m_active.uniqueKeys())
    cancelAll(id);
  m_providers.clear();
}

void AiService::cancelAll(const QString &connectionId) {
  const auto replies = m_active.values(connectionId);
  m_active.remove(connectionId);
  for (const QPointer<AiReply> &reply : replies) {
    if (reply)
      reply->cancel();
  }
}

IAiProvider *AiService::provider(const QString &connectionId) {
  const auto known = m_providers.find(connectionId);
  if (known != m_providers.end())
    return known->second.get();
  const AiConnection *connection = m_settings.connection(connectionId);
  const AiProviderType *type =
      connection ? m_registry.find(connection->provider) : nullptr;
  if (!type)
    return nullptr;
  auto created = type->create(*connection, m_transport);
  IAiProvider *result = created.get();
  if (result)
    m_providers[connectionId] = std::move(created);
  return result;
}

void AiService::setStatus(const QString &connectionId, State state,
                          const QString &message) {
  Status &status = m_status[connectionId];
  status.state = state;
  status.message = message;
  status.checked = QDateTime::currentDateTime();
  emit statusChanged(connectionId);
}

AiReply *AiService::track(const QString &connectionId, AiReply *reply) {
  m_active.insert(connectionId, reply);
  connect(reply, &AiReply::finished, this,
          [this, connectionId, reply](const AiResult &result) {
            m_active.remove(connectionId, reply);
            const State now = m_status.value(connectionId).state;
            if (m_settings.connection(connectionId) &&
                now != State::Disconnected) {
              switch (result.error.kind) {
              case AiErrorKind::None:
                if (now != State::Ready && now != State::Checking)
                  setStatus(connectionId, State::Ready);
                break;
              case AiErrorKind::Unreachable:
              case AiErrorKind::Authentication:
              case AiErrorKind::Blocked:
                setStatus(connectionId, State::Failed, result.error.message);
                break;
              default:
                break;
              }
            }
            emit activityChanged();
          });
  emit activityChanged();
  return reply;
}

int AiService::activeRequests() const {
  int count = 0;
  for (const QPointer<AiReply> &reply : m_active)
    count += reply && !reply->isFinished();
  return count;
}

AiReply *AiService::probe(const AiConnection &connection) {
  const AiProviderType *type = m_registry.find(connection.provider);
  if (!type)
    return AiReply::failed(
        {AiErrorKind::NotConfigured, tr("Unknown server type.")});
  std::shared_ptr<IAiProvider> provider = type->create(connection, m_transport);
  if (!provider)
    return AiReply::failed(
        {AiErrorKind::NotConfigured, tr("This server type is not available.")});
  AiReply *reply = provider->listModels();
  // The provider lives as long as its only request.
  connect(reply, &QObject::destroyed, reply, [provider]() {});
  return reply;
}

void AiService::check(const QString &connectionId) {
  IAiProvider *target = provider(connectionId);
  if (!target) {
    setStatus(connectionId, State::Failed,
              tr("This server type is not available. The extension that "
                 "provides it may not be loaded."));
    return;
  }
  const int generation = ++m_checkGeneration;
  m_checks[connectionId] = generation;
  setStatus(connectionId, State::Checking);
  AiReply *reply = track(connectionId, target->listModels());
  connect(reply, &AiReply::finished, this,
          [this, connectionId, generation](const AiResult &result) {
            if (m_checks.value(connectionId) != generation ||
                !m_settings.connection(connectionId) ||
                m_status.value(connectionId).state == State::Disconnected)
              return;
            if (!result.ok()) {
              setStatus(connectionId, State::Failed, result.error.message);
              return;
            }
            m_status[connectionId].models = result.models;
            setStatus(connectionId, State::Ready);
          });
}

void AiService::disconnectConnection(const QString &connectionId) {
  setStatus(connectionId, State::Disconnected,
            tr("Disconnected. Connect again to use this server."));
  cancelAll(connectionId);
}

QString AiService::problem(AiTask task) const {
  const auto selected = m_settings.tasks.value(task);
  if (m_settings.connections.isEmpty())
    return tr("No model server is set up yet.");
  if (!selected.isSet())
    return tr("No model is selected for \"%1\".")
        .arg(AiTasks::displayName(task));
  const AiConnection *connection = m_settings.connection(selected.connectionId);
  if (!connection)
    return tr("The server selected for \"%1\" was removed.")
        .arg(AiTasks::displayName(task));
  const auto verdict = AiNetworkPolicy{m_settings.offlineOnly}.check(
      connection->url, connection->approvedOrigin);
  if (verdict != AiNetworkPolicy::Verdict::Allowed)
    return AiNetworkPolicy::explain(verdict, connection->url);
  const Status status = m_status.value(selected.connectionId);
  if (status.state == State::Disconnected)
    return tr("\"%1\" is disconnected.").arg(connection->name);
  if (status.state == State::Ready && !status.models.isEmpty()) {
    for (const AiModelInfo &info : status.models) {
      if (info.id == selected.model)
        return {};
    }
    return tr("\"%1\" is no longer available on %2. Choose another model or "
              "install it again.")
        .arg(selected.model, connection->name);
  }
  return {};
}

QString AiService::describeTask(AiTask task) const {
  const auto selected = m_settings.tasks.value(task);
  const AiConnection *connection = m_settings.connection(selected.connectionId);
  return connection && selected.isSet()
             ? tr("%1 on %2").arg(selected.model, connection->name)
             : tr("No model");
}

AiModelInfo AiService::model(AiTask task) const {
  const auto selected = m_settings.tasks.value(task);
  const auto known =
      m_models.constFind(modelKey(selected.connectionId, selected.model));
  if (known != m_models.constEnd())
    return *known;
  AiModelInfo info;
  info.id = selected.model;
  return info;
}

void AiService::ensureModelInfo(AiTask task, QObject *context,
                                std::function<void(const AiModelInfo &)> done) {
  const auto selected = m_settings.tasks.value(task);
  const QString key = modelKey(selected.connectionId, selected.model);
  IAiProvider *target =
      problem(task).isEmpty() ? provider(selected.connectionId) : nullptr;
  if (m_models.contains(key) || !target) {
    done(model(task));
    return;
  }
  AiReply *reply =
      track(selected.connectionId, target->describeModel(selected.model));
  connect(reply, &AiReply::finished, this, [this, key](const AiResult &result) {
    if (result.ok() && !result.models.isEmpty())
      m_models[key] = result.models.first();
  });
  connect(reply, &AiReply::finished, context,
          [this, task, done](const AiResult &) { done(model(task)); });
}

int AiService::promptBudget(AiTask task) const {
  int window = m_settings.contextTokens;
  const int limit = model(task).contextLength;
  if (limit > 0)
    window = qMin(window, limit);
  // A small window still leaves room for the question itself.
  return qMax(512, window - qMin(m_settings.maxOutputTokens, window / 2));
}

AiReply *AiService::chat(AiTask task, AiChatRequest request) {
  const QString reason = problem(task);
  const auto selected = m_settings.tasks.value(task);
  IAiProvider *target =
      reason.isEmpty() ? provider(selected.connectionId) : nullptr;
  if (!target)
    return AiReply::failed(
        {AiErrorKind::NotConfigured,
         reason.isEmpty() ? tr("This server type is not available.") : reason});
  request.model = selected.model;
  request.timeouts.firstByteMs = m_settings.answerTimeoutSeconds * 1000;
  request.sampling.maxTokens =
      qMin(request.sampling.maxTokens, m_settings.maxOutputTokens);
  if (request.sampling.contextTokens <= 0)
    request.sampling.contextTokens = contextTokens(task);
  AiReply *reply = track(selected.connectionId, target->chat(request));
  noteAnswer(task, reply);
  return reply;
}

int AiService::contextTokens(AiTask task) const {
  const int limit = model(task).contextLength;
  return limit > 0 ? qMin(limit, m_settings.contextTokens)
                   : m_settings.contextTokens;
}

void AiService::noteAnswer(AiTask task, AiReply *reply) {
  const auto selected = m_settings.tasks.value(task);
  const QString key = modelKey(selected.connectionId, selected.model);
  connect(reply, &AiReply::finished, this, [this, key](const AiResult &result) {
    if (result.ok())
      m_lastAnswer[key].start();
    else if (result.error.kind == AiErrorKind::Timeout)
      m_lastAnswer.remove(key);
  });
}

bool AiService::isWarm(AiTask task) const {
  // Ollama unloads a model after five minutes.
  constexpr qint64 kWarmMs = 4 * 60 * 1000;
  const auto selected = m_settings.tasks.value(task);
  const auto last =
      m_lastAnswer.constFind(modelKey(selected.connectionId, selected.model));
  return last != m_lastAnswer.constEnd() && last->elapsed() < kWarmMs;
}

void AiService::warmUp(AiTask task, QObject *context,
                       std::function<void(const AiResult &)> done) {
  const auto selected = m_settings.tasks.value(task);
  QPointer<AiReply> &warming =
      m_warming[modelKey(selected.connectionId, selected.model)];
  if (!warming) {
    AiChatRequest request;
    request.messages = {AiMessage::user(QStringLiteral("Hi"))};
    request.sampling.maxTokens = 1;
    warming = chat(task, request);
  }
  connect(warming, &AiReply::finished, context, std::move(done));
}

AiReply *AiService::complete(AiCompletionRequest request) {
  const QString reason = problem(AiTask::Completion);
  const auto selected = m_settings.tasks.value(AiTask::Completion);
  IAiProvider *target =
      reason.isEmpty() ? provider(selected.connectionId) : nullptr;
  if (!target)
    return AiReply::failed({AiErrorKind::NotConfigured, reason});
  request.model = selected.model;
  request.fillInMiddle = model(AiTask::Completion).fillInMiddle;
  request.sampling.maxTokens = m_settings.completionMaxTokens;
  // As for chat: Ollama loads a model again when this changes.
  request.sampling.contextTokens = contextTokens(AiTask::Completion);
  request.timeouts = {m_settings.completionLatencyMs,
                      m_settings.completionLatencyMs,
                      m_settings.completionLatencyMs};
  AiReply *reply = track(selected.connectionId, target->complete(request));
  noteAnswer(AiTask::Completion, reply);
  return reply;
}
