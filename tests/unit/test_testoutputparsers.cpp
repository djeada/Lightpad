#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

#include "test_templates/testconfiguration.h"
#include "test_templates/testdiscovery.h"
#include "test_templates/testoutputparser.h"
#include "test_templates/testsource.h"

Q_DECLARE_METATYPE(TestResult)
Q_DECLARE_METATYPE(DiscoveredTest)

class TestOutputParsers : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();

  void testTapParserBasic();
  void testTapParserSkip();
  void testTapParserMixed();

  void testJunitXmlBasic();
  void testJunitXmlWithFailure();
  void testJunitXmlWithSkipped();

  void testJsonGoTestFormat();

  void testJsonJestFormat();

  void testJsonCargoFormat();
  void testStableCargoOutput();
  void testStableCargoTemplate();

  void testPytestBasicOutput();
  void testPytestMixedStatuses();
  void testPytestFailureSectionAttachesToExistingResult();
  void testPytestStructuredMetadataAndOutput();
  void testPytestStructuredDiscoveryLocations();
  void testParserDecodesSplitUtf8();

  void testJunitXmlWithFileAndLine();

  void testCtestBasicOutput();
  void testCtestCapturesFailureOutput();
  void testCtestMixedResults();
  void testCtestPrefersGoogleTestInnerDuration();

  void testGenericRegexDefaults();
  void testGenericRegexCustomPatterns();

  void testParserFactory();

  void testConfigurationFromJson();
  void testConfigurationToJson();
  void testConfigurationRunOverridesFromJson();
  void testConfigurationManagerSubstituteVariables();
  void testConfigurationManagerLoadTemplates();
  void testGtestCmakeTemplateSkipsRedundantConfigure();
  void testConfigurationManagerAssignsIdsToUserConfigs();
  void testConfigurationManagerPersistsDefaultById();
  void testConfigurationManagerKeepsUnreadableConfig();
  void testConfigurationManagerPrefersUserOverridesById();
  void testPreferredConfigurationForPythonFile();
  void testPreferredConfigurationForPythonDirectory();

  void testCtestDiscoveryParseJsonOutput();
  void testCtestDiscoveryParseJsonOutputEmpty();
  void testCtestDiscoveryParseDashN();
  void testCtestDiscoveryParseDashNEmpty();

  void testGTestParseListTestsOutput();
  void testGTestParseListTestsOutputEmpty();
  void testGTestBuildFilter();
  void testGTestBuildFilterEmpty();
  void testGTestBuildFilterSingle();

  void testPytestDiscoveryParse();
  void testPytestDiscoveryParseEmpty();

  void testGoTestDiscoveryParse();
  void testGoPackagesAndOutput();
  void testGoTestDiscoveryNamesPackages();
  void testGoTestDiscoveryParseEmpty();

  void testCargoTestDiscoveryParse();
  void testCargoTestDiscoveryParseEmpty();

  void testJestDiscoveryParse();
  void testJestDiscoveryParseEmpty();

  void testDiscoveryAdapterFactory();

  void testPytestDiscoveryAndResultIdsMatch();
  void testCtestDiscoveryAndResultIdsMatch();
  void testCtestRealJsonMetadata();
  void testJestCurrentOutputLocations();
  void testRustQualifiedDefinitions();
};

void TestOutputParsers::initTestCase() {
  qRegisterMetaType<TestResult>("TestResult");
  qRegisterMetaType<DiscoveredTest>("DiscoveredTest");
  qRegisterMetaType<QList<DiscoveredTest>>("QList<DiscoveredTest>");
}

void TestOutputParsers::testTapParserBasic() {
  TapParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  parser.feed("1..3\n");
  parser.feed("ok 1 - addition works\n");
  parser.feed("ok 2 - subtraction works\n");
  parser.feed("not ok 3 - division by zero\n");
  parser.finish();

  QCOMPARE(results.size(), 3);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[0].name, QString("addition works"));
  QCOMPARE(results[1].status, TestStatus::Passed);
  QCOMPARE(results[2].status, TestStatus::Failed);
}

void TestOutputParsers::testTapParserSkip() {
  TapParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  parser.feed("ok 1 - basic test # SKIP not implemented\n");
  parser.feed("ok 2 - todo test # TODO fix later\n");
  parser.finish();

  QCOMPARE(results.size(), 2);
  QCOMPARE(results[0].status, TestStatus::Skipped);
  QCOMPARE(results[0].message, QString("not implemented"));
  QCOMPARE(results[1].status, TestStatus::Skipped);
}

void TestOutputParsers::testTapParserMixed() {
  TapParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  const QByteArray data = "1..5\n"
                          "ok 1 - Test alpha\n"
                          "OK 2 - Test beta\n"
                          "Ok 3 - Test gamma\n"
                          "NOT OK 4 - Test delta\n"
                          "NOT OK 5 - Test epsilon # sKiP unavailable\n";
  parser.feed(data);
  parser.finish();

  QCOMPARE(results.size(), 5);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[0].name, QString("Test alpha"));
  QCOMPARE(results[1].status, TestStatus::Passed);
  QCOMPARE(results[1].name, QString("Test beta"));
  QCOMPARE(results[2].status, TestStatus::Passed);
  QCOMPARE(results[2].name, QString("Test gamma"));
  QCOMPARE(results[3].status, TestStatus::Failed);
  QCOMPARE(results[3].name, QString("Test delta"));
  QCOMPARE(results[4].status, TestStatus::Skipped);
  QCOMPARE(results[4].name, QString("Test epsilon"));
  QCOMPARE(results[4].message, QString("unavailable"));
}

void TestOutputParsers::testJunitXmlBasic() {
  JunitXmlParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<testsuites>
  <testsuite name="MathTests" tests="2">
    <testcase name="testAdd" classname="MathTests" time="0.012">
    </testcase>
    <testcase name="testSub" classname="MathTests" time="0.008">
    </testcase>
  </testsuite>
</testsuites>)";

  parser.feed(xml);
  parser.finish();

  QCOMPARE(results.size(), 2);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[0].name, QString("testAdd"));
  QCOMPARE(results[0].suite, QString("MathTests"));
  QCOMPARE(results[0].durationMs, 12);
  QCOMPARE(results[1].status, TestStatus::Passed);
  QCOMPARE(results[1].durationMs, 8);
}

void TestOutputParsers::testJunitXmlWithFailure() {
  JunitXmlParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray xml = R"(<?xml version="1.0"?>
<testsuites>
  <testsuite name="Suite">
    <testcase name="testPass" classname="Suite" time="0.001">
    </testcase>
    <testcase name="testFail" classname="Suite" time="0.002">
      <failure message="expected 1 got 2">at test.cpp:42</failure>
    </testcase>
    <testcase name="testError" classname="Suite" time="0.003">
      <error message="null pointer">segfault at 0x0</error>
    </testcase>
  </testsuite>
</testsuites>)";

  parser.feed(xml);
  parser.finish();

  QCOMPARE(results.size(), 3);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[1].status, TestStatus::Failed);
  QCOMPARE(results[1].message, QString("expected 1 got 2"));
  QCOMPARE(results[1].stackTrace, QString("at test.cpp:42"));
  QCOMPARE(results[2].status, TestStatus::Errored);
  QCOMPARE(results[2].message, QString("null pointer"));
}

void TestOutputParsers::testJunitXmlWithSkipped() {
  JunitXmlParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray xml = R"(<?xml version="1.0"?>
<testsuites>
  <testsuite name="Suite">
    <testcase name="testSkipped" classname="Suite" time="0.000">
      <skipped message="not applicable"/>
    </testcase>
  </testsuite>
</testsuites>)";

  parser.feed(xml);
  parser.finish();

  QCOMPARE(results.size(), 1);
  QCOMPARE(results[0].status, TestStatus::Skipped);
  QCOMPARE(results[0].message, QString("not applicable"));
}

