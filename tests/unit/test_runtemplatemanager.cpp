#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QMetaObject>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "run_templates/runtemplatemanager.h"

class TestRunTemplateManager : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();

  void testSubstituteVariables();
  void testSubstituteVariablesWithComplexPath();
  void testParseTemplateFromJson();
  void testCommonCppTestTemplatesPresent();
  void testMakefileTemplatesPresent();
  void testBuildCommandForMakefile();
  void testGetTemplatesForExtension();
  void testGetTemplateById();
  void testAssignmentPersistence();
  void testAssignmentHookPersistence();
  void testBuildCommand();
  void testPythonEnvironmentDisablesOutputBuffering();
  void testCustomPythonInterpreterRequiresFile();
  void testVirtualEnvPythonRequiresFile();
  void testEmptyFilePath();
  void testWorkspaceFolderSubstitution();
  void testCFilesUseTheCTemplate();
  void testShellTemplatesPassArgumentsToTheProgram();
  void testDebugRecipesAreWellFormed();
  void testShellSubstitutionQuotesValues_data();
  void testShellSubstitutionQuotesValues();
  void testShellSubstitutionLeavesUnknownVariables();
  void testShellScriptArgumentIndex();
  void testBuildCommandQuotesHostileFileName();
  void testAssignmentKeepsExistingEntries();
  void testAssignmentRefusesToOverwriteUnreadableConfig();
  void testProjectRunDefaults_data();
  void testProjectRunDefaults();
  void testNearestPackageAndExplicitAssignment();
  void testProjectDetectionStopsAtWorkspaceAndRepository();

private:
  QTemporaryDir m_tempDir;
};

void TestRunTemplateManager::initTestCase() { QVERIFY(m_tempDir.isValid()); }

void TestRunTemplateManager::cleanupTestCase() {}

void TestRunTemplateManager::testSubstituteVariables() {
  QString filePath = "/home/user/project/main.py";

  QString result1 =
      RunTemplateManager::substituteVariables("${file}", filePath);
  QCOMPARE(result1, filePath);

  QString result2 =
      RunTemplateManager::substituteVariables("${fileDir}", filePath);
  QCOMPARE(result2, QString("/home/user/project"));

  QString result3 =
      RunTemplateManager::substituteVariables("${fileBasename}", filePath);
  QCOMPARE(result3, QString("main.py"));

  QString result4 =
      RunTemplateManager::substituteVariables("${fileBasenameNoExt}", filePath);
  QCOMPARE(result4, QString("main"));

  QString result5 =
      RunTemplateManager::substituteVariables("${fileExt}", filePath);
  QCOMPARE(result5, QString("py"));
}

void TestRunTemplateManager::testSubstituteVariablesWithComplexPath() {
  QString filePath = "/home/user/my-project/src/hello_world.cpp";

  QString result = RunTemplateManager::substituteVariables(
      "g++ -o ${fileBasenameNoExt} ${file}", filePath);
  QCOMPARE(
      result,
      QString("g++ -o hello_world /home/user/my-project/src/hello_world.cpp"));
}

void TestRunTemplateManager::testParseTemplateFromJson() {

  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();

  QList<RunTemplate> templates = manager.getAllTemplates();
  QVERIFY(!templates.isEmpty());

  bool foundPython = false;
  for (const RunTemplate &tmpl : templates) {
    if (tmpl.id == "python3") {
      foundPython = true;
      QCOMPARE(tmpl.name, QString("Python 3"));
      QVERIFY(tmpl.extensions.contains("py"));
      QCOMPARE(tmpl.command, QString("${python}"));
      break;
    }
  }
  QVERIFY(foundPython);
}

void TestRunTemplateManager::testCommonCppTestTemplatesPresent() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();

  RunTemplate ctestTemplate = manager.getTemplateById("cpp_cmake_ctest");
  QVERIFY(ctestTemplate.isValid());
  QCOMPARE(ctestTemplate.command, QString("bash"));
  QVERIFY(ctestTemplate.args.join(" ").contains("ctest"));

  RunTemplate makeTemplate = manager.getTemplateById("cpp_make_test");
  QVERIFY(makeTemplate.isValid());
  QCOMPARE(makeTemplate.command, QString("make"));
  QVERIFY(makeTemplate.args.contains("test"));
}

