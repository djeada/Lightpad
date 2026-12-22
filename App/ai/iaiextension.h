#ifndef IAIEXTENSION_H
#define IAIEXTENSION_H

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QtPlugin>
#include <functional>
#include <memory>

// The interface for plugins that add model servers or tools. It only uses
// QtCore types and pure virtual classes, so a plugin does not link against
// Lightpad. See docs/AI_EXTENSIONS.md.
//
// A plugin runs inside Lightpad with the user's rights. The rules below are
// enforced for everything that goes through this interface; they are not a
// sandbox for the plugin's own code.

// Changes when this header changes in a way that breaks existing plugins.
constexpr int AiExtensionApiVersion = 1;

struct AiExtensionTool {
  QString name; // Letters, digits, '_' and '-'.
  QString description;
  // JSON Schema of the arguments. Strings with "format": "workspace-path"
  // arrive checked and relative to the project.
  QJsonObject parameters;
  // Shown to the user. Extension tools always need approval either way.
  bool readOnly = true;
};

// One approved call. Call finish() once, on the main thread.
class IAiExtensionCall {
public:
  virtual ~IAiExtensionCall() = default;
  virtual QString tool() const = 0;
  virtual QJsonObject arguments() const = 0;
  virtual QString projectRoot() const = 0;
  virtual bool isCancelled() const = 0;
  virtual void finish(bool ok, const QString &text) = 0;
};

struct AiExtensionProvider {
  QString id;
  QString displayName;
  QString defaultUrl;
};

// One model request. `kind` is "models" or "chat".
//
// request() for "chat": {"model", "messages": [{"role", "content",
// "tool_calls": [{"id", "name", "arguments"}], "tool_call_id"}], "tools":
// [{"name", "description", "parameters"}], "temperature", "max_tokens",
// "context_tokens", "stop"}.
class IAiExtensionStream {
public:
  virtual ~IAiExtensionStream() = default;
  virtual QString kind() const = 0;
  virtual QJsonObject request() const = 0;
  virtual bool isCancelled() const = 0;
  // Sends one HTTP request below the address of the user's connection, such
  // as "/api/chat". The network rules apply. An empty body means GET.
  // `onData` gets the body in pieces, `onDone` the status (0 when the
  // request failed) and an error message.
  virtual void
  send(const QString &path, const QByteArray &body,
       const std::function<void(const QByteArray &)> &onData,
       const std::function<void(int status, const QString &error)> &onDone) = 0;
  virtual void text(const QString &piece) = 0;
  // Ends the request. "models": {"models": [{"id", "context_length",
  // "tools"}]}. "chat": {"tool_calls": [{"id", "name", "arguments"}],
  // "prompt_tokens", "output_tokens"}, all optional.
  virtual void done(const QJsonObject &result) = 0;
  virtual void fail(const QString &message) = 0;
};

class IAiExtension {
public:
  virtual ~IAiExtension() = default;
  virtual int apiVersion() const { return AiExtensionApiVersion; }
  virtual QString id() const = 0;
  virtual QString displayName() const = 0;

  virtual QList<AiExtensionTool> tools() const { return {}; }
  virtual void callTool(std::shared_ptr<IAiExtensionCall> call) {
    call->finish(false, QStringLiteral("Not implemented."));
  }

  virtual QList<AiExtensionProvider> providers() const { return {}; }
  virtual void request(const QString &providerId,
                       std::shared_ptr<IAiExtensionStream> stream) {
    Q_UNUSED(providerId)
    stream->fail(QStringLiteral("Not implemented."));
  }
};

#define IAiExtension_iid "org.lightpad.IAiExtension/1.0"
Q_DECLARE_INTERFACE(IAiExtension, IAiExtension_iid)

#endif
