#include "ollamaprovider.h"

#include "aifim.h"

#include <QCoreApplication>
#include <QJsonDocument>

namespace {

QString tr(const char *text) {
  return QCoreApplication::translate("OllamaProvider", text);
}

QJsonObject options(const AiSampling &sampling) {
  QJsonObject object{{"temperature", sampling.temperature},
                     {"num_predict", sampling.maxTokens}};
  if (sampling.contextTokens > 0)
    object["num_ctx"] = sampling.contextTokens;
  if (sampling.seed >= 0)
    object["seed"] = sampling.seed;
  if (!sampling.stop.isEmpty())
    object["stop"] = QJsonArray::fromStringList(sampling.stop);
  return object;
}

QJsonObject message(const AiMessage &message) {
  switch (message.role) {
  case AiMessage::Role::System:
    return {{"role", "system"}, {"content", message.text}};
  case AiMessage::Role::User:
    return {{"role", "user"}, {"content", message.text}};
  case AiMessage::Role::Tool:
    return {{"role", "tool"},
            {"content", message.text},
            {"tool_name", message.toolName}};
  case AiMessage::Role::Assistant:
    break;
  }
  QJsonObject object{{"role", "assistant"}, {"content", message.text}};
  QJsonArray calls;
  for (const AiToolCall &call : message.toolCalls)
    calls.append(
        QJsonObject{{"function", QJsonObject{{"name", call.name},
                                             {"arguments", call.arguments}}}});
  if (!calls.isEmpty())
    object["tool_calls"] = calls;
  return object;
}

void readUsage(const QJsonObject &object, AiUsage &usage) {
  const auto ms = [&object](const char *key) {
    return object.contains(QLatin1String(key))
               ? object[QLatin1String(key)].toDouble() / 1e6
               : -1.0;
  };
  usage.promptTokens = object["prompt_eval_count"].toInt(-1);
  usage.outputTokens = object["eval_count"].toInt(-1);
  usage.loadMs = ms("load_duration");
  usage.promptMs = ms("prompt_eval_duration");
  usage.generationMs = ms("eval_duration");
}

// /api/chat and /api/generate both send one JSON object per line and differ
// only in where the text is.
AiStreamReply::Handlers streamHandlers() {
  AiStreamReply::Handlers handlers;
  handlers.line = [](AiStreamReply &reply, const QByteArray &line) {
    const QJsonDocument document = QJsonDocument::fromJson(line);
    if (!document.isObject()) {
      reply.fail(AiErrorKind::MalformedResponse,
                 tr("The server sent data that is not valid JSON. Check that "
                    "the address belongs to an Ollama server."));
      return;
    }
    const QJsonObject object = document.object();
    if (object.contains("error")) {
      reply.fail(AiErrorKind::Http, AiStreamReply::serverMessage(line));
      return;
    }
    const QJsonObject message = object["message"].toObject();
    for (const QJsonValue &value : message["tool_calls"].toArray()) {
      const QJsonObject function = value["function"].toObject();
      AiToolCall call;
      call.id = value["id"].toString();
      if (call.id.isEmpty())
        call.id = QStringLiteral("call_%1").arg(reply.data().toolCalls.size());
      call.name = function["name"].toString();
      call.arguments = function["arguments"].toObject();
      call.malformed = !function["arguments"].isObject();
      reply.data().toolCalls.append(call);
    }
    QPointer<AiStreamReply> guard(&reply);
    reply.appendText(object.contains("response")
                         ? object["response"].toString()
                         : message["content"].toString());
    if (!guard || reply.isFinished())
      return;
    if (object["done"].toBool()) {
      readUsage(object, reply.data().usage);
      reply.data().lengthLimited = object["done_reason"] == "length";
      reply.complete();
    }
  };
  handlers.end = [](AiStreamReply &reply) {
    reply.fail(AiErrorKind::IncompleteStream,
               tr("The answer ended early: the server closed the connection "
                  "before it was complete."));
  };
  return handlers;
}

AiModelInfo listedModel(const QJsonObject &object) {
  AiModelInfo info;
  info.id = object["model"].toString(object["name"].toString());
  info.sizeBytes = static_cast<qint64>(object["size"].toDouble());
  const QJsonObject details = object["details"].toObject();
  info.family = details["family"].toString();
  info.parameterSize = details["parameter_size"].toString();
  info.quantization = details["quantization_level"].toString();
  return info;
}

// A server that is up answers these at once.
constexpr AiTimeouts kQuick{10000, 10000, 20000};

} // namespace

