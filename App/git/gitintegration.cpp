#include "gitintegration.h"
#include "../core/io/fileopenguard.h"
#include "../core/logging/logger.h"
#include "gitconflictresolution.h"
#include "gitworktreemap.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QPointer>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QSet>
#include <QSettings>
#include <QTemporaryFile>
#include <QTextStream>
#include <QThread>
#include <QThreadPool>
#include <QTimer>

namespace {
constexpr int GIT_FINGERPRINT_TIMEOUT_MS = 15000;
constexpr int GIT_REBASELINE_DELAY_MS = 250;
constexpr int GIT_GATED_RETRY_MS = 2000;
constexpr int GIT_FINGERPRINT_MAX_STAT_FILES = 2000;

QByteArray runFingerprintCommand(const QString &repositoryPath,
                                 const QStringList &args, bool *ok) {
  QProcess process;
  process.setWorkingDirectory(repositoryPath);

  process.start("git", QStringList{"--no-optional-locks"} + args);
  if (!process.waitForFinished(GIT_FINGERPRINT_TIMEOUT_MS)) {
    process.kill();
    process.waitForFinished();
    *ok = false;
    return QByteArray();
  }
  *ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
  return process.readAllStandardOutput();
}

struct GitProcessResult {
  QString output;
  QString error;
  int exitCode = -1;
  bool started = false;
  bool timedOut = false;
  bool succeeded() const { return started && !timedOut && exitCode == 0; }
};

QString gitSubcommand(const QStringList &args) {
  for (int i = 0; i < args.size(); ++i) {
    const QString &arg = args.at(i);
    if (arg == QLatin1String("-c") || arg == QLatin1String("-C")) {
      ++i;
      continue;
    }
    if (!arg.startsWith(QLatin1Char('-'))) {
      return arg;
    }
  }
  return QString();
}

int gitCommandTimeoutMs(const QStringList &args) {
  static const QSet<QString> quickCommands = {
      "status",       "log",           "show",
      "diff",         "rev-parse",     "rev-list",
      "for-each-ref", "blame",         "ls-files",
      "cat-file",     "merge-base",    "name-rev",
      "describe",     "shortlog",      "reflog",
      "grep",         "symbolic-ref",  "merge-tree",
      "diff-tree",    "ls-tree",       "show-ref",
      "var",          "version",       "check-ignore",
      "cherry",       "count-objects", "config",
      "branch",       "tag",           "remote",
      "worktree",     "stash",         "check-ref-format"};
  static const QSet<QString> quickSubactions = {"list", "show", "log", "-v",
                                                "get-url"};

  const QString command = gitSubcommand(args);
  if (!quickCommands.contains(command)) {
    return GIT_LONG_COMMAND_TIMEOUT_MS;
  }
  if (command == QLatin1String("stash") || command == QLatin1String("remote") ||
      command == QLatin1String("worktree")) {
    const int index = args.indexOf(command);
    const QString action = args.value(index + 1);
    if (action.isEmpty() || !quickSubactions.contains(action)) {
      return GIT_LONG_COMMAND_TIMEOUT_MS;
    }
  }
  if (command == QLatin1String("tag") && (args.contains(QLatin1String("-a")) ||
                                          args.contains(QLatin1String("-s")) ||
                                          args.contains(QLatin1String("-m")))) {
    return GIT_LONG_COMMAND_TIMEOUT_MS;
  }
  return GIT_COMMAND_TIMEOUT_MS;
}

QProcessEnvironment gitProcessEnvironment(
    const QMap<QString, QString> &extraEnv = QMap<QString, QString>()) {
  QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
  env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0"));
  // Paths come from file lists, never from typed patterns: "a[1].txt" or "*"
  // has to mean the file of that name.
  env.insert(QStringLiteral("GIT_LITERAL_PATHSPECS"), QStringLiteral("1"));
  // Some answers can only be read as text, so keep them in English.
  env.insert(QStringLiteral("LANGUAGE"), QStringLiteral("en"));
  for (auto it = extraEnv.constBegin(); it != extraEnv.constEnd(); ++it) {
    env.insert(it.key(), it.value());
  }
  return env;
}

// Closing a window would delete the objects that are waiting for git.
class CloseBlocker : public QObject {
  bool eventFilter(QObject *, QEvent *event) override {
    if (event->type() != QEvent::Close) {
      return false;
    }
    event->ignore();
    return true;
  }
};

// A remote can take minutes. Keep painting meanwhile, but take no input: the
// caller expects to come back to the state it left.
bool waitForGit(QProcess &process, const QStringList &args, int timeoutMs) {
  static const QSet<QString> networkCommands = {"push", "pull", "fetch",
                                                "clone", "submodule"};
  auto *app = QCoreApplication::instance();
  if (!app || QThread::currentThread() != app->thread() ||
      !networkCommands.contains(gitSubcommand(args))) {
    return process.waitForFinished(timeoutMs);
  }
  CloseBlocker blocker;
  app->installEventFilter(&blocker);
  QEventLoop loop;
  QObject::connect(&process, &QProcess::finished, &loop, &QEventLoop::quit);
  QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
  if (process.state() != QProcess::NotRunning) {
    loop.exec(QEventLoop::ExcludeUserInputEvents);
  }
  return process.state() == QProcess::NotRunning;
}

const QStringList commitRefsArgs{
    "for-each-ref",
    "--format=%(objectname)%00%(*objectname)%00%(refname)%00"
    "%(HEAD)",
    "refs/heads", "refs/tags", "refs/remotes"};

QMap<QString, QList<GitRefDecoration>> parseCommitRefs(const QString &output) {
  QMap<QString, QList<GitRefDecoration>> refs;
  using Kind = GitRefDecoration::Kind;
  static const QList<QPair<QString, Kind>> prefixes = {
      {"refs/heads/", Kind::LocalBranch},
      {"refs/remotes/", Kind::RemoteBranch},
      {"refs/tags/", Kind::Tag}};
  for (const QString &line : output.split('\n', Qt::SkipEmptyParts)) {
    const QStringList parts = line.split(QChar('\0'));
    if (parts.size() < 4) {
      continue;
    }
    const QString hash = parts[1].isEmpty() ? parts[0] : parts[1];
    for (const auto &[prefix, kind] : prefixes) {
      if (hash.isEmpty() || parts[2].size() <= prefix.size() ||
          !parts[2].startsWith(prefix)) {
        continue;
      }
      GitRefDecoration decoration;
      decoration.kind = kind;
      decoration.name = parts[2].mid(prefix.size());
      decoration.isHead = parts[3] == QLatin1String("*");
      refs[hash].append(decoration);
    }
  }
  return refs;
}

GitProcessResult
runGitProcess(const QString &workingDirectory, const QStringList &args,
              const QMap<QString, QString> &extraEnv = QMap<QString, QString>(),
              const QByteArray *input = nullptr, int timeoutMs = -1) {
  GitProcessResult result;
  if (timeoutMs < 0) {
    timeoutMs = gitCommandTimeoutMs(args);
  }

  QProcess process;
  process.setWorkingDirectory(workingDirectory);
  process.setProcessEnvironment(gitProcessEnvironment(extraEnv));
  // Without this, git prints "\303\251.txt" for é.txt.
  process.start("git", QStringList{"-c", "core.quotePath=false"} + args);
  if (!process.waitForStarted(GIT_COMMAND_TIMEOUT_MS)) {
    LOG_WARNING("Git command failed to start: git " + args.join(" "));
    result.error = QStringLiteral("Could not start git");
    return result;
  }
  result.started = true;

  if (input) {
    process.write(*input);
  }
  process.closeWriteChannel();

  if (!waitForGit(process, args, timeoutMs)) {
    LOG_WARNING("Git command timed out: git " + args.join(" "));
    process.kill();
    process.waitForFinished(1000);
    result.timedOut = true;
    result.output = QString::fromUtf8(process.readAllStandardOutput());
    result.error =
        QStringLiteral("git %1 did not finish within %2 seconds and was "
                       "stopped")
            .arg(gitSubcommand(args))
            .arg(timeoutMs / 1000);
    return result;
  }

  result.output = QString::fromUtf8(process.readAllStandardOutput());
  result.error = QString::fromUtf8(process.readAllStandardError());
  result.exitCode =
      process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
  if (result.exitCode != 0) {
    LOG_DEBUG("Git command failed: git " + args.join(" ") + " - " +
              result.error);
  }
  return result;
}

// Options that keep a diff readable and appliable whatever the user configured.
QStringList patchDiffArgs(const QStringList &args) {
  return QStringList{QStringLiteral("diff"),
                     QStringLiteral("--no-color"),
                     QStringLiteral("--no-ext-diff"),
                     QStringLiteral("-U3"),
                     QStringLiteral("--src-prefix=a/"),
                     QStringLiteral("--dst-prefix=b/")} +
         args;
}

QString trimTrailingWhitespace(QString output) {
  int end = output.size();
  while (end > 0) {
    QChar ch = output[end - 1];
    if (ch == '\n' || ch == '\r' || ch == ' ')
      --end;
    else
      break;
  }
  output.truncate(end);
  return output;
}

QList<GitCommitInfo> parseCommitLogRecords(const QString &output) {
  QList<GitCommitInfo> result;

  if (output.isEmpty()) {
    return result;
  }

  const QStringList commits = output.split('\n', Qt::SkipEmptyParts);
  result.reserve(commits.size());

  for (const QString &line : commits) {
    QStringList parts = line.split(QChar('\0'));
    if (parts.size() < 7) {
      continue;
    }

    GitCommitInfo info;
    info.hash = parts[0];
    info.shortHash = parts[1];
    info.author = parts[2];
    info.authorEmail = parts[3];
    info.date = parts[4];
    info.relativeDate = parts[5];
    info.subject = parts[6];

    if (parts.size() > 7) {
      info.parents = parts[7].split(' ', Qt::SkipEmptyParts);
    }

    result.append(info);
  }

  return result;
}

QStringList commitLogPageArgs(int skip, int limit) {
  const QString format = "%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s%x00%P";
  return {"log", "--topo-order", QString("--skip=%1").arg(skip),
          QString("--max-count=%1").arg(limit),
          QString("--pretty=format:%1").arg(format)};
}

QStringList logPageArgs(const GitLogOptions &options, int skip, int limit) {
  QStringList args = commitLogPageArgs(skip, limit);

  if (options.firstParentOnly) {
    args << "--first-parent";
  }
  if (options.allRefs && options.revisionRange.isEmpty()) {
    args << "--all";
  }
  if (!options.revisionRange.isEmpty()) {
    args << options.revisionRange;
  }
  if (!options.pathFilter.isEmpty()) {
    args << "--" << options.pathFilter;
  }
  return args;
}

struct GitAsyncRecord {
  QStringList args;
  GitProcessResult result;
};

QString shellQuote(const QString &value) {
  QString quoted = value;
  quoted.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
  return QLatin1Char('\'') + quoted + QLatin1Char('\'');
}
} // namespace

GitIntegration::GitIntegration(QObject *parent)
    : QObject(parent), m_autoRefreshTimer(new QTimer(this)),
      m_rebaselineTimer(new QTimer(this)) {
  m_autoRefreshTimer->setInterval(GIT_AUTO_REFRESH_INTERVAL_MS);
  connect(m_autoRefreshTimer, &QTimer::timeout, this,
          &GitIntegration::checkForExternalChanges);

  m_rebaselineTimer->setSingleShot(true);
  m_rebaselineTimer->setInterval(GIT_REBASELINE_DELAY_MS);
  connect(m_rebaselineTimer, &QTimer::timeout, this,
          [this]() { startFingerprintCheck(false); });
  connect(this, &GitIntegration::statusChanged, this, [this]() {
    if (m_announcingExternalChange || !m_isValid) {
      return;
    }
    ++m_fingerprintGeneration;
    m_rebaselineTimer->start();
  });
}

GitIntegration::~GitIntegration() = default;

bool GitIntegration::setRepositoryPath(const QString &path) {
  QString repoRoot = findRepositoryRoot(path);

  if (repoRoot != m_repositoryPath || !m_isValid) {
    ++m_fingerprintGeneration;
    m_repositoryFingerprint.clear();
    m_knownConflicts.clear();
  }

  if (repoRoot.isEmpty()) {
    m_isValid = false;
    m_repositoryPath.clear();
    m_currentBranch.clear();
    m_autoRefreshTimer->stop();
    LOG_DEBUG("No git repository found at: " + path);
    return false;
  }

  m_repositoryPath = repoRoot;
  m_isValid = true;
  updateCurrentBranch();
  if (m_autoRefreshTimer->interval() > 0 && !m_autoRefreshTimer->isActive()) {
    m_autoRefreshTimer->start();
  }
  if (m_repositoryFingerprint.isEmpty()) {
    startFingerprintCheck(false);
  }

  hideProjectMetadata();
  QTimer::singleShot(3000, this, [this]() { hideProjectMetadata(); });

  LOG_INFO("Git repository found at: " + m_repositoryPath);
  return true;
}

void GitIntegration::hideProjectMetadata() {
  if (!m_isValid || m_repositoryPath.isEmpty()) {
    return;
  }
  const QString metadataDir = m_repositoryPath + QStringLiteral("/.lightpad");
  const QString gitDir = m_repositoryPath + QStringLiteral("/.git");
  if (!QFileInfo(metadataDir).isDir() || !QFileInfo(gitDir).isDir()) {
    return;
  }

  QDir().mkpath(gitDir + QStringLiteral("/info"));
  QFile exclude(gitDir + QStringLiteral("/info/exclude"));
  const QByteArray entry = ".lightpad/";
  if (exclude.exists() && exclude.open(QIODevice::ReadOnly)) {
    const QList<QByteArray> lines = exclude.readAll().split('\n');
    exclude.close();
    for (const QByteArray &line : lines) {
      const QByteArray trimmed = line.trimmed();
      if (trimmed == entry || trimmed == ".lightpad" ||
          trimmed == "/.lightpad/" || trimmed == "/.lightpad") {
        return;
      }
    }
  }
  if (!exclude.open(QIODevice::WriteOnly | QIODevice::Append)) {
    return;
  }
  if (exclude.size() > 0) {
    exclude.write("\n");
  }
  exclude.write("# Lightpad project metadata\n" + entry + "\n");
}

QString GitIntegration::repositoryPath() const { return m_repositoryPath; }

bool GitIntegration::isValidRepository() const { return m_isValid; }

QString GitIntegration::currentBranch() const { return m_currentBranch; }

QString GitIntegration::findRepositoryRoot(const QString &path) const {
  QDir dir(path);
  const QFileInfo info(path);
  if (info.isFile()) {
    dir = info.dir();
  }
  if (!dir.exists())
    return QString();

  const auto decodedPath = [](QString output) {
    if (output.endsWith('\n'))
      output.chop(1);
    return QDir::cleanPath(output);
  };
  const auto root =
      runGitProcess(dir.absolutePath(), {"rev-parse", "--show-toplevel"});
  if (root.succeeded())
    return decodedPath(root.output);
  const auto bare =
      runGitProcess(dir.absolutePath(), {"rev-parse", "--is-bare-repository"});
  if (bare.succeeded() && bare.output.trimmed() == "true") {
    const auto gitDir =
        runGitProcess(dir.absolutePath(), {"rev-parse", "--absolute-git-dir"});
    if (gitDir.succeeded())
      return decodedPath(gitDir.output);
  }
  return QString();
}

QString GitIntegration::executeGitCommand(const QStringList &args,
                                          bool *success) const {
  return trimTrailingWhitespace(executeGitCommandRaw(args, success));
}

QString GitIntegration::executeGitCommandRaw(const QStringList &args,
                                             bool *success) const {
  if (!m_isValid && !args.contains("rev-parse")) {
    if (success)
      *success = false;
    return QString();
  }

  const QString workingDirectory =
      m_repositoryPath.isEmpty() ? QDir::currentPath() : m_repositoryPath;
  const GitProcessResult result = runGitProcess(workingDirectory, args);

  if (success) {
    *success = result.succeeded();
  }
  if (!result.started) {
    return QString();
  }

  recordCommand(args, workingDirectory, result.output, result.error,
                result.exitCode);
  if (result.timedOut) {
    return QString();
  }
  return result.output;
}

QString GitIntegration::executeWordDiff(const QStringList &args) const {
  if (!m_isValid) {
    return QString();
  }

  bool success = false;
  QString output = executeGitCommand(args, &success);
  if (success) {
    return output;
  }
  return QString();
}

void GitIntegration::updateCurrentBranch() {
  bool success;
  QString branch =
      executeGitCommand({"rev-parse", "--abbrev-ref", "HEAD"}, &success);

  if (success) {
    if (m_currentBranch != branch) {
      m_currentBranch = branch;
      emit branchChanged(m_currentBranch);
    }
  }
}

QList<GitFileInfo> GitIntegration::getStatus() const {
  bool success;
  QString output =
      executeGitCommand({"status", "--porcelain", "-z", "-uall"}, &success);

  if (!success) {
    return QList<GitFileInfo>();
  }

  return parseStatusOutput(output);
}

