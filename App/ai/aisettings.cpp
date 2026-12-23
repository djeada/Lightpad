#include "aisettings.h"

#include "../settings/settingsmanager.h"

namespace {

const QMap<AiSettings::Permission, QString> &permissionIds() {
  static const QMap<AiSettings::Permission, QString> ids{
      {AiSettings::Permission::Allow, QStringLiteral("allow")},
      {AiSettings::Permission::Ask, QStringLiteral("ask")},
      {AiSettings::Permission::Deny, QStringLiteral("deny")}};
  return ids;
}

const QMap<AiSettings::AutoApprove, QString> &autoApproveIds() {
  static const QMap<AiSettings::AutoApprove, QString> ids{
      {AiSettings::AutoApprove::Nothing, QStringLiteral("ask")},
      {AiSettings::AutoApprove::Edits, QStringLiteral("edits")},
      {AiSettings::AutoApprove::EditsAndCommands, QStringLiteral("all")}};
  return ids;
}

QStringList strings(const QJsonValue &value) {
  QStringList list;
  for (const QJsonValue &entry : value.toArray()) {
    if (!entry.toString().isEmpty())
      list << entry.toString();
  }
  return list;
}

int bounded(const QJsonObject &object, const char *key, int fallback, int low,
            int high) {
  return qBound(low, object[QLatin1String(key)].toInt(fallback), high);
}

} // namespace

const AiConnection *AiSettings::connection(const QString &id) const {
  for (const AiConnection &entry : connections) {
    if (entry.id == id)
      return &entry;
  }
  return nullptr;
}

AiConnection *AiSettings::connection(const QString &id) {
  for (AiConnection &entry : connections) {
    if (entry.id == id)
      return &entry;
  }
  return nullptr;
}

QJsonObject AiSettings::toJson() const {
  QJsonArray connectionList;
  for (const AiConnection &entry : connections)
    connectionList.append(entry.toJson());
  QJsonObject taskObject;
  for (auto it = tasks.begin(); it != tasks.end(); ++it)
    taskObject[AiTasks::id(it.key())] =
        QJsonObject{{"connection", it->connectionId}, {"model", it->model}};
  QJsonObject permissions;
  for (auto it = toolPermissions.begin(); it != toolPermissions.end(); ++it)
    permissions[it.key()] = permissionIds().value(it.value());
  QJsonArray servers;
  for (const McpServer &server : mcpServers)
    servers.append(QJsonObject{
        {"name", server.name},
        {"command", server.command},
        {"arguments", QJsonArray::fromStringList(server.arguments)},
        {"environment", QJsonArray::fromStringList(server.environment)}});

  return {
      {"offlineOnly", offlineOnly},
      {"connections", connectionList},
      {"tasks", taskObject},
      {"limits", QJsonObject{{"contextTokens", contextTokens},
                             {"maxOutputTokens", maxOutputTokens},
                             {"answerTimeoutSeconds", answerTimeoutSeconds}}},
      {"completion",
       QJsonObject{{"enabled", completionEnabled},
                   {"debounceMs", completionDebounceMs},
                   {"latencyMs", completionLatencyMs},
                   {"maxTokens", completionMaxTokens},
                   {"disabledLanguages",
                    QJsonArray::fromStringList(completionDisabledLanguages)}}},
      {"history", QJsonObject{{"enabled", keepHistory}}},
      {"context", QJsonObject{{"exclude", contextExclude},
                              {"include", contextInclude},
                              {"allowSensitive", allowedSensitive},
                              {"maxFileKb", maxFileKb}}},
      {"agent", QJsonObject{{"maxSteps", agentMaxSteps},
                            {"maxMinutes", agentMaxMinutes},
                            {"maxTestRuns", agentMaxTestRuns},
                            {"approve", autoApproveIds().value(autoApprove)},
                            {"permissions", permissions}}},
      {"extensions",
       QJsonObject{{"enabled", extensionsEnabled}, {"mcpServers", servers}}}};
}

