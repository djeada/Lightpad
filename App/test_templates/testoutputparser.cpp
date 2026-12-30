#include "testoutputparser.h"
#include "pytestintegration.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QXmlStreamReader>

TapParser::TapParser(QObject *parent) : ITestOutputParser(parent) {}

void TapParser::feed(const QByteArray &data) {
  m_buffer += decode(data);
  while (m_buffer.contains('\n')) {
    int idx = m_buffer.indexOf('\n');
    QString line = m_buffer.left(idx).trimmed();
    m_buffer = m_buffer.mid(idx + 1);
    parseLine(line);
  }
}

void TapParser::finish() {
  if (!m_buffer.trimmed().isEmpty())
    parseLine(m_buffer.trimmed());
  m_buffer.clear();
}

void TapParser::parseLine(const QString &line) {
  emit outputLine(line, false);

  static QRegularExpression planRe(R"(^(\d+)\.\.(\d+)$)");
  auto planMatch = planRe.match(line);
  if (planMatch.hasMatch())
    return;

  static QRegularExpression resultRe(
      R"(^(ok|not ok)\s+(\d+)\s*-?\s*(.*?)(?:\s*#\s*(SKIP|TODO)\s*(.*))?$)",
      QRegularExpression::CaseInsensitiveOption);
  auto match = resultRe.match(line);
  if (match.hasMatch()) {
    m_testNumber++;
    TestResult result;
    result.id = QString::number(match.captured(2).toInt());
    result.name = match.captured(3).trimmed();
    if (result.name.isEmpty())
      result.name = "Test " + result.id;

    QString directive = match.captured(4).toUpper();
    bool ok = match.captured(1).compare("ok", Qt::CaseInsensitive) == 0;

    if (directive == "SKIP" || directive == "TODO") {
      result.status = TestStatus::Skipped;
      result.message = match.captured(5).trimmed();
    } else if (ok) {
      result.status = TestStatus::Passed;
      m_passed++;
    } else {
      result.status = TestStatus::Failed;
      result.message = match.captured(5).trimmed();
      m_failed++;
    }

    emit testFinished(result);
  }
}

JunitXmlParser::JunitXmlParser(QObject *parent) : ITestOutputParser(parent) {}

void JunitXmlParser::feed(const QByteArray &data) { m_buffer += data; }

void JunitXmlParser::finish() {
  QXmlStreamReader xml(m_buffer);

  QString currentSuite;
  while (!xml.atEnd()) {
    xml.readNext();
    if (xml.isStartElement()) {
      if (xml.name() == u"testsuite") {
        currentSuite = xml.attributes().value("name").toString();
        emit testSuiteStarted(currentSuite);
      } else if (xml.name() == u"testcase") {
        TestResult result;
        result.name = xml.attributes().value("name").toString();
        result.suite = xml.attributes().value("classname").toString();
        if (result.suite.isEmpty())
          result.suite = currentSuite;
        result.id = result.suite + "::" + result.name;

        QString file = xml.attributes().value("file").toString();
        if (!file.isEmpty())
          result.filePath = file;
        QString lineStr = xml.attributes().value("line").toString();
        if (!lineStr.isEmpty())
          result.line = lineStr.toInt();

        QString timeStr = xml.attributes().value("time").toString();
        if (!timeStr.isEmpty())
          result.durationMs = static_cast<int>(timeStr.toDouble() * 1000);

        result.status = TestStatus::Passed;

        while (!(xml.isEndElement() && xml.name() == u"testcase") &&
               !xml.atEnd()) {
          xml.readNext();
          if (xml.isStartElement()) {
            if (xml.name() == u"failure") {
              result.status = TestStatus::Failed;
              result.message = xml.attributes().value("message").toString();
              result.stackTrace = xml.readElementText();
            } else if (xml.name() == u"error") {
              result.status = TestStatus::Errored;
              result.message = xml.attributes().value("message").toString();
              result.stackTrace = xml.readElementText();
            } else if (xml.name() == u"skipped") {
              result.status = TestStatus::Skipped;
              result.message = xml.attributes().value("message").toString();
              xml.skipCurrentElement();
            } else if (xml.name() == u"system-out") {
              result.stdoutOutput = xml.readElementText();
            } else if (xml.name() == u"system-err") {
              result.stderrOutput = xml.readElementText();
            }
          }
        }

        emit testFinished(result);
      }
    } else if (xml.isEndElement()) {
      if (xml.name() == u"testsuite") {
        currentSuite.clear();
      }
    }
  }

  m_buffer.clear();
}