GitFileInfo GitIntegration::getFileStatus(const QString &filePath) const {
  GitFileInfo info;
  info.filePath = filePath;
  info.indexStatus = GitFileStatus::Clean;
  info.workTreeStatus = GitFileStatus::Clean;

  if (!m_isValid) {
    return info;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;
  QString output = executeGitCommand(
      {"status", "--porcelain", "-z", "-uall", "--", relativePath}, &success);

  if (!success || output.isEmpty()) {
    return info;
  }

  QList<GitFileInfo> parsed = parseStatusOutput(output);
  if (!parsed.isEmpty()) {
    return parsed.first();
  }

  return info;
}

QList<GitFileInfo>
GitIntegration::parseStatusOutput(const QString &output) const {
  QList<GitFileInfo> result;

  if (output.isEmpty()) {
    return result;
  }

  const QStringList records = output.split(QChar('\0'), Qt::SkipEmptyParts);

  for (int i = 0; i < records.size(); ++i) {
    const QString &record = records.at(i);
    if (record.length() < 4) {
      continue;
    }

    GitFileInfo info;

    QChar indexChar = record[0];
    QChar workTreeChar = record[1];
    info.filePath = record.mid(3);

    const auto hasSource = [](QChar c) { return c == 'R' || c == 'C'; };
    if ((hasSource(indexChar) || hasSource(workTreeChar)) &&
        i + 1 < records.size()) {
      info.originalPath = records.at(++i);
    }

    info.indexStatus = parseStatusChar(indexChar);
    info.workTreeStatus = parseStatusChar(workTreeChar);

    result.append(info);
  }

  return result;
}

GitFileStatus GitIntegration::parseStatusChar(QChar c) const {
  switch (c.toLatin1()) {
  case ' ':
    return GitFileStatus::Clean;
  case 'M':
    return GitFileStatus::Modified;
  case 'A':
    return GitFileStatus::Added;
  case 'D':
    return GitFileStatus::Deleted;
  case 'R':
    return GitFileStatus::Renamed;
  case 'C':
    return GitFileStatus::Copied;
  case 'U':
    return GitFileStatus::Unmerged;
  case '?':
    return GitFileStatus::Untracked;
  case '!':
    return GitFileStatus::Ignored;
  default:
    return GitFileStatus::Clean;
  }
}

QList<GitDiffLineInfo>
GitIntegration::getDiffLines(const QString &filePath) const {
  QList<GitDiffLineInfo> result;

  if (!m_isValid) {
    return result;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;

  QString output =
      executeGitCommand({"diff", "-U0", "--", relativePath}, &success);

  if (output.isEmpty()) {

    output = executeGitCommand({"diff", "-U0", "--cached", "--", relativePath},
                               &success);
    if (output.isEmpty()) {
      return result;
    }
  }

  QRegularExpression hunkHeader(
      R"(@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@)");
  QStringList lines = output.split('\n');

  int currentNewLine = 0;
  bool inHunk = false;

  for (const QString &line : lines) {
    QRegularExpressionMatch match = hunkHeader.match(line);
    if (match.hasMatch()) {
      currentNewLine = match.captured(3).toInt();
      int oldCount =
          match.captured(2).isEmpty() ? 1 : match.captured(2).toInt();
      int newCount =
          match.captured(4).isEmpty() ? 1 : match.captured(4).toInt();

      if (oldCount == 0 && newCount > 0) {
        for (int i = 0; i < newCount; ++i) {
          GitDiffLineInfo info;
          info.lineNumber = currentNewLine + i;
          info.type = GitDiffLineInfo::Type::Added;
          result.append(info);
        }
      } else if (newCount == 0 && oldCount > 0) {

        GitDiffLineInfo info;
        info.lineNumber = currentNewLine > 0 ? currentNewLine : 1;
        info.type = GitDiffLineInfo::Type::Deleted;
        result.append(info);
      }

      inHunk = true;
      continue;
    }

    if (inHunk && !line.isEmpty()) {
      if (line[0] == '+') {

        bool alreadyMarked = false;
        for (const auto &existing : result) {
          if (existing.lineNumber == currentNewLine) {
            alreadyMarked = true;
            break;
          }
        }
        if (!alreadyMarked) {
          GitDiffLineInfo info;
          info.lineNumber = currentNewLine;
          info.type = GitDiffLineInfo::Type::Modified;
          result.append(info);
        }
        currentNewLine++;
      } else if (line[0] == '-') {

      } else if (line[0] != '\\') {

        currentNewLine++;
      }
    }
  }

  return result;
}

QList<GitBranchInfo> GitIntegration::getBranches() const {
  QList<GitBranchInfo> result;

  if (!m_isValid) {
    return result;
  }

  bool success;
  QString output = executeGitCommand(
      {"for-each-ref",
       "--format=%(refname)%00%(HEAD)%00%(upstream:short)%00%(symref)",
       "refs/heads", "refs/remotes"},
      &success);

  if (!success) {
    return result;
  }

  const QStringList lines = output.split('\n', Qt::SkipEmptyParts);

  for (const QString &line : lines) {
    const QStringList parts = line.split(QChar('\0'));
    const QString refname = parts.value(0);
    if (!parts.value(3).isEmpty()) {
      continue;
    }

    GitBranchInfo info;
    if (refname.startsWith("refs/heads/")) {
      info.name = refname.mid(11);
      info.isRemote = false;
    } else if (refname.startsWith("refs/remotes/")) {
      info.name = refname.mid(13);
      info.isRemote = true;
    } else {
      continue;
    }
    if (info.name.isEmpty()) {
      continue;
    }

    info.isCurrent = !info.isRemote && parts.value(1) == "*";
    info.trackingBranch = parts.value(2);
    info.aheadCount = 0;
    info.behindCount = 0;

    result.append(info);
  }

  return result;
}

bool GitIntegration::stageFile(const QString &filePath) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;
  executeGitCommand({"add", "--", relativePath}, &success);

  if (success) {
    emit operationCompleted("File staged: " + relativePath);
    emit statusChanged();
  } else {
    reportFailure("Failed to stage file: " + relativePath);
  }

  return success;
}

bool GitIntegration::stageAll() {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  executeGitCommand({"add", "-A"}, &success);

  if (success) {
    emit operationCompleted("All changes staged");
    emit statusChanged();
  } else {
    reportFailure("Failed to stage all changes");
  }

  return success;
}

QString GitIntegration::repositoryRelativePath(const QString &filePath) const {
  const QString root = m_repositoryPath + QLatin1Char('/');
  return filePath.startsWith(root) ? filePath.mid(root.size()) : filePath;
}

bool GitIntegration::unstageFile(const QString &filePath) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  QStringList paths{relativePath};
  // Half of a staged rename is the deletion of the old name. Left behind, it
  // would be committed on its own.
  const QStringList renames =
      executeGitCommand(
          {"diff", "--cached", "--name-status", "-z", "-M", "--diff-filter=R"},
          nullptr)
          .split(QChar('\0'));
  for (int i = 0; i + 2 < renames.size(); i += 3) {
    if (renames.at(i + 2) == relativePath) {
      paths << renames.at(i + 1);
    }
  }

  bool success;
  executeGitCommand(QStringList{"reset", "--quiet", "--"} + paths, &success);

  if (success) {
    emit operationCompleted("File unstaged: " + relativePath);
    emit statusChanged();
  } else {
    reportFailure("Failed to unstage file: " + relativePath);
  }

  return success;
}

bool GitIntegration::commit(const QString &message) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (message.isEmpty()) {
    emit errorOccurred("Commit message cannot be empty");
    return false;
  }

  bool success;
  executeGitCommand({"commit", "-m", message}, &success);

  if (success) {
    emit operationCompleted("Changes committed");
    emit statusChanged();
  } else {
    reportFailure("Failed to commit changes");
  }

  return success;
}

bool GitIntegration::commitAmend(const QString &message) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  if (message.isEmpty()) {
    executeGitCommand({"commit", "--amend", "--no-edit"}, &success);
  } else {
    executeGitCommand({"commit", "--amend", "-m", message}, &success);
  }

  if (success) {
    emit operationCompleted("Last commit amended");
    emit statusChanged();
  } else {
    reportFailure("Failed to amend commit");
  }

  return success;
}

bool GitIntegration::checkoutBranch(const QString &branchName) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  executeGitCommand({"checkout", branchName, "--"}, &success);

  if (success) {
    updateCurrentBranch();
    emit operationCompleted("Switched to branch: " + branchName);
    emit statusChanged();
  } else {
    reportFailure("Failed to checkout branch: " + branchName);
  }

  return success;
}

bool GitIntegration::checkoutCommit(const QString &commitHash) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (commitHash.isEmpty()) {
    emit errorOccurred("Commit hash cannot be empty");
    return false;
  }

  bool success;
  executeGitCommand({"checkout", commitHash, "--"}, &success);

  if (success) {
    updateCurrentBranch();
    emit operationCompleted("Checked out commit: " + commitHash.left(7));
    emit statusChanged();
  } else {
    reportFailure("Failed to checkout commit: " + commitHash.left(7));
  }

  return success;
}

bool GitIntegration::createBranch(const QString &branchName, bool checkout) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;

  if (checkout) {
    executeGitCommand({"checkout", "-b", branchName}, &success);
  } else {
    executeGitCommand({"branch", branchName}, &success);
  }

  if (success) {
    if (checkout) {
      updateCurrentBranch();
    }
    emit operationCompleted("Branch created: " + branchName);
    emit statusChanged();
  } else {
    reportFailure("Failed to create branch: " + branchName);
  }

  return success;
}

bool GitIntegration::createBranchFromCommit(const QString &branchName,
                                            const QString &commitHash,
                                            bool checkout) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (branchName.isEmpty() || commitHash.isEmpty()) {
    emit errorOccurred("Branch name or commit hash cannot be empty");
    return false;
  }

  bool success;
  QStringList args =
      checkout ? QStringList({"checkout", "-b", branchName, commitHash, "--"})
               : QStringList({"branch", branchName, commitHash});
  executeGitCommand(args, &success);

  if (success) {
    if (checkout) {
      updateCurrentBranch();
    }
    emit operationCompleted("Branch created: " + branchName);
    emit statusChanged();
  } else {
    reportFailure("Failed to create branch: " + branchName);
  }

  return success;
}

bool GitIntegration::deleteBranch(const QString &branchName, bool force) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  QStringList args = {"branch", force ? "-D" : "-d", branchName};
  executeGitCommand(args, &success);

  if (success) {
    emit operationCompleted("Branch deleted: " + branchName);
    emit statusChanged();
  } else {
    reportFailure("Failed to delete branch: " + branchName);
  }

  return success;
}

QString GitIntegration::getFileDiff(const QString &filePath,
                                    bool staged) const {
  if (!m_isValid) {
    return QString();
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;
  if (staged) {
    return executeGitCommandRaw(patchDiffArgs({"--cached", "--", relativePath}),
                                &success);
  }

  QString diff =
      executeGitCommandRaw(patchDiffArgs({"--", relativePath}), &success);
  if (!diff.isEmpty()) {
    return diff;
  }

  GitFileInfo status = getFileStatus(filePath);
  if (status.workTreeStatus == GitFileStatus::Untracked ||
      status.indexStatus == GitFileStatus::Untracked) {
    const QString nullDevice =
#ifdef Q_OS_WIN
        "NUL";
#else
        "/dev/null";
#endif
    return executeGitCommandRaw(
        patchDiffArgs({"--no-index", "--", nullDevice, relativePath}),
        &success);
  }

  return diff;
}

bool GitIntegration::discardChanges(const QString &filePath) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;
  executeGitCommand({"checkout", "--", relativePath}, &success);

  if (success) {
    emit operationCompleted("Changes discarded: " + relativePath);
    emit statusChanged();
  } else {
    reportFailure("Failed to discard changes: " + relativePath);
  }

  return success;
}

bool GitIntegration::restoreFileFromHead(const QString &filePath) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;
  executeGitCommand({"checkout", "HEAD", "--", relativePath}, &success);

  if (success) {
    emit operationCompleted("Restored from HEAD: " + relativePath);
    emit statusChanged();
  } else {
    reportFailure("Failed to restore from HEAD: " + relativePath);
  }

  return success;
}

bool GitIntegration::discardAllChanges() {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  executeGitCommand({"checkout", "--", "."}, &success);

  if (success) {

    executeGitCommand({"clean", "-fd"}, &success);
    emit operationCompleted("All changes discarded");
    emit statusChanged();
  } else {
    reportFailure("Failed to discard all changes");
  }

  return success;
}

QList<GitCommitInfo> GitIntegration::getCommitLog(int maxCount,
                                                  const QString &branch) const {
  if (!m_isValid) {
    return {};
  }

  QString format = "%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s%x00%P";

  QStringList args = {"log", QString("--max-count=%1").arg(maxCount),
                      QString("--pretty=format:%1").arg(format)};

  if (!branch.isEmpty()) {
    args.append(branch);
  }

  bool success;
  QString output = executeGitCommand(args, &success);

  if (!success || output.isEmpty()) {
    return {};
  }

  return parseCommitLogOutput(output);
}

QList<GitCommitInfo>
GitIntegration::parseCommitLogOutput(const QString &output) const {
  return parseCommitLogRecords(output);
}

QList<GitCommitInfo> GitIntegration::getCommitLogPage(const QString &branch,
                                                      int skip,
                                                      int limit) const {
  if (!m_isValid || limit <= 0 || skip < 0) {
    return {};
  }

  const QString format = "%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s%x00%P";

  QStringList args = {"log", "--date-order", QString("--skip=%1").arg(skip),
                      QString("--max-count=%1").arg(limit),
                      QString("--pretty=format:%1").arg(format)};

  if (!branch.isEmpty()) {
    args.append(branch);
  }

  bool success;
  const QString output = executeGitCommand(args, &success);

  if (!success) {
    return {};
  }

  return parseCommitLogOutput(output);
}

QMap<QString, QList<GitRefDecoration>>
GitIntegration::getCommitRefsMap() const {
  bool success = false;
  const QString output =
      m_isValid ? executeGitCommand(commitRefsArgs, &success) : QString();
  return success ? parseCommitRefs(output)
                 : QMap<QString, QList<GitRefDecoration>>();
}

void GitIntegration::getCommitLogPageAsync(
    const QString &branch, int skip, int limit,
    const std::function<void(QList<GitCommitInfo>)> &callback) {

  QPointer<GitIntegration> self(this);
  const QString repoPath = m_repositoryPath;

  QThreadPool::globalInstance()->start([self, repoPath, branch, skip, limit,
                                        callback]() {
    QList<GitCommitInfo> page;
    QList<GitAsyncRecord> records;

    if (!repoPath.isEmpty() && limit > 0 && skip >= 0) {
      QStringList args = commitLogPageArgs(skip, limit);
      if (!branch.isEmpty()) {
        args.append(branch);
      }

      const GitProcessResult result = runGitProcess(repoPath, args);
      records.append(GitAsyncRecord{args, result});
      if (result.succeeded()) {
        page = parseCommitLogRecords(result.output);
      }
    }

    QMetaObject::invokeMethod(
        QCoreApplication::instance(),
        [self, callback, page, records, repoPath]() {
          if (!self) {
            return;
          }
          for (const GitAsyncRecord &record : records) {
            self->recordCommand(record.args, repoPath, record.result.output,
                                record.result.error, record.result.exitCode);
          }
          if (callback) {
            callback(page);
          }
        },
        Qt::QueuedConnection);
  });
}

void GitIntegration::getCommitRefsMapAsync(
    const std::function<void(QMap<QString, QList<GitRefDecoration>>)>
        &callback) {

  QPointer<GitIntegration> self(this);
  const QString repoPath = m_repositoryPath;

  QThreadPool::globalInstance()->start([self, repoPath, callback]() {
    QMap<QString, QList<GitRefDecoration>> refs;
    QList<GitAsyncRecord> records;

    if (!repoPath.isEmpty()) {
      const GitProcessResult result = runGitProcess(repoPath, commitRefsArgs);
      records.append(GitAsyncRecord{commitRefsArgs, result});
      if (result.succeeded()) {
        refs = parseCommitRefs(result.output);
      }
    }

    QMetaObject::invokeMethod(
        QCoreApplication::instance(),
        [self, callback, refs, records, repoPath]() {
          if (!self) {
            return;
          }
          for (const GitAsyncRecord &record : records) {
            self->recordCommand(record.args, repoPath, record.result.output,
                                record.result.error, record.result.exitCode);
          }
          if (callback) {
            callback(refs);
          }
        },
        Qt::QueuedConnection);
  });
}

GitCommitInfo
GitIntegration::getCommitDetails(const QString &commitHash) const {
  GitCommitInfo info;

  if (!m_isValid || commitHash.isEmpty()) {
    return info;
  }

  QString format = "%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s%x00%P%x00%b";

  bool success;
  QString output = executeGitCommand(
      {"show", "-s", QString("--pretty=format:%1").arg(format), commitHash},
      &success);

  if (!success || output.isEmpty()) {
    return info;
  }

  QStringList parts = output.split(QChar('\0'));
  if (parts.size() < 7) {
    return info;
  }

  info.hash = parts[0];
  info.shortHash = parts[1];
  info.author = parts[2];
  info.authorEmail = parts[3];
  info.date = parts[4];
  info.relativeDate = parts[5];
  info.subject = parts[6];

  if (parts.size() > 7) {
    info.parents = parts[7].split(' ', Qt::SkipEmptyParts);
  }

  if (parts.size() > 8) {
    info.body = parts[8].trimmed();
  }

  return info;
}

QString GitIntegration::getCommitDiff(const QString &commitHash) const {
  if (!m_isValid || commitHash.isEmpty()) {
    return QString();
  }

  bool success;
  QString diff =
      executeGitCommand({"show", "--diff-merges=first-parent", "--no-ext-diff",
                         "--no-textconv", "--pretty=format:", commitHash, "--"},
                        &success);

  return success ? diff : QString();
}

QString GitIntegration::getCommitAuthor(const QString &commitHash) const {
  if (!m_isValid || commitHash.isEmpty()) {
    return QString();
  }

  bool success;
  QString author = executeGitCommand(
      {"show", "-s", "--format=%an <%ae>", commitHash}, &success);

  return success ? author.trimmed() : QString();
}

QString GitIntegration::getCommitDate(const QString &commitHash) const {
  if (!m_isValid || commitHash.isEmpty()) {
    return QString();
  }

  bool success;
  QString date =
      executeGitCommand({"show", "-s", "--format=%ci", commitHash}, &success);

  return success ? date.trimmed() : QString();
}

QString GitIntegration::getCommitMessage(const QString &commitHash) const {
  if (!m_isValid || commitHash.isEmpty()) {
    return QString();
  }

  bool success;
  QString message =
      executeGitCommand({"show", "-s", "--format=%B", commitHash}, &success);

  return success ? message.trimmed() : QString();
}

