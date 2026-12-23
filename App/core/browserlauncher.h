#ifndef BROWSERLAUNCHER_H
#define BROWSERLAUNCHER_H

#include <QStringList>
#include <QUrl>

// Shows a file in the web browser, also when files of its type normally open
// in another program.
namespace BrowserLauncher {

void open(const QUrl &url);

// The command of a desktop entry's "Exec" line with the address filled in:
// the program and its arguments, or nothing if the line is not usable.
QStringList command(const QString &exec, const QUrl &url);

} // namespace BrowserLauncher

#endif
