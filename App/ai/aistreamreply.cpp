#include "aistreamreply.h"

#include <QJsonDocument>

AiStreamReply::AiStreamReply(IAiTransport *transport,
                             const AiHttpRequest &request, Handlers handlers)
    : m_transport(transport), m_handlers(std::move(handlers)) {
  start(request);
}

AiStreamReply::~AiStreamReply() { detach(); }

void AiStreamReply::start(const AiHttpRequest &request) {
  m_buffer.clear();
  m_received = 0;
  m_http = m_transport->send(request);
  connect(m_http, &AiHttpReply::dataReceived, this, &AiStreamReply::onData);
  connect(m_http, &AiHttpReply::finished, this, &AiStreamReply::onHttpFinished);
}

// Stops listening before aborting, so nothing re-enters this object.
void AiStreamReply::detach() {
  if (!m_http)
    return;
  AiHttpReply *http = m_http;
  m_http.clear();
  http->disconnect(this);
  http->abort();
}

void AiStreamReply::cancel() { fail(AiErrorKind::Cancelled, tr("Cancelled.")); }

void AiStreamReply::appendText(const QString &text) {
  if (text.isEmpty() || isFinished())
    return;
  m_result.text += text;
  emit textReceived(text);
}

void AiStreamReply::complete() {
  if (isFinished())
    return;
  detach();
  finish();
}

void AiStreamReply::fail(AiErrorKind kind, const QString &message) {
  if (isFinished())
    return;
  m_result.error = {kind, message};
  detach();
  finish();
}

void AiStreamReply::onData(const QByteArray &data) {
  m_received += data.size();
  if (m_received > MaxBytes) {
    fail(AiErrorKind::TooLarge, tr("The server sent an unreasonably large "
                                   "response. It was cut off."));
    return;
  }
  m_buffer += data;
  // Error bodies and whole-body responses are read when they are complete.
  if (m_http->status < 400 && m_handlers.line)
    consumeLines(false);
}

void AiStreamReply::consumeLines(bool last) {
  QPointer<AiStreamReply> guard(this);
  qsizetype start = 0;
  while (true) {
    const qsizetype newline = m_buffer.indexOf('\n', start);
    if (newline < 0)
      break;
    const QByteArray line = m_buffer.mid(start, newline - start).trimmed();
    start = newline + 1;
    if (!line.isEmpty())
      m_handlers.line(*this, line);
    if (!guard || isFinished())
      return;
  }
  m_buffer.remove(0, start);
  if (last && !m_buffer.trimmed().isEmpty()) {
    const QByteArray line = m_buffer.trimmed();
    m_buffer.clear();
    m_handlers.line(*this, line);
  }
}

void AiStreamReply::onHttpFinished() {
  AiHttpReply *http = m_http;
  if (!http || isFinished())
    return;
  const int status = http->status;
  const AiError error = http->error;
  m_http.clear();
  if (error) {
    fail(error.kind, error.message);
    return;
  }
  if (status >= 400) {
    if (!m_retried && m_handlers.retry) {
      const AiHttpRequest next = m_handlers.retry(status, m_buffer);
      if (!next.url.isEmpty()) {
        m_retried = true;
        start(next);
        return;
      }
    }
    // Bounded: this text is shown to the user as it is.
    const QString message = serverMessage(m_buffer).left(500);
    if (status == 401 || status == 403) {
      fail(AiErrorKind::Authentication,
           tr("The server rejected the API key (HTTP %1).").arg(status));
    } else if (status == 404 &&
               message.contains(QLatin1String("model"), Qt::CaseInsensitive)) {
      fail(AiErrorKind::ModelNotFound, message);
    } else {
      fail(AiErrorKind::Http,
           message.isEmpty()
               ? tr("The server answered with HTTP %1.").arg(status)
               : tr("The server answered with HTTP %1: %2")
                     .arg(status)
                     .arg(message));
    }
    return;
  }
  QPointer<AiStreamReply> guard(this);
  if (m_handlers.line)
    consumeLines(true);
  if (!guard || isFinished())
    return;
  m_handlers.end(*this);
}

QString AiStreamReply::serverMessage(const QByteArray &body) {
  const QJsonDocument document = QJsonDocument::fromJson(body);
  if (!document.isObject())
    return {};
  const QJsonValue error = document["error"];
  if (error.isObject())
    return error["message"].toString();
  if (error.isString())
    return error.toString();
  return document["message"].toString();
}

AiStreamReply::Handlers AiStreamReply::jsonBody(
    std::function<void(AiStreamReply &, const QJsonObject &)> parse) {
  Handlers handlers;
  handlers.end = [parse = std::move(parse)](AiStreamReply &reply) {
    const QJsonDocument document = QJsonDocument::fromJson(reply.m_buffer);
    if (!document.isObject()) {
      reply.fail(AiErrorKind::MalformedResponse,
                 tr("The server did not answer with valid JSON. Check that "
                    "the address and the server type match."));
      return;
    }
    parse(reply, document.object());
  };
  return handlers;
}
