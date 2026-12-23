#include "testdiscovery.h"
#include "pytestintegration.h"
#include "python/pythonbackendproject.h"
#include "python/pythonprojectenvironment.h"
#include "testsource.h"

#include "core/logging/logger.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

ProcessDiscoveryAdapter::~ProcessDiscoveryAdapter() {
  ProcessDiscoveryAdapter::cancel();
}

QProcess *ProcessDiscoveryAdapter::prepare(const QString &workDir) {
  cancel();
  if (workDir.isEmpty() || !QDir(workDir).exists()) {
    emit discoveryError(tr("Directory does not exist: %1").arg(workDir));
    return nullptr;
  }
  m_process = new QProcess(this);
  m_process->setWorkingDirectory(workDir);
  connect(m_process, &QProcess::finished, this,
          &ProcessDiscoveryAdapter::onProcessFinished);
  connect(m_process, &QProcess::errorOccurred, this,
          [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
              fail(m_process->errorString());
            }
          });
  return m_process;
}

void ProcessDiscoveryAdapter::run(const QString &program,
                                  const QStringList &arguments) {
  m_process->start(program, arguments);
}

void ProcessDiscoveryAdapter::cancel() {
  QProcess *process = std::exchange(m_process, nullptr);
  if (!process) {
    return;
  }
  process->disconnect(this);
  if (process->state() != QProcess::NotRunning) {
    process->kill();
    process->waitForFinished(3000);
  }
  // This can run from inside one of the process's own signals.
  process->deleteLater();
}

void ProcessDiscoveryAdapter::fail(const QString &message) {
  cancel();
  emit discoveryError(message);
}

QString ProcessDiscoveryAdapter::failureText(const QString &output,
                                             const QString &errors) const {
  Q_UNUSED(output)
  return errors.trimmed();
}

void ProcessDiscoveryAdapter::onProcessFinished(int exitCode,
                                                QProcess::ExitStatus status) {
  const QString output = QString::fromUtf8(m_process->readAllStandardOutput());
  const QString errors = QString::fromUtf8(m_process->readAllStandardError());
  const QString workDir = m_process->workingDirectory();
  const bool failed = status != QProcess::NormalExit || !accepts(exitCode);
  cancel();

  if ((failed || output.trimmed().isEmpty()) && retry(workDir)) {
    return;
  }
  if (failed && !isUsable(output)) {
    const QString reason = failureText(output, errors);
    emit discoveryError(
        reason.isEmpty()
            ? tr("%1 exited with code %2").arg(toolName()).arg(exitCode)
            : reason);
    return;
  }
  const QList<DiscoveredTest> tests = parse(output, workDir);
  LOG_INFO(
      QString("%1 discovery found %2 tests").arg(toolName()).arg(tests.size()));
  emit discoveryFinished(tests);
}

void CTestDiscoveryAdapter::discover(const QString &buildDir) {
  if (prepare(buildDir)) {
    m_usingJson = true;
    run("ctest", {"--show-only=json-v1"});
  }
}

// CMake before 3.14 cannot list tests as JSON.
bool CTestDiscoveryAdapter::retry(const QString &workDir) {
  if (!m_usingJson || !prepare(workDir)) {
    return false;
  }
  m_usingJson = false;
  run("ctest", {"-N"});
  return true;
}

QList<DiscoveredTest> CTestDiscoveryAdapter::parse(const QString &output,
                                                   const QString &) const {
  return m_usingJson ? parseJsonOutput(output.toUtf8())
                     : parseDashNOutput(output);
}

QList<DiscoveredTest>
CTestDiscoveryAdapter::parseJsonOutput(const QByteArray &data) {
  QList<DiscoveredTest> results;

  QJsonParseError error;
  QJsonDocument doc = QJsonDocument::fromJson(data, &error);
  if (error.error != QJsonParseError::NoError)
    return results;

  QJsonObject root = doc.object();
  QJsonArray tests = root["tests"].toArray();

  int ordinal = 0;
  const QJsonObject graph = root["backtraceGraph"].toObject();
  for (const QJsonValue &val : tests) {
    ++ordinal;
    QJsonObject testObj = val.toObject();
    DiscoveredTest test;
    test.name = testObj["name"].toString();
    test.id = QString::number(ordinal);
    if (testObj.contains("backtrace")) {
      const auto nodes = graph["nodes"].toArray();
      const int backtrace = testObj["backtrace"].toInt(-1);
      const auto node = backtrace >= 0 && backtrace < nodes.size()
                            ? nodes.at(backtrace).toObject()
                            : QJsonObject();
      if (node.contains("file") && node.contains("line")) {
        const auto files = graph["files"].toArray();
        const int index = node["file"].toInt(-1);
        if (index >= 0 && index < files.size())
          test.filePath = files.at(index).toString();
        test.line = node["line"].toInt();
      }
    }

    if (!test.name.isEmpty())
      results.append(test);
  }

  return results;
}