JsonTestParser::JsonTestParser(QObject *parent) : ITestOutputParser(parent) {}

void JsonTestParser::feed(const QByteArray &data) {
  m_buffer += decode(data);
  while (m_buffer.contains('\n')) {
    int idx = m_buffer.indexOf('\n');
    QString line = m_buffer.left(idx).trimmed();
    m_buffer = m_buffer.mid(idx + 1);
    if (!line.isEmpty())
      parseLine(line);
  }
}

void JsonTestParser::finish() {
  if (!m_buffer.trimmed().isEmpty())
    parseLine(m_buffer.trimmed());
  m_buffer.clear();
}

void JsonTestParser::parseLine(const QString &line) {
  QJsonParseError error;
  QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8(), &error);
  if (error.error != QJsonParseError::NoError) {
    emit outputLine(line, false);
    return;
  }

  QJsonObject obj = doc.object();
  if (obj.contains("Action")) {
    parseGoEvent(obj);
    return;
  }

  if (!obj.contains("testResults"))
    emit outputLine(line, false);

  if (obj.contains("testResults")) {
    QJsonArray results = obj["testResults"].toArray();
    for (const QJsonValue &suiteVal : results) {
      QJsonObject suiteObj = suiteVal.toObject();
      QString suiteName = suiteObj["testFilePath"].toString();
      if (suiteName.isEmpty())
        suiteName = suiteObj["name"].toString();
      emit testSuiteStarted(suiteName);

      QJsonArray tests = suiteObj.contains("assertionResults")
                             ? suiteObj["assertionResults"].toArray()
                             : suiteObj["testResults"].toArray();
      for (const QJsonValue &testVal : tests) {
        QJsonObject testObj = testVal.toObject();
        TestResult result;
        result.name = testObj["fullName"].toString();
        if (result.name.isEmpty())
          result.name = testObj["title"].toString();
        result.suite = suiteName;
        result.filePath = suiteName;
        result.line = testObj["location"].toObject()["line"].toInt(-1);
        result.id = result.suite + "::" + result.name;
        result.durationMs = testObj["duration"].toInt(-1);

        QString status = testObj["status"].toString();
        result.status = (status == "passed")   ? TestStatus::Passed
                        : (status == "failed") ? TestStatus::Failed
                        : (status == "pending" || status == "skipped")
                            ? TestStatus::Skipped
                            : TestStatus::Errored;

        if (!testObj["failureMessages"].toArray().isEmpty()) {
          QStringList msgs;
          for (const QJsonValue &m : testObj["failureMessages"].toArray())
            msgs.append(m.toString());
          result.message = msgs.join("\n");
          result.stackTrace = result.message;
          result.message = result.message.section('\n', 0, 0);
        }

        emit testFinished(result);
        emit outputLine(result.name + " — " + status, false);
      }
    }
    return;
  }

  if (obj.contains("type")) {
    QString type = obj["type"].toString();
    if (type == "test") {
      QString event = obj["event"].toString();
      QString name = obj["name"].toString();
      if (event == "started") {
        TestResult result;
        result.id = name;
        result.name = name;
        result.status = TestStatus::Running;
        emit testStarted(result);
      } else if (event == "ok" || event == "failed" || event == "ignored") {
        TestResult result;
        result.id = name;
        result.name = name;
        result.status = (event == "ok")       ? TestStatus::Passed
                        : (event == "failed") ? TestStatus::Failed
                                              : TestStatus::Skipped;
        if (obj.contains("stdout"))
          result.stdoutOutput = obj["stdout"].toString();
        emit testFinished(result);
      }
    }
  }
}