void TestRunTemplateManager::testMakefileTemplatesPresent() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();

  RunTemplate defaultTarget = manager.getTemplateById("make");
  QVERIFY(defaultTarget.isValid());
  QCOMPARE(defaultTarget.command, QString("make"));
  QVERIFY(defaultTarget.extensions.contains("Makefile"));
  QCOMPARE(defaultTarget.workingDirectory, QString("${fileDir}"));

  RunTemplate makeAll = manager.getTemplateById("make_all");
  QVERIFY(makeAll.isValid());
  QCOMPARE(makeAll.command, QString("make"));
  QVERIFY(makeAll.args.contains("all"));
  QVERIFY(makeAll.extensions.contains("Makefile"));

  RunTemplate makeClean = manager.getTemplateById("make_clean");
  QVERIFY(makeClean.isValid());
  QCOMPARE(makeClean.command, QString("make"));
  QVERIFY(makeClean.args.contains("clean"));

  RunTemplate makeTest = manager.getTemplateById("make_test");
  QVERIFY(makeTest.isValid());
  QCOMPARE(makeTest.command, QString("make"));
  QVERIFY(makeTest.args.contains("test"));

  RunTemplate makeInstall = manager.getTemplateById("make_install");
  QVERIFY(makeInstall.isValid());
  QCOMPARE(makeInstall.command, QString("make"));
  QVERIFY(makeInstall.args.contains("install"));

  RunTemplate makeRun = manager.getTemplateById("make_run");
  QVERIFY(makeRun.isValid());
  QCOMPARE(makeRun.command, QString("make"));
  QVERIFY(makeRun.args.contains("run"));

  RunTemplate makeParallel = manager.getTemplateById("make_parallel");
  QVERIFY(makeParallel.isValid());
  QCOMPARE(makeParallel.command, QString("bash"));
  QVERIFY(makeParallel.args.join(" ").contains("nproc"));

  QList<RunTemplate> makefileTemplates =
      manager.getTemplatesForExtension("Makefile");
  QVERIFY(makefileTemplates.size() >= 7);
}

void TestRunTemplateManager::testBuildCommandForMakefile() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  manager.setWorkspaceFolder(m_tempDir.path());

  QString makefilePath = m_tempDir.path() + "/Makefile";
  QFile file(makefilePath);
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("help:\n\t@echo help\n");
  file.close();

  QList<RunTemplate> templates = manager.getTemplatesForFilePath(makefilePath);
  QVERIFY(!templates.isEmpty());
  QCOMPARE(templates.first().id, QString("make"));

  QPair<QString, QStringList> cmd = manager.buildCommand(makefilePath);
  QCOMPARE(cmd.first, QString("make"));
  QVERIFY(cmd.second.isEmpty());

  FileTemplateAssignment assignment;
  assignment.templateId = "make";
  assignment.customArgs = QStringList() << "arena";
  QVERIFY(manager.assignTemplateToFile(makefilePath, assignment));

  cmd = manager.buildCommand(makefilePath);
  QCOMPARE(cmd.first, QString("make"));
  QCOMPARE(cmd.second, QStringList() << "arena");

  QVERIFY(manager.removeAssignment(makefilePath));
}

void TestRunTemplateManager::testGetTemplatesForExtension() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();

  QList<RunTemplate> pyTemplates = manager.getTemplatesForExtension("py");
  QVERIFY(!pyTemplates.isEmpty());

  bool foundPython = false;
  for (const RunTemplate &tmpl : pyTemplates) {
    if (tmpl.language == "Python") {
      foundPython = true;
      break;
    }
  }
  QVERIFY(foundPython);

  QList<RunTemplate> cppTemplates = manager.getTemplatesForExtension("cpp");
  QVERIFY(!cppTemplates.isEmpty());

  QList<RunTemplate> unknownTemplates =
      manager.getTemplatesForExtension("xyz123");
  QVERIFY(unknownTemplates.isEmpty());
}

void TestRunTemplateManager::testGetTemplateById() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();

  RunTemplate tmpl = manager.getTemplateById("python3");
  QVERIFY(tmpl.isValid());
  QCOMPARE(tmpl.name, QString("Python 3"));

  RunTemplate invalidTmpl = manager.getTemplateById("nonexistent_id");
  QVERIFY(!invalidTmpl.isValid());
}