AiSettings AiSettings::fromJson(const QJsonObject &object) {
  AiSettings settings;
  // Anything but an explicit "false" keeps the safe setting.
  settings.offlineOnly = object["offlineOnly"].toBool(true);
  for (const QJsonValue &value : object["connections"].toArray()) {
    const AiConnection entry = AiConnection::fromJson(value.toObject());
    if (!entry.id.isEmpty() && !settings.connection(entry.id))
      settings.connections.append(entry);
  }
  const QJsonObject tasks = object["tasks"].toObject();
  for (AiTask task : AiTasks::all()) {
    const QJsonObject entry = tasks[AiTasks::id(task)].toObject();
    const TaskModel model{entry["connection"].toString(),
                          entry["model"].toString()};
    if (model.isSet())
      settings.tasks[task] = model;
  }
  const QJsonObject limits = object["limits"].toObject();
  settings.contextTokens =
      bounded(limits, "contextTokens", settings.contextTokens, 1024, 1 << 20);
  settings.maxOutputTokens =
      bounded(limits, "maxOutputTokens", settings.maxOutputTokens, 64, 1 << 16);
  settings.answerTimeoutSeconds = bounded(
      limits, "answerTimeoutSeconds", settings.answerTimeoutSeconds, 5, 3600);

  const QJsonObject completion = object["completion"].toObject();
  settings.completionEnabled = completion["enabled"].toBool(false);
  settings.completionDebounceMs = bounded(
      completion, "debounceMs", settings.completionDebounceMs, 100, 5000);
  settings.completionLatencyMs = bounded(
      completion, "latencyMs", settings.completionLatencyMs, 500, 60000);
  settings.completionMaxTokens =
      bounded(completion, "maxTokens", settings.completionMaxTokens, 8, 1024);
  settings.completionDisabledLanguages =
      strings(completion["disabledLanguages"]);

  settings.keepHistory = object["history"]["enabled"].toBool(true);

  const QJsonObject context = object["context"].toObject();
  settings.contextExclude = context["exclude"].toString();
  settings.contextInclude = context["include"].toString();
  settings.allowedSensitive = context["allowSensitive"].toString();
  settings.maxFileKb =
      bounded(context, "maxFileKb", settings.maxFileKb, 1, 8192);

  const QJsonObject agent = object["agent"].toObject();
  settings.agentMaxSteps =
      bounded(agent, "maxSteps", settings.agentMaxSteps, 1, 200);
  settings.agentMaxMinutes =
      bounded(agent, "maxMinutes", settings.agentMaxMinutes, 1, 240);
  settings.agentMaxTestRuns =
      bounded(agent, "maxTestRuns", settings.agentMaxTestRuns, 1, 20);
  // Something unknown means asking; only a missing value means the default.
  if (agent.contains(QLatin1String("approve")))
    settings.autoApprove =
        autoApproveIds().key(agent["approve"].toString(), AutoApprove::Nothing);
  const QJsonObject permissions = agent["permissions"].toObject();
  for (auto it = permissions.begin(); it != permissions.end(); ++it)
    settings.toolPermissions[it.key()] =
        permissionIds().key(it->toString(), Permission::Ask);

  const QJsonObject extensions = object["extensions"].toObject();
  settings.extensionsEnabled = extensions["enabled"].toBool(false);
  for (const QJsonValue &value : extensions["mcpServers"].toArray()) {
    McpServer server{value["name"].toString(), value["command"].toString(),
                     strings(value["arguments"]),
                     strings(value["environment"])};
    if (!server.name.isEmpty() && !server.command.isEmpty())
      settings.mcpServers.append(server);
  }
  return settings;
}

AiSettings AiSettings::load() {
  return fromJson(SettingsManager::instance()
                      .getSettingsObject()
                      .value(QLatin1String("ai"))
                      .toObject());
}

void AiSettings::save() const {
  SettingsManager &manager = SettingsManager::instance();
  manager.setValue(QStringLiteral("ai"), toJson());
  manager.saveSettings();
}
