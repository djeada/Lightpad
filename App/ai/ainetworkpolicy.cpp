#include "ainetworkpolicy.h"

#include <QCoreApplication>
#include <QHostAddress>

namespace {
QString tr(const char *text) {
  return QCoreApplication::translate("AiNetworkPolicy", text);
}
} // namespace

bool AiNetworkPolicy::isUsable(const QUrl &url, QString *reason) {
  const auto fail = [reason](const QString &text) {
    if (reason)
      *reason = text;
    return false;
  };
  if (!url.isValid() || url.host().isEmpty())
    return fail(tr("Enter a complete address, such as "
                   "http://127.0.0.1:11434."));
  if (url.scheme() != QLatin1String("http") &&
      url.scheme() != QLatin1String("https"))
    return fail(tr("The address must start with http:// or https://."));
  if (!url.userInfo().isEmpty())
    return fail(tr("Do not put credentials in the address. Name an "
                   "environment variable for the key instead."));
  if (url.hasQuery() || url.hasFragment())
    return fail(tr("The address must not contain a query or fragment."));
  return true;
}

bool AiNetworkPolicy::isLoopback(const QUrl &url) {
  QString host = url.host().toLower();
  if (host == QLatin1String("localhost") || host == QLatin1String("localhost."))
    return true;
  QHostAddress address;
  if (!address.setAddress(host))
    return false;
  // isLoopback() also accepts IPv4 addresses mapped into IPv6.
  return address.isLoopback();
}

QString AiNetworkPolicy::origin(const QUrl &url) {
  if (!url.isValid() || url.host().isEmpty())
    return {};
  const int port = url.port(url.scheme() == QLatin1String("https") ? 443 : 80);
  QString host = url.host().toLower();
  if (host.contains(QLatin1Char(':')))
    host = QLatin1Char('[') + host + QLatin1Char(']');
  return QStringLiteral("%1://%2:%3").arg(url.scheme(), host).arg(port);
}

AiNetworkPolicy::Verdict
AiNetworkPolicy::check(const QUrl &url, const QString &approvedOrigin) const {
  if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() ||
      (url.scheme() != QLatin1String("http") &&
       url.scheme() != QLatin1String("https")))
    return Verdict::InvalidUrl;
  if (isLoopback(url))
    return Verdict::Allowed;
  if (offlineOnly)
    return Verdict::OfflineOnly;
  if (approvedOrigin.isEmpty() || approvedOrigin != origin(url))
    return Verdict::NotApproved;
  return Verdict::Allowed;
}

QString AiNetworkPolicy::explain(Verdict verdict, const QUrl &url) {
  switch (verdict) {
  case Verdict::Allowed:
    return {};
  case Verdict::InvalidUrl:
    return tr("The server address is not valid. Correct it in Preferences > "
              "AI.");
  case Verdict::OfflineOnly:
    return tr("%1 is not on this computer, and offline-only mode is on. "
              "Nothing was sent.")
        .arg(origin(url));
  case Verdict::NotApproved:
    return tr("%1 is not on this computer and has not been approved. Nothing "
              "was sent.")
        .arg(origin(url));
  }
  return {};
}