void TestRunTemplateManager::testAssignmentPersistence() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  manager.setWorkspaceFolder(m_tempDir.path());

  QString testFile = m_tempDir.path() + "/test.py";
  QFile file(testFile);
  file.open(QIODevice::WriteOnly);
  file.write("print('hello')");
  file.close();

  FileTemplateAssignment newAssignment;
  newAssignment.templateId = "python3";
  newAssignment.customArgs = QStringList() << "-v";
  newAssignment.pythonMode = PythonProjectEnvironment::workspaceVenvMode();
  newAssignment.pythonVenvPath = "${workspaceFolder}/.venv";
  bool assigned = manager.assignTemplateToFile(testFile, newAssignment);
  QVERIFY(assigned);

  FileTemplateAssignment assignment = manager.getAssignmentForFile(testFile);
  QCOMPARE(assignment.templateId, QString("python3"));
  QVERIFY(assignment.customArgs.contains("-v"));
  QCOMPARE(assignment.pythonMode,
           QString(PythonProjectEnvironment::workspaceVenvMode()));
  QCOMPARE(assignment.pythonVenvPath, QString("${workspaceFolder}/.venv"));

  QString configFile = m_tempDir.path() + "/.lightpad/run_config.json";
  QVERIFY(QFile::exists(configFile));

  bool removed = manager.removeAssignment(testFile);
  QVERIFY(removed);

  FileTemplateAssignment removedAssignment =
      manager.getAssignmentForFile(testFile);
  QVERIFY(removedAssignment.templateId.isEmpty());
}

void TestRunTemplateManager::testAssignmentHookPersistence() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  manager.setWorkspaceFolder(m_tempDir.path());

  QString testFile = m_tempDir.path() + "/hooks_test.py";
  QFile file(testFile);
  file.open(QIODevice::WriteOnly);
  file.write("print('hello')");
  file.close();

  FileTemplateAssignment newAssignment;
  newAssignment.templateId = "python3";
  newAssignment.preRunCommand = "echo PRE";
  newAssignment.postRunCommand = "echo POST";
  QVERIFY(manager.assignTemplateToFile(testFile, newAssignment));

  FileTemplateAssignment savedAssignment =
      manager.getAssignmentForFile(testFile);
  QCOMPARE(savedAssignment.preRunCommand, QString("echo PRE"));
  QCOMPARE(savedAssignment.postRunCommand, QString("echo POST"));

  QVERIFY(manager.removeAssignment(testFile));
}

void TestRunTemplateManager::testBuildCommand() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();

  QString testFile = m_tempDir.path() + "/hello.py";
  QFile file(testFile);
  file.open(QIODevice::WriteOnly);
  file.write("print('hello')");
  file.close();

  QPair<QString, QStringList> cmd = manager.buildCommand(testFile);
  QVERIFY(!cmd.first.isEmpty());

  QVERIFY(cmd.first.contains("python"));
}

void TestRunTemplateManager::testPythonEnvironmentDisablesOutputBuffering() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  manager.setWorkspaceFolder(m_tempDir.path());

  QString testFile = m_tempDir.path() + "/unbuffered.py";
  QFile file(testFile);
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("print('ready')\n");
  file.close();

  QMap<QString, QString> env = manager.getEnvironment(testFile);
  QCOMPARE(env.value("PYTHONUNBUFFERED"), QString("1"));
}

void TestRunTemplateManager::testCustomPythonInterpreterRequiresFile() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());

  PythonEnvironmentPreference preference;
  preference.mode = PythonProjectEnvironment::customInterpreterMode();
  preference.customInterpreter = dir.path();
  QVERIFY(!PythonProjectEnvironment::resolve(preference).found);

  preference.customInterpreter = QCoreApplication::applicationFilePath();
  const auto info = PythonProjectEnvironment::resolve(preference);
  QVERIFY(info.found);
  QCOMPARE(info.interpreter, preference.customInterpreter);
}

void TestRunTemplateManager::testVirtualEnvPythonRequiresFile() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
#ifdef Q_OS_WIN
  const QString python = dir.filePath("Scripts/python.exe");
#else
  const QString python = dir.filePath("bin/python");
#endif
  QVERIFY(QDir().mkpath(python));
  QVERIFY(PythonProjectEnvironment::pythonExecutableInEnvironment(dir.path())
              .isEmpty());