QList<GitBlameLineInfo>
GitIntegration::getBlameInfo(const QString &filePath) const {
  QList<GitBlameLineInfo> result;

  if (!m_isValid) {
    return result;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;
  QString output = executeGitCommand(
      {"blame", "--line-porcelain", "--", relativePath}, &success);

  if (success && !output.isEmpty()) {
    QStringList lines = output.split('\n');
    GitBlameLineInfo current;
    bool hasCurrent = false;
    QRegularExpression headerPattern(
        R"(^([0-9a-f]{7,64})\s+\d+\s+(\d+)(?:\s+\d+)?)");

    for (const QString &line : lines) {
      if (line.startsWith('\t')) {
        if (hasCurrent) {
          result.append(current);
          hasCurrent = false;
        }
        continue;
      }

      QRegularExpressionMatch headerMatch = headerPattern.match(line);
      if (headerMatch.hasMatch()) {
        current = GitBlameLineInfo();
        current.shortHash = headerMatch.captured(1).left(7);
        current.commitHash = headerMatch.captured(1);
        current.lineNumber = headerMatch.captured(2).toInt();
        hasCurrent = true;
        continue;
      }

      if (!hasCurrent) {
        continue;
      }

      if (line.startsWith("author ")) {
        current.author = line.mid(QString("author ").size());
        continue;
      }

      if (line.startsWith("author-mail ")) {
        current.authorEmail =
            line.mid(QString("author-mail ").size()).remove('<').remove('>');
        continue;
      }

      if (line.startsWith("author-time ")) {
        qint64 timestamp =
            line.mid(QString("author-time ").size()).toLongLong();
        QDateTime dt = QDateTime::fromSecsSinceEpoch(timestamp);
        current.date = dt.toString(Qt::ISODate);
        qint64 secsAgo =
            QDateTime::currentDateTime().toSecsSinceEpoch() - timestamp;
        auto ago = [](qint64 n, const char *unit) {
          return QString("%1 %2%3 ago").arg(n).arg(unit).arg(n == 1 ? "" : "s");
        };
        if (secsAgo < 60)
          current.relativeDate = "just now";
        else if (secsAgo < 3600)
          current.relativeDate = ago(secsAgo / 60, "minute");
        else if (secsAgo < 86400)
          current.relativeDate = ago(secsAgo / 3600, "hour");
        else if (secsAgo < 2592000)
          current.relativeDate = ago(secsAgo / 86400, "day");
        else if (secsAgo < 31536000)
          current.relativeDate = ago(secsAgo / 2592000, "month");
        else
          current.relativeDate = ago(secsAgo / 31536000, "year");
        continue;
      }

      if (line.startsWith("summary ")) {
        current.summary = line.mid(QString("summary ").size());
        continue;
      }
    }

    if (!result.isEmpty()) {
      return result;
    }
  }

  output = executeGitCommand({"blame", "--long", "--root", "--", relativePath},
                             &success);
  if (!success || output.isEmpty()) {
    return result;
  }

  QStringList blameLines = output.split('\n', Qt::SkipEmptyParts);
  int lineIndex = 1;
  QRegularExpression blamePattern(
      R"(^([0-9a-f]{7,64})\s+\((.+?)\s+(\d{4}-\d{2}-\d{2})\s+.+?\)\s(.*)$)");

  for (const QString &blameLine : blameLines) {
    QRegularExpressionMatch match = blamePattern.match(blameLine);
    if (!match.hasMatch()) {
      lineIndex++;
      continue;
    }

    GitBlameLineInfo info;
    info.lineNumber = lineIndex++;
    info.shortHash = match.captured(1).left(7);
    info.commitHash = match.captured(1);
    info.author = match.captured(2).trimmed();
    info.relativeDate = match.captured(3);
    info.summary = match.captured(4).trimmed();
    result.append(info);
  }

  return result;
}

QString GitIntegration::summarizeBlame(const QList<GitBlameLineInfo> &lines) {
  QStringList authors;
  QString latestAge;
  qint64 latest = 0;
  for (const GitBlameLineInfo &line : lines) {
    // Uncommitted lines are blamed on a hash of zeros.
    if (line.commitHash.count(QLatin1Char('0')) == line.commitHash.size()) {
      continue;
    }
    if (!authors.contains(line.author)) {
      authors.append(line.author);
    }
    // The fallback blame format only has a yyyy-MM-dd date in relativeDate.
    const QString date = line.date.isEmpty() ? line.relativeDate : line.date;
    const qint64 time =
        QDateTime::fromString(date, Qt::ISODate).toSecsSinceEpoch();
    if (latestAge.isEmpty() || time > latest) {
      latest = time;
      latestAge = line.relativeDate;
    }
  }
  if (authors.isEmpty()) {
    return {};
  }
  authors.sort(Qt::CaseInsensitive);
  const QString names =
      authors.size() <= 3
          ? authors.join(QStringLiteral(", "))
          : authors.mid(0, 2).join(QStringLiteral(", ")) + ", ...";
  return QStringLiteral("%1 author%2 (%3) | %4")
      .arg(authors.size())
      .arg(authors.size() > 1 ? QStringLiteral("s") : QString())
      .arg(names, latestAge);
}

void GitIntegration::refresh() {
  if (!m_isValid) {
    return;
  }

  updateCurrentBranch();
  emit statusChanged();
}

GitDiffHunk GitIntegration::getDiffHunkAtLine(const QString &filePath,
                                              int lineNumber) const {
  GitDiffHunk result;
  if (!m_isValid) {
    return result;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;
  QString output =
      executeGitCommandRaw({"diff", "-U3", "--", relativePath}, &success);
  if (output.isEmpty()) {
    output = executeGitCommandRaw(
        {"diff", "-U3", "--cached", "--", relativePath}, &success);
  }
  if (output.isEmpty()) {
    return result;
  }

  QRegularExpression hunkHeader(R"(@@ -\d+(?:,\d+)? \+(\d+)(?:,(\d+))? @@.*)");
  QStringList lines = output.split('\n');
  if (!lines.isEmpty() && lines.last().isEmpty()) {
    lines.removeLast();
  }

  int i = 0;
  while (i < lines.size()) {
    QRegularExpressionMatch match = hunkHeader.match(lines[i]);
    if (!match.hasMatch()) {
      ++i;
      continue;
    }

    int hunkStart = match.captured(1).toInt();
    int hunkCount = match.captured(2).isEmpty() ? 1 : match.captured(2).toInt();
    QString header = lines[i];
    QStringList hunkLines;
    ++i;

    while (i < lines.size() && !lines[i].startsWith("@@") &&
           !lines[i].startsWith("diff ")) {
      hunkLines.append(lines[i++]);
    }

    if (lineNumber >= hunkStart && lineNumber < hunkStart + hunkCount) {
      result.startLine = hunkStart;
      result.lineCount = hunkCount;
      result.header = header;
      result.lines = hunkLines;
      return result;
    }
  }

  return result;
}

QList<GitCommitFileStat>
GitIntegration::getCommitFileStats(const QString &commitHash) const {
  QList<GitCommitFileStat> result;
  if (!m_isValid || commitHash.isEmpty()) {
    return result;
  }

  bool success;
  QString output =
      executeGitCommand({"show", "--diff-merges=first-parent", "--numstat",
                         "-z", "--pretty=format:", commitHash, "--"},
                        &success);
  if (!success || output.isEmpty()) {
    return result;
  }

  const QStringList records = output.split(QChar('\0'));
  for (int i = 0; i < records.size(); ++i) {
    QString record = records.at(i);
    while (record.startsWith('\n')) {
      record.remove(0, 1);
    }
    QStringList parts = record.split('\t');
    if (parts.size() < 3) {
      continue;
    }
    GitCommitFileStat stat;
    stat.additions = parts[0] == "-" ? 0 : parts[0].toInt();
    stat.deletions = parts[1] == "-" ? 0 : parts[1].toInt();
    stat.filePath = parts[2];
    if (stat.filePath.isEmpty()) {
      if (i + 2 >= records.size()) {
        break;
      }
      i += 2;
      stat.filePath = records.at(i);
    }
    result.append(stat);
  }
  return result;
}

QList<GitCommitInfo> GitIntegration::getFileLog(const QString &filePath,
                                                int maxCount) const {
  QList<GitCommitInfo> result;
  if (!m_isValid || filePath.isEmpty()) {
    return result;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  QString format = "%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s%x00%P%x00%b";
  bool success;
  QString output = executeGitCommand({"log", QString("-n%1").arg(maxCount),
                                      QString("--pretty=format:%1").arg(format),
                                      "--follow", "--", relativePath},
                                     &success);

  if (!success || output.isEmpty()) {
    return result;
  }

  QStringList entries = output.split('\n');
  QString currentEntry;
  for (const QString &line : entries) {
    if (!currentEntry.isEmpty() && line.contains(QChar('\0'))) {

      QStringList parts = currentEntry.split(QChar('\0'));
      if (parts.size() >= 7) {
        GitCommitInfo info;
        info.hash = parts[0];
        info.shortHash = parts[1];
        info.author = parts[2];
        info.authorEmail = parts[3];
        info.date = parts[4];
        info.relativeDate = parts[5];
        info.subject = parts[6];
        if (parts.size() > 7)
          info.parents = parts[7].split(' ', Qt::SkipEmptyParts);
        if (parts.size() > 8)
          info.body = parts[8].trimmed();
        result.append(info);
      }
      currentEntry = line;
    } else {
      if (!currentEntry.isEmpty())
        currentEntry += '\n';
      currentEntry += line;
    }
  }

  if (!currentEntry.isEmpty()) {
    QStringList parts = currentEntry.split(QChar('\0'));
    if (parts.size() >= 7) {
      GitCommitInfo info;
      info.hash = parts[0];
      info.shortHash = parts[1];
      info.author = parts[2];
      info.authorEmail = parts[3];
      info.date = parts[4];
      info.relativeDate = parts[5];
      info.subject = parts[6];
      if (parts.size() > 7)
        info.parents = parts[7].split(' ', Qt::SkipEmptyParts);
      if (parts.size() > 8)
        info.body = parts[8].trimmed();
      result.append(info);
    }
  }

  return result;
}

QList<GitCommitInfo> GitIntegration::getLineHistory(const QString &filePath,
                                                    int startLine,
                                                    int endLine) const {
  QList<GitCommitInfo> result;
  if (!m_isValid || filePath.isEmpty()) {
    return result;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  QString range =
      QString("-L%1,%2:%3").arg(startLine).arg(endLine).arg(relativePath);
  bool success;
  QString output = executeGitCommand(
      {"log", "--no-patch",
       "--pretty=format:%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s", range},
      &success);

  if (!success || output.isEmpty()) {
    return result;
  }

  for (const QString &line : output.split('\n', Qt::SkipEmptyParts)) {
    QStringList parts = line.split(QChar('\0'));
    if (parts.size() >= 7) {
      GitCommitInfo info;
      info.hash = parts[0];
      info.shortHash = parts[1];
      info.author = parts[2];
      info.authorEmail = parts[3];
      info.date = parts[4];
      info.relativeDate = parts[5];
      info.subject = parts[6];
      result.append(info);
    }
  }

  return result;
}

QString GitIntegration::getFileAtRevision(const QString &filePath,
                                          const QString &revision) const {
  if (!m_isValid || filePath.isEmpty() || revision.isEmpty()) {
    return QString();
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;
  QString content = executeGitCommand(
      {"show", QString("%1:%2").arg(revision).arg(relativePath)}, &success);

  return success ? content : QString();
}

QString GitIntegration::getBranchDiff(const QString &branch1,
                                      const QString &branch2) const {
  if (!m_isValid || branch1.isEmpty() || branch2.isEmpty()) {
    return QString();
  }

  bool success;
  QString diff = executeGitCommand(
      {"diff", QString("%1...%2").arg(branch1).arg(branch2)}, &success);

  return success ? diff : QString();
}

bool GitIntegration::getAheadBehind(int &ahead, int &behind) const {
  ahead = 0;
  behind = 0;

  if (!m_isValid) {
    return false;
  }

  bool success;
  QString output = executeGitCommand(
      {"rev-list", "--left-right", "--count", "@{upstream}...HEAD"}, &success);

  if (!success || output.trimmed().isEmpty()) {
    return false;
  }

  QStringList parts = output.trimmed().split('\t');
  if (parts.size() == 2) {
    behind = parts[0].toInt();
    ahead = parts[1].toInt();
    return true;
  }
  return false;
}

bool GitIntegration::isDirty() const {
  if (!m_isValid) {
    return false;
  }

  bool success;
  QString output = executeGitCommand({"status", "--porcelain"}, &success);
  return success && !output.trimmed().isEmpty();
}

bool GitIntegration::stageHunkAtLine(const QString &filePath, int lineNumber) {
  GitDiffHunk hunk = getDiffHunkAtLine(filePath, lineNumber);
  if (hunk.lines.isEmpty()) {
    return false;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  QString patch = QString("diff --git a/%1 b/%1\n--- a/%1\n+++ b/%1\n%2\n")
                      .arg(relativePath)
                      .arg(hunk.header);
  for (const QString &line : hunk.lines) {
    patch += line + '\n';
  }

  QString tempPath = QDir::temp().filePath("lightpad_stage_hunk.patch");
  QFile tempFile(tempPath);
  if (!tempFile.open(QIODevice::WriteOnly | QIODevice::Text)) {
    return false;
  }
  tempFile.write(patch.toUtf8());
  tempFile.close();

  bool success;
  executeGitCommand({"apply", "--cached", tempPath}, &success);
  QFile::remove(tempPath);

  if (success) {
    emit statusChanged();
  }
  return success;
}

QString GitIntegration::workingPath() const { return m_workingPath; }

void GitIntegration::setWorkingPath(const QString &path) {
  QFileInfo info(path);
  if (info.isFile()) {
    m_workingPath = info.dir().absolutePath();
  } else {
    m_workingPath = QDir(path).absolutePath();
  }
}

QString GitIntegration::executeGitCommandAtPath(const QString &path,
                                                const QStringList &args,
                                                bool *success) const {
  const GitProcessResult result = runGitProcess(path, args);
  if (success) {
    *success = result.succeeded();
  }
  if (!result.started) {
    return QString();
  }

  const QString output = result.output.trimmed();
  recordCommand(args, path, output, result.error, result.exitCode);

  if (result.timedOut) {
    return QString();
  }
  if (result.exitCode != 0) {
    return result.error;
  }
  return output;
}

bool GitIntegration::initRepository(const QString &path) {
  QDir dir(path);
  if (!dir.exists()) {
    emit errorOccurred("Directory does not exist: " + path);
    return false;
  }

  bool success;
  executeGitCommandAtPath(path, {"init"}, &success);

  if (success) {

    m_repositoryPath = dir.absolutePath();
    m_isValid = true;
    m_workingPath = m_repositoryPath;
    updateCurrentBranch();
    ++m_fingerprintGeneration;
    m_repositoryFingerprint.clear();
    m_knownConflicts.clear();
    if (m_autoRefreshTimer->interval() > 0) {
      m_autoRefreshTimer->start();
    }

    emit repositoryInitialized(m_repositoryPath);
    emit operationCompleted("Repository initialized at: " + m_repositoryPath);
    emit statusChanged();

    LOG_INFO("Git repository initialized at: " + m_repositoryPath);
  } else {
    reportFailure("Failed to initialize repository at: " + path);
  }

  return success;
}

QList<GitRemoteInfo> GitIntegration::getRemotes() const {
  QList<GitRemoteInfo> result;

  if (!m_isValid) {
    return result;
  }

  bool success;
  QString output = executeGitCommand({"remote", "-v"}, &success);

  if (!success || output.isEmpty()) {
    return result;
  }

  QStringList lines = output.split('\n', Qt::SkipEmptyParts);
  QMap<QString, GitRemoteInfo> remoteMap;

  for (const QString &line : lines) {
    QStringList parts = line.split(QRegularExpression("\\s+"));
    if (parts.size() >= 2) {
      QString name = parts[0];
      QString url = parts[1];
      QString type = parts.size() > 2 ? parts[2] : "";

      if (!remoteMap.contains(name)) {
        GitRemoteInfo info;
        info.name = name;
        remoteMap[name] = info;
      }

      if (type.contains("fetch")) {
        remoteMap[name].fetchUrl = url;
      } else if (type.contains("push")) {
        remoteMap[name].pushUrl = url;
      } else {

        remoteMap[name].fetchUrl = url;
        remoteMap[name].pushUrl = url;
      }
    }
  }

  for (const auto &info : remoteMap) {
    result.append(info);
  }

  return result;
}

bool GitIntegration::addRemote(const QString &name, const QString &url) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (name.isEmpty() || url.isEmpty()) {
    emit errorOccurred("Remote name and URL cannot be empty");
    return false;
  }

  bool success;
  executeGitCommand({"remote", "add", name, url}, &success);

  if (success) {
    emit operationCompleted("Remote added: " + name);
  } else {
    reportFailure("Failed to add remote: " + name);
  }

  return success;
}

bool GitIntegration::removeRemote(const QString &name) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  executeGitCommand({"remote", "remove", name}, &success);

  if (success) {
    emit operationCompleted("Remote removed: " + name);
  } else {
    reportFailure("Failed to remove remote: " + name);
  }

  return success;
}

bool GitIntegration::fetch(const QString &remoteName) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  executeGitCommand({"fetch", remoteName}, &success);

  if (success) {
    emit operationCompleted("Fetched from: " + remoteName);
    emit statusChanged();
  } else {
    reportFailure("Failed to fetch from: " + remoteName);
  }

  return success;
}

bool GitIntegration::pull(const QString &remoteName,
                          const QString &branchName) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  // Without a choice in the settings, git refuses to pull diverged branches.
  bool configured = false;
  for (const QString &key :
       {QStringLiteral("pull.rebase"), QStringLiteral("pull.ff"),
        QStringLiteral("branch.%1.rebase").arg(m_currentBranch)}) {
    if (!configured)
      executeGitCommand({"config", "--get", key}, &configured);
  }
  QStringList args = {"pull"};
  if (!configured)
    args << "--no-rebase";
  args << remoteName;
  QString branch = branchName.isEmpty() ? m_currentBranch : branchName;
  if (!branch.isEmpty()) {
    args << branch;
  }

  bool success;
  QString output = executeGitCommand(args, &success);

  if (success) {
    emit pullCompleted(remoteName, branch);
    emit operationCompleted("Pulled from: " + remoteName + "/" + branch);
    updateCurrentBranch();
    emit statusChanged();

    if (hasMergeConflicts()) {
      QStringList conflicts = getConflictedFiles();
      emit mergeConflictsDetected(conflicts);
    }
  } else {

    if (hasMergeConflicts()) {
      QStringList conflicts = getConflictedFiles();
      emit mergeConflictsDetected(conflicts);
      emit errorOccurred("Pull resulted in merge conflicts");
    } else {
      reportFailure("Failed to pull from: " + remoteName);
    }
  }

  return success;
}

bool GitIntegration::push(const QString &remoteName, const QString &branchName,
                          bool setUpstream) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  QStringList args = {"push"};
  if (setUpstream) {
    args << "-u";
  }
  args << remoteName;

  QString branch = branchName.isEmpty() ? m_currentBranch : branchName;
  if (!branch.isEmpty()) {
    args << branch;
  }

  bool success;
  executeGitCommand(args, &success);

  if (success) {
    emit pushCompleted(remoteName, branch);
    emit operationCompleted("Pushed to: " + remoteName + "/" + branch);
    emit statusChanged();
  } else {
    reportFailure("Failed to push to: " + remoteName);
  }

  return success;
}

bool GitIntegration::hasMergeConflicts() const {
  if (!m_isValid) {
    return false;
  }

  // Asked after a failure, whose reason must survive the question.
  const QScopedValueRollback<QString> reason(m_lastError);
  return !getConflictedFiles().isEmpty();
}

QStringList GitIntegration::getConflictedFiles() const {
  QStringList result;

  if (!m_isValid) {
    return result;
  }

  bool success;
  QString output = executeGitCommand(
      {"diff", "--name-only", "-z", "--diff-filter=U"}, &success);

  if (success && !output.isEmpty()) {
    result = output.split(QChar('\0'), Qt::SkipEmptyParts);
    result.removeDuplicates();
  }

  return result;
}

QList<GitConflictMarker>
GitIntegration::getConflictMarkers(const QString &filePath) const {
  QList<GitConflictMarker> result;

  QString fullPath = filePath;
  if (!fullPath.startsWith('/') && !m_repositoryPath.isEmpty()) {
    fullPath = m_repositoryPath + "/" + filePath;
  }

  QFile file(fullPath);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return result;
  }

  QTextStream in(&file);
  QStringList lines;
  while (!in.atEnd()) {
    lines << in.readLine();
  }
  file.close();

  GitConflictMarker currentMarker;
  bool inConflict = false;
  bool inOurs = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (line.startsWith("<<<<<<<")) {
      currentMarker = GitConflictMarker();
      currentMarker.startLine = i + 1;
      inConflict = true;
      inOurs = true;
    } else if (line.startsWith("=======") && inConflict) {
      currentMarker.separatorLine = i + 1;
      inOurs = false;
    } else if (line.startsWith(">>>>>>>") && inConflict) {
      currentMarker.endLine = i + 1;
      result.append(currentMarker);
      inConflict = false;
    } else if (inConflict) {
      if (inOurs) {
        currentMarker.oursContent += line + "\n";
      } else {
        currentMarker.theirsContent += line + "\n";
      }
    }
  }

  return result;
}

