#include "aibuiltintools.h"

#include "../core/async/asyncworker.h"
#include "../core/processgroup.h"
#include "../filetree/projectsearch.h"
#include "aicontext.h"

#include <QCoreApplication>
#include <QDirIterator>
#include <QPointer>
#include <atomic>

namespace {

using Services = std::shared_ptr<AiToolServices>;

QString tr(const char *text) {
  return QCoreApplication::translate("AiTools", text);
}

QJsonObject object(const QJsonObject &properties,
                   const QStringList &required = {}) {
  return {{"type", "object"},
          {"properties", properties},
          {"required", QJsonArray::fromStringList(required)},
          {"additionalProperties", false}};
}

QJsonObject text(const char *description) {
  return {{"type", "string"}, {"description", description}};
}

QJsonObject path(const char *description, bool folder = false) {
  return {{"type", "string"},
          {"description", description},
          {"format", folder ? "workspace-folder" : "workspace-path"}};
}

QJsonObject number(const char *description, int minimum, int maximum) {
  return {{"type", "integer"},
          {"description", description},
          {"minimum", minimum},
          {"maximum", maximum}};
}

// Runs `work` on a worker thread and hands its text back. The run may be
// cancelled or gone by then.
void inBackground(
    AiToolRun *run,
    std::function<QString(const std::function<bool()> &, bool *ok)> work) {
  auto stop = std::make_shared<std::atomic_bool>(false);
  QObject::connect(run, &AiToolRun::cancelled, run, [stop]() { *stop = true; });
  QObject::connect(run, &QObject::destroyed, [stop]() { *stop = true; });
  QPointer<AiToolRun> guard(run);
  AsyncThreadPool::instance().submitTask([=](AsyncTask *task) {
    bool ok = true;
    const QString result =
        work([stop, task]() { return *stop || task->isCancelled(); }, &ok);
    QMetaObject::invokeMethod(
        QCoreApplication::instance(),
        [guard, result, ok]() {
          if (guard)
            guard->finish(ok, result);
        },
        Qt::QueuedConnection);
  });
}

AiTool listFiles(const Services &services) {
  AiTool tool;
  tool.name = QStringLiteral("list_files");
  tool.description = QStringLiteral(
      "List the project's files below a folder. Ignored files are left out.");
  tool.risk = AiRisk::ReadOnly;
  tool.readsProject = true;
  tool.parameters =
      object({{"folder", path("Folder relative to the project; empty for the "
                              "whole project",
                              true)}});
  tool.run = [services](AiToolRun *run) {
    const AiPathPolicy policy = services->policy();
    const auto folder =
        policy.resolveFolder(run->arguments["folder"].toString());
    if (!folder.ok())
      return run->finish(false, folder.message);
    inBackground(run, [policy, folder](const auto &cancelled, bool *) {
      constexpr int kLimit = 500;
      QStringList files;
      QStringList queue{folder.path};
      int visited = 0;
      bool more = false;
      while (!queue.isEmpty() && !cancelled() && !more) {
        const QDir directory(queue.takeFirst());
        const auto entries = directory.entryInfoList(
            QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &entry : entries) {
          if (++visited > 100000 || files.size() >= kLimit) {
            more = true;
            break;
          }
          const QString relative =
              QDir(policy.root()).relativeFilePath(entry.filePath());
          if (entry.isSymLink() || AiPathPolicy::isProtected(relative) ||
              policy.isSensitive(relative) ||
              policy.isExcluded(relative, entry.isDir()))
            continue;
          if (entry.isDir())
            queue << entry.filePath();
          else
            files << relative;
        }
      }
      files.sort();
      if (more)
        files << tr("(More files exist. List a subfolder to see them.)");
      return files.isEmpty() ? tr("No files.") : files.join('\n');
    });
  };
  return tool;
}

AiTool readFile(const Services &services) {
  AiTool tool;
  tool.name = QStringLiteral("read_file");
  tool.description = QStringLiteral(
      "Read a project file, including unsaved changes in the editor. Large "
      "files need a line range. Line numbers are not part of the output.");
  tool.risk = AiRisk::ReadOnly;
  tool.readsProject = true;
  tool.parameters =
      object({{"path", path("File relative to the project")},
              {"start_line", number("First line, from 1", 1, 10000000)},
              {"end_line", number("Last line", 1, 10000000)}},
             {"path"});
  tool.run = [services](AiToolRun *run) {
    const AiPathPolicy policy = services->policy();
    const auto target = policy.resolve(run->arguments["path"].toString(),
                                       AiPathPolicy::Access::Read);
    if (!target.ok())
      return run->finish(false, target.message);
    const AiDocument document = services->workspace->document(target.path);
    if (!document.ok())
      return run->finish(false, document.error);
    const QStringList lines = document.text.split('\n');
    const int start = run->arguments["start_line"].toInt(1);
    const int end =
        qMin<int>(run->arguments["end_line"].toInt(lines.size()), lines.size());
    if (start > end)
      return run->finish(false, tr("The file has %1 lines.").arg(lines.size()));
    QString content = lines.mid(start - 1, end - start + 1).join('\n');
    constexpr int kLimit = AiToolHost::MaxOutputChars - 400;
    if (content.size() > kLimit) {
      const qsizetype cut = content.lastIndexOf('\n', kLimit);
      content.truncate(cut > 0 ? cut : kLimit);
      const int last = start + content.count('\n');
      content += tr("\n(Cut after line %1 of %2. Read on with start_line.)")
                     .arg(last)
                     .arg(lines.size());
    }
    run->finish(true, content);
  };
  return tool;
}

AiTool searchProject(const Services &services) {
  AiTool tool;
  tool.name = QStringLiteral("search_project");
  tool.description = QStringLiteral(
      "Search the text of the project's files on disk. Returns path:line and "
      "the matching line.");
  tool.risk = AiRisk::ReadOnly;
  tool.readsProject = true;
  tool.timeoutMs = 30000;
  tool.parameters = object(
      {{"query",
        QJsonObject{{"type", "string"}, {"description", "Text to find"}}},
       {"folder", path("Only search below this folder", true)},
       {"files", text("Only search files matching these globs, such as "
                      "*.cpp, *.h")},
       {"regex", QJsonObject{{"type", "boolean"},
                             {"description", "query is a regular expression"}}},
       {"case_sensitive", QJsonObject{{"type", "boolean"}}}},
      {"query"});
  tool.run = [services](AiToolRun *run) {
    const AiPathPolicy policy = services->policy();
    const auto folder =
        policy.resolveFolder(run->arguments["folder"].toString());
    if (!folder.ok())
      return run->finish(false, folder.message);
    ProjectSearch::Options options;
    options.rootPath = policy.root();
    options.scopePath = folder.path;
    options.query = run->arguments["query"].toString();
    options.mode = ProjectSearch::Mode::Contents;
    options.includes = run->arguments["files"].toString();
    options.excludes = policy.searchExcludes();
    options.regularExpression = run->arguments["regex"].toBool();
    options.caseSensitive = run->arguments["case_sensitive"].toBool();
    options.maxFileBytes = qint64(services->maxFileKb) * 1024;
    inBackground(run, [policy, options](const auto &cancelled, bool *ok) {
      const auto results = ProjectSearch::search(options, cancelled);
      if (!results.error.isEmpty()) {
        *ok = false;
        return results.error;
      }
      QStringList lines;
      QHash<QString, bool> allowed;
      for (const auto &match : results.matches) {
        auto known = allowed.constFind(match.filePath);
        if (known == allowed.constEnd())
          known = allowed.insert(
              match.filePath,
              policy.resolve(match.filePath, AiPathPolicy::Access::Read).ok());
        if (!*known)
          continue;
        if (lines.size() >= 100) {
          lines << tr("(More matches exist. Narrow the search.)");
          break;
        }
        lines << QStringLiteral("%1:%2: %3")
                     .arg(match.relativePath)
                     .arg(match.line)
                     .arg(match.preview.trimmed().left(300));
      }
      return lines.isEmpty() ? tr("No matches.") : lines.join('\n');
    });
  };
  return tool;
}

AiTool getDiagnostics(const Services &services) {
  AiTool tool;
  tool.name = QStringLiteral("get_diagnostics");
  tool.description = QStringLiteral(
      "Errors and warnings the editor currently shows for a file, or for all "
      "files when no path is given.");
  tool.risk = AiRisk::ReadOnly;
  tool.readsProject = true;
  tool.parameters = object({{"path", path("File relative to the project")}});
  tool.run = [services](AiToolRun *run) {
    const AiPathPolicy policy = services->policy();
    const QString wanted = run->arguments["path"].toString();
    const QStringList paths = wanted.isEmpty()
                                  ? services->workspace->filesWithDiagnostics()
                                  : QStringList{wanted};
    AiContextBuilder builder(*services->workspace, policy, services->maxFileKb);
    for (const QString &file : paths.mid(0, 50))
      builder.addDiagnostics(file);
    QString output;
    for (const AiContextItem &item : builder.build(1 << 20).items) {
      if (item.included)
        output += item.relative + QLatin1String(":\n") + item.text;
    }
    run->finish(true,
                output.isEmpty() ? tr("No problems are reported.") : output);
  };
  return tool;
}

AiTool getSymbols(const Services &services) {
  AiTool tool;
  tool.name = QStringLiteral("get_symbols");
  tool.description = QStringLiteral(
      "Outline of a file: classes and functions with their line numbers.");
  tool.risk = AiRisk::ReadOnly;
  tool.readsProject = true;
  tool.parameters =
      object({{"path", path("File relative to the project")}}, {"path"});
  tool.run = [services](AiToolRun *run) {
    const AiPathPolicy policy = services->policy();
    AiContextBuilder builder(*services->workspace, policy, services->maxFileKb);
    builder.addSymbols(run->arguments["path"].toString());
    const AiContextItem item = builder.build(1 << 20).items.value(0);
    run->finish(item.included, item.included ? item.text : item.reason);
  };
  return tool;
}

AiTool proposeEdit(const Services &services) {
  AiTool tool;
  tool.name = QStringLiteral("propose_edit");
  tool.description = QStringLiteral(
      "Propose changes to one or more files. The user reviews the diff, and "
      "either all files are written or none. For each file give either "
      "\"edits\", where old_text is copied exactly from the file and occurs "
      "only once, or \"content\" for a new or completely rewritten file, or "
      "\"delete\": true.");
  tool.risk = AiRisk::Write;
  tool.parameters = object(
      {{"summary", text("What the change does, in one line")},
       {"files",
        QJsonObject{
            {"type", "array"},
            {"minItems", 1},
            {"maxItems", 50},
            {"items",
             object(
                 {{"path", path("File relative to the project")},
                  {"edits",
                   QJsonObject{
                       {"type", "array"},
                       {"minItems", 1},
                       {"items", object({{"old_text", text("Text to replace")},
                                         {"new_text", text("New text")}},
                                        {"old_text", "new_text"})}}},
                  {"content", text("The whole new file")},
                  {"delete", QJsonObject{{"type", "boolean"}}}},
                 {"path"})}}}},
      {"files"});
  tool.prepare = [services](const QJsonObject &arguments, AiApproval *approval,
                            QString *error) {
    auto changes =
        AiChanges::fromJson(arguments["files"].toArray(), *services->workspace,
                            services->policy(), error);
    if (!changes)
      return false;
    changes->title = arguments["summary"].toString().simplified().left(200);
    if (changes->title.isEmpty())
      changes->title = tr("Change %1 files").arg(changes->files.size());
    approval->title = changes->title;
    approval->detail.clear();
    approval->changes = *changes;
    return true;
  };
  tool.run = [services](AiToolRun *run) {
    const AiPathPolicy policy = services->policy();
    AiTransaction transaction(*services->workspace, policy,
                              *services->checkpoints);
    const AiApplyResult result = transaction.apply(run->changes);
    if (!result.checkpointId.isEmpty() && services->applied)
      services->applied(result.checkpointId, run->changes);
    if (!result.ok)
      return run->finish(false, result.error);
    QStringList names;
    for (const AiFileChange &file : std::as_const(run->changes.files))
      names << file.relative;
    run->finish(
        true,
        tr("Applied. Changed files: %1.").arg(names.join(QLatin1String(", "))));
  };
  return tool;
}

AiTool runTests(const Services &services) {
  AiTool tool;
  tool.name = QStringLiteral("run_tests");
  tool.description = QStringLiteral(
      "Run the project's tests with its configured test runner: one test, "
      "one file, or all of them.");
  tool.risk = AiRisk::Execute;
  tool.timeoutMs = 10 * 60 * 1000;
  tool.parameters = object(
      {{"path", path("Test file")}, {"test", text("Name of a single test")}});
  const auto targetOf = [services](const QJsonObject &arguments) {
    AiTestTarget target;
    const QString relative = arguments["path"].toString();
    if (!relative.isEmpty())
      target.filePath = services->policy().root() + '/' + relative;
    target.testName = arguments["test"].toString();
    target.configuration = AiTestRunner::configurationFor(target.filePath);
    return target;
  };
  tool.prepare = [services, targetOf](const QJsonObject &arguments,
                                      AiApproval *approval, QString *error) {
    if (!services->tests) {
      *error = tr("Tests are not available.");
      return false;
    }
    const AiTestTarget target = targetOf(arguments);
    if (!target.configuration.isValid()) {
      *error = tr("No test configuration is set up for this project.");
      return false;
    }
    approval->title = tr("Run tests: %1").arg(target.describe());
    approval->detail =
        tr("Configuration: %1\nCommand: %2 %3")
            .arg(target.configuration.name, target.configuration.command,
                 target.configuration.args.join(' '));
    return true;
  };
  tool.run = [services, targetOf](AiToolRun *run) {
    QObject::connect(run, &AiToolRun::cancelled, services->tests,
                     &AiTestRunner::stop);
    QPointer<AiToolRun> guard(run);
    services->tests->run(targetOf(run->arguments), services->policy().root(),
                         [guard](const AiTestReport &report) {
                           if (guard)
                             guard->finish(report.started, report.text);
                         });
  };
  return tool;
}

AiTool runCommand(const Services &services) {
  AiTool tool;
  tool.name = QStringLiteral("run_command");
  tool.description = QStringLiteral(
      "Run a shell command in the project folder, such as a build. The user "
      "approves every command. It cannot read input.");
  tool.risk = AiRisk::Execute;
  tool.timeoutMs = 5 * 60 * 1000;
  tool.parameters =
      object({{"command", QJsonObject{{"type", "string"},
                                      {"description", "The command line"}}}},
             {"command"});
  tool.prepare = [](const QJsonObject &arguments, AiApproval *approval,
                    QString *error) {
    const QString command = arguments["command"].toString();
    if (command.trimmed().isEmpty()) {
      *error = tr("The command is empty.");
      return false;
    }
    for (const QChar ch : command) {
      // Characters that could make the shown command differ from what runs.
      if ((ch.unicode() < 32 && ch != '\n' && ch != '\t') ||
          ch.unicode() == 127 || ch.category() == QChar::Other_Format) {
        *error = tr("The command contains invisible characters.");
        return false;
      }
    }
    approval->title = tr("Run a command in the project folder");
    approval->detail = command;
    return true;
  };
  tool.run = [services](AiToolRun *run) {
    const QString root = services->policy().root();
    if (root.isEmpty())
      return run->finish(false, tr("Open a project folder first."));
    auto *process = new QProcess(run);
    process->setWorkingDirectory(root);
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setStandardInputFile(QProcess::nullDevice());
    ProcessGroup::isolate(process);
    auto output = std::make_shared<QByteArray>();
    QObject::connect(process, &QProcess::readyRead, run, [process, output]() {
      output->append(process->readAll());
      // Keep the start and the most recent part.
      constexpr qsizetype kHalf = 256 * 1024;
      if (output->size() > 4 * kHalf)
        *output = output->left(kHalf) + "\n[...]\n" + output->right(kHalf);
    });
    const auto report = [output](const QString &status) {
      return status + '\n' + QString::fromUtf8(*output);
    };
    QObject::connect(run, &AiToolRun::cancelled, process, [process]() {
      process->disconnect();
      ProcessGroup::stop(process, 300);
    });
    QObject::connect(process, &QProcess::errorOccurred, run,
                     [run, process, report](QProcess::ProcessError error) {
                       if (error == QProcess::FailedToStart)
                         run->finish(false, report(process->errorString()));
                     });
    QObject::connect(
        process, &QProcess::finished, run,
        [run, process, output, report](int code, QProcess::ExitStatus status) {
          output->append(process->readAll());
          const bool crashed = status == QProcess::CrashExit;
          run->finish(!crashed && code == 0,
                      report(crashed ? tr("The command crashed.")
                                     : tr("Exit code %1.").arg(code)));
        });
    const QString command = run->arguments["command"].toString();
#ifdef Q_OS_WIN
    process->setProgram(QStringLiteral("cmd.exe"));
    process->setNativeArguments(QStringLiteral("/D /S /C \"%1\"").arg(command));
    process->start();
#else
    process->start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), command});
#endif
  };
  return tool;
}

AiTool updatePlan(const Services &services) {
  AiTool tool;
  tool.name = QStringLiteral("update_plan");
  tool.description = QStringLiteral(
      "Show the user the steps of the task and how far they are. Send the "
      "whole list each time.");
  tool.risk = AiRisk::ReadOnly;
  tool.parameters = object(
      {{"steps",
        QJsonObject{
            {"type", "array"},
            {"maxItems", 30},
            {"items",
             object({{"step", text("What to do")},
                     {"status",
                      QJsonObject{
                          {"type", "string"},
                          {"enum", QJsonArray{"pending", "active", "done"}}}}},
                    {"step", "status"})}}}},
      {"steps"});
  tool.run = [services](AiToolRun *run) {
    if (services->planChanged)
      services->planChanged(run->arguments["steps"].toArray());
    run->finish(true, tr("Plan updated."));
  };
  return tool;
}

} // namespace

void AiBuiltinTools::add(AiToolHost &host, Services services) {
  for (const AiTool &tool :
       {listFiles(services), readFile(services), searchProject(services),
        getDiagnostics(services), getSymbols(services), proposeEdit(services),
        runTests(services), runCommand(services), updatePlan(services)})
    host.add(tool);
}