void TestOutputParsers::testJsonGoTestFormat() {
  JsonTestParser parser;
  QList<TestResult> started;
  QList<TestResult> finished;
  connect(&parser, &ITestOutputParser::testStarted,
          [&started](const TestResult &r) { started.append(r); });
  connect(&parser, &ITestOutputParser::testFinished,
          [&finished](const TestResult &r) { finished.append(r); });

  QByteArray data =
      R"({"Time":"2024-01-01T00:00:00Z","Action":"run","Package":"pkg","Test":"TestAdd"})"
      "\n"
      R"({"Time":"2024-01-01T00:00:01Z","Action":"pass","Package":"pkg","Test":"TestAdd","Elapsed":0.5})"
      "\n"
      R"({"Time":"2024-01-01T00:00:01Z","Action":"run","Package":"pkg","Test":"TestSub"})"
      "\n"
      R"({"Time":"2024-01-01T00:00:02Z","Action":"fail","Package":"pkg","Test":"TestSub","Elapsed":1.2})"
      "\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(started.size(), 2);
  QCOMPARE(finished.size(), 2);
  QCOMPARE(finished[0].status, TestStatus::Passed);
  QCOMPARE(finished[0].name, QString("TestAdd"));
  QCOMPARE(finished[0].durationMs, 500);
  QCOMPARE(finished[1].status, TestStatus::Failed);
  QCOMPARE(finished[1].durationMs, 1200);
}

void TestOutputParsers::testJsonJestFormat() {
  JsonTestParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray data =
      R"({"testResults":[{"testFilePath":"/src/math.test.js","testResults":[{"fullName":"Math addition","title":"addition","status":"passed","duration":5},{"fullName":"Math subtraction","title":"subtraction","status":"failed","duration":10,"failureMessages":["Expected 3 but got 4"]},{"fullName":"Math pending","title":"pending","status":"pending","duration":0}]}]})"
      "\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(results.size(), 3);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[0].name, QString("Math addition"));
  QCOMPARE(results[0].durationMs, 5);
  QCOMPARE(results[1].status, TestStatus::Failed);
  QCOMPARE(results[1].message, QString("Expected 3 but got 4"));
  QCOMPARE(results[2].status, TestStatus::Skipped);
}

void TestOutputParsers::testJsonCargoFormat() {
  JsonTestParser parser;
  QList<TestResult> started;
  QList<TestResult> finished;
  connect(&parser, &ITestOutputParser::testStarted,
          [&started](const TestResult &r) { started.append(r); });
  connect(&parser, &ITestOutputParser::testFinished,
          [&finished](const TestResult &r) { finished.append(r); });

  QByteArray data =
      R"({"type":"test","event":"started","name":"tests::test_add"})"
      "\n"
      R"({"type":"test","event":"ok","name":"tests::test_add"})"
      "\n"
      R"({"type":"test","event":"started","name":"tests::test_fail"})"
      "\n"
      R"({"type":"test","event":"failed","name":"tests::test_fail","stdout":"assertion failed"})"
      "\n"
      R"({"type":"test","event":"started","name":"tests::test_skip"})"
      "\n"
      R"({"type":"test","event":"ignored","name":"tests::test_skip"})"
      "\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(started.size(), 3);
  QCOMPARE(finished.size(), 3);
  QCOMPARE(finished[0].status, TestStatus::Passed);
  QCOMPARE(finished[0].name, QString("tests::test_add"));
  QCOMPARE(finished[1].status, TestStatus::Failed);
  QCOMPARE(finished[1].stdoutOutput, QString("assertion failed"));
  QCOMPARE(finished[2].status, TestStatus::Skipped);
}

void TestOutputParsers::testPytestBasicOutput() {
  PytestParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray data = "tests/test_math.py::test_add PASSED\n"
                    "tests/test_math.py::test_subtract PASSED\n"
                    "tests/test_math.py::test_divide FAILED\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(results.size(), 3);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[0].name, QString("test_add"));
  QCOMPARE(results[0].filePath, QString("tests/test_math.py"));
  QCOMPARE(results[1].status, TestStatus::Passed);
  QCOMPARE(results[2].status, TestStatus::Failed);
}

void TestOutputParsers::testPytestMixedStatuses() {
  PytestParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray data = "tests/test_example.py::test_pass PASSED\n"
                    "tests/test_example.py::test_skip SKIPPED\n"
                    "tests/test_example.py::test_error ERROR\n"
                    "tests/test_example.py::test_xfail XFAIL\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(results.size(), 4);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[1].status, TestStatus::Skipped);
  QCOMPARE(results[2].status, TestStatus::Errored);
  QCOMPARE(results[3].status, TestStatus::Passed);
}

void TestOutputParsers::testPytestStructuredMetadataAndOutput() {
  PytestParser parser;
  QSignalSpy finished(&parser, &ITestOutputParser::testFinished);
  QSignalSpy started(&parser, &ITestOutputParser::testStarted);
  QSignalSpy total(&parser, &ITestOutputParser::totalTestsChanged);
  QSignalSpy output(&parser, &ITestOutputParser::outputLine);
  parser.feed("@@LIGHTPAD_PYTEST@@{\"event\":\"session\",\"total\":1}\n");
  const QJsonObject metadata{
      {"event", "started"},
      {"id", "tests/test_api.py::TestAPI::test_endpoint[author role]"},
      {"name", "TestAPI::test_endpoint[author role]"},
      {"file", "/workspace/tests/test_api.py"},
      {"line", 42}};
  parser.feed("tests/test_api.py ");
  parser.feed("@@LIGHTPAD_PYTEST@@" +
              QJsonDocument(metadata).toJson(QJsonDocument::Compact) + '\n');
  QJsonObject result = metadata;
  result["event"] = "finished";
  result["status"] = "error";
  result["durationMs"] = 1204;
  result["message"] = "fixture failed";
  result["traceback"] = "tests/conftest.py:12: RuntimeError";
  result["stdout"] = QString::fromUtf8("setup: żółć");
  result["stderr"] = "database unavailable";
  const auto record = "@@LIGHTPAD_PYTEST@@" +
                      QJsonDocument(result).toJson(QJsonDocument::Compact) +
                      '\n';
  parser.feed(record.left(record.size() / 2));
  parser.feed(record.mid(record.size() / 2));
  parser.feed(
      "tests/test_api.py::TestAPI::test_endpoint[author role] ERROR [100%]\n");
  parser.finish();
  QCOMPARE(total.size(), 1);
  QCOMPARE(total.first().first().toInt(), 1);
  QCOMPARE(started.size(), 1);
  QCOMPARE(finished.size(),
           1); // Human pytest output must not duplicate the result.
  const auto parsed = finished.first().first().value<TestResult>();
  QCOMPARE(parsed.id, metadata["id"].toString());
  QCOMPARE(parsed.name, metadata["name"].toString());
  QCOMPARE(parsed.filePath, QString("/workspace/tests/test_api.py"));
  QCOMPARE(parsed.line, 42);
  QCOMPARE(parsed.durationMs, 1204);
  QCOMPARE(parsed.status, TestStatus::Errored);
  QCOMPARE(parsed.stackTrace, result["traceback"].toString());
  QCOMPARE(parsed.stdoutOutput, result["stdout"].toString());
  QCOMPARE(parsed.stderrOutput, result["stderr"].toString());
  for (const auto &line : output)
    QVERIFY(!line.first().toString().contains("@@LIGHTPAD_PYTEST@@"));
}

void TestOutputParsers::testPytestStructuredDiscoveryLocations() {
  const auto tests = PytestDiscoveryAdapter::parseCollectOutput(
      "tests/test_api.py::TestAPI::test_endpoint[author role]\n"
      "@@LIGHTPAD_PYTEST@@{\"event\":\"session\",\"total\":1}\n"
      "@@LIGHTPAD_PYTEST@@{\"event\":\"collected\",\"id\":\"tests/"
      "test_api.py::TestAPI::test_endpoint[author role]\","
      "\"name\":\"TestAPI::test_endpoint[author "
      "role]\",\"file\":\"/workspace/tests/test_api.py\",\"line\":42}\n"
      "1 test collected in 0.01s\n");
  QCOMPARE(tests.size(), 1);
  QCOMPARE(tests.first().name, QString("TestAPI::test_endpoint[author role]"));
  QCOMPARE(tests.first().filePath, QString("/workspace/tests/test_api.py"));
  QCOMPARE(tests.first().line, 42);
}