bool GitIntegration::resolveConflictOurs(const QString &filePath) {
  return resolveConflictWithSide(filePath, true);
}

bool GitIntegration::resolveConflictTheirs(const QString &filePath) {
  return resolveConflictWithSide(filePath, false);
}

bool GitIntegration::settleConflicts(const QString &filePath, bool ours) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }
  const QString relativePath = repositoryRelativePath(filePath);
  bool success = false;
  const QString stages = executeGitCommand(
      {"ls-files", "--unmerged", "-z", "--", relativePath}, &success);
  const bool bothSides = stages.contains(QStringLiteral(" 2\t")) &&
                         stages.contains(QStringLiteral(" 3\t"));
  const bool regular = !stages.contains(QStringLiteral("120000 ")) &&
                       !stages.contains(QStringLiteral("160000 "));
  const QString path = QDir(m_repositoryPath).filePath(relativePath);
  QFile file(path);
  if (!success || !bothSides || !regular || !file.open(QIODevice::ReadOnly))
    return resolveConflictWithSide(filePath, ours);

  // Latin-1 turns every byte into one character and back, so the text comes out
  // unchanged whatever its real encoding is.
  const QString content = QString::fromLatin1(file.readAll());
  file.close();
  ConflictFileResolver resolver;
  if (resolver.load(content) && !resolver.isAmbiguous()) {
    resolver.resolveAll(ours ? ConflictChoice::Ours : ConflictChoice::Theirs);
    QString error;
    if (!FileOpenGuard::writeFileAtomically(path, resolver.text().toLatin1(),
                                            &error)) {
      emit errorOccurred("Could not write " + relativePath + ": " + error);
      return false;
    }
    return markConflictResolved(filePath);
  }

  // Git leaves a file it cannot merge as our version. Anything else without
  // conflict markers was already decided by hand.
  const QString current =
      executeGitCommand({"hash-object", "--", relativePath}, &success)
          .trimmed();
  const bool undecided = !success || resolver.isAmbiguous() ||
                         content.contains(QStringLiteral("<<<<<<<")) ||
                         stages.contains(current + QStringLiteral(" 2\t"));
  return undecided ? resolveConflictWithSide(filePath, ours)
                   : markConflictResolved(filePath);
}

bool GitIntegration::resolveConflictWithSide(const QString &filePath,
                                             bool ours) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }
  const QString relativePath = repositoryRelativePath(filePath);

  bool success = false;
  const QString stages = executeGitCommand(
      {"ls-files", "--unmerged", "-z", "--", relativePath}, &success);
  const QString wanted = ours ? QStringLiteral(" 2\t") : QStringLiteral(" 3\t");
  QString error;
  if (success && !stages.isEmpty() && !stages.contains(wanted)) {
    // That side deleted the file, so choosing it means deleting it.
    executeGitCommandWithEnv({"rm", "--quiet", "--", relativePath}, {},
                             &success, &error);
  } else if (success) {
    executeGitCommandWithEnv(
        {"checkout", ours ? "--ours" : "--theirs", "--", relativePath}, {},
        &success, &error);
    if (success) {
      executeGitCommandWithEnv({"add", "--", relativePath}, {}, &success,
                               &error);
    }
  }

  if (success) {
    emit operationCompleted(
        QStringLiteral("Conflict resolved (%1): %2")
            .arg(ours ? QStringLiteral("ours") : QStringLiteral("theirs"),
                 relativePath));
    emit statusChanged();
  } else {
    reportFailure("Failed to resolve conflict: " + relativePath + "\n" +
                  error.trimmed());
  }
  return success;
}

bool GitIntegration::markConflictResolved(const QString &filePath) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  const QString relativePath = repositoryRelativePath(filePath);

  bool success;
  executeGitCommand({"add", "--", relativePath}, &success);

  if (success) {
    emit operationCompleted("Marked as resolved: " + relativePath);
    emit statusChanged();
  } else {
    reportFailure("Failed to mark as resolved: " + relativePath);
  }

  return success;
}

bool GitIntegration::abortMerge() {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  executeGitCommand({"merge", "--abort"}, &success);

  if (success) {
    emit operationCompleted("Merge aborted");
    emit statusChanged();
  } else {
    reportFailure("Failed to abort merge");
  }

  return success;
}

bool GitIntegration::continueMerge() {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (hasMergeConflicts()) {
    emit errorOccurred("Cannot continue merge: unresolved conflicts remain");
    return false;
  }

  bool success;
  executeGitCommand({"commit", "--no-edit"}, &success);

  if (success) {
    emit operationCompleted("Merge completed");
    emit statusChanged();
  } else {
    reportFailure("Failed to complete merge");
  }

  return success;
}

bool GitIntegration::continueCurrentOperation() {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  const GitOperation operation = repositoryState().operation;
  QStringList args;
  switch (operation) {
  case GitOperation::Merge:
    return continueMerge();
  case GitOperation::Rebase:
    args = {"rebase", "--continue"};
    break;
  case GitOperation::CherryPick:
    args = {"cherry-pick", "--continue"};
    break;
  case GitOperation::Revert:
    args = {"revert", "--continue"};
    break;
  case GitOperation::ApplyMailbox:
    args = {"am", "--continue"};
    break;
  case GitOperation::Bisect:
  case GitOperation::None:
    emit errorOccurred("There is nothing to continue");
    return false;
  }

  if (hasMergeConflicts()) {
    emit errorOccurred("Cannot continue: unresolved conflicts remain");
    return false;
  }

  QMap<QString, QString> env;
  if (operation == GitOperation::Rebase) {
    env = rebaseHelperEnvironment();
  }
  // Keep the message git prepared; there is no terminal for an editor.
  if (!env.contains("GIT_EDITOR")) {
    env.insert("GIT_EDITOR", "true");
  }

  bool success = false;
  QString error;
  executeGitCommandWithEnv(args, env, &success, &error);
  updateCurrentBranch();
  // Stopping on the next commit's conflicts is progress, not a failure.
  if (!success && !hasMergeConflicts()) {
    emit errorOccurred(error.isEmpty() ? QStringLiteral("Could not continue")
                                       : error);
  } else if (success) {
    emit operationCompleted(gitOperationName(operation) + " continued");
  }
  emit statusChanged();
  return success;
}

bool GitIntegration::abortCurrentOperation() {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  const GitOperation operation = repositoryState().operation;
  QStringList args;
  switch (operation) {
  case GitOperation::Merge:
    return abortMerge();
  case GitOperation::Rebase:
    args = {"rebase", "--abort"};
    break;
  case GitOperation::CherryPick:
    args = {"cherry-pick", "--abort"};
    break;
  case GitOperation::Revert:
    args = {"revert", "--abort"};
    break;
  case GitOperation::ApplyMailbox:
    args = {"am", "--abort"};
    break;
  case GitOperation::Bisect:
    args = {"bisect", "reset"};
    break;
  case GitOperation::None:
    emit errorOccurred("There is nothing to abort");
    return false;
  }

  bool success = false;
  QString error;
  executeGitCommand(args, &success);
  updateCurrentBranch();
  if (success) {
    emit operationCompleted(gitOperationName(operation) + " aborted");
  } else {
    reportFailure("Failed to abort: git " + args.join(' '));
  }
  emit statusChanged();
  return success;
}

bool GitIntegration::isMergeInProgress() const {
  if (!m_isValid) {
    return false;
  }

  const QString gitDir = gitDirPath();
  return !gitDir.isEmpty() && QFileInfo::exists(gitDir + "/MERGE_HEAD");
}

bool GitIntegration::mergeBranchWithOptions(const QString &branchName,
                                            const GitMergeOptions &options) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }
  if (branchName.isEmpty()) {
    emit errorOccurred("No branch selected to merge");
    return false;
  }

  QStringList args{"merge"};
  if (!options.allowFastForward) {
    args << "--no-ff";
  }
  if (!options.commitOnSuccess) {
    args << "--no-commit" << "--no-ff";
  }
  switch (options.preference) {
  case GitMergeOptions::Preference::PreferOurs:
    args << "-X" << "ours";
    break;
  case GitMergeOptions::Preference::PreferTheirs:
    args << "-X" << "theirs";
    break;
  case GitMergeOptions::Preference::Manual:
    break;
  }
  if (!options.message.trimmed().isEmpty()) {
    args << "-m" << options.message;
  }
  args << branchName;

  bool success = false;
  executeGitCommand(args, &success);

  if (success) {
    emit operationCompleted("Merged branch: " + branchName);
    emit statusChanged();
  } else if (hasMergeConflicts()) {
    emit mergeConflictsDetected(getConflictedFiles());
    emit errorOccurred("Merge conflicts detected");
  } else {
    reportFailure("Failed to merge branch: " + branchName);
  }

  emit statusChanged();
  return success && !hasMergeConflicts();
}

GitRefSummary GitIntegration::refSummary(const QString &ref) const {
  GitRefSummary summary;
  summary.ref = ref;
  if (!m_isValid || ref.isEmpty()) {
    return summary;
  }

  bool success = false;
  const QString output = executeGitCommand(
      {"log", "-1", "--format=%h%x1f%s%x1f%an%x1f%ar", ref, "--"}, &success);
  if (!success) {
    return summary;
  }

  const QStringList fields = output.trimmed().split(QChar(0x1f));
  if (fields.size() < 4) {
    return summary;
  }

  summary.exists = true;
  summary.shortHash = fields.at(0);
  summary.subject = fields.at(1);
  summary.author = fields.at(2);
  summary.relativeDate = fields.at(3);
  return summary;
}

bool GitIntegration::isAncestorRef(const QString &ancestor,
                                   const QString &descendant) const {
  if (!m_isValid || ancestor.isEmpty() || descendant.isEmpty()) {
    return false;
  }

  bool success = false;
  executeGitCommand({"merge-base", "--is-ancestor", ancestor, descendant},
                    &success);
  return success;
}

QStringList GitIntegration::filesChangedBetween(const QString &baseRef,
                                                const QString &ref) const {
  if (!m_isValid || baseRef.isEmpty() || ref.isEmpty()) {
    return {};
  }

  bool success = false;
  const QString output = executeGitCommand(
      {"diff", "--name-only", "-z", baseRef, ref, "--"}, &success);
  if (!success) {
    return {};
  }
  return output.split(QChar('\0'), Qt::SkipEmptyParts);
}

bool GitIntegration::writeWorkingFile(const QString &filePath,
                                      const QString &content) {
  if (!m_isValid || filePath.isEmpty()) {
    return false;
  }

  const QString path = QDir(m_repositoryPath).filePath(filePath);
  QFile current(path);
  if (current.open(QIODevice::ReadOnly)) {
    const QByteArray bytes = current.readAll();
    if (bytes == content.toUtf8()) {
      return true;
    }
    if (QString::fromUtf8(bytes).toUtf8() != bytes) {
      emit errorOccurred(filePath +
                         " is not UTF-8 text, so it was left untouched. "
                         "Choose one side, or resolve it outside Lightpad.");
      return false;
    }
    current.close();
  }
  QString error;
  if (!FileOpenGuard::writeFileAtomically(path, content.toUtf8(), &error)) {
    emit errorOccurred("Could not write " + filePath + ": " + error);
    return false;
  }
  emit statusChanged();
  return true;
}

bool GitIntegration::mergeBranch(const QString &branchName) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  executeGitCommand({"merge", branchName}, &success);

  if (success) {
    emit operationCompleted("Merged branch: " + branchName);
    emit statusChanged();
  } else {

    if (hasMergeConflicts()) {
      QStringList conflicts = getConflictedFiles();
      emit mergeConflictsDetected(conflicts);
      emit errorOccurred("Merge conflicts detected");
    } else {
      reportFailure("Failed to merge branch: " + branchName);
    }
  }

  return success && !hasMergeConflicts();
}

QList<GitStashEntry> GitIntegration::getStashList() const {
  QList<GitStashEntry> result;

  if (!m_isValid) {
    return result;
  }

  bool success;
  QString output = executeGitCommand({"stash", "list"}, &success);

  if (!success || output.isEmpty()) {
    return result;
  }

  return parseStashListOutput(output);
}

QList<GitStashEntry>
GitIntegration::parseStashListOutput(const QString &output) const {
  QList<GitStashEntry> result;

  QStringList lines = output.split('\n', Qt::SkipEmptyParts);

  QRegularExpression stashPattern(
      R"(stash@\{(\d+)\}: (?:On|WIP on) ([^:]+): (.+))");

  constexpr int MIN_HASH_LENGTH = 4;
  constexpr int MAX_ABBREV_HASH_LENGTH = 12;

  for (const QString &line : lines) {
    QRegularExpressionMatch match = stashPattern.match(line);
    if (match.hasMatch()) {
      GitStashEntry entry;
      entry.index = match.captured(1).toInt();
      entry.branch = match.captured(2).trimmed();
      entry.message = match.captured(3).trimmed();

      QString msgPart = entry.message;
      int spaceIndex = msgPart.indexOf(' ');
      if (spaceIndex >= MIN_HASH_LENGTH &&
          spaceIndex <= MAX_ABBREV_HASH_LENGTH) {
        QString potentialHash = msgPart.left(spaceIndex);

        static QRegularExpression hexPattern("^[0-9a-f]+$");
        if (hexPattern.match(potentialHash).hasMatch()) {
          entry.commitHash = potentialHash;
          entry.message = msgPart.mid(spaceIndex + 1);
        }
      }

      result.append(entry);
    }
  }

  return result;
}

QList<GitStashEntry> GitIntegration::stashList() const {
  return getStashList();
}

bool GitIntegration::stash(const QString &message, bool includeUntracked) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  QStringList args = {"stash", "push"};
  if (includeUntracked) {
    args << "-u";
  }
  if (!message.isEmpty()) {
    args << "-m" << message;
  }

  bool success;
  executeGitCommand(args, &success);

  if (success) {
    emit operationCompleted("Changes stashed" +
                            (message.isEmpty() ? "" : ": " + message));
    emit statusChanged();
  } else {
    reportFailure("Failed to stash changes");
  }

  return success;
}

bool GitIntegration::stashPop(int index) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  QString stashRef = QString("stash@{%1}").arg(index);
  executeGitCommand({"stash", "pop", stashRef}, &success);

  if (success) {
    emit operationCompleted("Stash popped");
    emit statusChanged();

    if (hasMergeConflicts()) {
      QStringList conflicts = getConflictedFiles();
      emit mergeConflictsDetected(conflicts);
    }
  } else {
    if (hasMergeConflicts()) {
      QStringList conflicts = getConflictedFiles();
      emit mergeConflictsDetected(conflicts);
      emit errorOccurred("Stash pop resulted in conflicts");
    } else {
      reportFailure("Failed to pop stash");
    }
  }

  return success;
}

bool GitIntegration::stashApply(int index) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  QString stashRef = QString("stash@{%1}").arg(index);
  executeGitCommand({"stash", "apply", stashRef}, &success);

  if (success) {
    emit operationCompleted(QString("Stash %1 applied").arg(index));
    emit statusChanged();

    if (hasMergeConflicts()) {
      QStringList conflicts = getConflictedFiles();
      emit mergeConflictsDetected(conflicts);
    }
  } else {
    if (hasMergeConflicts()) {
      QStringList conflicts = getConflictedFiles();
      emit mergeConflictsDetected(conflicts);
      emit errorOccurred("Stash apply resulted in conflicts");
    } else {
      emit errorOccurred(QString("Failed to apply stash %1").arg(index));
    }
  }

  return success;
}

bool GitIntegration::stashDrop(int index) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  QString stashRef = QString("stash@{%1}").arg(index);
  executeGitCommand({"stash", "drop", stashRef}, &success);

  if (success) {
    emit operationCompleted(QString("Stash %1 dropped").arg(index));
    emit statusChanged();
  } else {
    emit errorOccurred(QString("Failed to drop stash %1").arg(index));
  }

  return success;
}

bool GitIntegration::stashClear() {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success;
  executeGitCommand({"stash", "clear"}, &success);

  if (success) {
    emit operationCompleted("All stashes cleared");
    emit statusChanged();
  } else {
    reportFailure("Failed to clear stashes");
  }

  return success;
}

bool GitIntegration::cherryPick(const QString &commitHash) {
  if (!m_isValid)
    return false;

  bool success;
  QString output = executeGitCommand({"cherry-pick", commitHash}, &success);

  if (success) {
    emit operationCompleted(
        QString("Cherry-picked %1").arg(commitHash.left(7)));
    emit statusChanged();
  } else {
    reportFailure("Cherry-pick failed");
  }

  return success;
}

bool GitIntegration::revertCommit(const QString &commitHash) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (commitHash.isEmpty()) {
    emit errorOccurred("Commit hash cannot be empty");
    return false;
  }

  bool success;
  QString output =
      executeGitCommand({"revert", "--no-edit", commitHash}, &success);

  if (success) {
    emit operationCompleted(
        QString("Reverted commit %1").arg(commitHash.left(7)));
    emit statusChanged();
  } else {
    reportFailure("Revert failed");
  }

  return success;
}

bool GitIntegration::resetToCommit(const QString &commitHash,
                                   const QString &mode) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (commitHash.isEmpty()) {
    emit errorOccurred("Commit hash cannot be empty");
    return false;
  }

  QStringList validModes = {"soft", "mixed", "hard"};
  QString resetMode = mode.toLower();
  if (!validModes.contains(resetMode)) {
    emit errorOccurred("Invalid reset mode: " + mode);
    return false;
  }

  bool success;
  QString output = executeGitCommand(
      {"reset", "--" + resetMode, commitHash, "--"}, &success);

  if (success) {
    updateCurrentBranch();
    emit operationCompleted(
        QString("Reset (%1) to %2").arg(resetMode, commitHash.left(7)));
    emit statusChanged();
  } else {
    reportFailure("Reset failed");
  }

  return success;
}

