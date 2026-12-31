#include "cmakeproject.h"

#include "../core/logging/logger.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QThread>

namespace {

constexpr int CMAKE_PROCESS_TIMEOUT_MS = 600000;

using Variables = QHash<QString, QString>;

struct Subdirectory {
  QString relativeDir;
  Variables variables;
};

QString expanded(QString text, const Variables &variables) {
  static const QRegularExpression reference(
      QStringLiteral("\\$\\{([^${}]+)\\}"));
  constexpr qsizetype kMaxLength = 200000;
  qsizetype from = 0;
  // Bounded, as values can name each other and double with every step.
  for (int i = 0; i < 1000 && text.size() < kMaxLength; ++i) {
    const QRegularExpressionMatch match = reference.match(text, from);
    if (!match.hasMatch()) {
      break;
    }
    const auto value = variables.constFind(match.captured(1));
    if (value == variables.constEnd()) {
      from = match.capturedEnd();
      continue;
    }
    text.replace(match.capturedStart(), match.capturedLength(), *value);
    from = match.capturedStart();
  }
  return text;
}

// The arguments of a command; a list variable becomes several.
QStringList argumentsOf(const QString &text, const Variables &variables) {
  static const QRegularExpression argument(
      QStringLiteral("\"((?:[^\"\\\\]|\\\\.)*)\"|([^\\s\"]+)"));
  QStringList arguments;
  auto it = argument.globalMatch(text);
  while (it.hasNext()) {
    const QRegularExpressionMatch match = it.next();
    if (match.hasCaptured(1)) {
      arguments << expanded(match.captured(1), variables);
    } else {
      arguments << expanded(match.captured(2), variables)
                       .split(QLatin1Char(';'), Qt::SkipEmptyParts);
    }
  }
  return arguments;
}

QList<CMakeTargetInfo> parseTargetsInFile(const QString &projectRoot,
                                          const QString &relativeDir,
                                          Variables variables,
                                          QList<Subdirectory> *subdirectories) {
  QList<CMakeTargetInfo> targets;
  const QString directory =
      relativeDir.isEmpty() ? projectRoot : projectRoot + "/" + relativeDir;

  QFile file(directory + "/CMakeLists.txt");
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return targets;
  }

  // Join continued lines so multi-line add_executable() calls parse fully,
  // and strip line comments so disabled commands are ignored.
  QString contents = QString::fromUtf8(file.readAll());
  contents.replace(QLatin1String("\\\n"), QLatin1String(" "));
  QStringList activeLines;
  for (const QString &rawLine : contents.split(QLatin1Char('\n'))) {
    const int hashAt = rawLine.indexOf(QLatin1Char('#'));
    activeLines.append(hashAt >= 0 ? rawLine.left(hashAt) : rawLine);
  }
  contents = activeLines.join(QLatin1Char('\n'));

  const QString binaryRoot = QStringLiteral("${CMAKE_BINARY_DIR}");
  variables[QStringLiteral("CMAKE_CURRENT_SOURCE_DIR")] = directory;
  variables[QStringLiteral("CMAKE_CURRENT_LIST_DIR")] = directory;
  variables[QStringLiteral("CMAKE_CURRENT_BINARY_DIR")] =
      relativeDir.isEmpty() ? binaryRoot : binaryRoot + "/" + relativeDir;

  static const QRegularExpression commandRegex(
      QStringLiteral("\\b(project|set|list|(?:qt6?_)?add_executable|add_library|"
                     "target_sources|set_target_properties|add_subdirectory)"
                     "\\s*\\(([^)]*)\\)"),
      QRegularExpression::CaseInsensitiveOption);
  static const QStringList ignoredKeywords = {
      "WIN32",     "MACOSX_BUNDLE", "EXCLUDE_FROM_ALL", "SHARED",
      "STATIC",    "MODULE",        "OBJECT",           "UNKNOWN",
      "INTERFACE", "GLOBAL",        "PUBLIC",           "PRIVATE"};
  const auto addSources = [](CMakeTargetInfo &target,
                             const QStringList &arguments) {
    for (const QString &source : arguments) {
      if (!ignoredKeywords.contains(source)) {
        target.sources.append(source);
      }
    }
  };

  // A variable that was not known yet expands to nothing in its own value.
  const auto store = [&variables](const QString &name, QString value) {
    const QString itself = "${" + name + "}";
    value.remove(itself + ';').remove(itself);
    variables[name] = value;
  };