void TestOutputParsers::testPytestFailureSectionAttachesToExistingResult() {
  PytestParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray data =
      "tests/test_math.py::test_add PASSED                [ 33%]\n"
      "tests/test_math.py::TestOps::test_div FAILED       [ 66%]\n"
      "tests/test_math.py::test_sub FAILED                [100%]\n"
      "=================== FAILURES ===================\n"
      "______________ TestOps.test_div ______________\n"
      "E   ZeroDivisionError\n"
      "______________ test_sub ______________\n"
      "E   assert 1 == 2\n"
      "=========== short test summary info ============\n"
      "FAILED tests/test_math.py::test_sub - assert 1 == 2\n"
      "========= 2 failed, 1 passed in 0.12s =========\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(results.size(), 5);
  QCOMPARE(results[3].id, results[1].id);
  QVERIFY(results[3].stackTrace.contains("ZeroDivisionError"));
  QCOMPARE(results[4].id, results[2].id);
  QVERIFY(results[4].stackTrace.contains("assert 1 == 2"));
  QVERIFY(!results[4].stackTrace.contains("short test summary"));
}

void TestOutputParsers::testParserDecodesSplitUtf8() {
  PytestParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  const QByteArray data =
      QString("tests/test_x.py::test_café PASSED\n").toUtf8();
  const int split = data.indexOf("\xc3") + 1;
  parser.feed(data.left(split));
  parser.feed(data.mid(split));
  parser.finish();

  QCOMPARE(results.size(), 1);
  QCOMPARE(results[0].name, QString("test_café"));
}

void TestOutputParsers::testJunitXmlWithFileAndLine() {
  JunitXmlParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<testsuites>
  <testsuite name="MathTests" tests="2">
    <testcase name="TestAdd" classname="MathTests" file="/src/test_math.cpp" line="15" time="0.010">
    </testcase>
    <testcase name="TestSub" classname="MathTests" file="/src/test_math.cpp" line="22" time="0.008">
      <failure message="expected 1 got 2">at /src/test_math.cpp:23</failure>
    </testcase>
  </testsuite>
</testsuites>)";

  parser.feed(xml);
  parser.finish();

  QCOMPARE(results.size(), 2);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[0].filePath, QString("/src/test_math.cpp"));
  QCOMPARE(results[0].line, 15);
  QCOMPARE(results[1].status, TestStatus::Failed);
  QCOMPARE(results[1].filePath, QString("/src/test_math.cpp"));
  QCOMPARE(results[1].line, 22);
}

void TestOutputParsers::testCtestBasicOutput() {
  CtestParser parser;
  QList<TestResult> started;
  QList<TestResult> finished;
  connect(&parser, &ITestOutputParser::testStarted,
          [&started](const TestResult &r) { started.append(r); });
  connect(&parser, &ITestOutputParser::testFinished,
          [&finished](const TestResult &r) { finished.append(r); });

  QByteArray data =
      "    Start 1: LoggerTests\n"
      "1/3 Test #1: LoggerTests ..................   Passed    0.02 sec\n"
      "    Start 2: ThemeTests\n"
      "2/3 Test #2: ThemeTests ...................   Passed    0.01 sec\n"
      "    Start 3: FailTest\n"
      "3/3 Test #3: FailTest .....................***Failed    0.05 sec\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(started.size(), 3);
  QCOMPARE(finished.size(), 3);
  QCOMPARE(finished[0].status, TestStatus::Passed);
  QCOMPARE(finished[0].name, QString("LoggerTests"));
  QCOMPARE(finished[0].durationMs, 20);
  QCOMPARE(finished[1].status, TestStatus::Passed);
  QCOMPARE(finished[2].status, TestStatus::Failed);
  QCOMPARE(finished[2].name, QString("FailTest"));
}

void TestOutputParsers::testCtestCapturesFailureOutput() {
  CtestParser parser;
  QList<TestResult> finished;
  connect(&parser, &ITestOutputParser::testFinished,
          [&finished](const TestResult &r) { finished.append(r); });

  QByteArray data =
      "    Start 1: FailingTests\n"
      "1: [ RUN      ] FailingTests.ProducesDiff\n"
      "1: expected: 2\n"
      "1: actual  : 3\n"
      "1: [  FAILED  ] FailingTests.ProducesDiff\n"
      "1/1 Test #1: FailingTests ................***Failed    0.04 sec\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(finished.size(), 1);
  QCOMPARE(finished[0].status, TestStatus::Failed);
  QVERIFY(finished[0].stdoutOutput.contains("expected: 2"));
  QVERIFY(finished[0].stdoutOutput.contains("[  FAILED  ]"));
}

void TestOutputParsers::testCtestMixedResults() {
  CtestParser parser;
  QList<TestResult> finished;
  connect(&parser, &ITestOutputParser::testFinished,
          [&finished](const TestResult &r) { finished.append(r); });

  QByteArray data =
      "1/2 Test #1: PassTest .....................   Passed    0.10 sec\n"
      "2/2 Test #2: SkipTest .....................   Not Run   0.00 sec\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(finished.size(), 2);
  QCOMPARE(finished[0].status, TestStatus::Passed);
  QCOMPARE(finished[0].durationMs, 100);
  QCOMPARE(finished[1].status, TestStatus::Skipped);
}

void TestOutputParsers::testCtestPrefersGoogleTestInnerDuration() {
  CtestParser parser;
  QList<TestResult> finished;
  connect(&parser, &ITestOutputParser::testFinished,
          [&finished](const TestResult &r) { finished.append(r); });

  QByteArray data =
      "    Start 1: MissionProgressTest.SaveCampaignMissionResult\n"
      "1: [ RUN      ] MissionProgressTest.SaveCampaignMissionResult\n"
      "1: [       OK ] MissionProgressTest.SaveCampaignMissionResult (0 ms)\n"
      "1/1 Test #1: MissionProgressTest.SaveCampaignMissionResult ...   Passed "
      "   0.06 sec\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(finished.size(), 1);
  QCOMPARE(finished[0].status, TestStatus::Passed);
  QCOMPARE(finished[0].name,
           QString("MissionProgressTest.SaveCampaignMissionResult"));
  QCOMPARE(finished[0].durationMs, 0);
}

void TestOutputParsers::testGenericRegexDefaults() {
  GenericRegexParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray data = "PASS: test_one\n"
                    "FAIL: test_two\n"
                    "SKIP: test_three\n"
                    "some other output\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(results.size(), 3);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[0].name, QString("test_one"));
  QCOMPARE(results[1].status, TestStatus::Failed);
  QCOMPARE(results[1].name, QString("test_two"));
  QCOMPARE(results[2].status, TestStatus::Skipped);
}

void TestOutputParsers::testGenericRegexCustomPatterns() {
  GenericRegexParser parser(R"(^\[OK\]\s+(.+)$)", R"(^\[ERR\]\s+(.+)$)",
                            R"(^\[SKIP\]\s+(.+)$)");
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray data = "[OK] my_test_1\n"
                    "[ERR] my_test_2\n"
                    "[SKIP] my_test_3\n";

  parser.feed(data);
  parser.finish();

  QCOMPARE(results.size(), 3);
  QCOMPARE(results[0].status, TestStatus::Passed);
  QCOMPARE(results[0].name, QString("my_test_1"));
  QCOMPARE(results[1].status, TestStatus::Failed);
  QCOMPARE(results[2].status, TestStatus::Skipped);
}

void TestOutputParsers::testParserFactory() {
  std::unique_ptr<ITestOutputParser> stableCargo(
      TestOutputParserFactory::createParser("cargo"));
  QCOMPARE(stableCargo->formatId(), QString("cargo"));
  auto *tap = TestOutputParserFactory::createParser("tap");
  QVERIFY(tap != nullptr);
  QCOMPARE(tap->formatId(), QString("tap"));
  delete tap;

  auto *junit = TestOutputParserFactory::createParser("junit_xml");
  QVERIFY(junit != nullptr);
  QCOMPARE(junit->formatId(), QString("junit_xml"));
  delete junit;

  auto *json = TestOutputParserFactory::createParser("go_json");
  QVERIFY(json != nullptr);
  QCOMPARE(json->formatId(), QString("json"));
  delete json;

  auto *jest = TestOutputParserFactory::createParser("jest_json");
  QVERIFY(jest != nullptr);
  QCOMPARE(jest->formatId(), QString("json"));
  delete jest;

  auto *cargo = TestOutputParserFactory::createParser("cargo_json");
  QVERIFY(cargo != nullptr);
  QCOMPARE(cargo->formatId(), QString("json"));
  delete cargo;

  auto *pytest = TestOutputParserFactory::createParser("pytest");
  QVERIFY(pytest != nullptr);
  QCOMPARE(pytest->formatId(), QString("pytest"));
  delete pytest;

  auto *ctest = TestOutputParserFactory::createParser("ctest");
  QVERIFY(ctest != nullptr);
  QCOMPARE(ctest->formatId(), QString("ctest"));
  delete ctest;

  auto *generic = TestOutputParserFactory::createParser("generic");
  QVERIFY(generic != nullptr);
  QCOMPARE(generic->formatId(), QString("generic"));
  delete generic;

  auto *unknown = TestOutputParserFactory::createParser("unknown_format");
  QVERIFY(unknown != nullptr);
  QCOMPARE(unknown->formatId(), QString("generic"));
  delete unknown;
}

