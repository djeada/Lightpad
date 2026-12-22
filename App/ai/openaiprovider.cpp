#include "openaiprovider.h"

#include "aifim.h"

#include <QCoreApplication>
#include <QJsonDocument>
#include <QMap>

namespace {

QString tr(const char *text) {
  return QCoreApplication::translate("OpenAiProvider", text);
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
            {"tool_call_id", message.toolCallId}};
  case AiMessage::Role::Assistant:
    break;
  }
  QJsonObject object{{"role", "assistant"}, {"content", message.text}};
  QJsonArray calls;
  for (const AiToolCall &call : message.toolCalls)
    calls.append(QJsonObject{
        {"id", call.id},
        {"type", "function"},
        {"function", QJsonObject{{"name", call.name},
                                 {"arguments",
                                  QString::fromUtf8(
                                      QJsonDocument(call.arguments)
                                          .toJson(QJsonDocument::Compact))}}}});
  if (!calls.isEmpty())
    object["tool_calls"] = calls;
  return object;
}

// Tool calls arrive in pieces: the arguments are a string that is only JSON
// once the last piece is in.
struct PartialCall {
  QString id;
  QString name;
  QString arguments;
  QJsonObject object;
  bool isObject = false;
};

struct StreamState {
  QMap<int, PartialCall> calls;
  QByteArray raw; // Lines that are not events: maybe one JSON body.
  bool sawEvent = false;
  bool finished = false;
};

void addCalls(StreamState &state, const QJsonArray &calls) {
  int position = 0;
  for (const QJsonValue &value : calls) {
    PartialCall &call = state.calls[value["index"].toInt(position++)];
    if (value["id"].isString() && !value["id"].toString().isEmpty())
      call.id = value["id"].toString();
    const QJsonObject function = value["function"].toObject();
    call.name += function["name"].toString();
    if (function["arguments"].isObject()) {
      call.object = function["arguments"].toObject();
      call.isObject = true;
    } else {
      call.arguments += function["arguments"].toString();
    }
  }
}

void finishCalls(StreamState &state, AiResult &result) {
  for (const PartialCall &partial : std::as_const(state.calls)) {
    AiToolCall call;
    call.id = partial.id.isEmpty()
                  ? QStringLiteral("call_%1").arg(result.toolCalls.size())
                  : partial.id;
    call.name = partial.name;
    if (partial.isObject) {
      call.arguments = partial.object;
    } else if (!partial.arguments.trimmed().isEmpty()) {
      const QJsonDocument document =
          QJsonDocument::fromJson(partial.arguments.toUtf8());
      call.arguments = document.object();
      call.malformed = !document.isObject();
    }
    result.toolCalls.append(call);
  }
  state.calls.clear();
}

void readObject(AiStreamReply &reply, StreamState &state,
                const QJsonObject &object) {
  if (object.contains("error") && !object["error"].isNull()) {
    const QString text = AiStreamReply::serverMessage(
        QJsonDocument(object).toJson(QJsonDocument::Compact));
    reply.fail(AiErrorKind::Http,
               text.isEmpty() ? tr("The server reported an error.") : text);
    return;
  }
  const QJsonObject usage = object["usage"].toObject();
  if (!usage.isEmpty()) {
    reply.data().usage.promptTokens = usage["prompt_tokens"].toInt(-1);
    reply.data().usage.outputTokens = usage["completion_tokens"].toInt(-1);
  }
  // llama.cpp measures the phases itself.
  const QJsonObject timings = object["timings"].toObject();
  if (!timings.isEmpty()) {
    reply.data().usage.promptMs = timings["prompt_ms"].toDouble(-1);
    reply.data().usage.generationMs = timings["predicted_ms"].toDouble(-1);
  }
  const QJsonArray choices = object["choices"].toArray();
  if (choices.isEmpty())
    return;
  const QJsonObject choice = choices.first().toObject();
  // Streams send "delta", whole answers "message", /completions "text".
  const QJsonObject part = choice.contains("delta")
                               ? choice["delta"].toObject()
                               : choice["message"].toObject();
  addCalls(state, part["tool_calls"].toArray());
  const QString reason = choice["finish_reason"].toString();
  if (!reason.isEmpty()) {
    state.finished = true;
    reply.data().lengthLimited = reason == QLatin1String("length");
  }
  reply.appendText(choice.contains("text") ? choice["text"].toString()
                                           : part["content"].toString());
}

constexpr AiTimeouts kQuick{10000, 10000, 20000};

} // namespace

OpenAiProvider::OpenAiProvider(const AiConnection &connection,
                               IAiTransport *transport)
    : m_connection(connection), m_transport(transport) {
  QString path = m_connection.url.path();
  while (path.endsWith('/'))
    path.chop(1);
  // People paste the server's address with and without the version.
  if (path.isEmpty())
    path = QStringLiteral("/v1");
  m_connection.url.setPath(path);
}