#ifdef Q_OS_UNIX
  QVERIFY(QDir().rmdir(python));
  QVERIFY(QFile::link(QCoreApplication::applicationFilePath(), python));
  QCOMPARE(PythonProjectEnvironment::pythonExecutableInEnvironment(dir.path()),
           python);
#endif
}

void TestRunTemplateManager::testEmptyFilePath() {
  RunTemplateManager &manager = RunTemplateManager::instance();

  QPair<QString, QStringList> cmd = manager.buildCommand("");
  QVERIFY(cmd.first.isEmpty());

  FileTemplateAssignment assignment = manager.getAssignmentForFile("");
  QVERIFY(assignment.templateId.isEmpty());
}

void TestRunTemplateManager::testWorkspaceFolderSubstitution() {
  RunTemplateManager &manager = RunTemplateManager::instance();

  manager.setWorkspaceFolder("/tmp/lightpad-workspace");
  QString result = RunTemplateManager::substituteVariables(
      "${workspaceFolder}/tests", "/tmp/lightpad-workspace/src/main.cpp");
  QCOMPARE(result, QString("/tmp/lightpad-workspace/tests"));

  manager.setWorkspaceFolder(QString());
  result = RunTemplateManager::substituteVariables(
      "${workspaceFolder}", "/tmp/lightpad-workspace/src/main.cpp");
  QCOMPARE(result, QString("/tmp/lightpad-workspace/src"));
}

void TestRunTemplateManager::testCFilesUseTheCTemplate() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  manager.setWorkspaceFolder(m_tempDir.path());

  // The language catalog files C under "cpp", so the extension decides.
  QCOMPARE(
      manager.effectiveTemplateIdForFile(m_tempDir.path() + "/hello.c", "cpp"),
      QString("c_gcc"));
  QCOMPARE(manager.effectiveTemplateIdForFile(m_tempDir.path() + "/hello.cpp",
                                              "cpp"),
           QString("cpp_gcc"));
  // ".C" is a C++ extension; it must not capture ".c" files.
  QVERIFY(manager.getTemplatesForExtension("C").size() >= 3);
  for (const RunTemplate &tmpl : manager.getTemplatesForExtension("c")) {
    QVERIFY2(tmpl.languageId != "cpp" || tmpl.id.startsWith("c_"),
             qPrintable(tmpl.id));
  }
  manager.setWorkspaceFolder(QString());
}

void TestRunTemplateManager::testShellTemplatesPassArgumentsToTheProgram() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  manager.setWorkspaceFolder(m_tempDir.path());

  const QString testFile = m_tempDir.path() + "/args_roundtrip.cpp";
  QFile file(testFile);
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.write("int main() { return 0; }\n");
  file.close();

  FileTemplateAssignment assignment;
  assignment.templateId = "cpp_gcc";
  assignment.customArgs = {"--name", "two words"};
  assignment.compilerFlags = {"-O2"};
  QVERIFY(manager.assignTemplateToFile(testFile, assignment));

  const QPair<QString, QStringList> command = manager.buildCommand(testFile);
  QCOMPARE(command.first, QString("bash"));
  const QString script = command.second.last();
  const int run = script.indexOf("&&");
  QVERIFY(run > 0);
  // Flags compile, arguments go to the program after "&&", quoted.
  QVERIFY(script.left(run).contains("-O2"));
  QVERIFY(!script.left(run).contains("--name"));
  QVERIFY(script.mid(run).contains("'--name' 'two words'"));
  QVERIFY(manager.removeAssignment(testFile));
  manager.setWorkspaceFolder(QString());
}

void TestRunTemplateManager::testDebugRecipesAreWellFormed() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  int debuggable = 0;
  for (const RunTemplate &tmpl : manager.getAllTemplates()) {
    if (!tmpl.isDebuggable()) {
      continue;
    }
    ++debuggable;
    QVERIFY2(!tmpl.debug.value("type").toString().isEmpty(),
             qPrintable(tmpl.id));
    const QJsonArray build = tmpl.debug.value("build").toArray();
    if (!build.isEmpty()) {
      QStringList parts;
      for (const QJsonValue &part : build) {
        parts << part.toString();
      }
      // A debug build must produce the program the debugger starts.
      QVERIFY2(parts.contains("-g"), qPrintable(tmpl.id));
      QVERIFY2(parts.contains(tmpl.debug.value("program").toString()),
               qPrintable(tmpl.id));
    }
  }
  QVERIFY(debuggable >= 15);
  QVERIFY(manager.getTemplateById("python3").isDebuggable());
  QVERIFY(manager.getTemplateById("c_clang").isDebuggable());
  QVERIFY(!manager.getTemplateById("pdflatex").isDebuggable());
}