void TestOutputParsers::testConfigurationFromJson() {
  QJsonObject obj;
  obj["id"] = "pytest";
  obj["name"] = "pytest";
  obj["language"] = "Python";
  obj["command"] = "python3";
  obj["workingDirectory"] = "${workspaceFolder}";
  obj["discoveryDirectory"] = "${workspaceFolder}/build";
  obj["outputFormat"] = "pytest";
  obj["testFilePattern"] = "test_*.py";
  QJsonArray ext;
  ext.append("py");
  obj["extensions"] = ext;
  QJsonArray args;
  args.append("-m");
  args.append("pytest");
  args.append("-v");
  obj["args"] = args;
  QJsonObject runFile;
  QJsonArray runFileArgs;
  runFileArgs.append("-m");
  runFileArgs.append("pytest");
  runFileArgs.append("${file}");
  runFile["args"] = runFileArgs;
  obj["runFile"] = runFile;

  TestConfiguration cfg = TestConfiguration::fromJson(obj);

  QCOMPARE(cfg.id, QString("pytest"));
  QCOMPARE(cfg.name, QString("pytest"));
  QCOMPARE(cfg.language, QString("Python"));
  QCOMPARE(cfg.command, QString("python3"));
  QCOMPARE(cfg.extensions.size(), 1);
  QCOMPARE(cfg.extensions[0], QString("py"));
  QCOMPARE(cfg.args.size(), 3);
  QCOMPARE(cfg.runFile.args.size(), 3);
  QCOMPARE(cfg.discoveryDirectory, QString("${workspaceFolder}/build"));
  QCOMPARE(cfg.outputFormat, QString("pytest"));
  QCOMPARE(cfg.testFilePattern, QString("test_*.py"));
  QVERIFY(cfg.isValid());
}

void TestOutputParsers::testConfigurationToJson() {
  TestConfiguration cfg;
  cfg.id = "go_test";
  cfg.name = "Go Test";
  cfg.language = "Go";
  cfg.command = "go";
  cfg.args = {"test", "-v", "-json"};
  cfg.extensions = {"go"};
  cfg.workingDirectory = "${workspaceFolder}";
  cfg.discoveryDirectory = "${workspaceFolder}/build";
  cfg.outputFormat = "go_json";
  cfg.runFile.args = {"test", "./single.go"};
  cfg.runFailed.args = {"test", "-v", "-json", "-run", "${testName}", "./..."};
  cfg.runSuite.args = {"test", "-v", "-json", "-run", "^${testName}", "./..."};

  QJsonObject obj = cfg.toJson();

  QCOMPARE(obj["id"].toString(), QString("go_test"));
  QCOMPARE(obj["name"].toString(), QString("Go Test"));
  QCOMPARE(obj["command"].toString(), QString("go"));
  QCOMPARE(obj["args"].toArray().size(), 3);
  QCOMPARE(obj["discoveryDirectory"].toString(),
           QString("${workspaceFolder}/build"));
  QCOMPARE(obj["outputFormat"].toString(), QString("go_json"));
  QVERIFY(obj.contains("runFile"));
  QCOMPARE(obj["runFile"].toObject()["args"].toArray().size(), 2);
  QVERIFY(obj.contains("runFailed"));
  QCOMPARE(obj["runFailed"].toObject()["args"].toArray().size(), 6);
  QVERIFY(obj.contains("runSuite"));
  QCOMPARE(obj["runSuite"].toObject()["args"].toArray().size(), 6);
}

void TestOutputParsers::testConfigurationRunOverridesFromJson() {
  QJsonObject obj;
  obj["id"] = "gtest_cmake";
  obj["name"] = "Google Test (CTest)";
  obj["command"] = "bash";
  QJsonArray args;
  args.append("-lc");
  args.append("ctest --test-dir build -V");
  obj["args"] = args;
  obj["discoveryDirectory"] = "${workspaceFolder}/build";

  QJsonObject runFile;
  QJsonArray runFileArgs;
  runFileArgs.append("-lc");
  runFileArgs.append("ctest --test-dir build -V -R '${fileBasenameNoExt}'");
  runFile["args"] = runFileArgs;
  obj["runFile"] = runFile;

  QJsonObject runFailed;
  QJsonArray failedArgs;
  failedArgs.append("-lc");
  failedArgs.append("ctest --test-dir build -V -R '${testName}'");
  runFailed["args"] = failedArgs;
  obj["runFailed"] = runFailed;

  QJsonObject runSuite;
  QJsonArray suiteArgs;
  suiteArgs.append("-lc");
  suiteArgs.append("ctest --test-dir build -V -R '^${testName}'");
  runSuite["args"] = suiteArgs;
  obj["runSuite"] = runSuite;

  TestConfiguration cfg = TestConfiguration::fromJson(obj);

  QCOMPARE(cfg.runFile.args.size(), 2);
  QVERIFY(cfg.runFile.args[1].contains("${fileBasenameNoExt}"));
  QCOMPARE(cfg.runFailed.args.size(), 2);
  QVERIFY(cfg.runFailed.args[1].contains("${testName}"));
  QCOMPARE(cfg.runSuite.args.size(), 2);
  QVERIFY(cfg.runSuite.args[1].contains("${testName}"));
  QCOMPARE(cfg.discoveryDirectory, QString("${workspaceFolder}/build"));

  QJsonObject out = cfg.toJson();
  QVERIFY(out.contains("runFailed"));
  QVERIFY(out.contains("runSuite"));
  QVERIFY(out.contains("runFile"));
  QCOMPARE(out["discoveryDirectory"].toString(),
           QString("${workspaceFolder}/build"));
  QCOMPARE(out["runFile"].toObject()["args"].toArray().size(), 2);
  QCOMPARE(out["runFailed"].toObject()["args"].toArray().size(), 2);
  QCOMPARE(out["runSuite"].toObject()["args"].toArray().size(), 2);
}

void TestOutputParsers::testConfigurationManagerSubstituteVariables() {
  QString result = TestConfigurationManager::substituteVariables(
      "python3 -m pytest ${file}", "/home/user/project/test_main.py",
      "/home/user/project");
  QCOMPARE(result,
           QString("python3 -m pytest /home/user/project/test_main.py"));

  result = TestConfigurationManager::substituteVariables(
      "${workspaceFolder}/build", "/home/user/project/main.cpp",
      "/home/user/project");
  QCOMPARE(result, QString("/home/user/project/build"));

  result = TestConfigurationManager::substituteVariables(
      "pytest -k ${testName}", "/home/user/project/test.py",
      "/home/user/project", "test_addition");
  QCOMPARE(result, QString("pytest -k test_addition"));

  result = TestConfigurationManager::substituteVariables(
      "${fileBasenameNoExt}", "/home/user/project/test_math.py",
      "/home/user/project");
  QCOMPARE(result, QString("test_math"));
}

void TestOutputParsers::testConfigurationManagerLoadTemplates() {

  TestConfigurationManager &mgr = TestConfigurationManager::instance();
  bool loaded = mgr.loadTemplates();

  if (loaded) {
    QVERIFY(!mgr.allTemplates().isEmpty());

    TestConfiguration pytest = mgr.templateById("pytest");
    if (pytest.isValid()) {
      QCOMPARE(pytest.language, QString("Python"));
      QCOMPARE(pytest.command, QString("${python}"));
      QCOMPARE(pytest.outputFormat, QString("pytest"));
      QVERIFY(!pytest.runFile.args.isEmpty());

      QVERIFY(!pytest.runFailed.args.isEmpty());
    }

    TestConfiguration gtest = mgr.templateById("gtest_cmake");
    if (gtest.isValid()) {
      QCOMPARE(gtest.language, QString("C++"));
      QCOMPARE(gtest.discoveryDirectory, QString("${workspaceFolder}/build"));
      QVERIFY(!gtest.runFailed.args.isEmpty());
      QVERIFY(!gtest.runSuite.args.isEmpty());
    }
  }
}