AiHttpRequest OpenAiProvider::request(const QString &path,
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

AiReply *OpenAiProvider::listModels() {
  return new AiStreamReply(
      m_transport, request("/models", {}, kQuick),
      AiStreamReply::jsonBody(
          [](AiStreamReply &reply, const QJsonObject &body) {
            if (!body["data"].isArray()) {
              reply.fail(AiErrorKind::MalformedResponse,
                         tr("This does not look like an OpenAI-compatible "
                            "server."));
              return;
            }
            for (const QJsonValue &value : body["data"].toArray()) {
              AiModelInfo info;
              info.id = value["id"].toString();
              // Not part of OpenAI's API; servers name it differently.
              for (const char *key :
                   {"max_context_length", "context_length", "max_model_len"}) {
                if (info.contextLength <= 0)
                  info.contextLength = value[QLatin1String(key)].toInt();
              }
              const QJsonObject meta = value["meta"].toObject();
              if (info.contextLength <= 0)
                info.contextLength = meta["n_ctx_train"].toInt();
              info.sizeBytes = static_cast<qint64>(meta["size"].toDouble());
              if (info.isValid())
                reply.data().models.append(info);
            }
            reply.complete();
          }));
}

AiReply *OpenAiProvider::stream(const QString &path, QJsonObject body,
                                const AiTimeouts &timeouts) {
  body["stream"] = true;
  body["stream_options"] = QJsonObject{{"include_usage", true}};
  auto state = std::make_shared<StreamState>();

  AiStreamReply::Handlers handlers;
  handlers.line = [state](AiStreamReply &reply, const QByteArray &line) {
    if (!line.startsWith("data:")) {
      // Event names, ids and keep-alive comments carry nothing.
      if (!line.startsWith(':') && !line.startsWith("event:") &&
          !line.startsWith("id:") && !line.startsWith("retry:"))
        state->raw += line + '\n';
      return;
    }
    const QByteArray payload = line.mid(5).trimmed();
    state->sawEvent = true;
    if (payload == "[DONE]") {
      finishCalls(*state, reply.data());
      reply.complete();
      return;
    }
    const QJsonDocument document = QJsonDocument::fromJson(payload);
    if (!document.isObject()) {
      reply.fail(AiErrorKind::MalformedResponse,
                 tr("The server sent data that is not valid JSON."));
      return;
    }
    readObject(reply, *state, document.object());
  };
  handlers.end = [state](AiStreamReply &reply) {
    if (!state->sawEvent) {
      // The server ignored "stream" and sent the whole answer.
      const QJsonDocument document = QJsonDocument::fromJson(state->raw);
      if (!document.isObject() || (!document.object().contains("choices") &&
                                   !document.object().contains("error"))) {
        reply.fail(AiErrorKind::MalformedResponse,
                   tr("The server did not answer with a completion. Check "
                      "that the address and the server type match."));
        return;
      }
      QPointer<AiStreamReply> guard(&reply);
      readObject(reply, *state, document.object());
      if (!guard || reply.isFinished())
        return;
      state->finished = true;
    }
    // Some servers leave out [DONE] but always send a finish reason.
    if (!state->finished) {
      reply.fail(AiErrorKind::IncompleteStream,
                 tr("The answer ended early: the server closed the "
                    "connection before it was complete."));
      return;
    }
    finishCalls(*state, reply.data());
    reply.complete();
  };
  QJsonObject plain = body;
  plain["stream"] = false;
  plain.remove("stream_options");
  handlers.retry = [plain = request(path, plain, timeouts)](
                       int status, const QByteArray &answer) {
    const bool refusedStreaming =
        (status == 400 || status == 422 || status == 501) &&
        answer.toLower().contains("stream");
    return refusedStreaming ? plain : AiHttpRequest();
  };
  return new AiStreamReply(m_transport, request(path, body, timeouts),
                           std::move(handlers));
}

AiReply *OpenAiProvider::chat(const AiChatRequest &chat) {
  QJsonArray messages;
  for (const AiMessage &entry : chat.messages)
    messages.append(message(entry));
  QJsonObject body{{"model", chat.model},
                   {"messages", messages},
                   {"temperature", chat.sampling.temperature},
                   {"max_tokens", chat.sampling.maxTokens}};
  if (chat.sampling.seed >= 0)
    body["seed"] = chat.sampling.seed;
  if (!chat.sampling.stop.isEmpty())
    body["stop"] = QJsonArray::fromStringList(chat.sampling.stop);
  QJsonArray tools;
  for (const AiToolDefinition &tool : chat.tools)
    tools.append(QJsonObject{
        {"type", "function"},
        {"function", QJsonObject{{"name", tool.name},
                                 {"description", tool.description},
                                 {"parameters", tool.parameters}}}});
  if (!tools.isEmpty())
    body["tools"] = tools;
  return stream("/chat/completions", body, chat.timeouts);
}

AiReply *OpenAiProvider::complete(const AiCompletionRequest &completion) {
  const auto raw =
      AiFim::rawPrompt(completion.model, completion.prefix, completion.suffix);
  // These servers do not say whether they support "suffix", and several
  // ignore it silently. Only a known marker format is reliable.
  if (!raw) {
    AiChatRequest chat;
    chat.model = completion.model;
    chat.messages = AiFim::chatPrompt(completion);
    chat.sampling = completion.sampling;
    chat.timeouts = completion.timeouts;
    return this->chat(chat);
  }
  return stream(
      "/completions",
      {{"model", completion.model},
       {"prompt", raw->text},
       {"temperature", completion.sampling.temperature},
       {"max_tokens", completion.sampling.maxTokens},
       {"stop", QJsonArray::fromStringList(
                    (completion.sampling.stop + raw->stop).mid(0, 4))}},
      completion.timeouts);
}