void JsonTestParser::parseGoEvent(const QJsonObject &event) {
  constexpr qsizetype kMaxOutput = 256 * 1024;
  const QString action = event["Action"].toString();
  const QString package = event["Package"].toString();
  const QString test = event["Test"].toString();
  const QString id = test.isEmpty() ? package : package + "/" + test;

  if (action == "output" || action == "build-output") {
    QString text = event["Output"].toString();
    // The import path of a build is "pkg [pkg.test]".
    QString &kept =
        m_goOutput[action == "output"
                       ? id
                       : event["ImportPath"].toString().section(' ', 0, 0)];
    if (kept.size() < kMaxOutput)
      kept += text;
    if (text.endsWith('\n'))
      text.chop(1);
    emit outputLine(text, false);
    return;
  }

  TestResult result;
  result.id = id;
  result.name = test;
  result.suite = package;
  if (action == "run") {
    result.status = TestStatus::Running;
    emit testStarted(result);
    return;
  }
  if (action != "pass" && action != "fail" && action != "skip")
    return;

  static const QRegularExpression framing(
      R"(^(=== \w+\s|\s*--- (PASS|FAIL|SKIP): |# |FAIL$|exit status ))");
  QStringList lines;
  QString summary;
  for (const QString &line : m_goOutput.take(id).split('\n')) {
    if (framing.match(line).hasMatch())
      continue;
    lines << line;
    if (summary.isEmpty())
      summary = line.trimmed();
  }
  const QString output = lines.join('\n').trimmed();

  if (test.isEmpty()) {
    // The package itself: it did not build, or it stopped outside a test.
    if (action != "fail" || m_goFailedPackages.contains(package))
      return;
    result.name = event.contains("FailedBuild") ||
                          output.contains("[build failed]") ||
                          output.contains("[setup failed]")
                      ? tr("(build)")
                      : tr("(package)");
    result.id = package + "/" + result.name;
    result.status = TestStatus::Errored;
  } else {
    result.status = action == "pass"   ? TestStatus::Passed
                    : action == "fail" ? TestStatus::Failed
                                       : TestStatus::Skipped;
  }
  const double elapsed = event["Elapsed"].toDouble();
  if (elapsed > 0)
    result.durationMs = static_cast<int>(elapsed * 1000);
  result.stdoutOutput = output;
  if (action != "pass")
    result.message = summary;
  if (action == "fail") {
    result.stackTrace = output;
    m_goFailedPackages.insert(package);
  }
  emit testFinished(result);
}

PytestParser::PytestParser(QObject *parent) : ITestOutputParser(parent) {}

void PytestParser::feed(const QByteArray &data) {
  m_buffer += decode(data);
  while (m_buffer.contains('\n')) {
    int idx = m_buffer.indexOf('\n');
    QString line = m_buffer.left(idx);
    m_buffer = m_buffer.mid(idx + 1);
    parseLine(line);
  }
}

void PytestParser::finish() {
  if (!m_buffer.trimmed().isEmpty())
    parseLine(m_buffer);
  m_buffer.clear();

  if (m_inFailures)
    flushFailure();
  m_inFailures = false;
}

void PytestParser::flushFailure() {
  if (m_failureTestName.isEmpty())
    return;

  QString key = m_failureTestName;
  if (!m_failedResults.contains(key))
    key = QString(m_failureTestName).replace('.', "::");
  if (!m_failedResults.contains(key)) {
    key.clear();
    for (auto it = m_failedResults.constBegin();
         it != m_failedResults.constEnd(); ++it) {
      if (it.key().endsWith(m_failureTestName) ||
          m_failureTestName.endsWith(it.key())) {
        key = it.key();
        break;
      }
    }
  }

  TestResult result;
  if (!key.isEmpty()) {
    result = m_failedResults.take(key);
  } else {
    result.id = m_failureTestName;
    result.name = m_failureTestName;
    result.status = TestStatus::Failed;
  }
  result.stackTrace = m_failureMessage;
  m_failureTestName.clear();
  m_failureMessage.clear();
  emit testFinished(result);
}