void TestRunTemplateManager::testShellSubstitutionQuotesValues_data() {
  QTest::addColumn<QString>("script");
  QTest::addColumn<QString>("expectedTemplate");

  QTest::newRow("unquoted") << "printf '%s' ${v}" << "V";
  QTest::newRow("double") << "printf '%s' \"pre ${v} post\"" << "pre V post";
  QTest::newRow("single") << "printf '%s' 'pre ${v} post'" << "pre V post";
  QTest::newRow("adjacent") << "printf '%s' x${v}\"${v}\"'${v}'" << "xVVV";
  QTest::newRow("command-substitution")
      << "printf '%s' \"$(printf '%s' \"${v}\")\"" << "V";
  QTest::newRow("backtick") << "printf '%s' \"`printf '%s' ${v}`\"" << "V";
  QTest::newRow("subshell") << "(printf '%s' \"${v}\") && printf '!'" << "V!";
  QTest::newRow("escaped-quote") << "printf '%s' \\\"${v}\\\"" << "\"V\"";
  QTest::newRow("comment") << "printf '%s' ${v} # it's ${v}" << "V";
}

void TestRunTemplateManager::testShellSubstitutionQuotesValues() {
  QFETCH(QString, script);
  QFETCH(QString, expectedTemplate);

  if (QStandardPaths::findExecutable("bash").isEmpty()) {
    QSKIP("bash is not available");
  }

  QTemporaryDir dir;
  QVERIFY(dir.isValid());

  const QStringList values = {"plain",
                              "with space",
                              "x$(touch pwned1)",
                              "x`touch pwned2`",
                              "a\"b",
                              "a'b",
                              "a\\b",
                              "a\\\\'\"$HOME",
                              ";touch pwned3;",
                              "$'x'",
                              "'\"'\"`$(touch pwned4)`"};

  for (const QString &value : values) {
    QMap<QString, QString> vars;
    vars.insert("v", value);
    const QString substituted =
        PythonProjectEnvironment::substituteShellVariables(script, vars);

    QProcess process;
    process.setWorkingDirectory(dir.path());
    process.start("bash", {"-c", substituted});
    QVERIFY(process.waitForFinished(10000));
    QString expected = expectedTemplate;
    expected.replace("V", value);
    QCOMPARE(QString::fromUtf8(process.readAllStandardOutput()), expected);
    QVERIFY2(QDir(dir.path()).entryList(QDir::Files).isEmpty(),
             qPrintable(substituted));
  }
}

void TestRunTemplateManager::testShellSubstitutionLeavesUnknownVariables() {
  QMap<QString, QString> vars;
  vars.insert("file", "a b");
  QCOMPARE(PythonProjectEnvironment::substituteShellVariables(
               "echo ${HOME} ${file} $PATH", vars),
           QString("echo ${HOME} 'a b' $PATH"));
  QCOMPARE(PythonProjectEnvironment::substituteShellVariables(
               "echo \"${file}\" ./\"${file}\"/x", vars),
           QString("echo 'a b' ./'a b'/x"));
  // Quotes that hold more than the variable have to stay.
  QCOMPARE(PythonProjectEnvironment::substituteShellVariables(
               "echo \"in ${file}\"", vars),
           QString("echo \"in \"'a b'\"\""));
  QCOMPARE(PythonProjectEnvironment::substituteShellVariables(
               "echo \"a\"${file}\"b\"", vars),
           QString("echo \"a\"'a b'\"b\""));
  QCOMPARE(PythonProjectEnvironment::substituteShellVariables("echo '${file}'",
                                                              vars),
           QString("echo 'a b'"));
#ifndef Q_OS_WIN
  QCOMPARE(PythonProjectEnvironment::quoteForDisplay("-std=c11"),
           QString("-std=c11"));
  QCOMPARE(PythonProjectEnvironment::quoteForDisplay("cc 'a b' && ./'a'"),
           QString("\"cc 'a b' && ./'a'\""));
  QCOMPARE(PythonProjectEnvironment::quoteForDisplay("a;b"), QString("'a;b'"));
  QCOMPARE(PythonProjectEnvironment::quoteForDisplay("it's $HOME"),
           QString("'it'\\''s $HOME'"));
#endif
  QCOMPARE(PythonProjectEnvironment::shellQuote("it's"), QString("'it'\\''s'"));
}

