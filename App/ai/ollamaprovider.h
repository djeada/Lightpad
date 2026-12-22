#ifndef OLLAMAPROVIDER_H
#define OLLAMAPROVIDER_H

#include "aistreamreply.h"

// Ollama's native API.
class OllamaProvider : public IAiProvider {
public:
  OllamaProvider(const AiConnection &connection, IAiTransport *transport);

  AiReply *listModels() override;
  AiReply *describeModel(const QString &model) override;
  AiReply *chat(const AiChatRequest &request) override;
  AiReply *complete(const AiCompletionRequest &request) override;
  AiReply *loadedModels() override;

private:
  AiHttpRequest request(const QString &path, const QJsonObject &body,
                        const AiTimeouts &timeouts) const;

  AiConnection m_connection;
  IAiTransport *m_transport;
};

#endif