void PytestParser::parseLine(const QString &line) {
  const auto record = PytestIntegration::record(line);
  if (!record.isEmpty()) {
    m_structuredOutput = true;
    const QString event = record.value("event").toString();
    if (event == "session") {
      emit totalTestsChanged(record.value("total").toInt());
      return;
    }
    TestResult result;
    result.id = record.value("id").toString();
    result.name = record.value("name").toString();
    result.filePath = record.value("file").toString();
    result.suite = result.id.section("::", 0, 0);
    result.line = record.value("line").toInt(-1);
    if (event == "collected" || event == "started") {
      result.status =
          event == "started" ? TestStatus::Running : TestStatus::Queued;
      emit testStarted(result);
    } else if (event == "finished") {
      const QString status = record.value("status").toString();
      result.status = status == "passed"    ? TestStatus::Passed
                      : status == "skipped" ? TestStatus::Skipped
                      : status == "error"   ? TestStatus::Errored
                                            : TestStatus::Failed;
      result.durationMs = record.value("durationMs").toInt(-1);
      result.message = record.value("message").toString();
      result.stackTrace = record.value("traceback").toString();
      result.stdoutOutput = record.value("stdout").toString();
      result.stderrOutput = record.value("stderr").toString();
      emit testFinished(result);
    }
    return;
  }
  emit outputLine(line, false);
  if (m_structuredOutput)
    return;

  static QRegularExpression resultRe(
      R"(^(.+?)::(.+?)\s+(PASSED|FAILED|SKIPPED|ERROR|XFAIL|XPASS)(?:\s+\[\s*\d+%\])?$)");
  auto match = resultRe.match(line.trimmed());
  if (match.hasMatch()) {
    TestResult result;
    result.filePath = match.captured(1);
    result.name = match.captured(2);
    result.suite = match.captured(1);
    result.id = result.filePath + "::" + result.name;

    QString status = match.captured(3);
    if (status == "PASSED" || status == "XFAIL")
      result.status = TestStatus::Passed;
    else if (status == "FAILED" || status == "XPASS")
      result.status = TestStatus::Failed;
    else if (status == "SKIPPED")
      result.status = TestStatus::Skipped;
    else if (status == "ERROR")
      result.status = TestStatus::Errored;

    if (result.status == TestStatus::Failed)
      m_failedResults.insert(result.name, result);

    emit testFinished(result);
    return;
  }

  const QString trimmed = line.trimmed();
  static QRegularExpression failureHeaderRe(R"(^=+ FAILURES =+$)");
  if (failureHeaderRe.match(trimmed).hasMatch()) {
    m_inFailures = true;
    return;
  }

  if (!m_inFailures)
    return;

  static QRegularExpression sectionRe(R"(^=+ .+ =+$)");
  static QRegularExpression summaryRe(R"(^=+ .* in [\d.]+s)");
  if (sectionRe.match(trimmed).hasMatch() ||
      summaryRe.match(trimmed).hasMatch()) {
    flushFailure();
    m_inFailures = false;
    return;
  }

  static QRegularExpression failNameRe(R"(^_+ (.+?) _+$)");
  auto failMatch = failNameRe.match(trimmed);
  if (failMatch.hasMatch()) {
    flushFailure();
    m_failureTestName = failMatch.captured(1);
    m_failureMessage.clear();
  } else {
    m_failureMessage += line + "\n";
  }
}

CtestParser::CtestParser(QObject *parent) : ITestOutputParser(parent) {}

void CtestParser::feed(const QByteArray &data) {
  m_buffer += decode(data);
  while (m_buffer.contains('\n')) {
    int idx = m_buffer.indexOf('\n');
    QString line = m_buffer.left(idx);
    m_buffer = m_buffer.mid(idx + 1);
    parseLine(line);
  }
}

void CtestParser::finish() {
  if (!m_buffer.trimmed().isEmpty())
    parseLine(m_buffer);
  m_buffer.clear();
  m_activeTests.clear();
  m_currentTestId.clear();
}

