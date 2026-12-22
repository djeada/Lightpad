#include "aitestrunner.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QTimer>

QString AiTestTarget::describe() const {
  if (!label.isEmpty())
    return label;
  if (!testName.isEmpty())
    return testName;
  if (!filePath.isEmpty())
    return QFileInfo(filePath).fileName();
  return QCoreApplication::translate("AiTestRunner", "all tests");
}

AiTestRunner::AiTestRunner(QObject *parent) : QObject(parent) {
  connect(&m_manager, &TestRunManager::outputLine, this,
          [this](const QString &line, bool) {
            m_output << line.left(2000);
            if (m_output.size() > 400)
              m_output.removeFirst();
          });
  connect(&m_manager, &TestRunManager::processFinished, this,
          [this](int exitCode, bool normalExit) {
            m_exitCode = exitCode;
            m_normalExit = normalExit;
          });
  connect(&m_manager, &TestRunManager::runFinished, this, [this]() {
    // The manager is still finishing its own work at this point.
    const int generation = m_generation;
    QTimer::singleShot(0, this, [this, generation]() {
      if (generation == m_generation)
        finish();
    });
  });
}

TestConfiguration AiTestRunner::configurationFor(const QString &filePath) {
  auto &manager = TestConfigurationManager::instance();
  TestConfiguration configuration;
  if (!filePath.isEmpty())
    configuration = manager.preferredConfigurationForPath(filePath);
  if (!configuration.isValid() && !manager.defaultConfigurationId().isEmpty())
    configuration = manager.configurationById(manager.defaultConfigurationId());
  if (!configuration.isValid() && !manager.userConfigurations().isEmpty())
    configuration = manager.userConfigurations().first();
  return configuration;
}

void AiTestRunner::run(const AiTestTarget &target, const QString &workspace,
                       Done done) {
  if (isRunning() || !target.configuration.isValid()) {
    AiTestReport report;
    report.text = isRunning() ? tr("A test run is already in progress.")
                              : tr("No test configuration is set up for "
                                   "this project.");
    QTimer::singleShot(0, this, [done, report]() { done(report); });
    return;
  }
  ++m_generation;
  m_done = std::move(done);
  m_workspace = workspace;
  m_output.clear();
  m_exitCode = 0;
  m_normalExit = true;
  m_elapsed.start();
  m_manager.clearResults();
  if (!target.testName.isEmpty())
    m_manager.runSingleTest(target.configuration, workspace, target.testName,
                            target.filePath);
  else if (!target.filePath.isEmpty())
    m_manager.runFile(target.configuration, workspace, target.filePath);
  else
    m_manager.runAll(target.configuration, workspace);
}

void AiTestRunner::stop() {
  if (!isRunning())
    return;
  ++m_generation;
  m_done = nullptr;
  m_manager.stop();
}

QString AiTestRunner::describeFailure(const TestResult &result,
                                      const QString &workspace) {
  QString text =
      QStringLiteral("FAILED %1")
          .arg(result.suite.isEmpty()
                   ? result.name
                   : result.suite + QLatin1String("::") + result.name);
  if (!result.filePath.isEmpty()) {
    const QString path = QDir::isAbsolutePath(result.filePath)
                             ? QDir(workspace).relativeFilePath(result.filePath)
                             : result.filePath;
    text += QStringLiteral(" (%1").arg(path);
    if (result.line > 0)
      text += QStringLiteral(":%1").arg(result.line);
    text += ')';
  }
  text += '\n';
  for (const QString &part : {result.message, result.stackTrace,
                              result.stdoutOutput, result.stderrOutput}) {
    if (!part.trimmed().isEmpty() && !text.contains(part.trimmed()))
      text += part.trimmed().left(3000) + '\n';
  }
  return text;
}

QByteArray AiTestRunner::signatureOf(const QList<TestResult> &failures) {
  // Numbers differ from run to run: times, addresses and line numbers.
  static const QRegularExpression numbers(
      QStringLiteral("0x[0-9a-fA-F]+|\\d+"));
  QStringList parts;
  for (const TestResult &failure : failures)
    parts << failure.suite + '\n' + failure.name + '\n' +
                 QString(failure.message).replace(numbers, "#");
  parts.sort();
  return QCryptographicHash::hash(parts.join('\n').toUtf8(),
                                  QCryptographicHash::Sha256);
}

void AiTestRunner::finish() {
  if (!m_done)
    return;
  AiTestReport report;
  report.started = true;
  report.elapsedMs = m_elapsed.elapsed();
  const auto results = m_manager.results();
  for (const TestResult &result : results) {
    if (result.status == TestStatus::Failed ||
        result.status == TestStatus::Errored)
      report.failures << result;
    else if (result.status == TestStatus::Passed)
      ++report.passedCount;
  }
  report.failedCount = report.failures.size();
  report.passed = report.failures.isEmpty() && report.passedCount > 0 &&
                  m_normalExit && m_exitCode == 0;
  report.text = tr("%1 passed, %2 failed, exit code %3, %4 s.\n")
                    .arg(report.passedCount)
                    .arg(report.failedCount)
                    .arg(m_exitCode)
                    .arg(report.elapsedMs / 1000.0, 0, 'f', 1);
  for (qsizetype i = 0; i < qMin<qsizetype>(report.failures.size(), 5); ++i)
    report.text += '\n' + describeFailure(report.failures[i], m_workspace);
  if (report.failures.size() > 5)
    report.text += tr("\n%1 more failures.\n").arg(report.failures.size() - 5);
  if (!report.passed && report.failures.isEmpty())
    // Nothing was reported: it did not build, or the runner is missing.
    report.text +=
        tr("\nNo test reported a failure. Last output:\n") +
        m_output.mid(qMax<qsizetype>(0, m_output.size() - 60)).join('\n');
  report.signature =
      report.failures.isEmpty()
          ? QCryptographicHash::hash(m_output.join('\n').toUtf8(),
                                     QCryptographicHash::Sha256)
          : signatureOf(report.failures);
  Done done = std::move(m_done);
  m_done = nullptr;
  done(report);
}
