#include "test_templates/testscope.h"
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "test_templates/testconfiguration.h"
#include "test_templates/testdiscovery.h"
#include "test_templates/testoutputparser.h"
#include "test_templates/testrunmanager.h"

Q_DECLARE_METATYPE(TestResult)
Q_DECLARE_METATYPE(DiscoveredTest)

class TestTestRunManager : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();

  void testInitialState();
  void testClearResults();
  void testIsRunningWhenIdle();
  void testFailedTestNamesEmpty();
  void testRunEmitsStartedSignal();
  void testRunEmitsFinishedSignal();
  void testResultAggregation();
  void testFailedTestNamesCollection();
  void testStopTerminatesProcess();
  void testRunAllWithTapOutput();
  void testRunAllWithPytestOutput();
  void testRunFileUsesRunFileOverride();
  void testPytestRunFailedUsesOrExpression();
  void testRunPatternUsesRunFailedOverride();
  void testClearAfterRun();
  void testRunReplacesStaleResults();
  void testFailedToStartFinishesRun();
  void testFailedTestFilterPerFramework();
  void testScopesRunsToAPath();
  void testStderrIsEmittedOnce();
  void testShellTemplateQuotesTestName();
  void testRealPytestReportingAndExactRerun();

private:
  QTemporaryDir m_tempDir;
  void createScript(const QString &path, const QString &content);
};

void TestTestRunManager::initTestCase() {
  qRegisterMetaType<TestResult>("TestResult");
  qRegisterMetaType<QList<DiscoveredTest>>("QList<DiscoveredTest>");
  QVERIFY(m_tempDir.isValid());
}

void TestTestRunManager::cleanupTestCase() {}

void TestTestRunManager::createScript(const QString &path,
                                      const QString &content) {
  QFile f(path);
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write(content.toUtf8());
  f.close();
  f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                   QFileDevice::ExeOwner);
}

void TestTestRunManager::testInitialState() {
  TestRunManager mgr;
  QCOMPARE(mgr.isRunning(), false);
  QVERIFY(mgr.results().isEmpty());
  QVERIFY(mgr.failedTestNames().isEmpty());
}

void TestTestRunManager::testClearResults() {
  TestRunManager mgr;
  mgr.clearResults();
  QVERIFY(mgr.results().isEmpty());
  QVERIFY(mgr.failedTestNames().isEmpty());
}

void TestTestRunManager::testIsRunningWhenIdle() {
  TestRunManager mgr;
  QCOMPARE(mgr.isRunning(), false);
}

void TestTestRunManager::testFailedTestNamesEmpty() {
  TestRunManager mgr;
  QStringList names = mgr.failedTestNames();
  QVERIFY(names.isEmpty());
}

void TestTestRunManager::testRunEmitsStartedSignal() {
  TestRunManager mgr;
  QSignalSpy startSpy(&mgr, &TestRunManager::runStarted);

  TestConfiguration config;
  config.name = "echo-test";
  config.command = "echo";
  config.args = {"hello"};
  config.outputFormat = "tap";

  mgr.runAll(config, m_tempDir.path());
  QCOMPARE(startSpy.count(), 1);

  QTest::qWait(500);
  mgr.stop();
}

void TestTestRunManager::testRunEmitsFinishedSignal() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  TestConfiguration config;
  config.name = "echo-test";
  config.command = "echo";
  config.args = {"done"};
  config.outputFormat = "tap";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);
}

void TestTestRunManager::testResultAggregation() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);
  QSignalSpy testFinishSpy(&mgr, &TestRunManager::testFinished);

  QString script = m_tempDir.filePath("tap_test.sh");
  createScript(script, "#!/bin/sh\n"
                       "echo '1..4'\n"
                       "echo 'ok 1 - passing_test'\n"
                       "echo 'not ok 2 - failing_test'\n"
                       "echo 'ok 3 - another_pass'\n"
                       "echo 'ok 4 - skipped_test # SKIP reason'\n");

  TestConfiguration config;
  config.name = "tap-test";
  config.command = "/bin/sh";
  config.args = {script};
  config.outputFormat = "tap";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  QList<QVariant> finishArgs = finishSpy.at(0);
  int passed = finishArgs.at(0).toInt();
  int failed = finishArgs.at(1).toInt();
  int skipped = finishArgs.at(2).toInt();

  QCOMPARE(passed, 2);
  QCOMPARE(failed, 1);
  QCOMPARE(skipped, 1);

  QCOMPARE(mgr.results().size(), 4);
}