void CtestParser::parseLine(const QString &line) {
  emit outputLine(line, false);

  static QRegularExpression resultRe(
      R"(^\s*\d+/\d+\s+Test\s+#(\d+):\s+(.+?)\s+\.{2,}\s*(.+?)\s+(\d+(?:\.\d+)?)\s+sec(?:\s+.*)?$)");
  auto match = resultRe.match(line.trimmed());
  if (match.hasMatch()) {
    const QString testId = match.captured(1);

    TestResult result = m_activeTests.take(testId);
    result.id = testId;
    result.name = match.captured(2);

    QString status = match.captured(3);
    if (status == "Passed")
      result.status = TestStatus::Passed;
    else if (status.contains("Not Run") || status.contains("Skipped"))
      result.status = TestStatus::Skipped;
    else if (status.contains("Timeout") || status.contains("Exception"))
      result.status = TestStatus::Errored;
    else
      result.status = TestStatus::Failed;

    if (result.durationMs < 0)
      result.durationMs = static_cast<int>(match.captured(4).toDouble() * 1000);
    result.stdoutOutput = result.stdoutOutput.trimmed();
    if (m_currentTestId == testId)
      m_currentTestId.clear();
    emit testFinished(result);
    return;
  }

  static QRegularExpression startRe(R"(^\s*Start\s+(\d+):\s+(.+?)\s*$)");
  auto startMatch = startRe.match(line.trimmed());
  if (startMatch.hasMatch()) {
    TestResult result;
    result.id = startMatch.captured(1);
    result.name = startMatch.captured(2);
    result.status = TestStatus::Running;
    m_activeTests[result.id] = result;
    m_currentTestId = result.id;
    emit testStarted(result);
    return;
  }

  static QRegularExpression prefixedOutputRe(R"(^\s*(\d+):\s?(.*)$)");
  auto outputMatch = prefixedOutputRe.match(line);
  if (outputMatch.hasMatch()) {
    appendOutput(outputMatch.captured(1), outputMatch.captured(2));
    return;
  }

  if (!m_currentTestId.isEmpty())
    appendOutput(m_currentTestId, line);
}

void CtestParser::appendOutput(const QString &testId, const QString &line) {
  auto it = m_activeTests.find(testId);
  if (it == m_activeTests.end())
    return;

  static QRegularExpression gtestResultRe(
      R"(^\[\s*(OK|FAILED|SKIPPED)\s*\]\s+(.+?)\s+\((\d+)\s+ms\)\s*$)");
  const QRegularExpressionMatch gtestMatch =
      gtestResultRe.match(line.trimmed());
  if (gtestMatch.hasMatch())
    it->durationMs = gtestMatch.captured(3).toInt();

  if (!it->stdoutOutput.isEmpty())
    it->stdoutOutput += "\n";
  it->stdoutOutput += line;
}

CargoTestParser::CargoTestParser(QObject *parent) : ITestOutputParser(parent) {}

void CargoTestParser::feed(const QByteArray &data) {
  m_buffer += decode(data);
  int newline;
  while ((newline = m_buffer.indexOf('\n')) >= 0) {
    const QString line = m_buffer.left(newline);
    m_buffer.remove(0, newline + 1);
    parseLine(line);
  }
}

void CargoTestParser::finish() {
  if (!m_buffer.isEmpty()) {
    parseLine(m_buffer);
  }
  m_buffer.clear();
  flushFailure();
}

void CargoTestParser::flushFailure() {
  if (m_failedTests.contains(m_failureTest) && !m_failureOutput.isEmpty()) {
    TestResult result = m_failedTests.value(m_failureTest);
    result.message = m_failureOutput.join('\n').trimmed();
    emit testFinished(result);
  }
  m_failureTest.clear();
  m_failureOutput.clear();
}

