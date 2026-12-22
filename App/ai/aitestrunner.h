#ifndef AITESTRUNNER_H
#define AITESTRUNNER_H

#include "../test_templates/testconfiguration.h"
#include "../test_templates/testrunmanager.h"

#include <QElapsedTimer>
#include <QObject>
#include <functional>

// What to run: a named test, a file, or everything when both are empty.
struct AiTestTarget {
  TestConfiguration configuration;
  QString filePath;
  QString testName;
  // For display, when the configuration itself already selects the test.
  QString label;
  QString describe() const;
};

struct AiTestReport {
  bool started = false;
  bool passed = false; // Something ran and nothing failed.
  int passedCount = 0;
  int failedCount = 0;
  QString text; // Bounded; failures with their locations first.
  // Equal for two runs that fail in the same way.
  QByteArray signature;
  QList<TestResult> failures;
  qint64 elapsedMs = 0;
};

// Runs tests with the project's own test configurations, apart from the test
// panel, so that neither disturbs the other's results.
class AiTestRunner : public QObject {
  Q_OBJECT
public:
  using Done = std::function<void(const AiTestReport &)>;
  explicit AiTestRunner(QObject *parent = nullptr);

  // The configuration the project uses for this file, or its default one.
  static TestConfiguration configurationFor(const QString &filePath);

  void run(const AiTestTarget &target, const QString &workspace, Done done);
  void stop();
  bool isRunning() const { return bool(m_done); }

  static QString describeFailure(const TestResult &result,
                                 const QString &workspace);
  static QByteArray signatureOf(const QList<TestResult> &failures);

private:
  void finish();

  TestRunManager m_manager;
  Done m_done;
  QString m_workspace;
  QStringList m_output;
  int m_exitCode = 0;
  bool m_normalExit = true;
  QElapsedTimer m_elapsed;
  int m_generation = 0;
};

#endif
