#ifndef AITRANSPORT_H
#define AITRANSPORT_H

#include "ainetworkpolicy.h"
#include "aitypes.h"

#include <QObject>

class QNetworkAccessManager;

struct AiHttpRequest {
  QByteArray method = "POST";
  QUrl url;
  QByteArray body; // JSON.
  QString apiKey;  // Sent as a bearer token; never logged.
  QString approvedOrigin;
  AiTimeouts timeouts;
};

// One HTTP exchange. `finished` is emitted exactly once, never from within
// send(), and the reply deletes itself afterwards.
class AiHttpReply : public QObject {
  Q_OBJECT
public:
  using QObject::QObject;
  virtual void abort() = 0;

  int status = 0;
  QByteArray contentType;
  // Transport failures only; an HTTP error status is not one.
  AiError error;

signals:
  void dataReceived(const QByteArray &data);
  void finished();
};

// The only way AI code reaches the network. Providers, including those from
// plugins, are handed one of these and must not open connections themselves.
class IAiTransport {
public:
  virtual ~IAiTransport() = default;
  virtual AiHttpReply *send(const AiHttpRequest &request) = 0;
};

class AiNetworkTransport : public QObject, public IAiTransport {
  Q_OBJECT
public:
  explicit AiNetworkTransport(QObject *parent = nullptr);

  void setPolicy(const AiNetworkPolicy &policy) { m_policy = policy; }
  const AiNetworkPolicy &policy() const { return m_policy; }

  AiHttpReply *send(const AiHttpRequest &request) override;

signals:
  // For the activity list: where a request went and how much it carried,
  // never what it said.
  void requestSent(const QString &origin, const QString &path, qint64 bytes);
  void requestBlocked(const QString &origin, const QString &reason);

private:
  AiNetworkPolicy m_policy;
  QNetworkAccessManager *m_loopback;
  QNetworkAccessManager *m_remote;
};

#endif