void TestTestRunManager::testFailedTestNamesCollection() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  QString script = m_tempDir.filePath("fail_test.sh");
  createScript(script, "#!/bin/sh\n"
                       "echo '1..3'\n"
                       "echo 'ok 1 - good_test'\n"
                       "echo 'not ok 2 - bad_test'\n"
                       "echo 'not ok 3 - worse_test'\n");

  TestConfiguration config;
  config.name = "fail-test";
  config.command = "/bin/sh";
  config.args = {script};
  config.outputFormat = "tap";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  QStringList failed = mgr.failedTestNames();
  QCOMPARE(failed.size(), 2);
  QVERIFY(failed.contains("bad_test"));
  QVERIFY(failed.contains("worse_test"));
}

void TestTestRunManager::testStopTerminatesProcess() {
  TestRunManager mgr;
  QSignalSpy startSpy(&mgr, &TestRunManager::runStarted);

  TestConfiguration config;
  config.name = "sleep-test";
  config.command = "sleep";
  config.args = {"30"};
  config.outputFormat = "tap";

  mgr.runAll(config, m_tempDir.path());
  QCOMPARE(startSpy.count(), 1);
  QVERIFY(mgr.isRunning());

  mgr.stop();
  QCOMPARE(mgr.isRunning(), false);
}

void TestTestRunManager::testRunAllWithTapOutput() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);
  QSignalSpy testStartSpy(&mgr, &TestRunManager::testStarted);

  QString script = m_tempDir.filePath("alltap.sh");
  createScript(script, "#!/bin/sh\n"
                       "echo '1..2'\n"
                       "echo 'ok 1 - first'\n"
                       "echo 'ok 2 - second'\n");

  TestConfiguration config;
  config.name = "tap-all";
  config.command = "/bin/sh";
  config.args = {script};
  config.outputFormat = "tap";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  QList<QVariant> finishArgs = finishSpy.at(0);
  QCOMPARE(finishArgs.at(0).toInt(), 2);
  QCOMPARE(finishArgs.at(1).toInt(), 0);
}

void TestTestRunManager::testRunAllWithPytestOutput() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  QString script = m_tempDir.filePath("pytest_out.sh");
  createScript(script, "#!/bin/sh\n"
                       "echo 'test_foo.py::test_bar PASSED'\n"
                       "echo 'test_foo.py::test_baz FAILED'\n"
                       "echo 'test_foo.py::test_skip SKIPPED'\n");

  TestConfiguration config;
  config.name = "pytest-mock";
  config.command = "/bin/sh";
  config.args = {script};
  config.outputFormat = "pytest";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  QList<QVariant> finishArgs = finishSpy.at(0);
  int passed = finishArgs.at(0).toInt();
  int failed = finishArgs.at(1).toInt();
  int skipped = finishArgs.at(2).toInt();

  QCOMPARE(passed, 1);
  QCOMPARE(failed, 1);
  QCOMPARE(skipped, 1);
}

void TestTestRunManager::testRunFileUsesRunFileOverride() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  const QString outputPath = m_tempDir.filePath("runfile-output.txt");
  const QString fileScript = m_tempDir.filePath("run_file.sh");
  createScript(fileScript, "#!/bin/sh\n"
                           "printf '%s' \"$1\" > \"$2\"\n"
                           "echo 'test_file.py::test_scoped PASSED'\n");

  TestConfiguration config;
  config.name = "pytest-file";
  config.command = "/bin/sh";
  config.args = {"-c", "exit 99"};
  config.runFile.args = {fileScript, "${file}", outputPath};
  config.outputFormat = "pytest";
  config.language = "Python";

  mgr.runFile(config, m_tempDir.path(), "/tmp/example/test_file.py");
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  QFile outputFile(outputPath);
  QVERIFY(outputFile.open(QIODevice::ReadOnly));
  QCOMPARE(QString::fromUtf8(outputFile.readAll()),
           QString("/tmp/example/test_file.py"));
}