  QSet<QString> ambiguous;
  auto it = commandRegex.globalMatch(contents);
  while (it.hasNext()) {
    const QRegularExpressionMatch match = it.next();
    const QString command = match.captured(1).toLower();
    QStringList arguments = argumentsOf(match.captured(2), variables);
    if (arguments.isEmpty()) {
      continue;
    }
    const QString name = arguments.takeFirst();

    if (command == "project") {
      variables[QStringLiteral("PROJECT_NAME")] = name;
      variables[QStringLiteral("PROJECT_SOURCE_DIR")] = directory;
      variables[QStringLiteral("PROJECT_BINARY_DIR")] =
          variables.value(QStringLiteral("CMAKE_CURRENT_BINARY_DIR"));
      if (relativeDir.isEmpty()) {
        variables[QStringLiteral("CMAKE_PROJECT_NAME")] = name;
      }
    } else if (command == "set") {
      if (const qsizetype cache = arguments.indexOf("CACHE"); cache >= 0) {
        arguments = arguments.first(cache);
      }
      arguments.removeAll(QStringLiteral("PARENT_SCOPE"));
      const QString value = arguments.join(QLatin1Char(';'));
      const QString before = variables.value(name);
      // Set again, probably in another branch: this parser cannot tell which
      // one counts. A value that extends the previous one is fine.
      if (!before.isEmpty() && before != value && !value.startsWith(before)) {
        ambiguous.insert(name);
      }
      if (ambiguous.contains(name)) {
        variables.remove(name);
      } else {
        store(name, value);
      }
    } else if (command == "list") {
      if (name.compare("APPEND", Qt::CaseInsensitive) == 0 &&
          arguments.size() > 1 && !ambiguous.contains(arguments.first())) {
        const QString list = arguments.takeFirst();
        const QString before = variables.value(list);
        store(list, (before.isEmpty() ? QString() : before + ";") +
                        arguments.join(QLatin1Char(';')));
      }
    } else if (command == "add_subdirectory") {
      if (!name.contains(QLatin1String("${"))) {
        const QString path =
            QDir::cleanPath(QDir(directory).absoluteFilePath(name));
        subdirectories->append(
            {QDir(projectRoot).relativeFilePath(path), variables});
      }
    } else if (command == "target_sources") {
      for (CMakeTargetInfo &target : targets) {
        if (target.name == name) {
          addSources(target, arguments);
        }
      }
    } else if (command == "set_target_properties") {
      arguments.prepend(name);
      const qsizetype properties = arguments.indexOf("PROPERTIES");
      if (properties < 0) {
        continue;
      }
      for (CMakeTargetInfo &target : targets) {
        if (!arguments.first(properties).contains(target.name)) {
          continue;
        }
        for (qsizetype i = properties + 1; i + 1 < arguments.size(); i += 2) {
          if (arguments.at(i) == "RUNTIME_OUTPUT_DIRECTORY") {
            target.runtimeDir = arguments.at(i + 1);
          } else if (arguments.at(i) == "OUTPUT_NAME") {
            target.outputName = arguments.at(i + 1);
          }
        }
      }
    } else if (!arguments.contains("IMPORTED") &&
               !arguments.contains("ALIAS")) {
      // Imported and alias targets have no sources to build.
      CMakeTargetInfo target;
      target.name = name;
      target.isExecutable = command.endsWith(QLatin1String("add_executable"));
      if (command.startsWith(QLatin1String("qt")))
        arguments.removeAll(QStringLiteral("MANUAL_FINALIZATION"));
      target.relativeDir = relativeDir;
      target.runtimeDir =
          variables.value(QStringLiteral("CMAKE_RUNTIME_OUTPUT_DIRECTORY"));
      addSources(target, arguments);
      targets.append(target);
    }
  }

  return targets;
}

} // namespace

CMakeProject::CMakeProject(QObject *parent) : QObject(parent) {}

bool CMakeProject::isCMakeProject(const QString &projectRoot) {
  if (projectRoot.isEmpty()) {
    return false;
  }
  return QFileInfo::exists(projectRoot + "/CMakeLists.txt");
}

QString CMakeProject::defaultBinaryDir(const QString &projectRoot) {
  return projectRoot + "/build";
}