void TestOutputParsers::testGtestCmakeTemplateSkipsRedundantConfigure() {
  TestConfigurationManager &mgr = TestConfigurationManager::instance();
  QVERIFY(mgr.loadTemplates());

  const TestConfiguration gtest = mgr.templateById("gtest_cmake");
  QVERIFY(gtest.isValid());
  QCOMPARE(gtest.command, QString("bash"));
  QVERIFY(!gtest.args.isEmpty());
  QVERIFY(gtest.args[1].contains("CMakeCache.txt"));
  QVERIFY(gtest.args[1].contains("cmake -S"));
  QVERIFY(gtest.args[1].contains("cmake --build"));
  QVERIFY(gtest.args[1].contains("-j2"));
  QVERIFY(gtest.args[1].contains("ctest --test-dir"));
  QVERIFY(gtest.args[1].contains("--output-on-failure -V"));

  QVERIFY(!gtest.runSingleTest.args.isEmpty());
  QVERIFY(gtest.runSingleTest.args[1].contains("CMakeCache.txt"));
  QVERIFY(gtest.runSingleTest.args[1].contains("-j2"));
  QVERIFY(gtest.runSingleTest.args[1].contains("-R '^${testName}$'"));

  QVERIFY(!gtest.runFailed.args.isEmpty());
  QVERIFY(gtest.runFailed.args[1].contains("CMakeCache.txt"));
  QVERIFY(gtest.runFailed.args[1].contains("-j2"));

  QVERIFY(!gtest.runSuite.args.isEmpty());
  QVERIFY(gtest.runSuite.args[1].contains("CMakeCache.txt"));
  QVERIFY(gtest.runSuite.args[1].contains("-j2"));
}

void TestOutputParsers::testConfigurationManagerAssignsIdsToUserConfigs() {
  TestConfigurationManager &mgr = TestConfigurationManager::instance();
  QVERIFY(mgr.loadTemplates());

  while (!mgr.userConfigurations().isEmpty())
    mgr.removeConfiguration(mgr.userConfigurations().first().id);
  mgr.setDefaultConfigurationId(QString());

  TestConfiguration cfg;
  cfg.name = "Custom Pytest";
  cfg.command = "${python}";
  cfg.templateId = "pytest";
  mgr.addConfiguration(cfg);

  const QList<TestConfiguration> users = mgr.userConfigurations();
  QCOMPARE(users.size(), 1);
  QVERIFY(!users.first().id.isEmpty());
  QVERIFY(users.first().id != QString("pytest"));
}

void TestOutputParsers::testConfigurationManagerPersistsDefaultById() {
  TestConfigurationManager &mgr = TestConfigurationManager::instance();
  QVERIFY(mgr.loadTemplates());

  while (!mgr.userConfigurations().isEmpty())
    mgr.removeConfiguration(mgr.userConfigurations().first().id);
  mgr.setDefaultConfigurationId(QString());

  TestConfiguration cfg;
  cfg.name = "Workspace Pytest";
  cfg.command = "${python}";
  cfg.args = {"-m", "pytest", "-q"};
  cfg.outputFormat = "pytest";
  cfg.workingDirectory = "${workspaceFolder}";
  cfg.runFile.args = {"-m", "pytest", "${file}"};
  mgr.addConfiguration(cfg);

  const QString savedId = mgr.userConfigurations().first().id;
  QVERIFY(!savedId.isEmpty());
  mgr.setDefaultConfigurationId(savedId);

  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());
  QVERIFY(mgr.saveUserConfigurations(tempDir.path()));

  QFile file(tempDir.path() + "/.lightpad/test/config.json");
  QVERIFY(file.open(QIODevice::ReadOnly));
  const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
  QVERIFY(doc.isObject());
  QCOMPARE(doc.object().value("defaultConfigurationId").toString(), savedId);
  QCOMPARE(doc.object().value("defaultConfiguration").toString(),
           QString("Workspace Pytest"));

  while (!mgr.userConfigurations().isEmpty())
    mgr.removeConfiguration(mgr.userConfigurations().first().id);
  mgr.setDefaultConfigurationId(QString());

  QVERIFY(mgr.loadUserConfigurations(tempDir.path()));
  QCOMPARE(mgr.defaultConfigurationId(), savedId);
  QCOMPARE(mgr.defaultConfigurationName(), QString("Workspace Pytest"));
  QCOMPARE(mgr.configurationById(savedId).runFile.args.size(), 3);
}

void TestOutputParsers::testConfigurationManagerKeepsUnreadableConfig() {
  TestConfigurationManager &mgr = TestConfigurationManager::instance();
  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());
  QVERIFY(QDir().mkpath(tempDir.path() + "/.lightpad/test"));
  const QString path = tempDir.path() + "/.lightpad/test/config.json";
  const QByteArray corrupt = "{\"configurations\": [";
  {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(corrupt);
  }

  QVERIFY(!mgr.loadUserConfigurations(tempDir.path()));
  QVERIFY(!mgr.saveUserConfigurations(tempDir.path()));

  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadOnly));
  QCOMPARE(file.readAll(), corrupt);
}

void TestOutputParsers::testConfigurationManagerPrefersUserOverridesById() {
  TestConfigurationManager &mgr = TestConfigurationManager::instance();
  QVERIFY(mgr.loadTemplates());

  while (!mgr.userConfigurations().isEmpty())
    mgr.removeConfiguration(mgr.userConfigurations().first().id);
  mgr.setDefaultConfigurationId(QString());

  TestConfiguration override = mgr.templateById("pytest");
  QVERIFY(override.isValid());
  override.name = "Pytest Override";
  override.command = "python3";
  mgr.addConfiguration(override);

  const QList<TestConfiguration> configs = mgr.allConfigurations();
  int pytestCount = 0;
  for (const TestConfiguration &cfg : configs) {
    if (cfg.id == "pytest")
      ++pytestCount;
  }

  QCOMPARE(pytestCount, 1);
  QCOMPARE(mgr.configurationById("pytest").name, QString("Pytest Override"));

  mgr.setDefaultConfigurationId("pytest");
  QCOMPARE(mgr.defaultConfigurationName(), QString("Pytest Override"));
}

void TestOutputParsers::testPreferredConfigurationForPythonFile() {
  TestConfigurationManager &mgr = TestConfigurationManager::instance();
  while (!mgr.userConfigurations().isEmpty())
    mgr.removeConfiguration(mgr.userConfigurations().first().id);
  mgr.setDefaultConfigurationId(QString());
  QVERIFY(mgr.loadTemplates());

  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());
  const QString filePath = QDir(tempDir.path()).filePath("test_math.py");
  QFile file(filePath);
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("def test_add():\n    assert 1 + 1 == 2\n");
  file.close();

  const TestConfiguration cfg = mgr.preferredConfigurationForPath(filePath);
  QVERIFY(cfg.isValid());
  QCOMPARE(cfg.id, QString("pytest"));
}

void TestOutputParsers::testPreferredConfigurationForPythonDirectory() {
  TestConfigurationManager &mgr = TestConfigurationManager::instance();
  while (!mgr.userConfigurations().isEmpty())
    mgr.removeConfiguration(mgr.userConfigurations().first().id);
  mgr.setDefaultConfigurationId(QString());
  QVERIFY(mgr.loadTemplates());

  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());
  QDir root(tempDir.path());
  QVERIFY(root.mkpath("tests"));

  QFile testFile(root.filePath("tests/test_math.py"));
  QVERIFY(testFile.open(QIODevice::WriteOnly));
  testFile.write("def test_add():\n    assert 1 + 1 == 2\n");
  testFile.close();

  QFile sourceFile(root.filePath("app.py"));
  QVERIFY(sourceFile.open(QIODevice::WriteOnly));
  sourceFile.write("print('hello')\n");
  sourceFile.close();

  const TestConfiguration cfg =
      mgr.preferredConfigurationForPath(root.filePath("tests"));
  QVERIFY(cfg.isValid());
  QCOMPARE(cfg.id, QString("pytest"));
}