void TestTestRunManager::testPytestRunFailedUsesOrExpression() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  const QString allScript = m_tempDir.filePath("pytest_all.sh");
  createScript(allScript, "#!/bin/sh\n"
                          "echo 'test_sample.py::bad_test FAILED'\n"
                          "echo 'test_sample.py::worse_test FAILED'\n");

  TestConfiguration config;
  config.name = "pytest-failed";
  config.command = "/bin/sh";
  config.args = {allScript};
  config.outputFormat = "pytest";
  config.language = "Python";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  const QString outputPath = m_tempDir.filePath("runfailed-output.txt");
  const QString failedScript = m_tempDir.filePath("pytest_failed.sh");
  createScript(failedScript, "#!/bin/sh\n"
                             "printf '%s' \"$1\" > \"$2\"\n");

  config.runFailed.args = {failedScript, "${testName}", outputPath};
  mgr.runFailed(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 2, 3000);

  QFile outputFile(outputPath);
  QVERIFY(outputFile.open(QIODevice::ReadOnly));
  QCOMPARE(QString::fromUtf8(outputFile.readAll()),
           QString("bad_test or worse_test"));
}

void TestTestRunManager::testRunPatternUsesRunFailedOverride() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  const QString outputPath = m_tempDir.filePath("runpattern-output.txt");
  const QString patternScript = m_tempDir.filePath("run_pattern.sh");
  createScript(patternScript, "#!/bin/sh\n"
                              "printf '%s' \"$1\" > \"$2\"\n");

  TestConfiguration config;
  config.name = "ctest-pattern";
  config.command = "/bin/sh";
  config.args = {"-c", "exit 99"};
  config.runFailed.args = {patternScript, "${testName}", outputPath};
  config.outputFormat = "ctest";
  config.language = "C++";

  mgr.runPattern(config, m_tempDir.path(), "^(Suite\\.One|Suite\\.Two)$");
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  QFile outputFile(outputPath);
  QVERIFY(outputFile.open(QIODevice::ReadOnly));
  QCOMPARE(QString::fromUtf8(outputFile.readAll()),
           QString("^(Suite\\.One|Suite\\.Two)$"));
}

void TestTestRunManager::testClearAfterRun() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  QString script = m_tempDir.filePath("clear_test.sh");
  createScript(script, "#!/bin/sh\n"
                       "echo '1..1'\n"
                       "echo 'ok 1 - pass'\n");

  TestConfiguration config;
  config.name = "clear-test";
  config.command = "/bin/sh";
  config.args = {script};
  config.outputFormat = "tap";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  QCOMPARE(mgr.results().size(), 1);

  mgr.clearResults();
  QVERIFY(mgr.results().isEmpty());
  QVERIFY(mgr.failedTestNames().isEmpty());
}

void TestTestRunManager::testRunReplacesStaleResults() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  QString script = m_tempDir.filePath("stale_test.sh");
  createScript(script, "#!/bin/sh\n"
                       "echo '1..2'\n"
                       "echo 'ok 1 - first'\n"
                       "echo 'not ok 2 - second'\n");

  TestConfiguration config;
  config.name = "stale-test";
  config.command = "/bin/sh";
  config.args = {script};
  config.outputFormat = "tap";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  QCOMPARE(mgr.results().size(), 2);
  QCOMPARE(mgr.failedTestNames().size(), 1);

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 2, 3000);

  QCOMPARE(mgr.results().size(), 2);
}

void TestTestRunManager::testFailedToStartFinishesRun() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  TestConfiguration config;
  config.name = "missing";
  config.command = m_tempDir.filePath("does-not-exist-binary");
  config.outputFormat = "tap";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);
  QVERIFY(!mgr.isRunning());
}

