#ifndef AITYPES_H
#define AITYPES_H

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QUrl>

// What a model is asked to do. Each task has its own connection and model.
enum class AiTask { Chat, Edit, Completion, Agent };

namespace AiTasks {
QString id(AiTask task);
QString displayName(AiTask task);
QList<AiTask> all();
} // namespace AiTasks

// Servers often do not report what a model can do; "unknown" is never shown
// or treated as "no".
enum class AiSupport { Unknown, No, Yes };

struct AiModelInfo {
  QString id;
  AiSupport chat = AiSupport::Unknown;
  AiSupport tools = AiSupport::Unknown;
  AiSupport fillInMiddle = AiSupport::Unknown;
  int contextLength = 0; // Tokens; 0 when the server does not say.
  qint64 sizeBytes = 0;
  QString family;
  QString parameterSize;
  QString quantization;

  bool isValid() const { return !id.isEmpty(); }
  // One line for menus; unreported values say so.
  QString summary() const;
};

struct AiToolCall {
  QString id;
  QString name;
  QJsonObject arguments;
  // The arguments were not a JSON object; `arguments` is empty.
  bool malformed = false;
};

struct AiToolDefinition {
  QString name;
  QString description;
  QJsonObject parameters; // JSON Schema of the arguments object.
};

struct AiMessage {
  enum class Role { System, User, Assistant, Tool };
  Role role = Role::User;
  QString text;
  QList<AiToolCall> toolCalls; // Assistant only.
  QString toolCallId;          // Tool only.
  QString toolName;            // Tool only.

  static AiMessage system(const QString &text) {
    return {Role::System, text, {}, {}, {}};
  }
  static AiMessage user(const QString &text) {
    return {Role::User, text, {}, {}, {}};
  }
  static AiMessage assistant(const QString &text,
                             const QList<AiToolCall> &calls = {}) {
    return {Role::Assistant, text, calls, {}, {}};
  }
  static AiMessage tool(const AiToolCall &call, const QString &text) {
    return {Role::Tool, text, {}, call.id, call.name};
  }
};

struct AiSampling {
  double temperature = 0.2;
  int maxTokens = 2048;
  // Tokens the server should reserve for prompt and answer. Ollama silently
  // drops the start of longer prompts when this is not sent.
  int contextTokens = 0;
  int seed = -1; // Negative: not sent.
  QStringList stop;
};

struct AiTimeouts {
  // Loading a model from disk happens before the first byte.
  int firstByteMs = 180000;
  int idleMs = 60000;
  int totalMs = 0; // 0: no limit.
};

struct AiChatRequest {
  QString model;
  QList<AiMessage> messages;
  QList<AiToolDefinition> tools;
  AiSampling sampling;
  AiTimeouts timeouts;
};

struct AiCompletionRequest {
  QString model;
  QString prefix;
  QString suffix;
  QString languageId;
  AiSupport fillInMiddle = AiSupport::Unknown;
  AiSampling sampling;
  AiTimeouts timeouts;
};

enum class AiErrorKind {
  None,
  NotConfigured, // No connection or model chosen for the task.
  Blocked,       // Refused by the network policy; nothing was sent.
  Unreachable,
  Timeout,
  Cancelled,
  Http,
  Authentication,
  ModelNotFound,
  MalformedResponse,
  IncompleteStream, // The connection ended before the answer did.
  TooLarge
};

struct AiError {
  AiErrorKind kind = AiErrorKind::None;
  QString message;
  explicit operator bool() const { return kind != AiErrorKind::None; }
};

// Counts and durations as reported by the server; negative when it did not.
struct AiUsage {
  int promptTokens = -1;
  int outputTokens = -1;
  double loadMs = -1;
  double promptMs = -1;
  double generationMs = -1;
};

struct AiResult {
  AiError error;
  // Text received so far, also after a failure or cancellation.
  QString text;
  QList<AiToolCall> toolCalls;
  QList<AiModelInfo> models; // Only for listModels() and describeModel().
  AiUsage usage;
  // The answer stopped at the token limit.
  bool lengthLimited = false;
  bool ok() const { return !error; }
};

Q_DECLARE_METATYPE(AiResult)

#endif
