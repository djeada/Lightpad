#ifndef SMOKETEST_H
#define SMOKETEST_H

#include <QObject>
#include <QStringList>
#include <QUrl>
#include <functional>

class MainWindow;

// "Lightpad --smoke-test <folder> --model-server <url>": checks in the real,
// packaged program that editing works and that the assistant can chat, change
// a file after approval and take the change back. The folder must be empty or
// from an earlier run; the server is scripts/package_smoke_test.py.
class SmokeTest : public QObject {
  Q_OBJECT
public:
  SmokeTest(MainWindow &window, const QString &folder, const QUrl &server);
  // 0 when everything passed. Also writes <folder>/smoke-report.txt, since a
  // windowed program has no console everywhere.
  int run();

private:
  bool check(const QString &what, bool ok);
  bool waitFor(const std::function<bool()> &condition, int ms = 20000);
  void testEditor();
  void testAssistant();

  MainWindow &m_window;
  QString m_folder;
  QUrl m_server;
  QStringList m_report;
  bool m_failed = false;
};

#endif
