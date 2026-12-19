#include "autosavemanager.h"
#include "../ui/mainwindow.h"
#include <QApplication>
#include <QDir>
#include <QFileInfo>

AutoSaveManager::AutoSaveManager(MainWindow *mainWindow, QObject *parent)
    : QObject(parent), m_mainWindow(mainWindow), m_timer(new QTimer(this)) {
  connect(m_timer, &QTimer::timeout, this, &AutoSaveManager::onTimer);
}

void AutoSaveManager::setEnabled(bool enabled) {
  if (m_enabled != enabled) {
    m_enabled = enabled;

    if (m_enabled && !m_pendingFiles.isEmpty()) {
      m_timer->start(m_delaySeconds * 1000);
    } else {
      m_timer->stop();
    }

    emit stateChanged();
  }
}

bool AutoSaveManager::isEnabled() const { return m_enabled; }

void AutoSaveManager::setDelay(int seconds) {
  m_delaySeconds = qMax(5, seconds);

  if (m_timer->isActive()) {
    m_timer->setInterval(m_delaySeconds * 1000);
  }
}

int AutoSaveManager::delay() const { return m_delaySeconds; }

void AutoSaveManager::markModified(const QString &filePath) {
  if (filePath.isEmpty()) {
    return;
  }

  m_pendingFiles.insert(QDir::cleanPath(filePath));

  if (m_enabled && !m_timer->isActive()) {
    m_timer->start(m_delaySeconds * 1000);
  }
}

void AutoSaveManager::markSaved(const QString &filePath) {
  m_pendingFiles.remove(QDir::cleanPath(filePath));

  if (m_pendingFiles.isEmpty()) {
    m_timer->stop();
  }
}

void AutoSaveManager::saveAllPending() {
  if (!m_mainWindow || m_pendingFiles.isEmpty()) {
    return;
  }

  // Saving changes the pending set via the document's modification signals.
  const QSet<QString> toSave = m_pendingFiles;
  for (const QString &filePath : toSave) {
    const QFileInfo file(filePath);
    if (!file.isFile() || !file.isWritable() ||
        !m_mainWindow->isOpenFileModified(filePath)) {
      markSaved(filePath);
      continue;
    }

    if (m_mainWindow->save(filePath, true)) {
      emit fileSaved(filePath);
    } else {
      emit saveError(filePath, tr("Failed to save file"));
    }
  }
}

int AutoSaveManager::pendingCount() const { return m_pendingFiles.size(); }

void AutoSaveManager::onTimer() {
  // Save As and close prompts run nested event loops. Let the user decide
  // which file to write, or whether to discard the draft, before autosaving.
  if (m_enabled && !QApplication::activeModalWidget()) {
    saveAllPending();
  }
}