OllamaProvider::OllamaProvider(const AiConnection &connection,
                               IAiTransport *transport)
    : m_connection(connection), m_transport(transport) {
  QString path = m_connection.url.path();
  while (path.endsWith('/'))
    path.chop(1);
  if (path.endsWith(QLatin1String("/api")))
    path.chop(4);
  m_connection.url.setPath(path);
}

AiHttpRequest OllamaProvider::request(const QString &path,
                                      const QJsonObject &body,
                                      const AiTimeouts &timeouts) const {
  AiHttpRequest request;
  request.url = m_connection.url;
  request.url.setPath(m_connection.url.path() + path);
  request.apiKey = m_connection.apiKey();
  request.approvedOrigin = m_connection.approvedOrigin;
  request.timeouts = timeouts;
  if (body.isEmpty())
    request.method = "GET";
  else
    request.body = QJsonDocument(body).toJson(QJsonDocument::Compact);
  return request;
}

AiReply *OllamaProvider::listModels() {
  return new AiStreamReply(
      m_transport, request("/api/tags", {}, kQuick),
      AiStreamReply::jsonBody(
          [](AiStreamReply &reply, const QJsonObject &body) {
            if (!body["models"].isArray()) {
              reply.fail(AiErrorKind::MalformedResponse,
                         tr("This does not look like an Ollama server."));
              return;
            }
            for (const QJsonValue &value : body["models"].toArray()) {
              const AiModelInfo info = listedModel(value.toObject());
              if (info.isValid())
                reply.data().models.append(info);
            }
            reply.complete();
          }));
}

AiReply *OllamaProvider::describeModel(const QString &model) {
  return new AiStreamReply(
      m_transport, request("/api/show", {{"model", model}}, kQuick),
      AiStreamReply::jsonBody([model](AiStreamReply &reply,
                                      const QJsonObject &body) {
        AiModelInfo info = listedModel(body);
        info.id = model;
        const QJsonObject details = body["model_info"].toObject();
        for (auto it = details.begin(); it != details.end(); ++it) {
          if (it.key().endsWith(QLatin1String(".context_length")))
            info.contextLength = it->toInt();
        }
        // Older servers do not send the list at all.
        if (body["capabilities"].isArray()) {
          const QJsonArray capabilities = body["capabilities"].toArray();
          const auto has = [&capabilities](const char *name) {
            return capabilities.contains(QLatin1String(name)) ? AiSupport::Yes
                                                              : AiSupport::No;
          };
          info.chat = has("completion");
          info.tools = has("tools");
          info.fillInMiddle = has("insert");
        }
        reply.data().models = {info};
        reply.complete();
      }));
}

AiReply *OllamaProvider::loadedModels() {
  return new AiStreamReply(
      m_transport, request("/api/ps", {}, kQuick),
      AiStreamReply::jsonBody(
          [](AiStreamReply &reply, const QJsonObject &body) {
            for (const QJsonValue &value : body["models"].toArray())
              reply.data().models.append(listedModel(value.toObject()));
            reply.complete();
          }));
}

AiReply *OllamaProvider::chat(const AiChatRequest &chat) {
  QJsonArray messages;
  for (const AiMessage &entry : chat.messages)
    messages.append(message(entry));
  QJsonObject body{{"model", chat.model},
                   {"messages", messages},
                   {"stream", true},
                   {"options", options(chat.sampling)}};
  QJsonArray tools;
  for (const AiToolDefinition &tool : chat.tools)
    tools.append(QJsonObject{
        {"type", "function"},
        {"function", QJsonObject{{"name", tool.name},
                                 {"description", tool.description},
                                 {"parameters", tool.parameters}}}});
  if (!tools.isEmpty())
    body["tools"] = tools;
  return new AiStreamReply(
      m_transport, request("/api/chat", body, chat.timeouts), streamHandlers());
}

AiReply *OllamaProvider::complete(const AiCompletionRequest &completion) {
  const auto raw =
      AiFim::rawPrompt(completion.model, completion.prefix, completion.suffix);
  if (completion.fillInMiddle != AiSupport::Yes && !raw) {
    AiChatRequest chat;
    chat.model = completion.model;
    chat.messages = AiFim::chatPrompt(completion);
    chat.sampling = completion.sampling;
    chat.timeouts = completion.timeouts;
    return this->chat(chat);
  }
  AiSampling sampling = completion.sampling;
  QJsonObject body{{"model", completion.model}, {"stream", true}};
  if (completion.fillInMiddle == AiSupport::Yes) {
    body["prompt"] = completion.prefix;
    body["suffix"] = completion.suffix;
  } else {
    body["prompt"] = raw->text;
    body["raw"] = true;
    sampling.stop += raw->stop;
  }
  body["options"] = options(sampling);
  return new AiStreamReply(m_transport,
                           request("/api/generate", body, completion.timeouts),
                           streamHandlers());
}