void TestOutputParsers::testCtestDiscoveryParseJsonOutput() {
  QByteArray json = R"({
    "kind": "ctestInfo",
    "version": { "major": 1, "minor": 0 },
    "tests": [
      {
        "name": "LoggerTests",
        "index": 1,
        "command": ["/path/to/test_logger"],
        "properties": []
      },
      {
        "name": "ThemeTests",
        "index": 2,
        "command": ["/path/to/test_theme"],
        "properties": [
          { "name": "WORKING_DIRECTORY", "value": "/home/user/project/build" }
        ]
      },
      {
        "name": "DocumentTests",
        "index": 3,
        "command": ["/path/to/test_document"],
        "properties": []
      }
    ]
  })";

  QList<DiscoveredTest> tests = CTestDiscoveryAdapter::parseJsonOutput(json);

  QCOMPARE(tests.size(), 3);
  QCOMPARE(tests[0].name, QString("LoggerTests"));
  QCOMPARE(tests[0].id, QString("1"));
  QCOMPARE(tests[1].name, QString("ThemeTests"));
  QCOMPARE(tests[1].id, QString("2"));
  QVERIFY(
      tests[1].filePath.isEmpty()); // A working directory is not a source file.
  QCOMPARE(tests[2].name, QString("DocumentTests"));
  QCOMPARE(tests[2].id, QString("3"));
}

void TestOutputParsers::testCtestDiscoveryParseJsonOutputEmpty() {
  QByteArray json = R"({"tests": []})";
  QList<DiscoveredTest> tests = CTestDiscoveryAdapter::parseJsonOutput(json);
  QCOMPARE(tests.size(), 0);

  QList<DiscoveredTest> bad =
      CTestDiscoveryAdapter::parseJsonOutput("not json");
  QCOMPARE(bad.size(), 0);
}

void TestOutputParsers::testCtestDiscoveryParseDashN() {
  QString output = "Test project /home/user/project/build\n"
                   "  Test  #1: LoggerTests\n"
                   "  Test  #2: ThemeTests\n"
                   "  Test  #3: DocumentTests\n"
                   "  Test  #4: SettingsTests\n"
                   "\n"
                   "Total Tests: 4\n";

  QList<DiscoveredTest> tests = CTestDiscoveryAdapter::parseDashNOutput(output);

  QCOMPARE(tests.size(), 4);
  QCOMPARE(tests[0].name, QString("LoggerTests"));
  QCOMPARE(tests[0].id, QString("1"));
  QCOMPARE(tests[1].name, QString("ThemeTests"));
  QCOMPARE(tests[1].id, QString("2"));
  QCOMPARE(tests[2].name, QString("DocumentTests"));
  QCOMPARE(tests[2].id, QString("3"));
  QCOMPARE(tests[3].name, QString("SettingsTests"));
  QCOMPARE(tests[3].id, QString("4"));
}

void TestOutputParsers::testCtestDiscoveryParseDashNEmpty() {
  QList<DiscoveredTest> tests = CTestDiscoveryAdapter::parseDashNOutput("");
  QCOMPARE(tests.size(), 0);

  QList<DiscoveredTest> noTests = CTestDiscoveryAdapter::parseDashNOutput(
      "Test project /build\nTotal Tests: 0\n");
  QCOMPARE(noTests.size(), 0);
}

void TestOutputParsers::testGTestParseListTestsOutput() {
  QString output = "Running main() from gtest_main.cc\n"
                   "MathTests.\n"
                   "  TestAdd\n"
                   "  TestSubtract\n"
                   "  TestMultiply\n"
                   "StringTests.\n"
                   "  TestConcat\n"
                   "  TestSplit # This is a comment\n";

  QList<DiscoveredTest> tests =
      GTestDiscoveryAdapter::parseListTestsOutput(output);

  QCOMPARE(tests.size(), 5);
  QCOMPARE(tests[0].suite, QString("MathTests"));
  QCOMPARE(tests[0].name, QString("TestAdd"));
  QCOMPARE(tests[0].id, QString("MathTests.TestAdd"));
  QCOMPARE(tests[1].name, QString("TestSubtract"));
  QCOMPARE(tests[1].id, QString("MathTests.TestSubtract"));
  QCOMPARE(tests[2].name, QString("TestMultiply"));
  QCOMPARE(tests[3].suite, QString("StringTests"));
  QCOMPARE(tests[3].name, QString("TestConcat"));
  QCOMPARE(tests[3].id, QString("StringTests.TestConcat"));
  QCOMPARE(tests[4].name, QString("TestSplit"));
  QCOMPARE(tests[4].id, QString("StringTests.TestSplit"));
}

void TestOutputParsers::testGTestParseListTestsOutputEmpty() {
  QList<DiscoveredTest> tests = GTestDiscoveryAdapter::parseListTestsOutput("");
  QCOMPARE(tests.size(), 0);
}

void TestOutputParsers::testGTestBuildFilter() {
  QStringList names = {"MathTests.TestAdd", "MathTests.TestSubtract",
                       "StringTests.TestConcat"};
  QString filter = GTestDiscoveryAdapter::buildGTestFilter(names);
  QCOMPARE(filter,
           QString("MathTests.TestAdd:MathTests.TestSubtract:StringTests."
                   "TestConcat"));
}

void TestOutputParsers::testGTestBuildFilterEmpty() {
  QString filter = GTestDiscoveryAdapter::buildGTestFilter({});
  QVERIFY(filter.isEmpty());
}

void TestOutputParsers::testGTestBuildFilterSingle() {
  QString filter =
      GTestDiscoveryAdapter::buildGTestFilter({"MathTests.TestAdd"});
  QCOMPARE(filter, QString("MathTests.TestAdd"));
}

void TestOutputParsers::testPytestDiscoveryParse() {
  QString output = "test_math.py::TestArithmetic::test_add\n"
                   "test_math.py::TestArithmetic::test_subtract\n"
                   "test_math.py::test_standalone\n"
                   "tests/test_util.py::test_helper\n"
                   "\n"
                   "4 tests collected\n";

  QList<DiscoveredTest> tests =
      PytestDiscoveryAdapter::parseCollectOutput(output);

  QCOMPARE(tests.size(), 4);
  QCOMPARE(tests[0].name, QString("test_add"));
  QCOMPARE(tests[0].suite, QString("TestArithmetic"));
  QCOMPARE(tests[0].filePath, QString("test_math.py"));
  QCOMPARE(tests[0].id, QString("test_math.py::TestArithmetic::test_add"));
  QCOMPARE(tests[1].name, QString("test_subtract"));
  QCOMPARE(tests[1].suite, QString("TestArithmetic"));
  QCOMPARE(tests[2].name, QString("test_standalone"));
  QVERIFY(tests[2].suite.isEmpty());
  QCOMPARE(tests[2].filePath, QString("test_math.py"));
  QCOMPARE(tests[3].name, QString("test_helper"));
  QCOMPARE(tests[3].filePath, QString("tests/test_util.py"));
}

void TestOutputParsers::testPytestDiscoveryParseEmpty() {
  QList<DiscoveredTest> tests = PytestDiscoveryAdapter::parseCollectOutput("");
  QCOMPARE(tests.size(), 0);

  QList<DiscoveredTest> noTests =
      PytestDiscoveryAdapter::parseCollectOutput("no tests ran in 0.01s\n");
  QCOMPARE(noTests.size(), 0);
}

void TestOutputParsers::testGoTestDiscoveryParse() {
  QString output = "TestAdd\n"
                   "TestSubtract\n"
                   "TestSuite_MethodA\n"
                   "BenchmarkSort\n"
                   "ok  example.com/pkg 0.003s\n";

  QList<DiscoveredTest> tests = GoTestDiscoveryAdapter::parseListOutput(output);

  QCOMPARE(tests.size(), 4);
  QCOMPARE(tests[0].name, QString("TestAdd"));
  QCOMPARE(tests[0].id, QString("TestAdd"));
  QVERIFY(tests[0].suite.isEmpty());
  QCOMPARE(tests[2].name, QString("TestSuite_MethodA"));
  QCOMPARE(tests[2].suite, QString("TestSuite"));
  QCOMPARE(tests[3].name, QString("BenchmarkSort"));
}

void TestOutputParsers::testGoTestDiscoveryParseEmpty() {
  QList<DiscoveredTest> tests = GoTestDiscoveryAdapter::parseListOutput("");
  QCOMPARE(tests.size(), 0);

  QList<DiscoveredTest> noTests =
      GoTestDiscoveryAdapter::parseListOutput("ok  example.com/pkg 0.001s\n");
  QCOMPARE(noTests.size(), 0);
}