QList<DiscoveredTest>
CTestDiscoveryAdapter::parseDashNOutput(const QString &output) {
  QList<DiscoveredTest> results;

  static QRegularExpression testLineRe(R"(^\s*Test\s+#(\d+):\s+(.+?)\s*$)");

  const QStringList lines = output.split('\n');
  for (const QString &line : lines) {
    auto match = testLineRe.match(line.trimmed());
    if (match.hasMatch()) {
      DiscoveredTest test;
      test.id = match.captured(1);
      test.name = match.captured(2);
      results.append(test);
    }
  }

  return results;
}

void GTestDiscoveryAdapter::discover(const QString &buildDir) {
  if (m_executablePath.isEmpty()) {
    fail(tr("No GoogleTest executable path set"));
  } else if (prepare(buildDir)) {
    run(m_executablePath, {"--gtest_list_tests"});
  }
}

QList<DiscoveredTest> GTestDiscoveryAdapter::parse(const QString &output,
                                                   const QString &) const {
  return parseListTestsOutput(output);
}

void GTestDiscoveryAdapter::setExecutablePath(const QString &path) {
  m_executablePath = path;
}

QList<DiscoveredTest>
GTestDiscoveryAdapter::parseListTestsOutput(const QString &output) {
  QList<DiscoveredTest> results;
  QString currentSuite;

  const QStringList lines = output.split('\n');
  for (const QString &rawLine : lines) {
    if (rawLine.trimmed().isEmpty())
      continue;

    QString trimmed = rawLine.trimmed();
    bool isIndented = rawLine.startsWith(' ') || rawLine.startsWith('\t');

    if (!isIndented && trimmed.endsWith('.')) {
      currentSuite = trimmed.chopped(1);
      continue;
    }

    if (!isIndented || currentSuite.isEmpty())
      continue;

    QString testName = trimmed;
    int commentIdx = testName.indexOf('#');
    if (commentIdx >= 0)
      testName = testName.left(commentIdx).trimmed();

    if (!testName.isEmpty()) {
      DiscoveredTest test;
      test.suite = currentSuite;
      test.name = testName;
      test.id = currentSuite + "." + testName;
      results.append(test);
    }
  }

  return results;
}

QString GTestDiscoveryAdapter::buildGTestFilter(const QStringList &testNames) {
  if (testNames.isEmpty())
    return QString();
  return testNames.join(':');
}

void PytestDiscoveryAdapter::discover(const QString &workDir) {
  QProcess *process = prepare(workDir);
  if (!process) {
    return;
  }
  const QString workspace =
      m_workspaceFolder.isEmpty() ? workDir : m_workspaceFolder;
  const auto backend = PythonBackendProject::discover(workspace);
  const auto python =
      PythonProjectEnvironment::resolve(backend.pythonPreference(), workspace);
  auto environment = QProcessEnvironment::systemEnvironment();
  auto extra = PythonProjectEnvironment::activationEnvironment(python);
  if (backend.isValid())
    extra["PYTHONPATH"] = backend.environment().value("PYTHONPATH");
  for (auto it = extra.begin(); it != extra.end(); ++it)
    environment.insert(it.key(), it.value());
  for (auto it = m_configuration.env.begin(); it != m_configuration.env.end();
       ++it)
    environment.insert(it.key(), PythonProjectEnvironment::substituteVariables(
                                     it.value(), workspace, {}, workDir,
                                     backend.pythonPreference()));
  QString program =
      python.interpreter.isEmpty() ? QString("python3") : python.interpreter;
  QStringList arguments{"-m", "pytest"};
  if (PytestIntegration::supports(m_configuration.command,
                                  m_configuration.args)) {
    program = m_configuration.command == "${python}"
                  ? program
                  : TestConfigurationManager::substituteVariables(
                        m_configuration.command, {}, workspace);
    arguments = TestConfigurationManager::substituteArguments(
        m_configuration.command, m_configuration.args, {}, workspace, {});
  }
  arguments << "--collect-only" << "-q" << "--no-header";
  m_reporterDirectory = std::make_unique<QTemporaryDir>();
  PytestIntegration::install(*m_reporterDirectory, environment, arguments,
                             program);
  process->setProcessEnvironment(environment);
  run(program, arguments);
}