bool GitIntegration::rewordCommit(const QString &commitHash,
                                  const QString &newMessage) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (commitHash.isEmpty() || newMessage.isEmpty()) {
    emit errorOccurred("Commit hash and new message cannot be empty");
    return false;
  }

  bool success;
  QString headHash =
      executeGitCommand({"rev-parse", "HEAD"}, &success).trimmed();

  if (!success) {
    reportFailure("Failed to determine HEAD commit");
    return false;
  }

  if (headHash.startsWith(commitHash) || commitHash.startsWith(headHash)) {
    // --only leaves whatever is staged out of the reworded commit.
    executeGitCommand({"commit", "--amend", "--only", "-m", newMessage},
                      &success);

    if (success) {
      emit operationCompleted(
          QString("Reworded commit %1").arg(commitHash.left(7)));
      emit statusChanged();
    } else {
      reportFailure("Failed to reword commit message");
    }
    return success;
  }

  if (!canRewriteHistory())
    return false;

  const QString fullHash =
      executeGitCommand(
          {"rev-parse", "--verify", "--quiet", commitHash + "^{commit}"},
          &success)
          .trimmed();
  if (!success || fullHash.isEmpty()) {
    emit errorOccurred(QString("Failed to resolve commit %1").arg(commitHash));
    return false;
  }
  const QString problem = commitRewriteProblem(fullHash);
  if (!problem.isEmpty()) {
    emit errorOccurred(QString("Cannot reword commit: %1").arg(problem));
    return false;
  }

  QString todo = QStringLiteral("reword %1\n").arg(fullHash);
  const QStringList above =
      executeGitCommand({"rev-list", "--reverse", fullHash + "..HEAD"},
                        &success)
          .split('\n', Qt::SkipEmptyParts);
  for (const QString &hash : above) {
    todo += QStringLiteral("pick %1\n").arg(hash.trimmed());
  }
  if (!success ||
      prepareRebaseHelpers(todo, {{fullHash, newMessage}}).isEmpty()) {
    emit errorOccurred("Could not prepare the rebase plan");
    return false;
  }

  QString error;
  success = runRebaseWithHelpers({"rebase", "-i", fullHash + "^"}, &error);
  if (!success && isRebaseInProgress()) {
    executeGitCommand({"rebase", "--abort"}, nullptr);
  }
  updateCurrentBranch();
  emit statusChanged();
  if (success) {
    emit operationCompleted(
        QString("Reworded commit %1").arg(commitHash.left(7)));
  } else {
    emit errorOccurred(QString("Failed to reword commit %1: %2")
                           .arg(commitHash.left(7), error));
  }
  return success;
}

bool GitIntegration::canRewriteHistory() {
  const GitOperation operation = repositoryState().operation;
  if (operation == GitOperation::None)
    return true;
  emit errorOccurred(QString("%1 is in progress. Finish or abort it first.")
                         .arg(gitOperationName(operation)));
  return false;
}

QString GitIntegration::commitRewriteProblem(const QString &fullHash) const {
  bool success = false;
  executeGitCommand({"merge-base", "--is-ancestor", fullHash, "HEAD"},
                    &success);
  if (!success) {
    return QStringLiteral("Commit %1 is not part of the current branch")
        .arg(fullHash.left(7));
  }

  executeGitCommand({"rev-parse", "--verify", "--quiet", fullHash + "^"},
                    &success);
  if (!success) {
    return QStringLiteral("Commit %1 is the root commit and cannot be changed "
                          "this way")
        .arg(fullHash.left(7));
  }

  const QString merges = executeGitCommand(
      {"rev-list", "--merges", "--count", fullHash + "^..HEAD"}, &success);
  if (!success) {
    return QStringLiteral("Could not inspect the history above %1")
        .arg(fullHash.left(7));
  }
  if (merges.trimmed().toInt() > 0) {
    return QStringLiteral("The history above %1 contains merge commits; "
                          "rewriting it would flatten them")
        .arg(fullHash.left(7));
  }
  return QString();
}

bool GitIntegration::dropCommit(const QString &commitHash) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (commitHash.isEmpty()) {
    emit errorOccurred("Commit hash cannot be empty");
    return false;
  }
  if (!canRewriteHistory())
    return false;

  bool success;
  QString headHash =
      executeGitCommand({"rev-parse", "HEAD"}, &success).trimmed();

  if (!success) {
    reportFailure("Failed to determine HEAD commit");
    return false;
  }

  QString fullHash = executeGitCommand({"rev-parse", "--verify", "--quiet",
                                        commitHash + "^{commit}"},
                                       &success)
                         .trimmed();
  if (!success || fullHash.isEmpty()) {
    emit errorOccurred(QString("Failed to resolve commit %1").arg(commitHash));
    return false;
  }

  if (fullHash == headHash) {
    QString error;
    executeGitCommandWithInput({"reset", "--keep", "HEAD~1"}, QByteArray(),
                               &success, &error);
    if (success) {
      updateCurrentBranch();
      emit operationCompleted(
          QString("Dropped commit %1").arg(commitHash.left(7)));
      emit statusChanged();
    } else {
      emit errorOccurred(
          error.isEmpty()
              ? QStringLiteral("Failed to drop HEAD commit")
              : QStringLiteral("Failed to drop HEAD commit: %1").arg(error));
    }
    return success;
  }

  const QString problem = commitRewriteProblem(fullHash);
  if (!problem.isEmpty()) {
    emit errorOccurred(QString("Cannot drop commit: %1").arg(problem));
    return false;
  }

  const QStringList range =
      executeGitCommand({"rev-list", "--reverse", fullHash + "..HEAD"},
                        &success)
          .split('\n', Qt::SkipEmptyParts);
  if (!success) {
    emit errorOccurred(
        QString("Failed to list commits above %1").arg(commitHash.left(7)));
    return false;
  }

  QString todo;
  for (const QString &hash : range) {
    todo += QStringLiteral("pick %1\n").arg(hash.trimmed());
  }
  if (todo.isEmpty()) {
    todo = QStringLiteral("noop\n");
  }

  if (prepareRebaseHelpers(todo, {}).isEmpty()) {
    emit errorOccurred("Could not prepare the rebase plan");
    return false;
  }

  QString error;
  if (runRebaseWithHelpers({"rebase", "-i", fullHash + "^"}, &error)) {
    updateCurrentBranch();
    emit operationCompleted(
        QString("Dropped commit %1").arg(commitHash.left(7)));
    emit statusChanged();
    return true;
  }

  if (isRebaseInProgress()) {
    executeGitCommand({"rebase", "--abort"}, nullptr);
  }
  updateCurrentBranch();
  emit statusChanged();
  emit errorOccurred(
      QString("Failed to drop commit %1: %2").arg(commitHash.left(7), error));
  return false;
}

bool GitIntegration::squashCommits(const QStringList &commitHashes,
                                   const QString &newMessage) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (commitHashes.size() < 2) {
    emit errorOccurred("Need at least two commits to squash");
    return false;
  }

  if (newMessage.isEmpty()) {
    emit errorOccurred("Squash message cannot be empty");
    return false;
  }
  if (!canRewriteHistory())
    return false;

  bool success;
  QSet<QString> selected;
  for (const QString &h : commitHashes) {
    QString full =
        executeGitCommand({"rev-parse", "--verify", "--quiet", h + "^{commit}"},
                          &success)
            .trimmed();
    if (!success || full.isEmpty()) {
      emit errorOccurred(QString("Failed to resolve commit %1").arg(h));
      return false;
    }
    selected.insert(full);
  }

  const QStringList firstParentHistory =
      executeGitCommand({"rev-list", "--first-parent",
                         QString("--max-count=%1").arg(selected.size()),
                         "HEAD"},
                        &success)
          .split('\n', Qt::SkipEmptyParts);
  if (!success || firstParentHistory.isEmpty()) {
    reportFailure("Failed to determine HEAD commit");
    return false;
  }

  if (QSet<QString>(firstParentHistory.cbegin(), firstParentHistory.cend()) !=
      selected) {
    emit errorOccurred(
        "Only a contiguous run of commits ending at the latest commit (HEAD) "
        "can be squashed");
    return false;
  }

  const QString oldest = firstParentHistory.last();
  const QString base =
      executeGitCommand({"rev-parse", "--verify", "--quiet", oldest + "^1"},
                        &success)
          .trimmed();
  const bool squashingRoot = !success || base.isEmpty();

  QStringList treeArgs{"commit-tree", "HEAD^{tree}"};
  if (!squashingRoot) {
    treeArgs << "-p" << base;
  }
  treeArgs << "-F" << "-";

  QByteArray message = newMessage.toUtf8();
  if (!message.endsWith('\n')) {
    message.append('\n');
  }

  QString error;
  const QString newCommit =
      executeGitCommandWithInput(treeArgs, message, &success, &error).trimmed();
  if (!success || newCommit.isEmpty()) {
    emit errorOccurred(
        QString("Failed to create squashed commit: %1").arg(error));
    return false;
  }

  executeGitCommand({"reset", "--soft", newCommit}, &success);
  if (!success) {
    reportFailure("Failed to move the branch to the squashed commit");
    return false;
  }

  updateCurrentBranch();
  emit operationCompleted(
      QString("Squashed %1 commits").arg(commitHashes.size()));
  emit statusChanged();
  return true;
}

bool GitIntegration::moveCommitToBranch(const QString &commitHash,
                                        const QString &targetBranch) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  if (commitHash.isEmpty() || targetBranch.isEmpty()) {
    emit errorOccurred("Commit hash and target branch cannot be empty");
    return false;
  }

  bool success;
  QString currentBranch =
      executeGitCommand({"symbolic-ref", "--quiet", "--short", "HEAD"},
                        &success)
          .trimmed();
  if (!success || currentBranch.isEmpty()) {
    emit errorOccurred("Moving a commit needs a checked-out branch, but HEAD "
                       "is detached");
    return false;
  }

  if (currentBranch == targetBranch) {
    emit errorOccurred("Commit is already on the target branch");
    return false;
  }

  const QString fullHash =
      executeGitCommand(
          {"rev-parse", "--verify", "--quiet", commitHash + "^{commit}"},
          &success)
          .trimmed();
  if (!success || fullHash.isEmpty()) {
    emit errorOccurred(QString("Failed to resolve commit %1").arg(commitHash));
    return false;
  }

  const QString headHash =
      executeGitCommand({"rev-parse", "HEAD"}, &success).trimmed();
  if (!success) {
    reportFailure("Failed to determine HEAD commit");
    return false;
  }

  if (fullHash != headHash) {
    const QString problem = commitRewriteProblem(fullHash);
    if (!problem.isEmpty()) {
      emit errorOccurred(QString("Cannot move commit: %1").arg(problem));
      return false;
    }
  }

  const QString targetRef = "refs/heads/" + targetBranch;
  const QString targetTip =
      executeGitCommand({"rev-parse", "--verify", "--quiet", targetRef},
                        &success)
          .trimmed();
  if (!success || targetTip.isEmpty()) {
    emit errorOccurred(
        QString("Branch %1 does not exist locally").arg(targetBranch));
    return false;
  }

  if (isDirty()) {
    emit errorOccurred(
        "Working tree has uncommitted changes. Please commit or stash "
        "them before moving commits between branches.");
    return false;
  }

  executeGitCommand({"checkout", targetBranch, "--"}, &success);
  if (!success) {
    emit errorOccurred(
        QString("Failed to checkout branch %1").arg(targetBranch));
    return false;
  }

  executeGitCommand({"cherry-pick", fullHash}, &success);
  if (!success) {
    executeGitCommand({"cherry-pick", "--abort"}, nullptr);
    executeGitCommand({"checkout", currentBranch, "--"}, nullptr);
    updateCurrentBranch();
    emit errorOccurred(QString("Failed to cherry-pick %1 onto %2")
                           .arg(commitHash.left(7), targetBranch));
    return false;
  }

  executeGitCommand({"checkout", currentBranch, "--"}, &success);
  if (!success) {
    updateCurrentBranch();
    reportFailure("Failed to return to original branch");
    return false;
  }

  if (!dropCommit(fullHash)) {
    const QString movedTip =
        executeGitCommand({"rev-parse", targetRef}, nullptr).trimmed();
    executeGitCommand({"update-ref", targetRef, targetTip, movedTip}, nullptr);
    updateCurrentBranch();
    return false;
  }

  updateCurrentBranch();
  emit operationCompleted(
      QString("Moved commit %1 to %2").arg(commitHash.left(7), targetBranch));
  emit statusChanged();
  return true;
}

QList<QPair<QString, QString>> GitIntegration::listWorktrees() const {
  QList<QPair<QString, QString>> result;
  for (const GitWorktreeCard &card : parseWorktreeList(worktreeListRaw())) {
    result.append({card.path, card.branch.isEmpty()
                                  ? QStringLiteral("(detached)")
                                  : card.branch});
  }
  return result;
}

bool GitIntegration::addWorktree(const QString &path, const QString &branch,
                                 bool createBranch) {
  if (!m_isValid)
    return false;

  QStringList args = {"worktree", "add"};
  if (createBranch)
    args << "-b" << branch << path;
  else
    args << path << branch;

  bool success;
  QString output = executeGitCommand(args, &success);

  if (success) {
    emit operationCompleted(QString("Added worktree at %1").arg(path));
  } else {
    emit errorOccurred(
        QString("Failed to add worktree: %1").arg(output.trimmed()));
  }

  return success;
}

bool GitIntegration::removeWorktree(const QString &path) {
  if (!m_isValid)
    return false;

  bool success;
  QString output = executeGitCommand({"worktree", "remove", path}, &success);

  if (success) {
    emit operationCompleted(QString("Removed worktree at %1").arg(path));
  } else {
    emit errorOccurred(
        QString("Failed to remove worktree: %1").arg(output.trimmed()));
  }

  return success;
}

QMap<int, qint64>
GitIntegration::getBlameTimestamps(const QString &filePath) const {
  QMap<int, qint64> result;
  if (!m_isValid)
    return result;

  bool success;
  QString output = executeGitCommand(
      {"blame", "--line-porcelain", "--", filePath}, &success);
  if (!success)
    return result;

  int currentLine = 0;
  qint64 currentTimestamp = 0;
  static const QRegularExpression headerRe(
      "^([0-9a-f]{7,40})\\s+\\d+\\s+(\\d+)");

  for (const QString &line : output.split('\n')) {
    QRegularExpressionMatch match = headerRe.match(line);
    if (match.hasMatch()) {
      currentLine = match.captured(2).toInt();
    } else if (line.startsWith("author-time ")) {
      currentTimestamp = line.mid(12).toLongLong();
      if (currentLine > 0)
        result[currentLine] = currentTimestamp;
    }
  }

  return result;
}

QList<GitTagInfo> GitIntegration::getTags() const {
  QList<GitTagInfo> result;
  if (!m_isValid)
    return result;

  bool success;
  QString output = executeGitCommand(
      {"tag",
       "--format=%(refname:short)%09%(objectname:short)%09%(*objectname:short)"
       "%09%(objecttype)"},
      &success);

  if (!success)
    return result;

  QStringList lines = output.split('\n', Qt::SkipEmptyParts);

  for (const QString &line : lines) {
    QStringList parts = line.split('\t');
    if (parts.size() < 4)
      continue;

    GitTagInfo info;
    info.name = parts.value(0).trimmed();
    QString objectHash = parts.value(1).trimmed();
    QString derefHash = parts.value(2).trimmed();
    QString objectType = parts.value(3).trimmed();

    info.isAnnotated = (objectType == "tag");
    info.hash =
        info.isAnnotated && !derefHash.isEmpty() ? derefHash : objectHash;

    result.append(info);
  }

  return result;
}

bool GitIntegration::renameBranch(const QString &oldName,
                                  const QString &newName) {
  if (!m_isValid)
    return false;

  bool success;
  QString output =
      executeGitCommand({"branch", "-m", oldName, newName}, &success);

  if (success) {
    emit operationCompleted(
        QString("Renamed branch '%1' to '%2'").arg(oldName, newName));
  } else {
    emit errorOccurred(
        QString("Failed to rename branch: %1").arg(output.trimmed()));
  }

  return success;
}

bool GitIntegration::rebaseBranch(const QString &ontoBranch) {
  if (!m_isValid)
    return false;

  bool success;
  QString output = executeGitCommand({"rebase", ontoBranch}, &success);

  if (success) {
    emit operationCompleted(QString("Rebased onto '%1'").arg(ontoBranch));
  } else {
    emit errorOccurred(QString("Failed to rebase onto '%1': %2")
                           .arg(ontoBranch, output.trimmed()));
  }

  return success;
}

QList<GitReflogEntry> GitIntegration::getReflog(int count) const {
  QList<GitReflogEntry> result;
  if (!m_isValid)
    return result;

  bool success;
  QString output = executeGitCommand(
      {"reflog", QString("--format=%h%x09%gd%x09%gs%x09%s%x09%cr"),
       QString("-n"), QString::number(count)},
      &success);

  if (!success || output.isEmpty())
    return result;

  QStringList lines = output.split('\n', Qt::SkipEmptyParts);

  for (const QString &line : lines) {
    QStringList parts = line.split('\t');
    if (parts.size() < 5)
      continue;

    GitReflogEntry entry;
    entry.shortHash = parts.value(0).trimmed();
    entry.hash = entry.shortHash;
    entry.action = parts.value(2).trimmed();
    entry.subject = parts.value(3).trimmed();
    entry.relativeDate = parts.value(4).trimmed();

    result.append(entry);
  }

  return result;
}

QStringList GitIntegration::getBackupRefs() const {
  QStringList result;
  if (!m_isValid)
    return result;

  bool success;
  QString output = executeGitCommand(
      {"for-each-ref", "--format=%(refname)", "refs/backup/"}, &success);

  if (!success || output.isEmpty())
    return result;

  QStringList lines = output.split('\n', Qt::SkipEmptyParts);
  for (const QString &line : lines) {
    QString trimmed = line.trimmed();
    if (!trimmed.isEmpty())
      result.append(trimmed);
  }

  return result;
}

QStringList GitIntegration::getCommitRefs(const QString &hash) const {
  QStringList result;
  if (!m_isValid)
    return result;

  bool success;
  QString branchOutput = executeGitCommand(
      {"branch", "--all", "--points-at", hash, "--format=%(refname:short)"},
      &success);

  if (success && !branchOutput.isEmpty()) {
    QStringList lines = branchOutput.split('\n', Qt::SkipEmptyParts);
    for (const QString &line : lines) {
      QString trimmed = line.trimmed();
      if (!trimmed.isEmpty())
        result.append(trimmed);
    }
  }

  QString tagOutput = executeGitCommand({"tag", "--points-at", hash}, &success);

  if (success && !tagOutput.isEmpty()) {
    QStringList lines = tagOutput.split('\n', Qt::SkipEmptyParts);
    for (const QString &line : lines) {
      QString trimmed = line.trimmed();
      if (!trimmed.isEmpty())
        result.append(QString("tag: %1").arg(trimmed));
    }
  }

  return result;
}