void TestTestRunManager::testFailedTestFilterPerFramework() {
  const QStringList names = {"Suite.One", "Suite.Two"};

  TestConfiguration ctest;
  ctest.outputFormat = "ctest";
  QCOMPARE(TestRunManager::failedTestFilter(ctest, names),
           QString("^(Suite\\.One|Suite\\.Two)$"));

  TestConfiguration gtest;
  gtest.outputFormat = "generic";
  gtest.runFailed.args = {"--gtest_filter=${testName}"};
  QCOMPARE(TestRunManager::failedTestFilter(gtest, names),
           QString("Suite.One:Suite.Two"));

  TestConfiguration go;
  go.outputFormat = "go_json";
  QCOMPARE(TestRunManager::failedTestFilter(
               go, {"TestA/sub_case", "TestA/other", "TestB"}),
           QString("^(TestA|TestB)$"));

  TestConfiguration jest;
  jest.outputFormat = "jest_json";
  QCOMPARE(TestRunManager::failedTestFilter(jest, {"adds (1+1)", "b"}),
           QString("^(adds \\(1\\+1\\)|b)$"));

  TestConfiguration cargo;
  cargo.outputFormat = "cargo_json";
  QCOMPARE(TestRunManager::failedTestFilter(cargo, {"only"}), QString("only"));
  QVERIFY(TestRunManager::failedTestFilter(cargo, {"a", "b"}).isEmpty());
  cargo.outputFormat = "cargo";
  QCOMPARE(TestRunManager::failedTestFilter(cargo, {"tests::only"}),
           QString("tests::only"));
  QVERIFY(TestRunManager::failedTestFilter(cargo, {"a", "b"}).isEmpty());

  TestConfiguration pytest;
  pytest.outputFormat = "pytest";
  QCOMPARE(TestRunManager::failedTestFilter(pytest, {"a", "b"}),
           QString("a or b"));
}

void TestTestRunManager::testStderrIsEmittedOnce() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);
  QStringList lines;
  connect(&mgr, &TestRunManager::outputLine,
          [&lines](const QString &line, bool) { lines.append(line); });

  const QString script = m_tempDir.filePath("stderr_once.sh");
  createScript(script, "#!/bin/sh\n"
                       "echo 'unique-stderr-line' 1>&2\n"
                       "echo 'test_a.py::test_ok PASSED'\n");

  TestConfiguration config;
  config.name = "stderr";
  config.command = "/bin/sh";
  config.args = {script};
  config.outputFormat = "pytest";

  mgr.runAll(config, m_tempDir.path());
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 3000);

  int occurrences = 0;
  for (const QString &line : lines)
    occurrences += line.count("unique-stderr-line");
  QCOMPARE(occurrences, 1);
  QCOMPARE(finishSpy.at(0).at(0).toInt(), 1);
}

void TestTestRunManager::testShellTemplateQuotesTestName() {
  TestRunManager mgr;
  QSignalSpy finishSpy(&mgr, &TestRunManager::runFinished);

  QTemporaryDir workspace;
  QVERIFY(workspace.isValid());

  TestConfiguration config;
  config.name = "shell";
  config.command = "bash";
  config.args = {"-c", "exit 0"};
  config.runSingleTest.args = {
      "-lc", "printf '%s' '^${testName}$' > \"${workspaceFolder}/out.txt\""};
  config.outputFormat = "tap";

  const QString hostile = "x'$(touch pwned)\"`touch pwned2`";
  mgr.runSingleTest(config, workspace.path(), hostile);
  QTRY_COMPARE_WITH_TIMEOUT(finishSpy.count(), 1, 5000);

  QFile out(workspace.filePath("out.txt"));
  QVERIFY(out.open(QIODevice::ReadOnly));
  QCOMPARE(QString::fromUtf8(out.readAll()), "^" + hostile + "$");
  QVERIFY(!QFile::exists(workspace.filePath("pwned")));
  QVERIFY(!QFile::exists(workspace.filePath("pwned2")));
}