QString CMakeProject::findProjectRoot(const QString &startPath) {
  QDir dir(startPath);
  while (true) {
    if (isCMakeProject(dir.absolutePath())) {
      return dir.absolutePath();
    }
    if (!dir.cdUp()) {
      return QString();
    }
  }
}

QList<CMakeTargetInfo>
CMakeProject::parseTargets(const QString &projectRoot) const {
  Variables variables;
  variables[QStringLiteral("CMAKE_SOURCE_DIR")] = projectRoot;
  QList<Subdirectory> pending{{QString(), variables}};
  QList<CMakeTargetInfo> targets;
  QSet<QString> visited;
  while (!pending.isEmpty() && visited.size() < 200) {
    const Subdirectory next = pending.takeFirst();
    if (visited.contains(next.relativeDir)) {
      continue;
    }
    visited.insert(next.relativeDir);
    targets.append(parseTargetsInFile(projectRoot, next.relativeDir,
                                      next.variables, &pending));
  }
  return targets;
}

QList<CMakeTargetInfo>
CMakeProject::parseExecutableTargets(const QString &projectRoot) const {
  QList<CMakeTargetInfo> executables;
  for (const CMakeTargetInfo &target : parseTargets(projectRoot)) {
    if (target.isExecutable) {
      executables.append(target);
    }
  }
  return executables;
}

QString CMakeProject::executablePathFor(const CMakeTargetInfo &target,
                                        const QString &binaryDir) {
  if (target.name.isEmpty() || binaryDir.isEmpty()) {
    return QString();
  }
  QString fileName =
      target.outputName.isEmpty() ? target.name : target.outputName;
#ifdef Q_OS_WIN
  fileName += ".exe";
#endif
  const QString directory = target.relativeDir.isEmpty()
                                ? binaryDir
                                : binaryDir + "/" + target.relativeDir;
  QString runtimeDir = target.runtimeDir;
  runtimeDir.replace(QLatin1String("${CMAKE_BINARY_DIR}"), binaryDir);
  if (runtimeDir.isEmpty() || runtimeDir.contains(QLatin1Char('$'))) {
    return directory + "/" + fileName;
  }
  return QDir::cleanPath(QDir(directory).absoluteFilePath(runtimeDir)) + "/" +
         fileName;
}

QString CMakeProject::findBuiltExecutable(const QString &fileName,
                                          const QString &binaryDir) {
  if (fileName.isEmpty() || binaryDir.isEmpty()) {
    return QString();
  }
  QString found;
  QDirIterator it(binaryDir, {fileName}, QDir::Files | QDir::Executable,
                  QDirIterator::Subdirectories);
  while (it.hasNext()) {
    const QString path = it.next();
    if (path.contains(QLatin1String("/CMakeFiles/"))) {
      continue;
    }
    if (!found.isEmpty()) {
      return QString();
    }
    found = path;
  }
  return found;
}

QString CMakeProject::targetForSource(const QList<CMakeTargetInfo> &targets,
                                      const QString &projectRoot,
                                      const QString &sourcePath) {
  if (sourcePath.isEmpty() || projectRoot.isEmpty()) {
    return QString();
  }
  const QString wanted = QFileInfo(sourcePath).absoluteFilePath();

  for (const CMakeTargetInfo &target : targets) {
    const QDir targetDir(target.relativeDir.isEmpty()
                             ? projectRoot
                             : projectRoot + "/" + target.relativeDir);
    for (const QString &source : target.sources) {
      // Unexpanded CMake variables cannot be resolved without running CMake.
      if (source.contains(QLatin1String("${"))) {
        continue;
      }
      if (QDir::cleanPath(targetDir.absoluteFilePath(source)) == wanted) {
        return target.name;
      }
    }
  }
  return QString();
}

bool CMakeProject::hasUnresolvedSources(const QList<CMakeTargetInfo> &targets) {
  for (const CMakeTargetInfo &target : targets) {
    for (const QString &source : target.sources) {
      if (source.contains(QLatin1String("${")) ||
          source.contains(QLatin1Char('*'))) {
        return true;
      }
    }
  }
  return false;
}

bool CMakeProject::needsConfigure(const QString &binaryDir) {
  return !QFileInfo::exists(binaryDir + "/CMakeCache.txt");
}

