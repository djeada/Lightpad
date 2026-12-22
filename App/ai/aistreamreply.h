#ifndef AISTREAMREPLY_H
#define AISTREAMREPLY_H

#include "aiprovider.h"

#include <QPointer>

// A reply read line by line from an HTTP stream. The provider supplies the
// handlers; buffering, limits, HTTP errors and cancellation live here.
class AiStreamReply : public AiReply {
  Q_OBJECT
public:
  struct Handlers {
    // One complete line, without its line ending.
    std::function<void(AiStreamReply &, const QByteArray &)> line;
    // The body ended normally with a 2xx status. Must call complete() or
    // fail().
    std::function<void(AiStreamReply &)> end;
    // Asked once when the server refuses the request: a request to send
    // instead, or one with an empty URL to give up.
    std::function<AiHttpRequest(int status, const QByteArray &body)> retry;
  };

  AiStreamReply(IAiTransport *transport, const AiHttpRequest &request,
                Handlers handlers);
  ~AiStreamReply() override;

  void cancel() override;

  void appendText(const QString &text);
  void complete();
  void fail(AiErrorKind kind, const QString &message);
  AiResult &data() { return m_result; }

  // Runs `parse` on the whole body: for endpoints that do not stream.
  static Handlers
  jsonBody(std::function<void(AiStreamReply &, const QJsonObject &)> parse);

  // "error" as a string or as an object with a message.
  static QString serverMessage(const QByteArray &body);

  // More than any useful answer; protects against a runaway server.
  static constexpr qint64 MaxBytes = 32 * 1024 * 1024;

private:
  void start(const AiHttpRequest &request);
  void onData(const QByteArray &data);
  void onHttpFinished();
  void consumeLines(bool last);
  void detach();

  IAiTransport *m_transport;
  Handlers m_handlers;
  QPointer<AiHttpReply> m_http;
  QByteArray m_buffer;
  qint64 m_received = 0;
  bool m_retried = false;
};

#endif
