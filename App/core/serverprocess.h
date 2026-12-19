#ifndef SERVERPROCESS_H
#define SERVERPROCESS_H

#include <QProcess>
#include <QTimer>

// Language servers and debug adapters usually exit asynchronously. Their
// owner can also disappear before the event loop delivers the last signals.
class ServerProcess final : public QProcess {
public:
  using QProcess::QProcess;

  ~ServerProcess() override {
    if (state() == NotRunning)
      return;
    blockSignals(true);
    if (!waitForFinished(200) && state() != NotRunning) {
      kill();
      waitForFinished(1000);
    }
  }

  void terminateWithTimeout() {
    if (state() == NotRunning)
      return;
    terminate();
    QTimer::singleShot(2000, this, [this]() {
      if (state() != NotRunning)
        kill();
    });
  }
};

#endif