void TestRunTemplateManager::testShellScriptArgumentIndex() {
  QCOMPARE(PythonProjectEnvironment::shellScriptArgumentIndex("bash",
                                                              {"-c", "echo"}),
           1);
  QCOMPARE(PythonProjectEnvironment::shellScriptArgumentIndex("/bin/sh",
                                                              {"-lc", "echo"}),
           1);
  QCOMPARE(PythonProjectEnvironment::shellScriptArgumentIndex(
               "zsh", {"-o", "pipefail", "-ic", "echo"}),
           3);
  QCOMPARE(PythonProjectEnvironment::shellScriptArgumentIndex(
               "bash", {"script.sh", "-c", "echo"}),
           -1);
  QCOMPARE(PythonProjectEnvironment::shellScriptArgumentIndex(
               "python3", {"-c", "print(1)"}),
           -1);
}

void TestRunTemplateManager::testBuildCommandQuotesHostileFileName() {
  if (QStandardPaths::findExecutable("bash").isEmpty()) {
    QSKIP("bash is not available");
  }

  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  manager.setWorkspaceFolder(dir.path());

  const QString binDir = dir.path() + "/bin";
  QVERIFY(QDir().mkpath(binDir));
  QFile fakeCompiler(binDir + "/g++");
  QVERIFY(fakeCompiler.open(QIODevice::WriteOnly));
  fakeCompiler.write("#!/bin/sh\n"
                     "printf '#!/bin/sh\\necho ran\\n' > \"$3\"\n"
                     "chmod +x \"$3\"\n");
  fakeCompiler.close();
  fakeCompiler.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                              QFileDevice::ExeOwner);

  const QString srcDir = dir.path() + "/src";
  QVERIFY(QDir().mkpath(srcDir));
  const QString hostile = srcDir + "/x$(touch pwned)a\"b'c.cpp";
  QFile source(hostile);
  QVERIFY(source.open(QIODevice::WriteOnly));
  source.write("int main() { return 0; }\n");
  source.close();

  FileTemplateAssignment assignment;
  assignment.templateId = "cpp_gcc";
  assignment.sourceFiles = QStringList()
                           << "${fileDir}/extra $(touch pwned2).cpp";
  QVERIFY(manager.assignTemplateToFile(hostile, assignment));

  const QPair<QString, QStringList> cmd = manager.buildCommand(hostile, "cpp");
  QCOMPARE(cmd.first, QString("bash"));

  QProcess process;
  process.setWorkingDirectory(srcDir);
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert("PATH", binDir + ":" + env.value("PATH"));
  process.setProcessEnvironment(env);
  process.start(cmd.first, cmd.second);
  QVERIFY(process.waitForFinished(10000));
  QCOMPARE(QString::fromUtf8(process.readAllStandardOutput()).trimmed(),
           QString("ran"));
  QVERIFY(!QFile::exists(srcDir + "/pwned"));
  QVERIFY(!QFile::exists(srcDir + "/pwned2"));
  QVERIFY(QFile::exists(srcDir + "/x$(touch pwned)a\"b'c"));

  QVERIFY(manager.removeAssignment(hostile));
  manager.setWorkspaceFolder(QString());
}

void TestRunTemplateManager::testAssignmentKeepsExistingEntries() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QVERIFY(QDir().mkpath(dir.path() + "/.lightpad"));
  const QString configPath = dir.path() + "/.lightpad/run_config.json";
  {
    QFile file(configPath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("{\"version\":\"1.0\",\"assignments\":[{\"file\":\"a.py\","
               "\"template\":\"python3\"}]}");
  }

  manager.setWorkspaceFolder(QString());
  manager.setWorkspaceFolder(dir.path());
  FileTemplateAssignment assignment;
  assignment.templateId = "python3";
  QVERIFY(manager.assignTemplateToFile(dir.path() + "/b.py", assignment));

  QFile file(configPath);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const QJsonArray entries =
      QJsonDocument::fromJson(file.readAll()).object()["assignments"].toArray();
  QCOMPARE(entries.size(), 2);
  manager.setWorkspaceFolder(QString());
}

