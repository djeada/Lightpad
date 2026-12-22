#ifndef AIPROVIDER_H
#define AIPROVIDER_H

#include "aitransport.h"
#include "aitypes.h"

#include <QObject>
#include <functional>
#include <memory>

// A model server the user added. Nothing is contacted until they ask.
struct AiConnection {
  QString id;
  QString name;
  QString provider; // Provider type, such as "ollama".
  QUrl url;
  // Origin the user agreed to send code to; only needed when the server is
  // not on this computer. Changing the address makes it stale.
  QString approvedOrigin;
  // Environment variable holding the API key.
  QString apiKeyEnv;
  // Typed in this session. Never written to disk.
  QString sessionKey;

  QString apiKey() const;
  bool isLoopback() const { return AiNetworkPolicy::isLoopback(url); }
  QJsonObject toJson() const;
  static AiConnection fromJson(const QJsonObject &object);
};

// One request to a model. `finished` is emitted exactly once and never from
// within the call that made the request; the reply then deletes itself, so
// hold it in a QPointer.
class AiReply : public QObject {
  Q_OBJECT
public:
  using QObject::QObject;
  virtual void cancel() = 0;
  bool isFinished() const { return m_finished; }
  const AiResult &result() const { return m_result; }

  // A reply that fails on the next event loop turn.
  static AiReply *failed(const AiError &error);

signals:
  void textReceived(const QString &text);
  void finished(const AiResult &result);

protected:
  void finish();
  AiResult m_result;

private:
  bool m_finished = false;
};

// Talks to one kind of model server. Implementations must do all networking
// through the transport they are given; it enforces the network policy.
class IAiProvider {
public:
  virtual ~IAiProvider() = default;
  virtual AiReply *listModels() = 0;
  // Details of one model in result().models. By default taken from the list.
  virtual AiReply *describeModel(const QString &model);
  virtual AiReply *chat(const AiChatRequest &request) = 0;
  // Text to insert between prefix and suffix.
  virtual AiReply *complete(const AiCompletionRequest &request) = 0;
  // Memory used by loaded models, where the server tells: result().models
  // with sizeBytes set. Null when it does not.
  virtual AiReply *loadedModels() { return nullptr; }
};

using AiProviderFactory = std::function<std::unique_ptr<IAiProvider>(
    const AiConnection &, IAiTransport *)>;

struct AiProviderType {
  QString id;
  QString displayName;
  QUrl defaultUrl;
  AiProviderFactory create;
  // "builtin" or the plugin that registered it.
  QString source = QStringLiteral("builtin");
};

class AiProviderRegistry {
public:
  AiProviderRegistry();
  // False when the id is empty or taken: plugins cannot replace a provider.
  bool add(const AiProviderType &type);
  void removeSource(const QString &source);
  const AiProviderType *find(const QString &id) const;
  QList<AiProviderType> types() const { return m_types; }

private:
  QList<AiProviderType> m_types;
};

#endif