namespace {

QString readTrimmedFile(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return QString();
  }
  return QString::fromUtf8(file.readAll()).trimmed();
}

QString sequencerProgress(const QString &dir, const QString &currentFile,
                          const QString &totalFile) {
  const QString current = readTrimmedFile(dir + "/" + currentFile);
  const QString total = readTrimmedFile(dir + "/" + totalFile);
  if (current.isEmpty() || total.isEmpty()) {
    return QString();
  }
  return QObject::tr("%1 of %2").arg(current, total);
}

GitOperation detectGitOperation(const QString &gitDir, QString *detail) {
  if (detail) {
    detail->clear();
  }
  if (gitDir.isEmpty()) {
    return GitOperation::None;
  }

  const QString rebaseMerge = gitDir + "/rebase-merge";
  if (QFileInfo::exists(rebaseMerge)) {
    if (detail) {
      *detail = sequencerProgress(rebaseMerge, "msgnum", "end");
    }
    return GitOperation::Rebase;
  }

  const QString rebaseApply = gitDir + "/rebase-apply";
  if (QFileInfo::exists(rebaseApply)) {

    const bool isAm = QFileInfo::exists(rebaseApply + "/applying");
    if (detail) {
      *detail = sequencerProgress(rebaseApply, "next", "last");
    }
    return isAm ? GitOperation::ApplyMailbox : GitOperation::Rebase;
  }

  if (QFileInfo::exists(gitDir + "/CHERRY_PICK_HEAD")) {
    return GitOperation::CherryPick;
  }
  if (QFileInfo::exists(gitDir + "/REVERT_HEAD")) {
    return GitOperation::Revert;
  }
  if (QFileInfo::exists(gitDir + "/MERGE_HEAD")) {
    return GitOperation::Merge;
  }
  if (QFileInfo::exists(gitDir + "/BISECT_LOG")) {
    return GitOperation::Bisect;
  }
  return GitOperation::None;
}

} // namespace

QString GitIntegration::gitDirPath() const {
  if (!m_isValid) {
    return QString();
  }

  bool success = false;
  const QString dir =
      executeGitCommand({"rev-parse", "--absolute-git-dir"}, &success);
  if (success && !dir.isEmpty()) {
    return dir;
  }
  return m_repositoryPath + "/.git";
}

GitRepositoryState GitIntegration::repositoryState() const {
  GitRepositoryState state;
  if (!m_isValid) {
    return state;
  }

  state.valid = true;
  state.repositoryRoot = m_repositoryPath;

  bool success = false;
  const QString status = executeGitCommand(
      {"status", "--porcelain=v2", "--branch", "--untracked-files=all"},
      &success);
  if (success) {
    parseGitStatusPorcelainV2(status, state);
  }

  if (!state.unbornBranch) {
    const QString subject =
        executeGitCommand({"log", "-1", "--format=%s"}, &success);
    if (success) {
      state.headSubject = subject;
    }
  }

  const QString stashes = executeGitCommand({"stash", "list"}, &success);
  if (success) {
    state.stashCount = stashes.split('\n', Qt::SkipEmptyParts).size();
  }

  state.operation = detectGitOperation(gitDirPath(), &state.operationDetail);

  return state;
}

QString GitIntegration::executeGitCommandWithInput(const QStringList &args,
                                                   const QByteArray &input,
                                                   bool *success,
                                                   QString *errorOutput) const {
  if (!m_isValid) {
    if (success) {
      *success = false;
    }
    return QString();
  }

  const QString workingDirectory =
      m_repositoryPath.isEmpty() ? QDir::currentPath() : m_repositoryPath;
  const GitProcessResult result =
      runGitProcess(workingDirectory, args, {}, &input);

  if (errorOutput) {
    *errorOutput = result.error.trimmed();
  }
  if (success) {
    *success = result.succeeded();
  }
  if (!result.started) {
    return QString();
  }

  recordCommand(args, workingDirectory, result.output, result.error,
                result.exitCode);
  return result.timedOut ? QString() : result.output;
}

QString GitIntegration::getWorkingVsHeadDiff(const QString &filePath) const {
  if (!m_isValid) {
    return QString();
  }

  bool success = false;
  const QString output =
      executeGitCommandRaw(patchDiffArgs({"HEAD", "--", filePath}), &success);
  return success ? output : QString();
}

bool GitIntegration::applyPatch(const QString &patch, bool cached,
                                bool reverse) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }
  if (patch.trimmed().isEmpty()) {
    return false;
  }
  if (patch.contains(QChar::ReplacementCharacter)) {
    // Its bytes were lost on the way here, so git would store the wrong ones.
    emit errorOccurred("This file is not UTF-8 text, so parts of it cannot be "
                       "staged or discarded. Use the whole file instead.");
    return false;
  }

  QStringList args{"apply"};
  if (cached) {
    args << "--cached";
  }
  if (reverse) {
    args << "--reverse";
  }

  args << "--recount" << "--unidiff-zero" << "--whitespace=nowarn" << "-";

  bool success = false;
  QString error;
  executeGitCommandWithInput(args, patch.toUtf8(), &success, &error);

  if (!success) {
    emit errorOccurred(error.isEmpty() ? QStringLiteral("git apply failed")
                                       : error);
    return false;
  }

  emit statusChanged();
  return true;
}

QList<GitCommitInfo> GitIntegration::getLogPage(const GitLogOptions &options,
                                                int skip, int limit) const {
  if (!m_isValid || limit <= 0 || skip < 0) {
    return {};
  }

  bool success = false;
  const QString output =
      executeGitCommand(logPageArgs(options, skip, limit), &success);
  if (!success) {
    return {};
  }

  return parseCommitLogOutput(output);
}

void GitIntegration::getLogPageAsync(
    const GitLogOptions &options, int skip, int limit,
    const std::function<void(QList<GitCommitInfo>)> &callback) {
  QPointer<GitIntegration> self(this);
  const QString repoPath = m_isValid ? m_repositoryPath : QString();
  QThreadPool::globalInstance()->start([self, repoPath, options, skip, limit,
                                        callback]() {
    QList<GitCommitInfo> page;
    QList<GitAsyncRecord> records;
    if (!repoPath.isEmpty() && limit > 0 && skip >= 0) {
      const QStringList args = logPageArgs(options, skip, limit);
      const GitProcessResult result = runGitProcess(repoPath, args);
      records.append(GitAsyncRecord{args, result});
      if (result.succeeded()) {
        page = parseCommitLogRecords(result.output);
      }
    }
    QMetaObject::invokeMethod(
        QCoreApplication::instance(),
        [self, callback, page, records, repoPath]() {
          if (!self) {
            return;
          }
          for (const GitAsyncRecord &record : records) {
            self->recordCommand(record.args, repoPath, record.result.output,
                                record.result.error, record.result.exitCode);
          }
          callback(page);
        },
        Qt::QueuedConnection);
  });
}

QMap<QString, QStringList> GitIntegration::getWorktreeAnchors() const {
  QMap<QString, QStringList> anchors;
  const QString here = QDir(m_repositoryPath).absolutePath();
  for (const GitWorktreeCard &card : parseWorktreeList(worktreeListRaw())) {
    if (!card.headHash.isEmpty() && QDir(card.path).absolutePath() != here) {
      anchors[card.headHash] << card.name;
    }
  }
  return anchors;
}

QMap<QString, QStringList> GitIntegration::getStashAnchors() const {
  QMap<QString, QStringList> anchors;
  if (!m_isValid) {
    return anchors;
  }

  bool success = false;
  const QString output = executeGitCommand(
      {"reflog", "show", "--format=%gd%x00%P", "refs/stash"}, &success);
  if (!success) {
    return anchors;
  }

  const QStringList lines = output.split('\n', Qt::SkipEmptyParts);
  for (const QString &line : lines) {
    const QStringList parts = line.split(QChar('\0'));
    if (parts.size() < 2) {
      continue;
    }
    const QStringList parents = parts[1].split(' ', Qt::SkipEmptyParts);
    if (parents.isEmpty()) {
      continue;
    }
    anchors[parents.first()] << parts[0];
  }

  return anchors;
}

bool GitIntegration::createTag(const QString &name, const QString &commitHash,
                               const QString &message) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  QStringList args{"tag"};
  if (!message.isEmpty()) {
    args << "-a" << name << "-m" << message;
  } else {
    args << name;
  }
  if (!commitHash.isEmpty()) {
    args << commitHash;
  }

  bool success = false;
  executeGitCommand(args, &success);
  if (success) {
    emit operationCompleted("Created tag: " + name);
    emit statusChanged();
  } else {
    reportFailure("Failed to create tag: " + name);
  }
  return success;
}

bool GitIntegration::deleteTag(const QString &name) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success = false;
  executeGitCommand({"tag", "-d", name}, &success);
  if (success) {
    emit operationCompleted("Deleted tag: " + name);
    emit statusChanged();
  } else {
    reportFailure("Failed to delete tag: " + name);
  }
  return success;
}

QString GitIntegration::getMergeBase(const QString &refA,
                                     const QString &refB) const {
  if (!m_isValid || refA.isEmpty() || refB.isEmpty()) {
    return QString();
  }

  bool success = false;
  const QString output =
      executeGitCommand({"merge-base", refA, refB}, &success);
  return success ? output.trimmed() : QString();
}

GitSyncState GitIntegration::syncState(int maxCommits) const {
  GitSyncState state;
  if (!m_isValid) {
    return state;
  }

  state.valid = true;

  bool success = false;
  const QString head =
      executeGitCommand({"rev-parse", "--abbrev-ref", "HEAD"}, &success);
  if (!success) {
    return state;
  }
  if (head == QLatin1String("HEAD")) {
    state.detachedHead = true;
    return state;
  }
  state.branch = head;

  state.remoteBranch = state.branch;
  const QString upstream = executeGitCommand(
      {"rev-parse", "--abbrev-ref", "--symbolic-full-name", "@{upstream}"},
      &success);
  if (!success || upstream.isEmpty()) {
    const QList<GitRemoteInfo> remotes = getRemotes();
    const bool hasOrigin = std::any_of(
        remotes.cbegin(), remotes.cend(), [](const GitRemoteInfo &remote) {
          return remote.name == QLatin1String("origin");
        });
    state.remote = hasOrigin || remotes.isEmpty() ? QStringLiteral("origin")
                                                  : remotes.first().name;
    return state;
  }
  // A remote's name can contain a slash, so do not cut the upstream's name.
  state.remote = executeGitCommand(
      {"config", "--get", QStringLiteral("branch.%1.remote").arg(head)},
      &success);
  const QString merge = executeGitCommand(
      {"config", "--get", QStringLiteral("branch.%1.merge").arg(head)},
      &success);
  if (merge.startsWith(QLatin1String("refs/heads/")))
    state.remoteBranch = merge.mid(11);
  state.upstream = upstream;
  state.hasUpstream = true;

  state.mergeBase = getMergeBase(QStringLiteral("HEAD"), upstream);

  state.incoming =
      getCommitLogPage(QStringLiteral("HEAD..%1").arg(upstream), 0, maxCommits);
  state.outgoing =
      getCommitLogPage(QStringLiteral("%1..HEAD").arg(upstream), 0, maxCommits);

  return state;
}

GitPullStrategy GitIntegration::configuredPullStrategy() const {
  if (!m_isValid) {
    return GitPullStrategy::Merge;
  }

  bool success = false;
  const QString rebase =
      executeGitCommand({"config", "--get", "pull.rebase"}, &success);
  const QString ff =
      executeGitCommand({"config", "--get", "pull.ff"}, &success);
  return parsePullStrategyConfig(rebase, ff);
}

bool GitIntegration::pullWithStrategy(const QString &remoteName,
                                      const QString &branchName,
                                      GitPullStrategy strategy) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  QStringList args{"pull"};
  switch (strategy) {
  case GitPullStrategy::Merge:
    args << "--no-rebase";
    break;
  case GitPullStrategy::Rebase:
    args << "--rebase";
    break;
  case GitPullStrategy::FastForwardOnly:
    args << "--ff-only";
    break;
  }
  if (!remoteName.isEmpty()) {
    args << remoteName;
    if (!branchName.isEmpty()) {
      args << branchName;
    }
  }

  bool success = false;
  executeGitCommand(args, &success);

  if (success) {
    updateCurrentBranch();
    emit operationCompleted("Pulled from " + remoteName);
    emit pullCompleted(remoteName, branchName);
    emit statusChanged();
  } else {
    reportFailure("Failed to pull from " + remoteName);
  }
  return success;
}

bool GitIntegration::pushWithForce(const QString &remoteName,
                                   const QString &branchName, bool setUpstream,
                                   GitPushForce force) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  QStringList args{"push"};
  switch (force) {
  case GitPushForce::None:
    break;
  case GitPushForce::WithLease:
    args << "--force-with-lease";
    break;
  case GitPushForce::Force:
    args << "--force";
    break;
  }
  if (setUpstream) {
    args << "--set-upstream";
  }
  if (!remoteName.isEmpty()) {
    args << remoteName;
    if (!branchName.isEmpty()) {
      args << branchName;
    }
  }

  bool success = false;
  executeGitCommand(args, &success);

  if (success) {
    emit operationCompleted("Pushed to " + remoteName);
    emit pushCompleted(remoteName, branchName);
    emit statusChanged();
  } else {
    reportFailure("Failed to push to " + remoteName);
  }
  return success;
}

bool GitIntegration::setUpstreamBranch(const QString &remoteName,
                                       const QString &branchName) {
  if (!m_isValid || remoteName.isEmpty() || branchName.isEmpty()) {
    return false;
  }

  bool success = false;
  executeGitCommand(
      {"branch", "--set-upstream-to", remoteName + "/" + branchName}, &success);

  if (success) {
    emit operationCompleted("Upstream set to " + remoteName + "/" + branchName);
    emit statusChanged();
  } else {
    reportFailure("Failed to set upstream to " + remoteName + "/" + branchName);
  }
  return success;
}

bool GitIntegration::unstageAll() {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success = false;
  // With a pathspec, reset keeps an unfinished merge; "--mixed HEAD" ends it.
  executeGitCommand({"reset", "--quiet", "--", "."}, &success);
  if (success) {
    emit statusChanged();
  }
  return success;
}

QList<GitFileRevision>
GitIntegration::getFileTimeline(const QString &filePath,
                                const GitFileTimelineOptions &options, int skip,
                                int limit) const {
  if (!m_isValid || filePath.isEmpty() || limit <= 0 || skip < 0) {
    return {};
  }

  const QString format = "%x01%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s%x00%P";

  QStringList base{"log", QString("--skip=%1").arg(skip),
                   QString("--max-count=%1").arg(limit),
                   QString("--pretty=format:%1").arg(format)};
  if (options.followRenames) {

    base << "--follow";
  }
  if (options.firstParentOnly) {
    base << "--first-parent";
  }
  if (options.allBranches) {
    base << "--branches" << "--tags" << "--remotes";
  }
  if (!options.author.isEmpty()) {
    base << QString("--author=%1").arg(options.author);
  }
  if (!options.since.isEmpty()) {
    base << QString("--since=%1").arg(options.since);
  }
  if (!options.until.isEmpty()) {
    base << QString("--until=%1").arg(options.until);
  }

  QStringList nameArgs = base;
  nameArgs << "--name-status" << "--" << filePath;
  QStringList statArgs = base;
  statArgs << "--numstat" << "--" << filePath;

  bool success = false;
  const QString nameStatus = executeGitCommand(nameArgs, &success);
  if (!success) {
    return {};
  }
  const QString numstat = executeGitCommand(statArgs, &success);

  QList<GitFileRevision> revisions =
      parseFileTimeline(nameStatus, success ? numstat : QString());

  if (options.hasLineRange()) {

    QSet<QString> touching;
    for (const GitCommitInfo &commit : getLineHistory(
             filePath, options.lineRangeStart, options.lineRangeEnd)) {
      touching.insert(commit.hash);
    }
    QList<GitFileRevision> filtered;
    for (const GitFileRevision &revision : revisions) {
      if (touching.contains(revision.commit.hash)) {
        filtered.append(revision);
      }
    }
    revisions = filtered;
  }

  return revisions;
}

QStringList GitIntegration::predictMergeConflicts(const QString &refA,
                                                  const QString &refB) const {
  if (!m_isValid || refA.isEmpty() || refB.isEmpty()) {
    return {};
  }

  bool success = false;
  const QString output = executeGitCommand(
      {"merge-tree", "--write-tree", "--name-only", refA, refB}, &success);
  if (success) {

    return {};
  }
  if (output.trimmed().isEmpty()) {

    return {};
  }
  return parseMergeTreeConflicts(output);
}

QList<GitCommitInfo>
GitIntegration::getUnreachableAfterDelete(const QString &branchName,
                                          int maxCount) const {
  if (!m_isValid || branchName.isEmpty()) {
    return {};
  }

  const QString format = "%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s%x00%P";
  QStringList args = {"log", QString("--max-count=%1").arg(maxCount),
                      QString("--pretty=format:%1").arg(format), branchName,
                      "--not"};

  bool success = false;
  const QString refs =
      executeGitCommand({"for-each-ref", "--format=%(refname)", "refs/heads",
                         "refs/remotes", "refs/tags"},
                        &success);
  if (!success) {
    return {};
  }

  const QString selfRef = QStringLiteral("refs/heads/%1").arg(branchName);
  bool haveOther = false;
  for (const QString &ref : refs.split('\n', Qt::SkipEmptyParts)) {
    if (ref == selfRef) {
      continue;
    }
    args << ref;
    haveOther = true;
  }
  if (!haveOther) {

    args.removeAll(QStringLiteral("--not"));
  }

  const QString output = executeGitCommand(args, &success);
  if (!success) {
    return {};
  }
  return parseCommitLogOutput(output);
}

bool GitIntegration::cherryPickNoCommit(const QString &commitHash) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }

  bool success = false;
  executeGitCommand({"cherry-pick", "-n", commitHash}, &success);
  if (success) {
    emit operationCompleted("Applied " + commitHash.left(7) +
                            " without committing");
    emit statusChanged();
  } else {
    reportFailure("Failed to apply " + commitHash.left(7));
  }
  return success;
}

QList<GitCommitInfo> GitIntegration::getCommitsWithoutRef(int maxCount) const {
  if (!m_isValid) {
    return {};
  }

  const QString format = "%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s%x00%P";
  bool success = false;
  const QString output =
      executeGitCommand({"log", QString("--max-count=%1").arg(maxCount),
                         QString("--pretty=format:%1").arg(format), "HEAD",
                         "--not", "--branches", "--tags", "--remotes"},
                        &success);
  if (!success) {
    return {};
  }
  return parseCommitLogOutput(output);
}