// pytest reports broken test files on its standard output.
QString PytestDiscoveryAdapter::failureText(const QString &output,
                                            const QString &errors) const {
  QStringList parts;
  for (const QString &line : output.split('\n')) {
    if (PytestIntegration::record(line).isEmpty()) {
      parts << line;
    }
  }
  return (parts.join('\n').trimmed() + '\n' + errors.trimmed()).trimmed();
}

QList<DiscoveredTest> PytestDiscoveryAdapter::parse(const QString &output,
                                                    const QString &) const {
  return parseCollectOutput(output);
}

QList<DiscoveredTest>
PytestDiscoveryAdapter::parseCollectOutput(const QString &output) {
  QList<DiscoveredTest> results;
  QList<DiscoveredTest> structured;

  const QStringList lines = output.split('\n');
  for (const QString &rawLine : lines) {
    QString line = rawLine.trimmed();
    const auto record = PytestIntegration::record(line);
    if (record.value("event") == "collected") {
      DiscoveredTest test;
      test.id = record.value("id").toString();
      test.name = record.value("name").toString();
      test.filePath = record.value("file").toString();
      test.line = record.value("line").toInt(-1);
      structured << test;
      continue;
    }
    if (line.isEmpty() || line.startsWith("no tests") ||
        line.startsWith("===") || line.startsWith("---"))
      continue;

    if (line.contains(" tests collected") || line.contains(" test collected") ||
        line.contains("warnings summary"))
      break;

    int firstSep = line.indexOf("::");
    if (firstSep < 0)
      continue;

    DiscoveredTest test;
    test.filePath = line.left(firstSep);
    QString remainder = line.mid(firstSep + 2);

    int secondSep = remainder.indexOf("::");
    if (secondSep >= 0) {

      test.suite = remainder.left(secondSep);
      test.name = remainder.mid(secondSep + 2);
    } else {
      test.name = remainder;
    }

    test.id = line;
    if (!test.name.isEmpty())
      results.append(test);
  }

  return structured.isEmpty() ? results : structured;
}

void GoTestDiscoveryAdapter::discover(const QString &workDir) {
  if (prepare(workDir)) {
    // Benchmarks are left out: a test run does not include them.
    run("go", {"test", "-json", "-list", "^(Test|Example|Fuzz)", "./..."});
  }
}

QList<DiscoveredTest> GoTestDiscoveryAdapter::parse(const QString &output,
                                                    const QString &) const {
  return output.trimmed().startsWith('{') ? parseJsonListOutput(output)
                                          : parseListOutput(output);
}

QString GoTestDiscoveryAdapter::failureText(const QString &output,
                                            const QString &errors) const {
  QString text = errors;
  for (const QString &line : output.split('\n'))
    text += QJsonDocument::fromJson(line.toUtf8())
                .object()
                .value("Output")
                .toString();
  return text.trimmed();
}

QList<DiscoveredTest>
GoTestDiscoveryAdapter::parseJsonListOutput(const QString &output) {
  static const QRegularExpression name(R"(^(Test|Example|Fuzz)\w*$)");
  QList<DiscoveredTest> results;
  for (const QString &line : output.split('\n')) {
    const QJsonObject event = QJsonDocument::fromJson(line.toUtf8()).object();
    const QString text = event["Output"].toString().trimmed();
    if (event["Action"].toString() != "output" || !name.match(text).hasMatch())
      continue;
    DiscoveredTest test;
    test.name = text;
    test.suite = event["Package"].toString();
    test.id = test.suite + "/" + text; // as reported by a run
    results.append(test);
  }
  return results;
}

QList<DiscoveredTest>
GoTestDiscoveryAdapter::parseListOutput(const QString &output) {
  QList<DiscoveredTest> results;

  const QStringList lines = output.split('\n');
  for (const QString &rawLine : lines) {
    QString line = rawLine.trimmed();
    if (line.isEmpty())
      continue;

    if (line.startsWith("ok ") || line.startsWith("? "))
      continue;

    if (line.startsWith("Test") || line.startsWith("Benchmark") ||
        line.startsWith("Example") || line.startsWith("Fuzz")) {
      DiscoveredTest test;
      test.name = line;
      test.id = line;

      int underscoreIdx = line.indexOf('_');
      if (underscoreIdx > 0 && line.startsWith("Test"))
        test.suite = line.left(underscoreIdx);

      results.append(test);
    }
  }

  return results;
}

