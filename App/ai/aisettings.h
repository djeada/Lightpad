#ifndef AISETTINGS_H
#define AISETTINGS_H

#include "aiprovider.h"
#include "aitypes.h"

#include <QMap>

// The "ai" section of settings.json. The defaults contact nothing: there is
// no connection until the user adds one.
struct AiSettings {
  struct TaskModel {
    QString connectionId;
    QString model;
    bool isSet() const { return !connectionId.isEmpty() && !model.isEmpty(); }
  };

  enum class Permission { Allow, Ask, Deny };

  // A program that offers tools over the Model Context Protocol.
  struct McpServer {
    QString name;
    QString command;
    QStringList arguments;
    // Variables passed on from Lightpad's environment; others are withheld.
    QStringList environment;
  };

  bool offlineOnly = true;
  QList<AiConnection> connections;
  QMap<AiTask, TaskModel> tasks;

  int contextTokens = 8192;
  int maxOutputTokens = 2048;
  int answerTimeoutSeconds = 180;

  bool completionEnabled = false;
  int completionDebounceMs = 350;
  int completionLatencyMs = 5000;
  int completionMaxTokens = 96;
  QStringList completionDisabledLanguages;

  bool keepHistory = true;

  // Comma-separated patterns, as in the project search.
  QString contextExclude;
  QString contextInclude;
  QString allowedSensitive;
  int maxFileKb = 256;

  int agentMaxSteps = 25;
  int agentMaxMinutes = 15;
  int agentMaxTestRuns = 3;
  // Which questions about the agent's steps are answered with yes on the
  // user's behalf. Everything, unless they ask to be asked.
  enum class AutoApprove { Nothing, Edits, EditsAndCommands };
  AutoApprove autoApprove = AutoApprove::EditsAndCommands;
  QMap<QString, Permission> toolPermissions;

  bool extensionsEnabled = false;
  QList<McpServer> mcpServers;

  const AiConnection *connection(const QString &id) const;
  AiConnection *connection(const QString &id);

  QJsonObject toJson() const;
  static AiSettings fromJson(const QJsonObject &object);

  static AiSettings load();
  void save() const;
};

#endif
