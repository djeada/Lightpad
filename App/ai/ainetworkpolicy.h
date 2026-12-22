#ifndef AINETWORKPOLICY_H
#define AINETWORKPOLICY_H

#include <QString>
#include <QUrl>

// Decides whether an AI request may be sent to a URL. Every request passes
// here immediately before it is sent, whatever the settings pages allowed.
struct AiNetworkPolicy {
  // Only loopback addresses, even when a remote endpoint was approved.
  bool offlineOnly = true;

  enum class Verdict { Allowed, InvalidUrl, OfflineOnly, NotApproved };

  // `approvedOrigin` is the origin the user agreed to for this connection.
  Verdict check(const QUrl &url, const QString &approvedOrigin) const;
  static QString explain(Verdict verdict, const QUrl &url);

  // True for localhost, 127.0.0.0/8 and ::1. Names are not resolved: any
  // other name counts as remote, wherever it may point.
  static bool isLoopback(const QUrl &url);
  // "scheme://host:port" with the default port filled in; empty if invalid.
  static QString origin(const QUrl &url);
  // http(s), a host, and no user info, query or fragment.
  static bool isUsable(const QUrl &url, QString *reason = nullptr);
};

#endif