void TestTestRunManager::testRealPytestReportingAndExactRerun() {
  const QString python = qEnvironmentVariable("LIGHTPAD_TEST_PYTHON");
  if (python.isEmpty())
    QSKIP("Set LIGHTPAD_TEST_PYTHON to an interpreter with pytest for this "
          "integration check.");
  QTemporaryDir project;
  QVERIFY(project.isValid());
  const QString path = project.filePath("test_endpoints.py");
  const QByteArray source =
      "import pytest, sys\n"
      "@pytest.fixture\n"
      "def captured():\n"
      "    print('setup output')\n"
      "    yield\n"
      "    print('teardown stderr', file=sys.stderr)\n"
      "@pytest.mark.parametrize('role', ['author role', 'admin'])\n"
      "def test_endpoint(captured, role):\n"
      "    print('body: ' + role)\n"
      "    assert role == 'admin'\n"
      "class TestOther:\n"
      "    def test_endpoint(self): pass\n"
      "@pytest.fixture\n"
      "def broken(): raise RuntimeError('fixture unavailable')\n"
      "def test_fixture_error(broken): pass\n"
      "@pytest.mark.xfail(reason='expected failure')\n"
      "def test_expected_failure(): assert False\n";
  QFile file(path);
  QVERIFY(file.open(QIODevice::WriteOnly));
  QCOMPARE(file.write(source), source.size());
  file.close();
  TestConfiguration config;
  config.id = "real_pytest";
  config.name = config.id;
  config.command = python;
  config.args = {"-m", "pytest", "-q", "--tb=short", project.path()};
  config.outputFormat = "pytest";
  PytestDiscoveryAdapter discovery;
  discovery.setTestConfiguration(config, project.path());
  QSignalSpy discovered(&discovery, &ITestDiscoveryAdapter::discoveryFinished);
  QSignalSpy discoveryError(&discovery, &ITestDiscoveryAdapter::discoveryError);
  discovery.discover(project.path());
  QTRY_VERIFY_WITH_TIMEOUT(!discovered.isEmpty() || !discoveryError.isEmpty(),
                           15000);
  QVERIFY2(discoveryError.isEmpty(),
           qPrintable(discoveryError.isEmpty()
                          ? QString()
                          : discoveryError.first().first().toString()));
  const auto tests = discovered.first().first().value<QList<DiscoveredTest>>();
  QCOMPARE(tests.size(), 5);
  for (const auto &test : tests) {
    QVERIFY(test.line > 0);
    QCOMPARE(test.filePath, path);
    if (test.id.contains("::test_endpoint["))
      QCOMPARE(test.line, 8);
  }
  TestRunManager runner;
  QSignalSpy finished(&runner, &TestRunManager::runFinished);
  QSignalSpy results(&runner, &TestRunManager::testFinished);
  QSignalSpy process(&runner, &TestRunManager::processStarted);
  QSignalSpy output(&runner, &TestRunManager::outputLine);
  runner.runAll(config, project.path());
  QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
  QCOMPARE(results.size(), 5);
  QCOMPARE(finished.first().at(0).toInt(), 2);
  QCOMPARE(finished.first().at(1).toInt(), 1);
  QCOMPARE(finished.first().at(2).toInt(), 1);
  QCOMPARE(finished.first().at(3).toInt(), 1);
  for (const auto &result : runner.results()) {
    QVERIFY(result.durationMs >= 0);
    QVERIFY(result.line > 0);
    QCOMPARE(result.filePath, path);
    if (result.id.endsWith("[author role]")) {
      QCOMPARE(result.status, TestStatus::Failed);
      QVERIFY(result.stackTrace.contains("AssertionError"));
      QVERIFY(result.stdoutOutput.contains("setup output"));
      QVERIFY(result.stdoutOutput.contains("body: author role"));
      QCOMPARE(result.stderrOutput.count("teardown stderr"), 1);
    }
  }
  for (const auto &line : output)
    QVERIFY(!line.first().toString().contains("@@LIGHTPAD_PYTEST@@"));
  // Repair both failures, then rerun their exact IDs, including the spaced
  // parameter.
  QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
  auto repaired = source;
  repaired.replace("assert role == 'admin'", "assert role");
  repaired.replace("raise RuntimeError('fixture unavailable')", "return True");
  file.write(repaired);
  file.close();
  results.clear();
  runner.runFailed(config, project.path());
  QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 15000);
  QCOMPARE(results.size(), 2);
  QCOMPARE(finished.last().at(0).toInt(), 2);
  const auto arguments = process.last().at(1).toStringList();
  QVERIFY(arguments.contains("test_endpoints.py::test_endpoint[author role]"));
  QVERIFY(arguments.contains("test_endpoints.py::test_fixture_error"));
  QVERIFY(!arguments.contains("-k"));
}

