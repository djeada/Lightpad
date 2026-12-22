#ifndef OPENAIPROVIDER_H
#define OPENAIPROVIDER_H

#include "aistreamreply.h"

// Servers that speak OpenAI's HTTP API: LM Studio, llama.cpp's llama-server,
// vLLM and others.
class OpenAiProvider : public IAiProvider {
public:
  OpenAiProvider(const AiConnection &connection, IAiTransport *transport);

  AiReply *listModels() override;
  AiReply *chat(const AiChatRequest &request) override;
  AiReply *complete(const AiCompletionRequest &request) override;

private:
  AiHttpRequest request(const QString &path, const QJsonObject &body,
                        const AiTimeouts &timeouts) const;
  AiReply *stream(const QString &path, QJsonObject body,
                  const AiTimeouts &timeouts);

  AiConnection m_connection;
  IAiTransport *m_transport;
};

#endif