void TestOutputParsers::testCargoTestDiscoveryParse() {
  QString output = "tests::test_basic: test\n"
                   "tests::math::test_add: test\n"
                   "tests::math::test_sub: test\n"
                   "integration::test_full: test\n"
                   "\n"
                   "4 tests, 0 benchmarks\n";

  QList<DiscoveredTest> tests =
      CargoTestDiscoveryAdapter::parseListOutput(output);

  QCOMPARE(tests.size(), 4);
  QCOMPARE(tests[0].name, QString("test_basic"));
  QCOMPARE(tests[0].suite, QString("tests"));
  QCOMPARE(tests[0].id, QString("tests::test_basic"));
  QCOMPARE(tests[1].name, QString("test_add"));
  QCOMPARE(tests[1].suite, QString("tests::math"));
  QCOMPARE(tests[1].id, QString("tests::math::test_add"));
  QCOMPARE(tests[3].name, QString("test_full"));
  QCOMPARE(tests[3].suite, QString("integration"));
}

void TestOutputParsers::testCargoTestDiscoveryParseEmpty() {
  QList<DiscoveredTest> tests = CargoTestDiscoveryAdapter::parseListOutput("");
  QCOMPARE(tests.size(), 0);

  QList<DiscoveredTest> noTests =
      CargoTestDiscoveryAdapter::parseListOutput("\n0 tests, 0 benchmarks\n");
  QCOMPARE(noTests.size(), 0);
}

void TestOutputParsers::testJestDiscoveryParse() {
  QString output = "/home/user/project/src/__tests__/math.test.js\n"
                   "/home/user/project/src/__tests__/util.test.ts\n"
                   "/home/user/project/tests/integration.test.js\n";

  QList<DiscoveredTest> tests = JestDiscoveryAdapter::parseListOutput(output);

  QCOMPARE(tests.size(), 3);
  QCOMPARE(tests[0].name, QString("math.test.js"));
  QCOMPARE(tests[0].filePath,
           QString("/home/user/project/src/__tests__/math.test.js"));
  QCOMPARE(tests[0].suite, QString("__tests__"));
  QCOMPARE(tests[1].name, QString("util.test.ts"));
  QCOMPARE(tests[2].name, QString("integration.test.js"));
  QCOMPARE(tests[2].suite, QString("tests"));
}

void TestOutputParsers::testJestDiscoveryParseEmpty() {
  QList<DiscoveredTest> tests = JestDiscoveryAdapter::parseListOutput("");
  QCOMPARE(tests.size(), 0);
}

void TestOutputParsers::testDiscoveryAdapterFactory() {

  std::unique_ptr<ITestDiscoveryAdapter> pytest(
      TestDiscoveryAdapterFactory::createForConfiguration("pytest"));
  QVERIFY(pytest != nullptr);
  QCOMPARE(pytest->adapterId(), QString("pytest"));

  std::unique_ptr<ITestDiscoveryAdapter> ctestCmake(
      TestDiscoveryAdapterFactory::createForConfiguration("gtest_cmake"));
  QVERIFY(ctestCmake != nullptr);
  QCOMPARE(ctestCmake->adapterId(), QString("ctest"));

  std::unique_ptr<ITestDiscoveryAdapter> ctestMake(
      TestDiscoveryAdapterFactory::createForConfiguration("gtest_make"));
  QVERIFY(ctestMake != nullptr);
  QCOMPARE(ctestMake->adapterId(), QString("ctest"));

  std::unique_ptr<ITestDiscoveryAdapter> goTest(
      TestDiscoveryAdapterFactory::createForConfiguration("go_test"));
  QVERIFY(goTest != nullptr);
  QCOMPARE(goTest->adapterId(), QString("go_test"));

  std::unique_ptr<ITestDiscoveryAdapter> cargo(
      TestDiscoveryAdapterFactory::createForConfiguration("cargo_test"));
  QVERIFY(cargo != nullptr);
  QCOMPARE(cargo->adapterId(), QString("cargo_test"));

  std::unique_ptr<ITestDiscoveryAdapter> jest(
      TestDiscoveryAdapterFactory::createForConfiguration("jest"));
  QVERIFY(jest != nullptr);
  QCOMPARE(jest->adapterId(), QString("jest"));

  ITestDiscoveryAdapter *unknown =
      TestDiscoveryAdapterFactory::createForConfiguration("unknown_framework");
  QVERIFY(unknown == nullptr);
}

void TestOutputParsers::testPytestDiscoveryAndResultIdsMatch() {

  QString collectOutput = "tests/test_math.py::TestArithmetic::test_add\n"
                          "tests/test_math.py::test_standalone\n"
                          "\n"
                          "2 tests collected\n";
  QList<DiscoveredTest> discovered =
      PytestDiscoveryAdapter::parseCollectOutput(collectOutput);
  QCOMPARE(discovered.size(), 2);

  PytestParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray runOutput =
      "tests/test_math.py::TestArithmetic::test_add PASSED [50%]\n"
      "tests/test_math.py::test_standalone PASSED [100%]\n";
  parser.feed(runOutput);
  parser.finish();
  QCOMPARE(results.size(), 2);

  QCOMPARE(results[0].id, discovered[0].id);
  QCOMPARE(results[1].id, discovered[1].id);

  QCOMPARE(discovered[0].filePath, QString("tests/test_math.py"));
  QCOMPARE(discovered[1].filePath, QString("tests/test_math.py"));

  QCOMPARE(results[0].filePath, QString("tests/test_math.py"));
  QCOMPARE(results[1].filePath, QString("tests/test_math.py"));
}

void TestOutputParsers::testCtestDiscoveryAndResultIdsMatch() {

  QByteArray json = R"({
    "tests": [
      { "name": "LoggerTests", "index": 1, "command": ["/build/test_logger"], "properties": [] },
      { "name": "ThemeTests",  "index": 2, "command": ["/build/test_theme"],  "properties": [] }
    ]
  })";
  QList<DiscoveredTest> discovered =
      CTestDiscoveryAdapter::parseJsonOutput(json);
  QCOMPARE(discovered.size(), 2);
  QCOMPARE(discovered[0].id, QString("1"));
  QCOMPARE(discovered[1].id, QString("2"));

  CtestParser parser;
  QList<TestResult> results;
  connect(&parser, &ITestOutputParser::testFinished,
          [&results](const TestResult &r) { results.append(r); });

  QByteArray runOutput =
      "    Start 1: LoggerTests\n"
      "1/2 Test #1: LoggerTests .................   Passed    0.02 sec\n"
      "    Start 2: ThemeTests\n"
      "2/2 Test #2: ThemeTests ..................   Passed    0.01 sec\n";
  parser.feed(runOutput);
  parser.finish();
  QCOMPARE(results.size(), 2);

  QCOMPARE(results[0].id, discovered[0].id);
  QCOMPARE(results[1].id, discovered[1].id);
}

void TestOutputParsers::testStableCargoOutput() {
  CargoTestParser parser;
  QMap<QString, TestResult> results;
  connect(
      &parser, &ITestOutputParser::testFinished,
      [&results](const TestResult &result) { results[result.id] = result; });
  // Feed byte by byte to cover arbitrary process chunk boundaries and UTF-8.
  const QByteArray output =
      QString::fromUtf8(
          "running 4 tests\n"
          "test tests::addition ... ok\n"
          "test tests::panic - should panic ... ok\n"
          "test tests::slow ... ignored, needs a database\n"
          "test tests::failure ... FAILED\n"
          "\nfailures:\n\n"
          "---- tests::failure stdout ----\n"
          "thread 'tests::failure' panicked at src/lib.rs:12:9:\n"
          "expected café\n\n"
          "failures:\n    tests::failure\n\n"
          "test result: FAILED. 2 passed; 1 failed; 1 ignored; 0 measured\n"
          "test doc_example (line 2) ... ok")
          .toUtf8();
  for (const char byte : output) {
    parser.feed(QByteArray(1, byte));
  }
  parser.finish();
  QCOMPARE(results.size(), 5);
  QCOMPARE(results["tests::addition"].status, TestStatus::Passed);
  QCOMPARE(results["tests::panic"].status, TestStatus::Passed);
  QCOMPARE(results["tests::slow"].status, TestStatus::Skipped);
  QCOMPARE(results["tests::slow"].message, QString("needs a database"));
  QCOMPARE(results["tests::failure"].status, TestStatus::Failed);
  QCOMPARE(results["tests::failure"].suite, QString("tests"));
  QVERIFY(
      results["tests::failure"].message.contains(QString::fromUtf8("café")));
  QVERIFY(!results["tests::failure"].message.contains("test result:"));
  QCOMPARE(results["doc_example (line 2)"].status, TestStatus::Passed);
  const auto discovered = CargoTestDiscoveryAdapter::parseListOutput(
      "tests::addition: test\ntests::failure: test\n");
  QVERIFY(results.contains(discovered[0].id));
  QVERIFY(results.contains(discovered[1].id));
}