void CargoTestDiscoveryAdapter::discover(const QString &workDir) {
  if (prepare(workDir)) {
    run("cargo", {"test", "--", "--list"});
  }
}

QList<DiscoveredTest>
CargoTestDiscoveryAdapter::parse(const QString &output,
                                 const QString &workDir) const {
  QList<DiscoveredTest> tests = parseListOutput(output);
  for (DiscoveredTest &test : tests) {
    TestSource::rustDefinition(workDir, test.id, &test.filePath, &test.line);
  }
  return tests;
}

QList<DiscoveredTest>
CargoTestDiscoveryAdapter::parseListOutput(const QString &output) {
  QList<DiscoveredTest> results;

  const QStringList lines = output.split('\n');
  for (const QString &rawLine : lines) {
    QString line = rawLine.trimmed();
    if (line.isEmpty())
      continue;

    if (!line.endsWith(": test"))
      continue;

    QString fullName = line.left(line.length() - 6);

    DiscoveredTest test;
    test.id = fullName;

    int lastSep = fullName.lastIndexOf("::");
    if (lastSep >= 0) {
      test.suite = fullName.left(lastSep);
      test.name = fullName.mid(lastSep + 2);
    } else {
      test.name = fullName;
    }

    if (!test.name.isEmpty())
      results.append(test);
  }

  return results;
}

void JestDiscoveryAdapter::discover(const QString &workDir) {
  if (!prepare(workDir)) {
    return;
  }
  m_reporterDirectory = std::make_unique<QTemporaryDir>();
  QFile source(":/test_templates/lightpad_jest_discover.cjs");
  const QString script = m_reporterDirectory->filePath("discover.cjs");
  QFile target(script);
  if (!source.open(QIODevice::ReadOnly) || !target.open(QIODevice::WriteOnly)) {
    fail(tr("Cannot load the bundled Jest discovery script."));
    return;
  }
  target.write(source.readAll());
  target.close();
  run("node", {script});
}

QList<DiscoveredTest> JestDiscoveryAdapter::parse(const QString &output,
                                                  const QString &) const {
  return parseListOutput(output);
}

QList<DiscoveredTest>
JestDiscoveryAdapter::parseListOutput(const QString &output) {
  QList<DiscoveredTest> results;
  const auto document = QJsonDocument::fromJson(output.toUtf8());
  if (document.isArray()) {
    for (const auto &value : document.array()) {
      if (value.isString()) {
        const QString file = value.toString();
        results << DiscoveredTest{
            QFileInfo(file).fileName(), file, file, file, 1, true};
      } else {
        const auto entry = value.toObject();
        const QString file = entry["file"].toString();
        results << DiscoveredTest{
            entry["name"].toString(), file,
            entry["id"].toString(),   file,
            entry["line"].toInt(-1),  entry["isFile"].toBool()};
      }
    }
    return results;
  }

  const QStringList lines = output.split('\n');
  for (const QString &rawLine : lines) {
    QString line = rawLine.trimmed();
    if (line.isEmpty())
      continue;

    QFileInfo fi(line);
    DiscoveredTest test;
    test.filePath = line;
    test.name = fi.fileName();
    test.id = line;
    test.isFile = true;

    test.suite = fi.dir().dirName();

    if (!test.name.isEmpty())
      results.append(test);
  }

  return results;
}

ITestDiscoveryAdapter *
TestDiscoveryAdapterFactory::createForConfiguration(const QString &configId,
                                                    QObject *parent) {
  if (configId == "pytest")
    return new PytestDiscoveryAdapter(parent);
  if (configId == "gtest_cmake" || configId == "gtest_make" ||
      configId == "ctest_c")
    return new CTestDiscoveryAdapter(parent);
  if (configId == "go_test")
    return new GoTestDiscoveryAdapter(parent);
  if (configId == "cargo_test")
    return new CargoTestDiscoveryAdapter(parent);
  if (configId == "jest")
    return new JestDiscoveryAdapter(parent);
  return nullptr;
}
