#ifndef VIEWERRELOAD_H
#define VIEWERRELOAD_H

#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QTimer>
#include <QWidget>
#include <functional>

// Calls reload when a viewer's file was written or replaced. Tools write a file
// in several steps, or delete it first, so this waits until it is quiet.
inline void reloadViewerOnChange(QWidget *viewer, const QString &filePath,
                                 std::function<void()> reload) {
  constexpr int kQuietMs = 300;
  constexpr int kAttempts = 40;
  delete viewer->findChild<QFileSystemWatcher *>("viewerFileWatcher",
                                                 Qt::FindDirectChildrenOnly);
  auto *watcher = new QFileSystemWatcher({filePath}, viewer);
  watcher->setObjectName("viewerFileWatcher");
  auto *timer = new QTimer(watcher);
  timer->setSingleShot(true);
  timer->setInterval(kQuietMs);
  auto *attempts = new int(0);
  QObject::connect(watcher, &QObject::destroyed,
                   [attempts]() { delete attempts; });
  QObject::connect(watcher, &QFileSystemWatcher::fileChanged, timer,
                   [timer, attempts]() {
                     *attempts = 0;
                     timer->start();
                   });
  QObject::connect(
      timer, &QTimer::timeout, viewer,
      [watcher, timer, attempts, filePath, reload = std::move(reload)]() {
        if (!QFileInfo::exists(filePath)) {
          if (++*attempts < kAttempts)
            timer->start();
          return;
        }
        if (!watcher->files().contains(filePath))
          watcher->addPath(filePath);
        reload();
      });
}

#endif