void TestRunTemplateManager::
    testAssignmentRefusesToOverwriteUnreadableConfig() {
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QVERIFY(QDir().mkpath(dir.path() + "/.lightpad"));
  const QString configPath = dir.path() + "/.lightpad/run_config.json";
  const QByteArray corrupt = "{\"assignments\": [";
  {
    QFile file(configPath);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(corrupt);
  }

  manager.setWorkspaceFolder(QString());
  manager.setWorkspaceFolder(dir.path());
  FileTemplateAssignment assignment;
  assignment.templateId = "python3";
  QVERIFY(!manager.assignTemplateToFile(dir.path() + "/b.py", assignment));

  QFile file(configPath);
  QVERIFY(file.open(QIODevice::ReadOnly));
  QCOMPARE(file.readAll(), corrupt);
  manager.setWorkspaceFolder(QString());
}

void TestRunTemplateManager::testProjectRunDefaults_data() {
  QTest::addColumn<QString>("marker");
  QTest::addColumn<QByteArray>("manifest");
  QTest::addColumn<QString>("source");
  QTest::addColumn<QString>("language");
  QTest::addColumn<QString>("templateId");
  QTest::addColumn<QString>("program");
  QTest::addColumn<QStringList>("arguments");
  QTest::addColumn<QString>("directory");

  QTest::newRow("cargo module")
      << QStringLiteral("Cargo.toml")
      << QByteArray("[package]\nname = 'demo'\n")
      << QStringLiteral("src/nested/helper.rs") << QStringLiteral("rust")
      << QStringLiteral("rust_cargo_run") << QStringLiteral("cargo")
      << QStringList{"run"} << QStringLiteral(".");
  QTest::newRow("go package with siblings")
      << QStringLiteral("go.mod") << QByteArray("module example.com/demo\n")
      << QStringLiteral("cmd/app/main.go") << QStringLiteral("go")
      << QStringLiteral("go_run_package") << QStringLiteral("go")
      << QStringList{"run", "."} << QStringLiteral("cmd/app");
  QTest::newRow("go workspace")
      << QStringLiteral("go.work") << QByteArray("go 1.22\nuse ./app\n")
      << QStringLiteral("app/main.go") << QStringLiteral("")
      << QStringLiteral("go_run_package") << QStringLiteral("go")
      << QStringList{"run", "."} << QStringLiteral("app");
  QTest::newRow("go test file")
      << QStringLiteral("go.mod") << QByteArray("module example.com/demo\n")
      << QStringLiteral("pkg/math_test.go") << QStringLiteral("go")
      << QStringLiteral("go_test") << QStringLiteral("go")
      << QStringList{"test", "-v", "./..."} << QStringLiteral("pkg");
  QTest::newRow("npm commonjs")
      << QStringLiteral("package.json")
      << QByteArray(R"({"scripts":{"start":"node src/main.cjs"}})")
      << QStringLiteral("src/main.cjs") << QStringLiteral("nodejs")
      << QStringLiteral("npm_start") << QStringLiteral("npm")
      << QStringList{"start"} << QStringLiteral(".");
  QTest::newRow("npm typescript")
      << QStringLiteral("package.json")
      << QByteArray(R"({"scripts":{"start":"tsx src/main.ts"}})")
      << QStringLiteral("src/main.ts") << QStringLiteral("ts")
      << QStringLiteral("npm_start") << QStringLiteral("npm")
      << QStringList{"start"} << QStringLiteral(".");
  QTest::newRow("standalone commonjs")
      << QStringLiteral("") << QByteArray()
      << QStringLiteral("scripts/main.cjs") << QStringLiteral("")
      << QStringLiteral("nodejs") << QStringLiteral("node")
      << QStringList{"${file}"} << QStringLiteral("scripts");
  QTest::newRow("package without start")
      << QStringLiteral("package.json")
      << QByteArray(R"({"scripts":{"build":"tsc"}})")
      << QStringLiteral("src/main.mjs") << QStringLiteral("js")
      << QStringLiteral("nodejs") << QStringLiteral("node")
      << QStringList{"${file}"} << QStringLiteral("src");
  QTest::newRow("malformed package")
      << QStringLiteral("package.json") << QByteArray("{ broken")
      << QStringLiteral("src/main.js") << QStringLiteral("js")
      << QStringLiteral("nodejs") << QStringLiteral("node")
      << QStringList{"${file}"} << QStringLiteral("src");
  QTest::newRow("invalid start type")
      << QStringLiteral("package.json")
      << QByteArray(R"({"scripts":{"start":true}})")
      << QStringLiteral("src/main.js") << QStringLiteral("js")
      << QStringLiteral("nodejs") << QStringLiteral("node")
      << QStringList{"${file}"} << QStringLiteral("src");
}

