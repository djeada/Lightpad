#include "cargoproject.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QStandardPaths>

namespace {

constexpr int kTimeoutMs = 10000;

QString tr(const char *text) {
  return QCoreApplication::translate("CargoProject", text);
}

QString canonical(const QString &path) {
  const QString result = QFileInfo(path).canonicalFilePath();
  return result.isEmpty() ? QDir::cleanPath(path) : result;
}

QString findTool(const QString &name) {
  const QString found = QStandardPaths::findExecutable(name);
  // A desktop session often does not have this directory in its PATH.
  return found.isEmpty() ? QStandardPaths::findExecutable(
                               name, {QDir::homePath() + "/.cargo/bin"})
                         : found;
}

bool run(const QString &tool, const QStringList &arguments,
         const QString &directory, QByteArray *output, QString *error) {
  const QString program = findTool(tool);
  if (program.isEmpty()) {
    *error = tr("%1 was not found.").arg(tool);
    return false;
  }
  QProcess process;
  process.setWorkingDirectory(directory);
  process.start(program, arguments, QIODevice::ReadOnly);
  if (!process.waitForFinished(kTimeoutMs)) {
    process.kill();
    process.waitForFinished(1000);
    *error = tr("%1 did not answer.").arg(tool);
    return false;
  }
  *output = process.readAllStandardOutput();
  *error = QString::fromUtf8(process.readAllStandardError()).trimmed();
  return process.exitStatus() == QProcess::NormalExit &&
         process.exitCode() == 0;
}

struct RunArguments {
  QString package;
  QString bin;
  QString example;
  QStringList features;
  QStringList program;
};

RunArguments parseRunArguments(const QStringList &arguments) {
  static const QStringList takesValue{"--bin",        "--example",
                                      "--package",    "-p",
                                      "--features",   "-F",
                                      "--profile",    "--target",
                                      "-j",           "--jobs",
                                      "--color",      "--config",
                                      "--target-dir", "--manifest-path",
                                      "-Z",           "--message-format"};
  RunArguments result;
  for (int i = 0; i < arguments.size(); ++i) {
    const QString argument = arguments[i];
    // The first word that is no option starts the program's own arguments.
    if (argument == "--" || !argument.startsWith('-')) {
      result.program = arguments.mid(argument == "--" ? i + 1 : i);
      break;
    }
    QString name = argument;
    QString value;
    if (argument.startsWith("--") && argument.contains('=')) {
      name = argument.section('=', 0, 0);
      value = argument.section('=', 1);
    } else if (takesValue.contains(argument)) {
      value = arguments.value(++i);
    }
    if (name == "--bin")
      result.bin = value;
    else if (name == "--example")
      result.example = value;
    else if (name == "--package" || name == "-p")
      result.package = value;
    else if (name == "--features" || name == "-F")
      result.features << "--features" << value;
    else if (name == "--all-features" || name == "--no-default-features")
      result.features << name;
  }
  return result;
}

} // namespace