QStringList CMakeProject::configureCommand(const QString &projectRoot,
                                           const QString &binaryDir) {
  // The debug launch flow is the only caller, so configure for debugging:
  // without a build type single-config generators compile without -g and the
  // adapter has no line information to stop on.
  return {"cmake",
          "-S",
          projectRoot,
          "-B",
          binaryDir,
          "-DCMAKE_BUILD_TYPE=Debug",
          "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"};
}

QStringList CMakeProject::buildCommand(const QString &binaryDir, int jobs) {
  return buildCommand(binaryDir, jobs, QString());
}

QStringList CMakeProject::buildCommand(const QString &binaryDir, int jobs,
                                       const QString &targetName) {
  QStringList args = {"cmake", "--build", binaryDir};
  if (!targetName.trimmed().isEmpty()) {
    args << "--target" << targetName.trimmed();
  }
  if (jobs > 0) {
    args << "-j" << QString::number(jobs);
  }
  return args;
}

bool CMakeProject::configure(const QString &projectRoot,
                             const QString &binaryDir, QString *output,
                             QString *errorMessage) const {
  if (projectRoot.isEmpty() || binaryDir.isEmpty()) {
    if (errorMessage) {
      *errorMessage = QObject::tr("CMake configure: invalid paths");
    }
    return false;
  }

  // Already configured: the subsequent build re-checks the generator.
  if (!needsConfigure(binaryDir)) {
    return true;
  }

  QProcess process;
  process.setWorkingDirectory(projectRoot);
  const QStringList args = configureCommand(projectRoot, binaryDir);
  process.start(args.first(), args.mid(1));

  if (!process.waitForStarted(10000)) {
    if (errorMessage) {
      *errorMessage =
          QObject::tr("Failed to start cmake: %1").arg(process.errorString());
    }
    return false;
  }
  if (!process.waitForFinished(CMAKE_PROCESS_TIMEOUT_MS)) {
    process.kill();
    if (errorMessage) {
      *errorMessage = QObject::tr("CMake configure timed out");
    }
    return false;
  }

  const QByteArray combined =
      process.readAllStandardOutput() + process.readAllStandardError();
  if (output) {
    *output = QString::fromUtf8(combined);
  }

  if (process.exitCode() != 0 || process.exitStatus() != QProcess::NormalExit) {
    if (errorMessage) {
      *errorMessage =
          QObject::tr("CMake configure failed:\n%1")
              .arg(QString::fromUtf8(combined).trimmed().left(4000));
    }
    return false;
  }

  LOG_INFO("CMake project configured in " + binaryDir);
  return true;
}

bool CMakeProject::build(const QString &binaryDir, int jobs, QString *output,
                         QString *errorMessage) const {
  if (binaryDir.isEmpty()) {
    if (errorMessage) {
      *errorMessage = QObject::tr("CMake build: invalid binary directory");
    }
    return false;
  }

  QStringList args = buildCommand(binaryDir, jobs);

  QProcess process;
  process.setWorkingDirectory(binaryDir);
  process.start(args.first(), args.mid(1));

  if (!process.waitForStarted(10000)) {
    if (errorMessage) {
      *errorMessage =
          QObject::tr("Failed to start cmake: %1").arg(process.errorString());
    }
    return false;
  }
  if (!process.waitForFinished(CMAKE_PROCESS_TIMEOUT_MS)) {
    process.kill();
    if (errorMessage) {
      *errorMessage = QObject::tr("CMake build timed out");
    }
    return false;
  }

  const QByteArray combined =
      process.readAllStandardOutput() + process.readAllStandardError();
  if (output) {
    *output = QString::fromUtf8(combined);
  }

  if (process.exitCode() != 0 || process.exitStatus() != QProcess::NormalExit) {
    if (errorMessage) {
      *errorMessage =
          QObject::tr("Build failed:\n%1")
              .arg(QString::fromUtf8(combined).trimmed().left(4000));
    }
    return false;
  }

  return true;
}

QString CMakeProject::resolveBinaryDirectory(const QString &projectRoot,
                                             const QString &configuredPath) {
  if (!configuredPath.trimmed().isEmpty()) {
    QDir dir(configuredPath.trimmed());
    if (dir.isRelative()) {
      return QDir(projectRoot).absoluteFilePath(configuredPath.trimmed());
    }
    return dir.absolutePath();
  }
  return defaultBinaryDir(projectRoot);
}