void TestOutputParsers::testStableCargoTemplate() {
  auto &manager = TestConfigurationManager::instance();
  manager.loadTemplates();
  const auto config = manager.templateById("cargo_test");
  QVERIFY(config.isValid());
  QCOMPARE(config.outputFormat, QString("cargo"));
  QVERIFY(!config.args.contains("-Z"));
  QVERIFY(!config.args.contains("--format=json"));
  QVERIFY(config.runSingleTest.args.contains("--exact"));
}

void TestOutputParsers::testCtestRealJsonMetadata() {
  const auto tests = CTestDiscoveryAdapter::parseJsonOutput(R"({
    "backtraceGraph":{"files":["/project/CMakeLists.txt"],"nodes":[{"file":0,"line":8}]},
    "tests":[{"name":"case one","backtrace":0,"properties":[{"name":"WORKING_DIRECTORY","value":"/project/build"}]},
             {"name":"case two","backtrace":99}]
  })");
  QCOMPARE(tests.size(), 2);
  QCOMPARE(tests[0].id, QString("1"));
  QCOMPARE(tests[1].id, QString("2"));
  QCOMPARE(tests[0].filePath, QString("/project/CMakeLists.txt"));
  QCOMPARE(tests[0].line, 8);
  QVERIFY(tests[1].filePath.isEmpty());
  CtestParser parser;
  QSignalSpy results(&parser, &ITestOutputParser::testFinished);
  parser.feed("Start 1: case one\n1/2 Test #1: case one ............... Passed "
              "0.02 sec\n"
              "Start 2: case two\n2/2 Test #2: case two ............... "
              "***Skipped 0.00 sec\n");
  parser.finish();
  QCOMPARE(results.size(), 2);
  QCOMPARE(results[0].first().value<TestResult>().id, tests[0].id);
  QCOMPARE(results[1].first().value<TestResult>().status, TestStatus::Skipped);
}

void TestOutputParsers::testJestCurrentOutputLocations() {
  JsonTestParser parser;
  QSignalSpy results(&parser, &ITestOutputParser::testFinished);
  QSignalSpy output(&parser, &ITestOutputParser::outputLine);
  parser.feed(
      R"({"testResults":[{"name":"/project/api.test.js","assertionResults":[{"fullName":"HTTP response [author]","status":"failed","duration":7,"location":{"line":12,"column":3},"failureMessages":["Expected 418\nat api.test.js:14:3"]},{"fullName":"HTTP skipped","status":"pending","duration":null,"location":{"line":18}}]}]})"
      "\n");
  parser.finish();
  QCOMPARE(results.size(), 2);
  const auto failed = results[0].first().value<TestResult>();
  QCOMPARE(failed.filePath, QString("/project/api.test.js"));
  QCOMPARE(failed.line, 12);
  QCOMPARE(failed.durationMs, 7);
  QVERIFY(failed.stackTrace.contains("api.test.js:14:3"));
  QCOMPARE(results[1].first().value<TestResult>().durationMs, -1);
  for (const auto &line : output)
    QVERIFY(!line.first().toString().contains("assertionResults"));
}

void TestOutputParsers::testRustQualifiedDefinitions() {
  QTemporaryDir project;
  QVERIFY(project.isValid());
  QDir(project.path()).mkpath("src");
  const QString source = project.filePath("src/lib.rs");
  QFile file(source);
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("// mod fake { fn duplicate() {} }\n"
             "mod tests {\n"
             "  #[test] fn duplicate() {}\n"
             "  mod nested {\n"
             "    #[test] fn duplicate() {}\n"
             "  }\n}\n");
  file.close();
  QString path;
  int line = 0;
  QVERIFY(TestSource::rustDefinition(project.path(), "tests::duplicate", &path,
                                     &line));
  QCOMPARE(path, source);
  QCOMPARE(line, 3);
  QVERIFY(TestSource::rustDefinition(project.path(), "tests::nested::duplicate",
                                     &path, &line));
  QCOMPARE(line, 5);
  QVERIFY(!TestSource::rustDefinition(project.path(), "fake::duplicate", &path,
                                      &line));
}

void TestOutputParsers::testGoPackagesAndOutput() {
  // As printed by Go 1.26, without the times.
  const QByteArray data =
      R"({"ImportPath":"ex/bad [ex/bad.test]","Action":"build-output","Output":"# ex/bad [ex/bad.test]\n"}
{"ImportPath":"ex/bad [ex/bad.test]","Action":"build-output","Output":"bad/bad_test.go:3:29: undefined: undefined\n"}
{"ImportPath":"ex/bad [ex/bad.test]","Action":"build-fail"}
{"Action":"run","Package":"ex/a","Test":"TestFoo"}
{"Action":"output","Package":"ex/a","Test":"TestFoo","Output":"=== RUN   TestFoo\n"}
{"Action":"output","Package":"ex/a","Test":"TestFoo","Output":"    a_test.go:3: boom\n"}
{"Action":"output","Package":"ex/a","Test":"TestFoo","Output":"--- FAIL: TestFoo (0.00s)\n"}
{"Action":"fail","Package":"ex/a","Test":"TestFoo","Elapsed":0}
{"Action":"output","Package":"ex/a","Output":"FAIL\n"}
{"Action":"fail","Package":"ex/a","Elapsed":0.001}
{"Action":"run","Package":"ex/b","Test":"TestFoo"}
{"Action":"pass","Package":"ex/b","Test":"TestFoo","Elapsed":0}
{"Action":"pass","Package":"ex/b","Elapsed":0.002}
{"Action":"output","Package":"ex/bad","Output":"FAIL\tex/bad [build failed]\n"}
{"Action":"fail","Package":"ex/bad","Elapsed":0,"FailedBuild":"ex/bad [ex/bad.test]"}
)";
  JsonTestParser parser;
  QList<TestResult> finished;
  connect(&parser, &ITestOutputParser::testFinished,
          [&](const TestResult &result) { finished << result; });
  QSignalSpy output(&parser, &ITestOutputParser::outputLine);
  parser.feed(data);
  parser.finish();

  QCOMPARE(finished.size(), 3);
  QCOMPARE(finished[0].id, QString("ex/a/TestFoo"));
  QCOMPARE(finished[0].status, TestStatus::Failed);
  QCOMPARE(finished[0].message, QString("a_test.go:3: boom"));
  QCOMPARE(finished[1].id, QString("ex/b/TestFoo"));
  QCOMPARE(finished[1].status, TestStatus::Passed);
  QCOMPARE(finished[2].suite, QString("ex/bad"));
  QCOMPARE(finished[2].status, TestStatus::Errored);
  QVERIFY(finished[2].message.contains("undefined: undefined"));
  // The run output is text, not JSON.
  QCOMPARE(output.at(1).first().toString(),
           QString("bad/bad_test.go:3:29: undefined: undefined"));
}

void TestOutputParsers::testGoTestDiscoveryNamesPackages() {
  const QString output =
      R"({"Action":"start","Package":"ex/a"}
{"Action":"output","Package":"ex/b/c","Output":"TestFoo\n"}
{"Action":"output","Package":"ex/b/c","Output":"ok  \tex/b/c\t0.001s\n"}
{"Action":"output","Package":"ex/a","Output":"TestFoo\n"}
)";
  const auto tests = GoTestDiscoveryAdapter::parseJsonListOutput(output);
  QCOMPARE(tests.size(), 2);
  QCOMPARE(tests[0].id, QString("ex/b/c/TestFoo"));
  QCOMPARE(tests[1].id, QString("ex/a/TestFoo"));
  QCOMPARE(tests[1].suite, QString("ex/a"));
}

QTEST_MAIN(TestOutputParsers)
#include "test_testoutputparsers.moc"
