#ifndef PROCESSGROUP_H
#define PROCESSGROUP_H

#include <QProcess>
#ifdef Q_OS_UNIX
#include <signal.h>
#include <unistd.h>
#endif

// A run is often a shell, make or a test runner with children of its own.
// Killing only the program we started leaves those running.
namespace ProcessGroup {

// Call before start().
inline void isolate(QProcess *process) {
#ifdef Q_OS_UNIX
  process->setChildProcessModifier([]() { ::setsid(); });
#else
  Q_UNUSED(process)
#endif
}

inline void stop(QProcess *process, int graceMs) {
  if (process->state() == QProcess::NotRunning) {
    return;
  }
#ifdef Q_OS_UNIX
  const auto group = static_cast<pid_t>(process->processId());
  if (group > 0) {
    ::kill(-group, SIGTERM);
    process->waitForFinished(graceMs);
    ::kill(-group, SIGKILL);
  }
#else
  process->terminate();
  process->waitForFinished(graceMs);
#endif
  if (process->state() != QProcess::NotRunning) {
    process->kill();
    process->waitForFinished(1000);
  }
}

} // namespace ProcessGroup

#endif
