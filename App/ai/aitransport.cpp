#include "aitransport.h"

#include "../core/logging/logger.h"

#include <QNetworkAccessManager>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QPointer>
#include <QTimer>

namespace {

// A request that was refused before anything was sent.
class BlockedReply : public AiHttpReply {
public:
  explicit BlockedReply(const QString &message) {
    error = {AiErrorKind::Blocked, message};
    QTimer::singleShot(0, this, [this]() { done(); });
  }
  void abort() override {
    error = {AiErrorKind::Cancelled, AiNetworkTransport::tr("Cancelled.")};
    done();
  }

private:
  void done() {
    if (m_done)
      return;
    m_done = true;
    emit finished();
    deleteLater();
  }
  bool m_done = false;
};

class NetworkReply : public AiHttpReply {
public:
  NetworkReply(QNetworkReply *reply, const AiTimeouts &timeouts)
      : m_reply(reply), m_idleMs(timeouts.idleMs) {
    reply->setParent(this);
    m_idle.setSingleShot(true);
    m_total.setSingleShot(true);
    const auto expire = [this]() {
      fail({AiErrorKind::Timeout,
            m_receivedAny
                ? AiNetworkTransport::tr("The model stopped responding.")
                : AiNetworkTransport::tr(
                      "The model server did not answer in time.")});
    };
    connect(&m_idle, &QTimer::timeout, this, expire);
    connect(&m_total, &QTimer::timeout, this, expire);
    if (timeouts.firstByteMs > 0)
      m_idle.start(timeouts.firstByteMs);
    if (timeouts.totalMs > 0)
      m_total.start(timeouts.totalMs);

    connect(reply, &QNetworkReply::readyRead, this, [this]() { read(); });
    connect(reply, &QNetworkReply::finished, this, [this]() { onFinished(); });
  }

  void abort() override {
    fail({AiErrorKind::Cancelled, AiNetworkTransport::tr("Cancelled.")});
  }

private:
  void read() {
    if (m_done)
      return;
    status =
        m_reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    contentType = m_reply->header(QNetworkRequest::ContentTypeHeader)
                      .toString()
                      .toLatin1()
                      .toLower();
    m_receivedAny = true;
    if (m_idleMs > 0)
      m_idle.start(m_idleMs);
    else
      m_idle.stop();
    const QByteArray data = m_reply->readAll();
    if (!data.isEmpty())
      emit dataReceived(data);
  }

  void onFinished() {
    if (m_done)
      return;
    QPointer<NetworkReply> guard(this);
    read();
    if (!guard || m_done)
      return;
    const auto code = m_reply->error();
    if (status >= 300 && status < 400) {
      // Following it could take the prompt to a host nobody approved.
      fail({AiErrorKind::Blocked,
            AiNetworkTransport::tr("The server tried to redirect the request "
                                   "to another address. It was not "
                                   "followed.")});
      return;
    }
    // Qt also reports 4xx and 5xx as errors; those are left to the provider,
    // which can read the server's explanation.
    if (code != QNetworkReply::NoError && status < 400) {
      const bool cut = status > 0;
      fail({cut ? AiErrorKind::IncompleteStream : AiErrorKind::Unreachable,
            cut ? AiNetworkTransport::tr(
                      "The connection to the model server was lost.")
                : AiNetworkTransport::tr("Cannot reach the model server: %1")
                      .arg(m_reply->errorString())});
      return;
    }
    finish();
  }

  void fail(const AiError &reason) {
    if (m_done)
      return;
    error = reason;
    finish();
  }

  void finish() {
    m_done = true;
    m_idle.stop();
    m_total.stop();
    if (m_reply->isRunning())
      m_reply->abort();
    emit finished();
    deleteLater();
  }

  QNetworkReply *m_reply;
  QTimer m_idle;
  QTimer m_total;
  int m_idleMs;
  bool m_receivedAny = false;
  bool m_done = false;
};

// Keeps nothing: no AI server needs cookies.
class NoCookies : public QNetworkCookieJar {
public:
  using QNetworkCookieJar::QNetworkCookieJar;
  QList<QNetworkCookie> cookiesForUrl(const QUrl &) const override {
    return {};
  }
  bool setCookiesFromUrl(const QList<QNetworkCookie> &, const QUrl &) override {
    return false;
  }
};

} // namespace

AiNetworkTransport::AiNetworkTransport(QObject *parent)
    : QObject(parent), m_loopback(new QNetworkAccessManager(this)),
      m_remote(new QNetworkAccessManager(this)) {
  // Without this, a system-wide proxy would be handed the prompts meant for
  // this computer.
  m_loopback->setProxy(QNetworkProxy::NoProxy);
  for (auto *manager : {m_loopback, m_remote}) {
    manager->setCookieJar(new NoCookies(manager));
    manager->setRedirectPolicy(QNetworkRequest::ManualRedirectPolicy);
  }
}

AiHttpReply *AiNetworkTransport::send(const AiHttpRequest &request) {
  const QString origin = AiNetworkPolicy::origin(request.url);
  QString blocked;
  const auto verdict = m_policy.check(request.url, request.approvedOrigin);
  const bool loopback = AiNetworkPolicy::isLoopback(request.url);
  if (verdict != AiNetworkPolicy::Verdict::Allowed)
    blocked = AiNetworkPolicy::explain(verdict, request.url);
  else if (!loopback && !request.apiKey.isEmpty() &&
           request.url.scheme() != QLatin1String("https"))
    blocked = tr("The API key was not sent to %1 because the connection is "
                 "not encrypted. Use an https:// address.")
                  .arg(origin);
  if (!blocked.isEmpty()) {
    LOG_WARNING("AI request blocked: " + origin);
    emit requestBlocked(origin, blocked);
    return new BlockedReply(blocked);
  }

  QNetworkRequest network(request.url);
  network.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
  network.setRawHeader("Accept", "application/json, text/event-stream, "
                                 "application/x-ndjson");
  // The default user agent names the Qt version and nothing else useful.
  network.setRawHeader("User-Agent", "Lightpad");
  if (!request.apiKey.isEmpty())
    network.setRawHeader("Authorization", "Bearer " + request.apiKey.toUtf8());
  network.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                       QNetworkRequest::ManualRedirectPolicy);
  network.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                       QNetworkRequest::AlwaysNetwork);
  network.setAttribute(QNetworkRequest::CacheSaveControlAttribute, false);
  network.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);

  auto *manager = loopback ? m_loopback : m_remote;
  QNetworkReply *reply = request.method == "GET"
                             ? manager->get(network)
                             : manager->post(network, request.body);
  LOG_DEBUG(QString("AI request: %1 %2 (%3 bytes)")
                .arg(origin, request.url.path())
                .arg(request.body.size()));
  emit requestSent(origin, request.url.path(), request.body.size());
  return new NetworkReply(reply, request.timeouts);
}