void TestTestRunManager::testScopesRunsToAPath() {
  QTemporaryDir dir;
  const QString root = QFileInfo(dir.path()).canonicalFilePath();
  const auto write = [&](const QString &name, const QByteArray &text) {
    QDir().mkpath(QFileInfo(root + "/" + name).path());
    QFile file(root + "/" + name);
    if (file.open(QIODevice::WriteOnly))
      file.write(text);
  };
  write("Cargo.toml", "");
  write("src/net/tcp.rs", "");
  write("src/lib.rs", "");
  write("tests/api.rs", "");
  write("tools/Cargo.toml", "");
  write("tools/src/main.rs", "");
  write("pkg/a_test.go", "func TestMain(m *testing.M) {}\n"
                         "func TestA(t *testing.T) {}\n"
                         "func helper() {}\nfunc ExampleB() {}\n");
  const auto scoped = [&](const TestConfiguration &config,
                          const QString &name) {
    return TestScope::forPath(config, root, root + "/" + name).args;
  };

  TestConfiguration go;
  go.command = "go";
  go.outputFormat = "go_json";
  go.args = {"test", "-v", "-json", "./..."};
  QCOMPARE(scoped(go, "pkg"),
           (QStringList{"test", "-v", "-json", root + "/pkg/..."}));
  QCOMPARE(scoped(go, "pkg/a_test.go"),
           (QStringList{"test", "-v", "-json", "-run", "^(TestA|ExampleB)$",
                        root + "/pkg"}));
  QCOMPARE(TestScope::forPath(go, root, root).args, go.args);

  TestConfiguration cargo;
  cargo.command = "cargo";
  cargo.outputFormat = "cargo";
  cargo.args = {"test", "--", "--color=never"};
  QCOMPARE(scoped(cargo, "src/net"),
           (QStringList{"test", "net::", "--", "--color=never"}));
  QCOMPARE(scoped(cargo, "src/net/tcp.rs"),
           (QStringList{"test", "net::tcp::", "--", "--color=never"}));
  QCOMPARE(scoped(cargo, "src/lib.rs"), cargo.args);
  QCOMPARE(scoped(cargo, "tests/api.rs"),
           (QStringList{"test", "--test", "api", "--", "--color=never"}));
  QCOMPARE(scoped(cargo, "tools"),
           (QStringList{"test", "--manifest-path", root + "/tools/Cargo.toml",
                        "--", "--color=never"}));

  TestConfiguration pytest;
  pytest.outputFormat = "pytest";
  pytest.args = {"-m", "pytest"};
  QCOMPARE(scoped(pytest, "tests"),
           (QStringList{"-m", "pytest", root + "/tests"}));

  const auto selected = [&](const QList<TestScope::GoTest> &tests) {
    return TestScope::forGoTests(go, tests).args.mid(3);
  };
  QCOMPARE(selected({{"ex/a", "TestA"}, {"ex/b", "TestB/x"}}),
           (QStringList{"-run", "^(TestA|TestB)$", "ex/a", "ex/b"}));
  QCOMPARE(selected({{"ex/a", "TestA/x"}}),
           (QStringList{"-run", "^TestA$/^x$", "ex/a"}));
  QCOMPARE(selected({{"ex/a", "(build)"}}), QStringList{"ex/a"});
}

QTEST_MAIN(TestTestRunManager)
#include "test_testrunmanager.moc"