void TestRunTemplateManager::testProjectRunDefaults() {
  QFETCH(QString, marker);
  QFETCH(QByteArray, manifest);
  QFETCH(QString, source);
  QFETCH(QString, language);
  QFETCH(QString, templateId);
  QFETCH(QString, program);
  QFETCH(QStringList, arguments);
  QFETCH(QString, directory);
  QTemporaryDir project(m_tempDir.path() + "/project with spaces-XXXXXX");
  QVERIFY(project.isValid());
  if (!marker.isEmpty()) {
    QFile file(project.filePath(marker));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(manifest);
  }
  const QString sourcePath = project.filePath(source);
  QVERIFY(QDir().mkpath(QFileInfo(sourcePath).absolutePath()));
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  manager.setWorkspaceFolder(project.path());
  QCOMPARE(manager.effectiveTemplateIdForFile(sourcePath, language),
           templateId);
  const auto command = manager.buildCommand(sourcePath, language);
  QCOMPARE(command.first, program);
  arguments.replaceInStrings("${file}", sourcePath);
  QCOMPARE(command.second, arguments);
  QCOMPARE(manager.getWorkingDirectory(sourcePath, language),
           QDir::cleanPath(project.filePath(directory)));
  manager.setWorkspaceFolder(QString());
}

void TestRunTemplateManager::testNearestPackageAndExplicitAssignment() {
  QTemporaryDir project;
  QVERIFY(project.isValid());
  QVERIFY(QDir(project.path()).mkpath("packages/child/src"));
  for (const QString &relative :
       {QString("package.json"), QString("packages/child/package.json")}) {
    QFile file(project.filePath(relative));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(R"({"scripts":{"start":"node index.js"}})");
  }
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  manager.setWorkspaceFolder(project.path());
  const QString path = project.filePath("packages/child/src/helper.js");
  QCOMPARE(manager.effectiveTemplateIdForFile(path), QString("npm_start"));
  QCOMPARE(manager.getWorkingDirectory(path),
           project.filePath("packages/child"));

  FileTemplateAssignment assignment;
  assignment.templateId = "nodejs";
  assignment.workingDirectory = "${workspaceFolder}/custom";
  assignment.customArgs = {"--flag"};
  assignment.customEnv.insert("NODE_ENV", "test");
  QVERIFY(manager.assignTemplateToFile(path, assignment));
  QCOMPARE(manager.effectiveTemplateIdForFile(path), QString("nodejs"));
  QCOMPARE(manager.buildCommand(path).second, QStringList({path, "--flag"}));
  QCOMPARE(manager.getWorkingDirectory(path), project.filePath("custom"));
  QCOMPARE(manager.getEnvironment(path).value("NODE_ENV"), QString("test"));
  manager.setWorkspaceFolder(QString());
}

void TestRunTemplateManager::
    testProjectDetectionStopsAtWorkspaceAndRepository() {
  QTemporaryDir project;
  QVERIFY(project.isValid());
  QVERIFY(QDir(project.path()).mkpath("workspace/src"));
  QFile manifest(project.filePath("Cargo.toml"));
  QVERIFY(manifest.open(QIODevice::WriteOnly));
  manifest.write("[package]\nname = 'parent'\n");
  manifest.close();
  const QString path = project.filePath("workspace/src/main.rs");
  RunTemplateManager &manager = RunTemplateManager::instance();
  manager.loadTemplates();
  manager.setWorkspaceFolder(project.filePath("workspace"));
  QCOMPARE(manager.effectiveTemplateIdForFile(path), QString("rust_run"));

  manager.setWorkspaceFolder(project.path());
  QFile gitBoundary(project.filePath("workspace/.git"));
  QVERIFY(gitBoundary.open(QIODevice::WriteOnly));
  gitBoundary.close();
  QCOMPARE(manager.effectiveTemplateIdForFile(path), QString("rust_run"));
  manager.setWorkspaceFolder(QString());
}

QTEST_MAIN(TestRunTemplateManager)
#include "test_runtemplatemanager.moc"