QString
GitIntegration::worktreeDirtySummary(const QString &worktreePath) const {
  if (!m_isValid || worktreePath.isEmpty()) {
    return QString();
  }

  bool success = false;
  const QString output = executeGitCommandAtPath(
      worktreePath, {"status", "--porcelain", "-uall"}, &success);
  if (!success) {
    return QString();
  }

  QStringList paths;
  for (const QString &line : output.split('\n', Qt::SkipEmptyParts)) {
    const QString entry = line.trimmed();
    const int space = entry.indexOf(QLatin1Char(' '));
    if (space > 0) {
      paths << entry.mid(space + 1).trimmed();
    }
  }
  return paths.join(QStringLiteral(", "));
}

QString GitIntegration::executeGitCommandWithEnv(
    const QStringList &args, const QMap<QString, QString> &extraEnv,
    bool *success, QString *errorOutput, bool *timedOut) const {
  if (timedOut) {
    *timedOut = false;
  }
  if (!m_isValid) {
    if (success) {
      *success = false;
    }
    return QString();
  }

  const QString workingDirectory =
      m_repositoryPath.isEmpty() ? QDir::currentPath() : m_repositoryPath;
  const GitProcessResult result =
      runGitProcess(workingDirectory, args, extraEnv);

  if (errorOutput) {
    *errorOutput = result.error.trimmed();
  }
  if (success) {
    *success = result.succeeded();
  }
  if (timedOut) {
    *timedOut = result.timedOut;
  }
  if (!result.started) {
    return QString();
  }

  recordCommand(args, workingDirectory, result.output, result.error,
                result.exitCode);
  return result.timedOut ? QString() : result.output;
}

QString
GitIntegration::prepareRebaseHelpers(const QString &todoText,
                                     const GitRebaseMessages &messages) const {
  const QString gitDir = gitDirPath();
  if (gitDir.isEmpty()) {
    return QString();
  }

  const QString dir = gitDir + "/lightpad-rebase";
  QDir(dir).removeRecursively();
  QDir().mkpath(dir);

  const auto writeFile = [](const QString &path, const QString &content,
                            bool executable) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
      return false;
    }
    file.write(content.toUtf8());
    file.close();
    if (executable) {
      file.setPermissions(file.permissions() | QFileDevice::ExeOwner |
                          QFileDevice::ExeGroup);
    }
    return true;
  };

  if (!writeFile(dir + "/todo", todoText, false)) {
    return QString();
  }

  for (const auto &[hash, message] : messages) {
    writeFile(dir + QStringLiteral("/msg-") + hash, message, false);
  }

  writeFile(dir + "/seq-editor.sh",
            QStringLiteral("#!/bin/sh\ncat %1 > \"$1\"\n")
                .arg(shellQuote(dir + "/todo")),
            true);

  // Git also opens the editor for a commit whose conflicts were just resolved,
  // so the message has to be looked up by the commit being replayed.
  writeFile(dir + "/msg-editor.sh",
            QStringLiteral("#!/bin/sh\n"
                           "d=%1\n"
                           "read_done() { while read -r c h r; do"
                           " cmd=$c; hash=$h; done; }\n"
                           "read_done < \"$d/../rebase-merge/done\"\n"
                           "case \"$cmd\" in reword|squash|fixup) ;;"
                           " *) exit 0 ;; esac\n"
                           "for f in \"$d\"/msg-*; do\n"
                           "  case \"${f##*/msg-}\" in\n"
                           "    \"$hash\"*) cat \"$f\" > \"$1\" ;;\n"
                           "  esac\n"
                           "done\n"
                           "exit 0\n")
                .arg(shellQuote(dir)),
            true);

  return dir;
}

QMap<QString, QString> GitIntegration::rebaseHelperEnvironment() const {
  const QString dir = gitDirPath() + "/lightpad-rebase";
  QMap<QString, QString> env;
  if (QFileInfo::exists(dir + "/seq-editor.sh")) {
    env.insert("GIT_SEQUENCE_EDITOR", shellQuote(dir + "/seq-editor.sh"));
    env.insert("GIT_EDITOR", shellQuote(dir + "/msg-editor.sh"));

    // Git removes lines that start with "#" from an edited message, and "#42"
    // may well start one.
    QString starts;
    for (const QFileInfo &message : QDir(dir).entryInfoList({"msg-*"})) {
      QFile file(message.filePath());
      if (message.suffix() == QLatin1String("sh") ||
          !file.open(QIODevice::ReadOnly))
        continue;
      for (const QByteArray &line : file.readAll().split('\n'))
        starts += line.isEmpty() ? QString() : QString(QLatin1Char(line[0]));
    }
    if (starts.contains(QLatin1Char('#'))) {
      for (const QChar mark : QStringLiteral(";@!$%^&|:~")) {
        if (starts.contains(mark))
          continue;
        const int count = qEnvironmentVariableIntValue("GIT_CONFIG_COUNT");
        env.insert("GIT_CONFIG_COUNT", QString::number(count + 1));
        env.insert(QString("GIT_CONFIG_KEY_%1").arg(count), "core.commentChar");
        env.insert(QString("GIT_CONFIG_VALUE_%1").arg(count), mark);
        break;
      }
    }
  }
  return env;
}

bool GitIntegration::startInteractiveRebase(const QString &onto,
                                            const GitRebasePlan &plan) {
  if (!m_isValid) {
    emit errorOccurred("Not in a git repository");
    return false;
  }
  if (plan.isEmpty() || !canRewriteHistory()) {
    return false;
  }

  const QString dir =
      prepareRebaseHelpers(plan.todoText(), plan.pendingMessages());
  if (dir.isEmpty()) {
    emit errorOccurred("Could not prepare the rebase plan");
    return false;
  }

  QString error;
  const bool success = runRebaseWithHelpers({"rebase", "-i", onto}, &error);

  if (success && isRebaseInProgress()) {
    updateCurrentBranch();
    emit operationCompleted("Rebase stopped — resolve and continue");
  } else if (success) {
    updateCurrentBranch();
    emit operationCompleted("Rebase finished");
  } else if (isRebaseInProgress()) {

    emit operationCompleted("Rebase stopped — resolve and continue");
  } else {
    emit errorOccurred(error.isEmpty() ? QStringLiteral("Rebase failed")
                                       : error);
  }

  emit statusChanged();
  return success;
}

bool GitIntegration::runRebaseWithHelpers(const QStringList &args,
                                          QString *errorOutput) {
  bool success = false;
  bool timedOut = false;
  QString error;
  executeGitCommandWithEnv(args, rebaseHelperEnvironment(), &success, &error,
                           &timedOut);
  if (timedOut) {
    success = false;
    if (isRebaseInProgress()) {
      executeGitCommand({"rebase", "--abort"}, nullptr);
      error += QStringLiteral("; the rebase was aborted");
    }
  }
  if (errorOutput) {
    *errorOutput = error;
  }
  return success;
}

bool GitIntegration::rebaseContinue() {
  if (!m_isValid) {
    return false;
  }
  QMap<QString, QString> env = rebaseHelperEnvironment();
  if (!env.contains("GIT_EDITOR")) {
    env.insert("GIT_EDITOR", "true");
  }
  bool success = false;
  QString error;
  executeGitCommandWithEnv({"rebase", "--continue"}, env, &success, &error);
  if (!success && !isRebaseInProgress()) {
    emit errorOccurred(error.isEmpty() ? QStringLiteral("Could not continue")
                                       : error);
  }
  updateCurrentBranch();
  emit statusChanged();
  return success;
}

bool GitIntegration::rebaseSkip() {
  if (!m_isValid) {
    return false;
  }
  bool success = false;
  executeGitCommandWithEnv({"rebase", "--skip"}, rebaseHelperEnvironment(),
                           &success);
  updateCurrentBranch();
  emit statusChanged();
  return success;
}

bool GitIntegration::rebaseAbort() {
  if (!m_isValid) {
    return false;
  }
  bool success = false;
  executeGitCommand({"rebase", "--abort"}, &success);
  updateCurrentBranch();
  emit statusChanged();
  return success;
}

bool GitIntegration::isRebaseInProgress() const {
  const QString gitDir = gitDirPath();
  if (gitDir.isEmpty()) {
    return false;
  }
  return QFileInfo::exists(gitDir + "/rebase-merge") ||
         QFileInfo::exists(gitDir + "/rebase-apply");
}

bool GitIntegration::rebaseProgress(int &current, int &total) const {
  current = 0;
  total = 0;

  const QString gitDir = gitDirPath();
  if (gitDir.isEmpty()) {
    return false;
  }

  const auto readInt = [](const QString &path, int *value) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      return false;
    }
    bool ok = false;
    const int parsed = QString::fromUtf8(file.readAll()).trimmed().toInt(&ok);
    if (ok) {
      *value = parsed;
    }
    return ok;
  };

  const QString merge = gitDir + "/rebase-merge";
  if (QFileInfo::exists(merge)) {
    return readInt(merge + "/msgnum", &current) &&
           readInt(merge + "/end", &total);
  }
  const QString apply = gitDir + "/rebase-apply";
  if (QFileInfo::exists(apply)) {
    return readInt(apply + "/next", &current) &&
           readInt(apply + "/last", &total);
  }
  return false;
}

QList<QPair<QString, QString>> GitIntegration::unmergedEntries() const {
  if (!m_isValid) {
    return {};
  }

  bool success = false;
  const QString output = executeGitCommand(
      {"status", "--porcelain=v2", "-z", "--untracked-files=no"}, &success);
  if (!success) {
    return {};
  }
  return parseUnmergedEntries(output);
}

QString GitIntegration::stageContent(const QString &filePath, int stage) const {
  if (!m_isValid || filePath.isEmpty() || stage < 1 || stage > 3) {
    return QString();
  }

  bool success = false;
  const QString content = executeGitCommand(
      {"show", QStringLiteral(":%1:%2").arg(stage).arg(filePath)}, &success);

  return success ? content : QString();
}

QString GitIntegration::workingFileContent(const QString &filePath) const {
  if (!m_isValid || filePath.isEmpty()) {
    return QString();
  }

  QFile file(QDir(m_repositoryPath).filePath(filePath));
  if (!file.open(QIODevice::ReadOnly)) {
    return QString();
  }
  return QString::fromUtf8(file.readAll());
}

GitConflictIdentities GitIntegration::conflictIdentities() const {
  GitConflictIdentities identities;
  if (!m_isValid) {
    return identities;
  }

  const QString gitDir = gitDirPath();
  const auto readRef = [&](const QString &relative) {
    QFile file(gitDir + "/" + relative);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
      return QString();
    }
    return QString::fromUtf8(file.readAll()).trimmed();
  };
  const auto describe = [&](const QString &hash, QString *author,
                            QString *subject) {
    if (hash.isEmpty()) {
      return;
    }
    const GitCommitInfo info = getCommitDetails(hash);
    *author = info.author;
    *subject = info.subject;
  };

  QString oursRef = QStringLiteral("HEAD");
  QString theirsRef;

  if (QFileInfo::exists(gitDir + "/rebase-merge")) {

    const QString onto = readRef("rebase-merge/onto");
    const QString headName = readRef("rebase-merge/head-name");
    identities.oursLabel =
        headName.isEmpty() ? tr("the branch being replayed onto")
                           : tr("%1 (replaying onto)")
                                 .arg(headName.section(QLatin1Char('/'), 2));
    oursRef = onto.isEmpty() ? QStringLiteral("HEAD") : onto;
    theirsRef = readRef("REBASE_HEAD");
    identities.theirsLabel = tr("the commit being replayed");
  } else if (QFileInfo::exists(gitDir + "/CHERRY_PICK_HEAD")) {
    theirsRef = readRef("CHERRY_PICK_HEAD");
    identities.oursLabel = tr("%1 (current branch)").arg(m_currentBranch);
    identities.theirsLabel = tr("the commit being copied");
  } else if (QFileInfo::exists(gitDir + "/REVERT_HEAD")) {
    theirsRef = readRef("REVERT_HEAD");
    identities.oursLabel = tr("%1 (current branch)").arg(m_currentBranch);
    identities.theirsLabel = tr("the commit being undone");
  } else {
    theirsRef = readRef("MERGE_HEAD");
    identities.oursLabel = tr("%1 (current branch)").arg(m_currentBranch);
    identities.theirsLabel = tr("the branch being merged in");
  }

  identities.oursHash = getCommitDetails(oursRef).hash;
  identities.theirsHash =
      theirsRef.isEmpty() ? QString() : getCommitDetails(theirsRef).hash;
  describe(identities.oursHash, &identities.oursAuthor,
           &identities.oursSubject);
  describe(identities.theirsHash, &identities.theirsAuthor,
           &identities.theirsSubject);

  if (!identities.oursHash.isEmpty() && !identities.theirsHash.isEmpty()) {
    identities.mergeBase =
        getMergeBase(identities.oursHash, identities.theirsHash);
    if (!identities.mergeBase.isEmpty()) {
      identities.mergeBaseSubject =
          getCommitDetails(identities.mergeBase).subject;
    }
  }

  if (!identities.theirsLabel.isEmpty() && !identities.theirsHash.isEmpty()) {
    const QStringList refs = getCommitRefs(identities.theirsHash);
    if (!refs.isEmpty()) {
      identities.theirsLabel =
          tr("%1 (%2)").arg(refs.first(), identities.theirsLabel);
    }
  }

  return identities;
}

bool GitIntegration::resolveConflictWith(const QString &filePath,
                                         const QString &content) {
  return writeWorkingFile(filePath, content) && markConflictResolved(filePath);
}

QList<GitCommitInfo> GitIntegration::getFileLogRange(const QString &filePath,
                                                     const QString &range,
                                                     int maxCount) const {
  if (!m_isValid || filePath.isEmpty() || range.isEmpty()) {
    return {};
  }

  const QString format = "%H%x00%h%x00%an%x00%ae%x00%aI%x00%ar%x00%s%x00%P";
  bool success = false;
  const QString output = executeGitCommand(
      {"log", QString("--max-count=%1").arg(maxCount),
       QString("--pretty=format:%1").arg(format), range, "--", filePath},
      &success);
  if (!success) {
    return {};
  }
  return parseCommitLogOutput(output);
}

QString GitIntegration::reflogRaw(int count) const {
  if (!m_isValid) {
    return QString();
  }

  bool success = false;
  const QString output =
      executeGitCommand({"reflog", QString("--max-count=%1").arg(count),
                         "--format=%gd%x00%gs%x00%H%x00%s%x00%ar"},
                        &success);
  return success ? output : QString();
}

bool GitIntegration::isCommitReachable(const QString &commitHash) const {
  if (!m_isValid || commitHash.isEmpty()) {
    return false;
  }

  bool success = false;
  const QString branches = executeGitCommand(
      {"branch", "--all", "--contains", commitHash}, &success);
  if (success && !branches.trimmed().isEmpty()) {
    return true;
  }

  const QString tags =
      executeGitCommand({"tag", "--contains", commitHash}, &success);
  return success && !tags.trimmed().isEmpty();
}

QList<GitStashDetail> GitIntegration::stashDetails() const {
  QList<GitStashDetail> details;
  if (!m_isValid) {
    return details;
  }

  bool success = false;
  const QString output = executeGitCommand(
      {"reflog", "show", "--format=%gd%x00%gs%x00%H%x00%P%x00%ar",
       "refs/stash"},
      &success);
  if (!success) {
    return details;
  }

  int index = 0;
  for (const QString &line :
       output.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
    const QStringList fields = line.split(QChar(0));
    if (fields.size() < 5) {
      continue;
    }

    GitStashDetail detail;
    detail.index = index++;
    detail.commitHash = fields.at(2);
    detail.relativeDate = fields.at(4);

    const QStringList parents =
        fields.at(3).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    detail.parentCount = parents.size();
    if (!parents.isEmpty()) {
      detail.baseHash = parents.first();
      detail.baseSubject = getCommitDetails(detail.baseHash).subject;
    }

    const QString subject = fields.at(1);
    const int colon = subject.indexOf(QLatin1Char(':'));
    if (colon > 0) {
      QString prefix = subject.left(colon).trimmed();
      detail.message = subject.mid(colon + 1).trimmed();
      if (prefix.startsWith(QLatin1String("WIP on "), Qt::CaseInsensitive)) {
        prefix = prefix.mid(7);
      } else if (prefix.startsWith(QLatin1String("On "), Qt::CaseInsensitive)) {
        prefix = prefix.mid(3);
      }
      detail.branch = prefix.trimmed();
    } else {
      detail.message = subject;
    }

    details.append(detail);
  }

  return details;
}

QString GitIntegration::stashNumstat(int index) const {
  if (!m_isValid) {
    return QString();
  }
  bool success = false;
  const QString output = executeGitCommand(
      {"stash", "show", "--numstat", QStringLiteral("stash@{%1}").arg(index)},
      &success);
  return success ? output : QString();
}

QString GitIntegration::stashNameStatus(int index) const {
  if (!m_isValid) {
    return QString();
  }
  bool success = false;
  const QString output =
      executeGitCommand({"stash", "show", "--name-status",
                         QStringLiteral("stash@{%1}").arg(index)},
                        &success);
  return success ? output : QString();
}

QString GitIntegration::stashDiff(int index) const {
  if (!m_isValid) {
    return QString();
  }
  bool success = false;
  const QString output = executeGitCommand(
      {"stash", "show", "-p", QStringLiteral("stash@{%1}").arg(index)},
      &success);
  return success ? output : QString();
}

bool GitIntegration::stashPaths(const QStringList &paths,
                                const QString &message, bool includeUntracked) {
  if (!m_isValid || paths.isEmpty()) {
    return false;
  }

  QStringList args{"stash", "push"};
  if (includeUntracked) {
    args << "--include-untracked";
  }
  if (!message.isEmpty()) {
    args << "-m" << message;
  }
  args << "--";
  args += paths;

  bool success = false;
  executeGitCommand(args, &success);
  if (success) {
    emit operationCompleted("Stashed " + QString::number(paths.size()) +
                            " path(s)");
    emit statusChanged();
  } else {
    reportFailure("Could not stash the selected paths");
  }
  return success;
}

bool GitIntegration::restoreStashPaths(int index, const QStringList &paths) {
  if (!m_isValid || paths.isEmpty()) {
    return false;
  }

  QStringList args{"checkout", QStringLiteral("stash@{%1}").arg(index), "--"};
  args += paths;

  bool success = false;
  executeGitCommand(args, &success);
  if (success) {
    emit operationCompleted("Restored " + QString::number(paths.size()) +
                            " path(s) from the stash");
    emit statusChanged();
  } else {
    reportFailure("Could not restore those paths from the stash");
  }
  return success;
}

