#include "aiprovider.h"

#include "ollamaprovider.h"
#include "openaiprovider.h"

#include <QPointer>
#include <QTimer>
#include <QUuid>

QString AiConnection::apiKey() const {
  if (!sessionKey.isEmpty())
    return sessionKey;
  return apiKeyEnv.isEmpty()
             ? QString()
             : qEnvironmentVariable(apiKeyEnv.toUtf8().constData());
}

QJsonObject AiConnection::toJson() const {
  QJsonObject object{{"id", id},
                     {"name", name},
                     {"provider", provider},
                     {"url", url.toString()}};
  if (!approvedOrigin.isEmpty())
    object["approvedOrigin"] = approvedOrigin;
  if (!apiKeyEnv.isEmpty())
    object["apiKeyEnv"] = apiKeyEnv;
  return object;
}

AiConnection AiConnection::fromJson(const QJsonObject &object) {
  AiConnection connection;
  connection.id = object["id"].toString();
  connection.name = object["name"].toString();
  connection.provider = object["provider"].toString();
  connection.url = QUrl(object["url"].toString(), QUrl::StrictMode);
  connection.approvedOrigin = object["approvedOrigin"].toString();
  connection.apiKeyEnv = object["apiKeyEnv"].toString();
  return connection;
}

void AiReply::finish() {
  if (m_finished)
    return;
  m_finished = true;
  emit finished(m_result);
  deleteLater();
}

namespace {

class FailedReply : public AiReply {
public:
  explicit FailedReply(const AiError &error) {
    m_result.error = error;
    QTimer::singleShot(0, this, [this]() { finish(); });
  }
  void cancel() override {
    m_result.error = {AiErrorKind::Cancelled, tr("Cancelled.")};
    finish();
  }
};

// Picks one model out of another reply.
class SelectModelReply : public AiReply {
public:
  SelectModelReply(AiReply *list, const QString &model) : m_list(list) {
    connect(list, &AiReply::finished, this,
            [this, model](const AiResult &result) {
              m_result = result;
              m_result.models.clear();
              for (const AiModelInfo &info : result.models) {
                if (info.id == model)
                  m_result.models = {info};
              }
              if (result.ok() && m_result.models.isEmpty())
                m_result.error = {
                    AiErrorKind::ModelNotFound,
                    tr("The server no longer offers \"%1\".").arg(model)};
              finish();
            });
  }
  void cancel() override {
    if (m_list)
      m_list->cancel();
  }

private:
  QPointer<AiReply> m_list;
};

} // namespace

AiReply *AiReply::failed(const AiError &error) {
  return new FailedReply(error);
}

AiReply *IAiProvider::describeModel(const QString &model) {
  return new SelectModelReply(listModels(), model);
}

AiProviderRegistry::AiProviderRegistry() {
  add({QStringLiteral("ollama"), QStringLiteral("Ollama"),
       QUrl(QStringLiteral("http://127.0.0.1:11434")),
       [](const AiConnection &connection, IAiTransport *transport) {
         return std::make_unique<OllamaProvider>(connection, transport);
       }});
  add({QStringLiteral("openai-compatible"),
       QStringLiteral("OpenAI-compatible (LM Studio, llama.cpp)"),
       QUrl(QStringLiteral("http://127.0.0.1:1234/v1")),
       [](const AiConnection &connection, IAiTransport *transport) {
         return std::make_unique<OpenAiProvider>(connection, transport);
       }});
}

bool AiProviderRegistry::add(const AiProviderType &type) {
  if (type.id.isEmpty() || !type.create || find(type.id))
    return false;
  m_types.append(type);
  return true;
}

void AiProviderRegistry::removeSource(const QString &source) {
  m_types.removeIf(
      [&source](const AiProviderType &type) { return type.source == source; });
}

const AiProviderType *AiProviderRegistry::find(const QString &id) const {
  for (const AiProviderType &type : m_types) {
    if (type.id == id)
      return &type;
  }
  return nullptr;
}