void CargoTestParser::parseLine(const QString &line) {
  emit outputLine(line, false);
  const QString trimmed = line.trimmed();
  static const QRegularExpression failureHeader(R"(^---- (.+) stdout ----$)");
  const auto failure = failureHeader.match(trimmed);
  if (failure.hasMatch()) {
    flushFailure();
    m_failureTest = failure.captured(1);
    return;
  }
  if (trimmed == "failures:" || trimmed.startsWith("test result:")) {
    flushFailure();
    return;
  }
  if (!m_failureTest.isEmpty()) {
    m_failureOutput.append(line);
    return;
  }

  static const QRegularExpression testLine(
      R"(^test (.+?) \.\.\. (ok|FAILED|ignored)(?:, (.*))?$)");
  const auto match = testLine.match(trimmed);
  if (!match.hasMatch()) {
    return;
  }

  TestResult result;
  result.name = match.captured(1);
  const QString panicSuffix = " - should panic";
  if (result.name.endsWith(panicSuffix)) {
    result.name.chop(panicSuffix.size());
  }
  result.id = result.name;
  const int separator = result.name.lastIndexOf("::");
  if (separator >= 0) {
    result.suite = result.name.left(separator);
  }
  const QString status = match.captured(2);
  result.status = status == "ok"       ? TestStatus::Passed
                  : status == "FAILED" ? TestStatus::Failed
                                       : TestStatus::Skipped;
  result.message = match.captured(3);
  if (result.status == TestStatus::Failed) {
    m_failedTests.insert(result.id, result);
  }
  emit testFinished(result);
}

GenericRegexParser::GenericRegexParser(QObject *parent)
    : ITestOutputParser(parent) {
  m_passRegex.setPattern(R"(^PASS:\s*(.+)$)");
  m_failRegex.setPattern(R"(^FAIL:\s*(.+)$)");
  m_skipRegex.setPattern(R"(^SKIP:\s*(.+)$)");
}

GenericRegexParser::GenericRegexParser(const QString &passPattern,
                                       const QString &failPattern,
                                       const QString &skipPattern,
                                       QObject *parent)
    : ITestOutputParser(parent), m_passRegex(passPattern),
      m_failRegex(failPattern), m_skipRegex(skipPattern) {}

void GenericRegexParser::setPassPattern(const QString &pattern) {
  m_passRegex.setPattern(pattern);
}

void GenericRegexParser::setFailPattern(const QString &pattern) {
  m_failRegex.setPattern(pattern);
}

void GenericRegexParser::setSkipPattern(const QString &pattern) {
  m_skipRegex.setPattern(pattern);
}

void GenericRegexParser::feed(const QByteArray &data) {
  m_buffer += decode(data);
  while (m_buffer.contains('\n')) {
    int idx = m_buffer.indexOf('\n');
    QString line = m_buffer.left(idx).trimmed();
    m_buffer = m_buffer.mid(idx + 1);
    if (!line.isEmpty())
      parseLine(line);
  }
}

void GenericRegexParser::finish() {
  if (!m_buffer.trimmed().isEmpty())
    parseLine(m_buffer.trimmed());
  m_buffer.clear();
}

void GenericRegexParser::parseLine(const QString &line) {
  emit outputLine(line, false);

  auto passMatch = m_passRegex.match(line);
  if (passMatch.hasMatch()) {
    TestResult result;
    result.name = passMatch.captured(passMatch.lastCapturedIndex()).trimmed();
    result.id = result.name;
    result.status = TestStatus::Passed;
    emit testFinished(result);
    return;
  }

  auto failMatch = m_failRegex.match(line);
  if (failMatch.hasMatch()) {
    TestResult result;
    result.name = failMatch.captured(failMatch.lastCapturedIndex()).trimmed();
    result.id = result.name;
    result.status = TestStatus::Failed;
    emit testFinished(result);
    return;
  }

  auto skipMatch = m_skipRegex.match(line);
  if (skipMatch.hasMatch()) {
    TestResult result;
    result.name = skipMatch.captured(skipMatch.lastCapturedIndex()).trimmed();
    result.id = result.name;
    result.status = TestStatus::Skipped;
    emit testFinished(result);
    return;
  }
}

ITestOutputParser *
TestOutputParserFactory::createParser(const QString &formatId,
                                      QObject *parent) {
  if (formatId == "tap")
    return new TapParser(parent);
  if (formatId == "junit_xml")
    return new JunitXmlParser(parent);
  if (formatId == "go_json" || formatId == "jest_json" ||
      formatId == "cargo_json" || formatId == "json")
    return new JsonTestParser(parent);
  if (formatId == "pytest")
    return new PytestParser(parent);
  if (formatId == "ctest")
    return new CtestParser(parent);
  if (formatId == "cargo")
    return new CargoTestParser(parent);
  if (formatId == "generic")
    return new GenericRegexParser(parent);

  return new GenericRegexParser(parent);
}