bool GitIntegration::stashBranch(const QString &branchName, int index) {
  if (!m_isValid || branchName.isEmpty()) {
    return false;
  }

  bool success = false;
  executeGitCommand(
      {"stash", "branch", branchName, QStringLiteral("stash@{%1}").arg(index)},
      &success);
  if (success) {
    updateCurrentBranch();
    emit operationCompleted("Created " + branchName + " from the stash");
    emit statusChanged();
  } else {
    reportFailure("Could not create a branch from the stash");
  }
  return success;
}

namespace {

constexpr int MAX_COMMAND_HISTORY = 500;
const char *MIRROR_MODE_KEY = "git/commandMirrorMode";
} // namespace

void GitIntegration::reportFailure(const QString &message) {
  QStringList reason;
  for (const QString &line : m_lastError.split('\n')) {
    if (!line.trimmed().isEmpty() && !line.startsWith(QLatin1String("hint:")))
      reason << line.trimmed();
  }
  const QString details = reason.join('\n');
  emit errorOccurred(details.isEmpty() || message.contains(details)
                         ? message
                         : message + '\n' + details);
}

void GitIntegration::recordCommand(const QStringList &args,
                                   const QString &workingDirectory,
                                   const QString &output, const QString &error,
                                   int exitCode) const {
  GitCommandRecord record;
  record.args = args;
  record.workingDirectory = workingDirectory;

  record.output = redactSecrets(output);
  record.error = redactSecrets(error);
  record.exitCode = exitCode;
  record.succeeded = exitCode == 0;
  record.when = QDateTime::currentDateTime();

  m_lastError = record.succeeded ? QString() : record.error;

  {
    QMutexLocker locker(&m_commandHistoryMutex);
    m_commandHistory.append(record);
    while (m_commandHistory.size() > MAX_COMMAND_HISTORY) {
      m_commandHistory.removeFirst();
    }
  }

  GitIntegration *self = const_cast<GitIntegration *>(this);
  emit self->commandExecuted(record);
}

QList<GitCommandRecord> GitIntegration::commandHistory() const {
  QMutexLocker locker(&m_commandHistoryMutex);
  return m_commandHistory;
}

void GitIntegration::clearCommandHistory() {
  QMutexLocker locker(&m_commandHistoryMutex);
  m_commandHistory.clear();
}

GitCommandMirrorMode GitIntegration::mirrorMode() {
  QSettings settings("Lightpad", "Lightpad");
  return static_cast<GitCommandMirrorMode>(
      settings
          .value(QString::fromLatin1(MIRROR_MODE_KEY),
                 static_cast<int>(GitCommandMirrorMode::Hidden))
          .toInt());
}

void GitIntegration::setMirrorMode(GitCommandMirrorMode mode) {
  QSettings settings("Lightpad", "Lightpad");
  settings.setValue(QString::fromLatin1(MIRROR_MODE_KEY),
                    static_cast<int>(mode));
}

QString GitIntegration::branchRefDetails() const {
  if (!m_isValid) {
    return QString();
  }

  bool success = false;
  const QString output = executeGitCommand(
      {"for-each-ref",
       "--format=%(refname)%00%(objectname)%00%(committerdate:relative)%00"
       "%(upstream:short)%00%(upstream:track)%00%(HEAD)",
       "refs/heads", "refs/remotes"},
      &success);
  return success ? output : QString();
}

QSet<QString> GitIntegration::mergedBranchNames(const QString &baseRef) const {
  QSet<QString> merged;
  if (!m_isValid || baseRef.isEmpty()) {
    return merged;
  }

  bool success = false;
  const QString output = executeGitCommand(
      {"branch", "--all", "--merged", baseRef, "--format=%(refname:short)"},
      &success);
  if (!success) {
    return merged;
  }

  for (const QString &line : output.split('\n', Qt::SkipEmptyParts)) {
    merged.insert(line.trimmed());
  }
  return merged;
}

QMap<QString, QString> GitIntegration::branchWorktreePaths() const {
  QMap<QString, QString> paths;
  for (const GitWorktreeCard &card : parseWorktreeList(worktreeListRaw())) {
    if (!card.branch.isEmpty()) {
      paths.insert(card.branch, card.path);
    }
  }
  return paths;
}

int GitIntegration::countCommitsNotIn(const QString &ref,
                                      const QString &baseRef) const {
  if (!m_isValid || ref.isEmpty() || baseRef.isEmpty()) {
    return 0;
  }

  bool success = false;
  const QString output = executeGitCommand(
      {"rev-list", "--count", QStringLiteral("%1..%2").arg(baseRef, ref)},
      &success);
  return success ? output.trimmed().toInt() : 0;
}

bool GitIntegration::unsetUpstream(const QString &branchName) {
  if (!m_isValid || branchName.isEmpty()) {
    return false;
  }

  bool success = false;
  executeGitCommand({"branch", "--unset-upstream", branchName}, &success);
  if (success) {
    emit operationCompleted(branchName + " no longer tracks anything");
    emit statusChanged();
  } else {
    reportFailure("Could not clear the upstream of " + branchName);
  }
  return success;
}

QString GitIntegration::worktreeListRaw() const {
  if (!m_isValid) {
    return QString();
  }
  bool success = false;
  const QString output =
      executeGitCommand({"worktree", "list", "--porcelain"}, &success);
  return success ? output : QString();
}

GitRepositoryState
GitIntegration::worktreeState(const QString &worktreePath) const {
  GitRepositoryState state;
  if (!m_isValid || worktreePath.isEmpty()) {
    return state;
  }

  bool success = false;
  const QString status = executeGitCommandAtPath(
      worktreePath,
      {"status", "--porcelain=v2", "--branch", "--untracked-files=all"},
      &success);
  if (!success) {
    return state;
  }

  state.valid = true;
  state.repositoryRoot = worktreePath;
  parseGitStatusPorcelainV2(status, state);

  const QString subject = executeGitCommandAtPath(
      worktreePath, {"log", "-1", "--format=%s"}, &success);
  if (success) {
    state.headSubject = subject;
  }
  return state;
}

bool GitIntegration::pruneWorktrees() {
  if (!m_isValid) {
    return false;
  }
  bool success = false;
  executeGitCommand({"worktree", "prune"}, &success);
  if (success) {
    emit operationCompleted("Pruned stale worktree entries");
    emit statusChanged();
  }
  return success;
}

bool GitIntegration::isBisecting() const {
  const QString gitDir = gitDirPath();
  return !gitDir.isEmpty() && QFileInfo::exists(gitDir + "/BISECT_LOG");
}

QString GitIntegration::bisectStart(const QString &badRef,
                                    const QString &goodRef) {
  if (!m_isValid || badRef.isEmpty() || goodRef.isEmpty()) {
    return QString();
  }

  bool success = false;

  const QString output =
      executeGitCommand({"bisect", "start", badRef, goodRef}, &success);
  if (success) {
    emit operationCompleted("Bisect started");
  } else {
    emit errorOccurred("Could not start the bisect");
  }
  emit statusChanged();
  return output;
}

QString GitIntegration::bisectMark(const QString &verdict) {
  if (!m_isValid || verdict.isEmpty()) {
    return QString();
  }

  bool success = false;
  const QString output = executeGitCommand({"bisect", verdict}, &success);
  updateCurrentBranch();
  emit statusChanged();
  return output;
}

QString GitIntegration::bisectLog() const {
  if (!m_isValid) {
    return QString();
  }
  bool success = false;
  const QString output = executeGitCommand({"bisect", "log"}, &success);
  return success ? output : QString();
}

bool GitIntegration::bisectReset() {
  if (!m_isValid) {
    return false;
  }
  bool success = false;
  executeGitCommand({"bisect", "reset"}, &success);
  updateCurrentBranch();
  emit statusChanged();
  return success;
}

QString GitIntegration::bisectRun(const QString &command, int *exitCode) {
  if (!m_isValid || command.trimmed().isEmpty()) {
    return QString();
  }

  QProcess process;
  process.setWorkingDirectory(m_repositoryPath);
  process.setProcessEnvironment(gitProcessEnvironment());
  process.setProcessChannelMode(QProcess::MergedChannels);

  process.start("git", {"bisect", "run", "sh", "-c", command});

  if (!process.waitForFinished(GIT_LONG_COMMAND_TIMEOUT_MS)) {
    process.kill();
    process.waitForFinished(1000);
    emit errorOccurred("The bisect run took too long and was stopped");
    if (exitCode) {
      *exitCode = -1;
    }
    return QString();
  }

  if (exitCode) {
    *exitCode = process.exitCode();
  }
  const QString output = QString::fromUtf8(process.readAll());
  recordCommand({"bisect", "run", "sh", "-c", command}, m_repositoryPath,
                output, QString(), process.exitCode());
  emit statusChanged();
  return output;
}

void GitIntegration::bisectRunAsync(
    const QString &command, const std::function<void(QString, int)> &callback) {
  if (!m_isValid || command.trimmed().isEmpty()) {
    if (callback) {
      callback(QString(), -1);
    }
    return;
  }

  const QStringList args{"bisect", "run", "sh", "-c", command};
  const QString repoPath = m_repositoryPath;

  auto *process = new QProcess(this);
  auto *watchdog = new QTimer(process);
  watchdog->setSingleShot(true);
  process->setWorkingDirectory(repoPath);
  process->setProcessEnvironment(gitProcessEnvironment());
  process->setProcessChannelMode(QProcess::MergedChannels);

  connect(watchdog, &QTimer::timeout, process, [this, process]() {
    process->setProperty("lightpadTimedOut", true);
    process->kill();
    emit errorOccurred("The bisect run took too long and was stopped");
  });

  connect(process, &QProcess::finished, this,
          [this, process, args, repoPath,
           callback](int code, QProcess::ExitStatus status) {
            const bool timedOut =
                process->property("lightpadTimedOut").toBool();
            const int exitCode =
                timedOut || status != QProcess::NormalExit ? -1 : code;
            const QString output = QString::fromUtf8(process->readAll());
            process->deleteLater();
            recordCommand(args, repoPath, output, QString(), exitCode);
            updateCurrentBranch();
            emit statusChanged();
            if (callback) {
              callback(timedOut ? QString() : output, exitCode);
            }
          });

  connect(process, &QProcess::errorOccurred, this,
          [this, process, callback](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart) {
              return;
            }
            process->deleteLater();
            emit errorOccurred("Could not start git bisect run");
            if (callback) {
              callback(QString(), -1);
            }
          });

  process->start("git", args);
  watchdog->start(GIT_LONG_COMMAND_TIMEOUT_MS);
}

namespace {

QString sliceLines(const QString &content, int startLine, int endLine) {
  const QStringList lines = content.split(QLatin1Char('\n'));
  QStringList slice;
  for (int i = startLine; i <= endLine && i <= lines.size(); ++i) {
    slice << lines.at(i - 1);
  }
  return slice.join(QLatin1Char('\n'));
}

} // namespace

QString GitIntegration::blameCommitForLine(const QString &filePath, int line,
                                           bool detectMoves) const {
  if (!m_isValid || filePath.isEmpty() || line <= 0) {
    return QString();
  }

  QStringList args{"blame", "--porcelain", "-L",
                   QStringLiteral("%1,%1").arg(line)};
  if (detectMoves) {
    args << "-M" << "-C";
  }
  args << "--" << filePath;

  bool success = false;
  const QString output = executeGitCommand(args, &success);
  if (!success || output.isEmpty()) {
    return QString();
  }

  return output.section(QLatin1Char('\n'), 0, 0)
      .section(QLatin1Char(' '), 0, 0);
}

QString GitIntegration::blameOriginalPath(const QString &filePath,
                                          int line) const {
  if (!m_isValid || filePath.isEmpty() || line <= 0) {
    return QString();
  }

  bool success = false;
  const QString output =
      executeGitCommand({"blame", "--porcelain", "-M", "-C", "-L",
                         QStringLiteral("%1,%1").arg(line), "--", filePath},
                        &success);
  if (!success) {
    return QString();
  }

  for (const QString &outputLine : output.split(QLatin1Char('\n'))) {
    if (outputLine.startsWith(QLatin1String("filename "))) {
      return outputLine.mid(9).trimmed();
    }
  }
  return QString();
}

QString GitIntegration::fileLines(const QString &filePath, int startLine,
                                  int endLine) const {
  if (!m_isValid || filePath.isEmpty()) {
    return QString();
  }

  QFile file(QDir(m_repositoryPath).filePath(filePath));
  if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
    return QString();
  }
  return sliceLines(QString::fromUtf8(file.readAll()), startLine, endLine);
}

QString GitIntegration::fileLinesAtRevision(const QString &filePath,
                                            const QString &revision,
                                            int startLine, int endLine) const {
  const QString content = getFileAtRevision(filePath, revision);
  if (content.isEmpty()) {
    return QString();
  }
  return sliceLines(content, startLine, endLine);
}

void GitIntegration::setAutoRefreshInterval(int intervalMs) {
  if (intervalMs <= 0) {
    m_autoRefreshTimer->stop();
    m_autoRefreshTimer->setInterval(0);
    return;
  }
  m_autoRefreshTimer->setInterval(intervalMs);
  if (m_isValid) {
    m_autoRefreshTimer->start();
  }
}

int GitIntegration::autoRefreshInterval() const {
  return m_autoRefreshTimer->interval();
}

void GitIntegration::setAutoRefreshGate(const std::function<bool()> &gate) {
  m_autoRefreshGate = gate;
}

void GitIntegration::checkForExternalChanges() {
  if (!m_isValid || m_fingerprintCheckRunning) {
    return;
  }
  startFingerprintCheck(true);
}

void GitIntegration::startFingerprintCheck(bool announceChanges) {
  if (!m_isValid) {
    return;
  }

  const QString repositoryPath = m_repositoryPath;
  const quint64 generation = m_fingerprintGeneration;
  if (announceChanges) {
    m_fingerprintCheckRunning = true;
  }

  QPointer<GitIntegration> self(this);
  QThreadPool::globalInstance()->start(
      [self, repositoryPath, generation, announceChanges]() {
        QStringList conflicts;
        const QByteArray fingerprint =
            repositoryFingerprint(repositoryPath, &conflicts);
        // The repository browser can close while git is running. Resolve
        // the weak pointer only on the UI thread, as with the history jobs.
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, generation, fingerprint, conflicts, announceChanges]() {
              if (self) {
                self->applyFingerprint(generation, fingerprint, conflicts,
                                       announceChanges);
              }
            },
            Qt::QueuedConnection);
      });
}

void GitIntegration::applyFingerprint(quint64 generation,
                                      const QByteArray &fingerprint,
                                      const QStringList &conflicts,
                                      bool announceChanges) {
  if (announceChanges) {
    m_fingerprintCheckRunning = false;
  }

  if (generation != m_fingerprintGeneration || fingerprint.isEmpty() ||
      !m_isValid) {
    return;
  }

  if (m_repositoryFingerprint.isEmpty() || !announceChanges) {
    m_repositoryFingerprint = fingerprint;
    m_knownConflicts = conflicts;
    return;
  }

  if (fingerprint == m_repositoryFingerprint) {
    return;
  }

  if (m_autoRefreshGate && !m_autoRefreshGate()) {
    QTimer::singleShot(GIT_GATED_RETRY_MS, this,
                       &GitIntegration::checkForExternalChanges);
    return;
  }

  const bool conflictsAppeared =
      m_knownConflicts.isEmpty() && !conflicts.isEmpty();
  m_repositoryFingerprint = fingerprint;
  m_knownConflicts = conflicts;

  LOG_DEBUG("Git repository changed outside Lightpad: " + m_repositoryPath);

  m_announcingExternalChange = true;
  updateCurrentBranch();
  emit statusChanged();
  emit externalChangesDetected();
  if (conflictsAppeared) {
    emit mergeConflictsDetected(conflicts);
  }
  m_announcingExternalChange = false;
}

QByteArray GitIntegration::repositoryFingerprint(const QString &repositoryPath,
                                                 QStringList *conflictedFiles) {
  if (repositoryPath.isEmpty()) {
    return QByteArray();
  }

  bool ok = false;
  const QByteArray status =
      runFingerprintCommand(repositoryPath,
                            {"status", "--porcelain=v2", "--branch",
                             "--untracked-files=normal", "-z"},
                            &ok);
  if (!ok) {
    return QByteArray();
  }

  QCryptographicHash hash(QCryptographicHash::Sha1);
  hash.addData(status);

  hash.addData(runFingerprintCommand(
      repositoryPath, {"for-each-ref", "--format=%(objectname) %(refname)"},
      &ok));

  const QDir root(repositoryPath);
  const QList<QByteArray> entries = status.split('\0');
  int statted = 0;
  for (int i = 0; i < entries.size(); ++i) {
    const QByteArray &entry = entries.at(i);
    int pathField = -1;
    if (entry.startsWith("1 ")) {
      pathField = 8;
    } else if (entry.startsWith("2 ")) {
      pathField = 9;
      ++i;
    } else if (entry.startsWith("u ")) {
      pathField = 10;
    } else if (entry.startsWith("? ")) {
      pathField = 1;
    }
    if (pathField < 0) {
      continue;
    }

    int start = 0;
    for (int field = 0; field < pathField && start >= 0; ++field) {
      start = entry.indexOf(' ', start);
      if (start >= 0) {
        ++start;
      }
    }
    if (start < 0) {
      continue;
    }
    const QString path = QString::fromUtf8(entry.mid(start));
    if (entry.startsWith("u ") && conflictedFiles) {
      conflictedFiles->append(path);
    }
    if (statted++ < GIT_FINGERPRINT_MAX_STAT_FILES) {
      const QFileInfo info(root.filePath(path));
      hash.addData(path.toUtf8());
      hash.addData(QByteArray::number(info.exists() ? info.size() : -1));
      hash.addData(QByteArray::number(
          info.exists() ? info.lastModified().toMSecsSinceEpoch() : 0));
    }
  }

  const QString gitDir = QString::fromUtf8(
      runFingerprintCommand(repositoryPath, {"rev-parse", "--absolute-git-dir"},
                            &ok)
          .trimmed());
  if (ok && !gitDir.isEmpty()) {
    const QDir dir(gitDir);
    for (const QString &marker :
         {QStringLiteral("MERGE_HEAD"), QStringLiteral("CHERRY_PICK_HEAD"),
          QStringLiteral("REVERT_HEAD"), QStringLiteral("REBASE_HEAD"),
          QStringLiteral("BISECT_LOG"), QStringLiteral("rebase-merge/msgnum"),
          QStringLiteral("rebase-apply/next"),
          QStringLiteral("sequencer/todo")}) {
      const QFileInfo info(dir.filePath(marker));
      if (info.exists()) {
        hash.addData(marker.toUtf8());
        hash.addData(QByteArray::number(info.size()));
        hash.addData(
            QByteArray::number(info.lastModified().toMSecsSinceEpoch()));
      }
    }
  }

  return hash.result();
}

#include "gitintegration_extras.inc"