CargoProgram CargoProject::programFor(const QString &filePath,
                                      const QJsonObject &metadata,
                                      const QStringList &runArguments) {
  const RunArguments wanted = parseRunArguments(runArguments);
  const QString file = canonical(filePath);
  CargoProgram result;

  // The innermost package around the file.
  QJsonObject package;
  qsizetype depth = -1;
  for (const QJsonValue &value : metadata["packages"].toArray()) {
    const QString root =
        QFileInfo(canonical(value.toObject()["manifest_path"].toString()))
            .path();
    if (!wanted.package.isEmpty()) {
      if (value.toObject()["name"].toString() == wanted.package)
        package = value.toObject();
    } else if (file.startsWith(root + '/') && root.size() > depth) {
      package = value.toObject();
      depth = root.size();
    }
  }
  if (package.isEmpty()) {
    result.error =
        wanted.package.isEmpty()
            ? tr("This file belongs to no package of the Cargo project.")
            : tr("The Cargo project has no package \"%1\".")
                  .arg(wanted.package);
    return result;
  }

  QJsonObject chosen;
  QStringList programs;
  for (const QJsonValue &value : package["targets"].toArray()) {
    const QJsonObject target = value.toObject();
    const QString kind = target["kind"].toArray().first().toString();
    if (!wanted.bin.isEmpty() || !wanted.example.isEmpty()) {
      const bool bin = !wanted.bin.isEmpty();
      if (kind == (bin ? "bin" : "example") &&
          target["name"].toString() == (bin ? wanted.bin : wanted.example))
        chosen = target;
      continue;
    }
    const bool own = canonical(target["src_path"].toString()) == file;
    if (own && (kind == "test" || kind == "bench")) {
      result.error =
          tr("This file holds tests. Run them from the Tests panel.");
      return result;
    }
    if (own && (kind == "bin" || kind == "example")) {
      chosen = target;
      break;
    }
    if (kind != "bin")
      continue;
    const QString name = target["name"].toString();
    programs.append(name);
    if (programs.size() == 1 || name == package["default_run"].toString())
      chosen = target;
  }
  if (chosen.isEmpty() && !(wanted.bin + wanted.example).isEmpty()) {
    result.error = tr("The package \"%1\" has no program \"%2\".")
                       .arg(package["name"].toString(),
                            wanted.bin.isEmpty() ? wanted.example : wanted.bin);
    return result;
  }
  if (chosen.isEmpty()) {
    result.error = tr("The package \"%1\" builds no program to debug.")
                       .arg(package["name"].toString());
    return result;
  }

  result.name = chosen["name"].toString();
  const bool example = chosen["kind"].toArray().first() == "example";
  result.path = metadata["target_directory"].toString() + "/debug/" +
                (example ? "examples/" : "") + result.name;
#ifdef Q_OS_WIN
  result.path += ".exe";
#endif
  result.buildCommand = {"cargo",
                         "build",
                         "--package",
                         package["name"].toString(),
                         example ? "--example" : "--bin",
                         result.name};
  const QStringList features = [&chosen]() {
    QStringList names;
    for (const QJsonValue &name : chosen["required-features"].toArray())
      names.append(name.toString());
    return names;
  }();
  if (!features.isEmpty())
    result.buildCommand << "--features" << features.join(',');
  result.buildCommand += wanted.features;
  result.arguments = wanted.program;
  return result;
}

CargoProgram CargoProject::programFor(const QString &filePath,
                                      const QString &packageRoot,
                                      const QStringList &runArguments) {
  QByteArray output;
  CargoProgram result;
  if (!run("cargo",
           {"metadata", "--no-deps", "--offline", "--format-version", "1"},
           packageRoot, &output, &result.error)) {
    if (result.error.isEmpty())
      result.error = tr("Cargo could not read this project.");
    return result;
  }
  return programFor(filePath, QJsonDocument::fromJson(output).object(),
                    runArguments);
}

QStringList CargoProject::gdbArguments(const QString &program) {
  const QFileInfo info(program);
  if (program.isEmpty() || !info.isAbsolute())
    return {};
  bool rust =
      QFileInfo::exists(info.path() + '/' + info.completeBaseName() + ".rs");
  // Not QDir::cdUp(): the directory may not exist before the first build.
  QString dir = info.absolutePath();
  while (!rust) {
    rust = QFileInfo::exists(dir + "/Cargo.toml");
    const QString parent = QFileInfo(dir).path();
    if (rust || parent == dir)
      break;
    dir = parent;
  }
  if (!rust)
    return {};

  static QHash<QString, QStringList> known;
  const auto found = known.constFind(dir);
  if (found != known.constEnd())
    return *found;

  QStringList arguments;
  QByteArray sysroot;
  QByteArray version;
  QString error;
  // One call cannot answer both questions.
  if (run("rustc", {"--print", "sysroot"}, dir, &sysroot, &error) &&
      run("rustc", {"--version", "--verbose"}, dir, &version, &error)) {
    const QString root = QString::fromUtf8(sysroot).trimmed();
    QString commit;
    for (const QString &line : QString::fromUtf8(version).split('\n'))
      if (line.startsWith("commit-hash: "))
        commit = line.section(' ', 1).trimmed();
    const QString printers = root + "/lib/rustlib/etc";
    if (!root.isEmpty() && QFileInfo(printers).isDir()) {
      arguments << "-iex" << "add-auto-load-safe-path " + printers << "-iex"
                << "directory \"" + printers + '"';
      // The standard library was compiled somewhere else.
      const QString sources = root + "/lib/rustlib/src/rust";
      if (!commit.isEmpty() && QFileInfo(sources).isDir())
        arguments << "-iex"
                  << "set substitute-path /rustc/" + commit + " \"" + sources +
                         '"';
      known.insert(dir, arguments);
    }
  }
  return arguments;
}
