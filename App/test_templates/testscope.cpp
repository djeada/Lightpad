#include "testscope.h"
#include "pytestintegration.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

namespace {

bool isGoTestName(const QString &name) {
  static const QRegularExpression pattern("^(Test|Example|Fuzz)");
  return pattern.match(name).hasMatch();
}

TestConfiguration withGoPackages(TestConfiguration configuration,
                                 const QStringList &packages,
                                 const QString &pattern) {
  QStringList &args = configuration.args;
  args.removeIf([](const QString &arg) { return arg.startsWith("./"); });
  QStringList scope;
  if (!pattern.isEmpty())
    scope << "-run" << pattern;
  scope << packages;
  // What follows -args belongs to the test program.
  qsizetype at = args.indexOf("-args");
  if (at < 0)
    at = args.size();
  for (const QString &arg : scope)
    args.insert(at++, arg);
  return configuration;
}

QString anyOf(const QStringList &names) {
  return "^(" + names.join('|') + ")$";
}

TestConfiguration goScope(const TestConfiguration &configuration,
                          const QFileInfo &path) {
  if (path.isDir())
    return withGoPackages(configuration, {path.absoluteFilePath() + "/..."},
                          {});
  QStringList names;
  QFile file(path.absoluteFilePath());
  if (path.fileName().endsWith("_test.go") && file.open(QIODevice::ReadOnly)) {
    static const QRegularExpression function(
        R"(^func\s+((?:Test|Example|Fuzz)\w*)\s*\()",
        QRegularExpression::MultilineOption);
    auto matches = function.globalMatch(QString::fromUtf8(file.readAll()));
    while (matches.hasNext()) {
      const QString name = matches.next().captured(1);
      if (name != "TestMain")
        names << name;
    }
  }
  return withGoPackages(configuration, {path.absolutePath()},
                        names.isEmpty() ? QString() : anyOf(names));
}

TestConfiguration cargoScope(TestConfiguration configuration,
                             const QString &workspace, const QFileInfo &path) {
  if (QFileInfo(configuration.command).baseName() != "cargo" ||
      configuration.args.value(0) != "test")
    return configuration;
  QDir crate(path.isDir() ? path.absoluteFilePath() : path.absolutePath());
  while (!crate.exists("Cargo.toml"))
    if (!crate.cdUp())
      return configuration;

  QStringList scope;
  if (crate != QDir(workspace))
    scope << "--manifest-path" << crate.filePath("Cargo.toml");
  QStringList parts =
      crate.relativeFilePath(path.absoluteFilePath()).split('/');
  if (parts.last().endsWith(".rs"))
    parts.last().chop(3);
  if (parts.first() == "tests") {
    // Every file here is a program of its own.
    scope << "--test" << (parts.size() > 1 ? parts.at(1) : QString("*"));
  } else if (parts.first() == "src" && parts.value(1) != "bin") {
    parts.removeFirst();
    if (!parts.isEmpty() && parts.last() == "mod")
      parts.removeLast();
    if (!parts.isEmpty() && parts != QStringList{"lib"} &&
        parts != QStringList{"main"})
      scope << parts.join("::") + "::";
  }
  for (qsizetype i = 0; i < scope.size(); ++i)
    configuration.args.insert(1 + i, scope.at(i));
  return configuration;
}

} // namespace

namespace TestScope {

TestConfiguration forPath(const TestConfiguration &configuration,
                          const QString &workspace, const QString &path) {
  const QFileInfo info(path);
  if (!info.exists() || QDir(path) == QDir(workspace) ||
      configuration.args.join(' ').contains("${file"))
    return configuration;

  const QString &format = configuration.outputFormat;
  if (format == "go_json")
    return goScope(configuration, info);
  if (format == "cargo" || format == "cargo_json")
    return cargoScope(configuration, workspace, info);
  TestConfiguration scoped = configuration;
  if (format == "pytest") {
    scoped = PytestIntegration::withTargets(scoped, {info.absoluteFilePath()});
  } else if (format == "jest_json") {
    if (info.isDir())
      scoped.args << QRegularExpression::escape(info.absoluteFilePath()) + "/";
    else
      scoped.args << "--runTestsByPath" << info.absoluteFilePath();
  }
  return scoped;
}

TestConfiguration forGoTests(const TestConfiguration &configuration,
                             const QList<GoTest> &tests) {
  QStringList packages, names;
  bool wholePackage = false;
  for (const GoTest &test : tests) {
    if (!test.package.isEmpty())
      packages << test.package;
    // A package that did not build is listed like a test.
    wholePackage = wholePackage || !isGoTestName(test.name);
    names << QRegularExpression::escape(test.name.section('/', 0, 0));
  }
  packages.removeDuplicates();
  names.removeDuplicates();
  if (packages.isEmpty())
    packages << "./...";

  QString pattern = wholePackage ? QString() : anyOf(names);
  if (tests.size() == 1 && tests.first().name.contains('/')) {
    // Go matches each level of a subtest on its own.
    QStringList levels;
    for (const QString &level : tests.first().name.split('/'))
      levels << "^" + QRegularExpression::escape(level) + "$";
    pattern = levels.join('/');
  }
  return withGoPackages(configuration, packages, pattern);
}

} // namespace TestScope
