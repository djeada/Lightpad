#include "browserlauncher.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>

namespace {

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
QString execLine(const QString &desktopId) {
  QFile file(
      QStandardPaths::locate(QStandardPaths::ApplicationsLocation, desktopId));
  if (desktopId.isEmpty() || !file.open(QIODevice::ReadOnly))
    return {};
  bool inEntry = false;
  while (!file.atEnd()) {
    const QString line = QString::fromUtf8(file.readLine()).trimmed();
    if (line.startsWith('['))
      inEntry = line == QLatin1String("[Desktop Entry]");
    else if (inEntry && line.startsWith(QLatin1String("Exec=")))
      return line.mid(5);
  }
  return {};
}
#endif

} // namespace

QStringList BrowserLauncher::command(const QString &exec, const QUrl &url) {
  const QString address = url.toString(QUrl::FullyEncoded);
  QStringList result;
  bool placed = false;
  for (const QString &part : QProcess::splitCommand(exec)) {
    if (part == QLatin1String("%u") || part == QLatin1String("%U") ||
        part == QLatin1String("%f") || part == QLatin1String("%F")) {
      if (!placed)
        result << address;
      placed = true;
    } else if (part.size() == 2 && part.startsWith('%')) {
      // The icon, the name and other things a browser does not need.
      if (part == QLatin1String("%%"))
        result << QStringLiteral("%");
    } else {
      result << part;
    }
  }
  if (result.isEmpty() || result.first() == address)
    return {};
  if (!placed)
    result << address;
  return result;
}

void BrowserLauncher::open(const QUrl &url) {
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
  // Opening the address would start the program for the file's type, which
  // may well be an editor.
  auto *query = new QProcess(QCoreApplication::instance());
  const auto done = [query, url](const QString &desktopId) {
    query->deleteLater();
    QStringList parts = command(execLine(desktopId), url);
    if (parts.isEmpty() || !QProcess::startDetached(parts.takeFirst(), parts))
      QDesktopServices::openUrl(url);
  };
  QObject::connect(query, &QProcess::finished, query, [query, done]() {
    done(QString::fromUtf8(query->readAllStandardOutput()).trimmed());
  });
  QObject::connect(query, &QProcess::errorOccurred, query,
                   [done](QProcess::ProcessError error) {
                     if (error == QProcess::FailedToStart)
                       done({});
                   });
  query->start(QStringLiteral("xdg-settings"),
               {QStringLiteral("get"), QStringLiteral("default-web-browser")});
#else
  QDesktopServices::openUrl(url);
#endif
}
