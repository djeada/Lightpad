#ifndef FAKEAISERVER_H
#define FAKEAISERVER_H

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <functional>

// A scripted model server on the loopback interface, so that tests use the
// real HTTP stack without a model or a network.
class FakeAiServer : public QObject {
public:
  struct Request {
    QByteArray method;
    QByteArray path;
    QMap<QByteArray, QByteArray> headers;
    QByteArray body;
    QJsonObject json() const { return QJsonDocument::fromJson(body).object(); }
  };

  struct Response {
    int status = 200;
    QByteArray type = "application/json";
    QMap<QByteArray, QByteArray> headers;
    // Sent one after the other, `delayMs` apart.
    QList<QByteArray> chunks;
    int delayMs = 0;
    int firstDelayMs = 0;
    bool hang = false;     // Never finishes the body.
    bool truncate = false; // Closes in the middle of the body.
  };
  using Handler = std::function<Response(const Request &)>;

  FakeAiServer() {
    m_server.listen(QHostAddress::LocalHost);
    connect(&m_server, &QTcpServer::newConnection, this, [this]() {
      while (QTcpSocket *socket = m_server.nextPendingConnection())
        serve(socket);
    });
  }

  QUrl url() const {
    return QUrl(
        QStringLiteral("http://127.0.0.1:%1").arg(m_server.serverPort()));
  }

  Handler handler;
  QList<Request> requests;
  int aborted = 0; // Connections the client closed before the end.

  QList<Request> requestsTo(const QByteArray &path) const {
    QList<Request> result;
    for (const Request &request : requests)
      if (request.path == path)
        result << request;
    return result;
  }

  static QByteArray line(const QJsonObject &object) {
    return QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
  }
  static QByteArray event(const QJsonObject &object) {
    return "data: " + line(object) + '\n';
  }
  static Response json(const QJsonObject &object, int status = 200) {
    Response response;
    response.status = status;
    response.chunks = {line(object)};
    return response;
  }
  // An Ollama chat answer, one line per piece.
  static Response ollama(const QStringList &pieces,
                         const QJsonArray &toolCalls = {}) {
    Response response;
    response.type = "application/x-ndjson";
    for (const QString &piece : pieces)
      response.chunks << line(
          {{"message", QJsonObject{{"role", "assistant"}, {"content", piece}}},
           {"done", false}});
    if (!toolCalls.isEmpty())
      response.chunks << line(
          {{"message", QJsonObject{{"role", "assistant"},
                                   {"content", ""},
                                   {"tool_calls", toolCalls}}},
           {"done", false}});
    response.chunks << line(
        {{"message", QJsonObject{{"role", "assistant"}, {"content", ""}}},
         {"done", true},
         {"done_reason", "stop"},
         {"prompt_eval_count", 12},
         {"eval_count", 5},
         {"eval_duration", 1000000000.0}});
    return response;
  }
  static QJsonObject call(const QString &name, const QJsonObject &arguments) {
    return {
        {"function", QJsonObject{{"name", name}, {"arguments", arguments}}}};
  }

  // Answers the discovery requests like an Ollama server with these models.
  static bool ollamaDiscovery(const Request &request, const QStringList &models,
                              const QJsonArray &capabilities,
                              Response *response) {
    if (request.path == "/api/tags") {
      QJsonArray list;
      for (const QString &model : models)
        list.append(QJsonObject{{"model", model}, {"size", 1000000}});
      *response = json({{"models", list}});
      return true;
    }
    if (request.path == "/api/show") {
      *response =
          json({{"capabilities", capabilities},
                {"model_info", QJsonObject{{"test.context_length", 32768}}}});
      return true;
    }
    return false;
  }

private:
  void serve(QTcpSocket *socket) {
    auto buffer = std::make_shared<QByteArray>();
    connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer]() {
      buffer->append(socket->readAll());
      const qsizetype end = buffer->indexOf("\r\n\r\n");
      if (end < 0)
        return;
      Request request;
      const QList<QByteArray> lines = buffer->left(end).split('\n');
      const QList<QByteArray> first = lines.first().trimmed().split(' ');
      request.method = first.value(0);
      request.path = first.value(1);
      for (const QByteArray &line : lines.mid(1)) {
        const qsizetype colon = line.indexOf(':');
        request.headers[line.left(colon).trimmed().toLower()] =
            line.mid(colon + 1).trimmed();
      }
      const qsizetype length = request.headers["content-length"].toLongLong();
      if (buffer->size() < end + 4 + length)
        return;
      request.body = buffer->mid(end + 4, length);
      buffer->clear();
      requests << request;
      Response response;
      response.status = 404;
      if (handler)
        response = handler(request);
      send(socket, response);
    });
    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
  }

  void send(QTcpSocket *socket, const Response &response) {
    QByteArray head = "HTTP/1.1 " + QByteArray::number(response.status) +
                      " Status\r\nContent-Type: " + response.type +
                      "\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n";
    for (auto it = response.headers.begin(); it != response.headers.end(); ++it)
      head += it.key() + ": " + it.value() + "\r\n";
    auto finished = std::make_shared<bool>(false);
    connect(socket, &QTcpSocket::disconnected, this, [this, finished]() {
      if (!*finished)
        ++aborted;
    });
    QPointer<QTcpSocket> guard(socket);
    auto step = std::make_shared<std::function<void(int)>>();
    std::weak_ptr<std::function<void(int)>> weak = step;
    *step = [this, guard, response, finished, weak](int index) {
      if (!guard || guard->state() != QAbstractSocket::ConnectedState)
        return;
      if (index < response.chunks.size()) {
        const QByteArray &chunk = response.chunks[index];
        guard->write(QByteArray::number(chunk.size(), 16) + "\r\n" + chunk +
                     "\r\n");
        guard->flush();
        auto self = weak.lock();
        QTimer::singleShot(response.delayMs, this,
                           [self, index]() { (*self)(index + 1); });
        return;
      }
      if (response.hang)
        return;
      *finished = true;
      if (!response.truncate)
        guard->write("0\r\n\r\n");
      guard->flush();
      guard->disconnectFromHost();
    };
    QTimer::singleShot(response.firstDelayMs, this, [guard, head, step]() {
      if (!guard)
        return;
      guard->write(head + "\r\n");
      (*step)(0);
    });
  }

  QTcpServer m_server;
};

#endif
