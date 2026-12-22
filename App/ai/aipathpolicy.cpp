#include "aipathpolicy.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace {

QString tr(const char *text) {
  return QCoreApplication::translate("AiPathPolicy", text);
}

QString globToRegex(const QString &glob) {
  QString expression;
  for (qsizetype i = 0; i < glob.size(); ++i) {
    const QChar ch = glob.at(i);
    if (ch == '*') {
      if (i + 1 < glob.size() && glob.at(i + 1) == '*') {
        ++i;
        if (i + 1 < glob.size() && glob.at(i + 1) == '/') {
          ++i;
          expression += QLatin1String("(?:.*/)?");
        } else {
          expression += QLatin1String(".*");
        }
      } else {
        expression += QLatin1String("[^/]*");
      }
    } else if (ch == '?') {
      expression += QLatin1String("[^/]");
    } else if (ch == '[') {
      const qsizetype close = glob.indexOf(']', i + 2);
      if (close < 0) {
        expression += QLatin1String("\\[");
        continue;
      }
      QString set = glob.mid(i + 1, close - i - 1);
      set.replace('\\', QLatin1String("\\\\"));
      if (set.startsWith('!'))
        set[0] = '^';
      expression += '[' + set + ']';
      i = close;
    } else if (ch == '\\' && i + 1 < glob.size()) {
      expression += QRegularExpression::escape(QString(glob.at(++i)));
    } else {
      expression += QRegularExpression::escape(QString(ch));
    }
  }
  return expression;
}

bool isInside(const QString &root, const QString &path) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
  const auto sensitivity = Qt::CaseInsensitive;
#else
  const auto sensitivity = Qt::CaseSensitive;
#endif
  const QString prefix = root.endsWith('/') ? root : root + '/';
  return path.compare(root, sensitivity) == 0 ||
         path.startsWith(prefix, sensitivity);
}

// The real location of a path whose last parts may not exist yet.
QString canonicalTarget(const QString &path) {
  QFileInfo info(path);
  QStringList missing;
  while (true) {
    const QString canonical = info.canonicalFilePath();
    if (!canonical.isEmpty()) {
      return missing.isEmpty()
                 ? canonical
                 : QDir::cleanPath(canonical + '/' + missing.join('/'));
    }
    // A dangling link would be written through to wherever it points.
    if (info.isSymLink())
      return {};
    missing.prepend(info.fileName());
    const QString parent = info.absolutePath();
    if (parent == info.absoluteFilePath())
      return {};
    info.setFile(parent);
  }
}

} // namespace

QString AiPathPolicy::defaultSensitivePatterns() {
  return QStringLiteral(
      ".env, .env.*, *.env, .envrc, *.pem, *.key, *.p12, *.pfx, *.jks, "
      "*.keystore, *.kdbx, *.ppk, *.asc, *.gpg, id_rsa*, id_dsa*, id_ecdsa*, "
      "id_ed25519*, .netrc, _netrc, .npmrc, .pypirc, .pgpass, .my.cnf, "
      ".git-credentials, .htpasswd, *.tfstate, *.tfstate.*, *.tfvars, "
      "credentials, credentials.*, secret, secret.*, secrets, secrets.*, "
      "service-account*.json, .aws/**, .ssh/**, .gnupg/**, .kube/**, "
      ".docker/config.json");
}

AiPathPolicy::AiPathPolicy(const QString &root, const Options &options)
    : m_options(options), m_exclude(parsePatterns(options.exclude)),
      m_include(parsePatterns(options.include)),
      m_sensitive(parsePatterns(defaultSensitivePatterns())),
      m_allowSensitive(parsePatterns(options.allowSensitive +
                                     QStringLiteral(", .env.example, "
                                                    ".env.sample, "
                                                    ".env.template"))),
      m_buildFolders(parsePatterns(
          QStringLiteral("node_modules, build, dist, .venv, venv, "
                         "__pycache__, .cache, .mypy_cache, .pytest_cache, "
                         ".tox, target, .hg, .svn"))) {
  if (!root.isEmpty())
    m_root = QFileInfo(root).canonicalFilePath();
}

QVector<QRegularExpression>
AiPathPolicy::parsePatterns(const QString &patterns) {
  QVector<QRegularExpression> result;
  for (QString pattern : patterns.split(',', Qt::SkipEmptyParts)) {
    pattern = QDir::fromNativeSeparators(pattern.trimmed());
    if (pattern.startsWith(QLatin1String("./")))
      pattern.remove(0, 2);
    while (pattern.endsWith('/'))
      pattern.chop(1);
    if (pattern.isEmpty())
      continue;
    // A pattern names a file or a folder anywhere in the project, and with
    // a folder everything in it.
    result.append(QRegularExpression(
        QStringLiteral("(?:^|/)%1(?:/.*)?$").arg(globToRegex(pattern)),
        QRegularExpression::CaseInsensitiveOption));
  }
  return result;
}

bool AiPathPolicy::matches(const QVector<QRegularExpression> &patterns,
                           const QString &relativePath) {
  for (const QRegularExpression &pattern : patterns) {
    if (pattern.match(relativePath).hasMatch())
      return true;
  }
  return false;
}

bool AiPathPolicy::isSensitive(const QString &relativePath) const {
  return matches(m_sensitive, relativePath) &&
         !matches(m_allowSensitive, relativePath);
}

bool AiPathPolicy::isProtected(const QString &relativePath) {
  // Writing here could run commands later: hooks, launch and test settings.
  static const QStringList folders = {".git",      ".hg",     ".svn",
                                      ".lightpad", ".vscode", ".idea"};
  for (const QString &part : relativePath.split('/')) {
    // NTFS also accepts trailing dots and spaces, and stream suffixes.
    QString name = part.section(':', 0, 0);
    while (name.endsWith('.') || name.endsWith(' '))
      name.chop(1);
    if (folders.contains(name, Qt::CaseInsensitive))
      return true;
  }
  return false;
}

AiPathPolicy::Rules AiPathPolicy::parseIgnoreFile(const QString &path,
                                                  const QString &folder) {
  Rules rules;
  QFile file(path);
  if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024)
    return rules;
  const QString prefix =
      folder.isEmpty() ? QString()
                       : QRegularExpression::escape(folder + QLatin1Char('/'));
  const auto lines = QString::fromUtf8(file.readAll()).split('\n');
  for (QString line : lines) {
    if (line.endsWith('\r'))
      line.chop(1);
    while (line.endsWith(' ') && !line.endsWith(QLatin1String("\\ ")))
      line.chop(1);
    if (line.isEmpty() || line.startsWith('#'))
      continue;
    Rule rule;
    if (line.startsWith('!')) {
      rule.negated = true;
      line.remove(0, 1);
    }
    if (line.endsWith('/')) {
      rule.directoryOnly = true;
      line.chop(1);
    }
    const bool anchored = line.contains('/');
    if (line.startsWith('/'))
      line.remove(0, 1);
    if (line.isEmpty())
      continue;
    rule.expression.setPattern(
        QLatin1Char('^') + prefix +
        (anchored ? QString() : QStringLiteral("(?:.*/)?")) +
        globToRegex(line) + QLatin1Char('$'));
    if (rule.expression.isValid())
      rules.append(rule);
  }
  return rules;
}

const AiPathPolicy::Rules &
AiPathPolicy::ignoreRules(const QString &folder) const {
  auto known = m_ignoreCache.constFind(folder);
  if (known == m_ignoreCache.constEnd()) {
    const QString base =
        folder.isEmpty() ? m_root : m_root + QLatin1Char('/') + folder;
    known = m_ignoreCache.insert(
        folder,
        parseIgnoreFile(base + QStringLiteral("/.gitignore"), folder) +
            parseIgnoreFile(base + QStringLiteral("/.aiignore"), folder));
  }
  return *known;
}

bool AiPathPolicy::isExcluded(const QString &relativePath,
                              bool directory) const {
  if (matches(m_exclude, relativePath))
    return true;
  if (matches(m_include, relativePath))
    return false;
  if (matches(m_buildFolders, relativePath))
    return true;
  if (!m_options.useIgnoreFiles)
    return false;
  // As in Git, an ignored folder hides everything in it, and a deeper ignore
  // file only matters when its folder is visible.
  const QStringList parts = relativePath.split('/', Qt::SkipEmptyParts);
  for (qsizetype depth = 1; depth <= parts.size(); ++depth) {
    const QString path = parts.mid(0, depth).join('/');
    const bool isDirectory = directory || depth < parts.size();
    bool ignored = false;
    for (qsizetype level = 0; level < depth; ++level) {
      for (const Rule &rule : ignoreRules(parts.mid(0, level).join('/'))) {
        if ((!rule.directoryOnly || isDirectory) &&
            rule.expression.match(path).hasMatch())
          ignored = !rule.negated;
      }
    }
    if (ignored)
      return true;
  }
  return false;
}

AiPathPolicy::Result AiPathPolicy::resolveAny(const QString &path,
                                              bool mustExist) const {
  Result result;
  if (m_root.isEmpty()) {
    result.reason = Reason::NoProject;
    result.message = tr("Open a project folder first.");
    return result;
  }
  const QString wanted = QDir::fromNativeSeparators(path.trimmed());
  bool printable = !wanted.isEmpty() && wanted.size() < 4096;
  for (const QChar ch : wanted)
    printable = printable && ch.unicode() >= 32 && ch.unicode() != 127;
  if (!printable) {
    result.message = tr("This is not a valid path.");
    return result;
  }
  const QString absolute = QDir::cleanPath(
      QDir::isAbsolutePath(wanted) ? wanted : m_root + '/' + wanted);
  const QString target = canonicalTarget(absolute);
  if (target.isEmpty() || !isInside(m_root, target)) {
    result.reason = Reason::OutsideProject;
    result.message = tr("%1 is outside the project.").arg(wanted);
    return result;
  }
  result.path = target;
  result.relative = QDir(m_root).relativeFilePath(target);
  // Both the name that was asked for and the file behind a link count.
  const QString named = isInside(m_root, absolute)
                            ? QDir(m_root).relativeFilePath(absolute)
                            : result.relative;
  for (const QString &name : {named, result.relative}) {
    if (isProtected(name)) {
      result.reason = Reason::Protected;
      result.message =
          tr("%1 is off limits: it belongs to Git or to editor settings that "
             "can run commands.")
              .arg(result.relative);
      return result;
    }
    if (isSensitive(name)) {
      result.reason = Reason::Sensitive;
      result.message =
          tr("%1 may contain credentials and is not shared with models.")
              .arg(result.relative);
      return result;
    }
  }
  const QFileInfo info(target);
  if (isExcluded(named, info.isDir()) ||
      isExcluded(result.relative, info.isDir())) {
    result.reason = Reason::Excluded;
    result.message = tr("%1 is ignored by the project or excluded in "
                        "Preferences > AI.")
                         .arg(result.relative);
    return result;
  }
  if (mustExist && !info.exists()) {
    result.reason = Reason::Missing;
    result.message = tr("%1 does not exist.").arg(result.relative);
    return result;
  }
  result.reason = Reason::Ok;
  return result;
}

AiPathPolicy::Result AiPathPolicy::resolve(const QString &path,
                                           Access access) const {
  Result result = resolveAny(path, access == Access::Read);
  if (!result.ok())
    return result;
  const QFileInfo info(result.path);
  if ((info.exists() && !info.isFile()) || result.relative == ".") {
    result.reason = Reason::NotAFile;
    result.message = tr("%1 is not a regular file.").arg(result.relative);
  }
  return result;
}

AiPathPolicy::Result AiPathPolicy::resolveFolder(const QString &path) const {
  if (path.trimmed().isEmpty() || path.trimmed() == ".") {
    if (!hasProject())
      return resolveAny(path, true);
    return {Reason::Ok, m_root, QString(), QString()};
  }
  Result result = resolveAny(path, true);
  if (result.ok() && !QFileInfo(result.path).isDir()) {
    result.reason = Reason::NotAFile;
    result.message = tr("%1 is not a folder.").arg(result.relative);
  }
  if (result.relative == ".")
    result.relative.clear();
  return result;
}

QString AiPathPolicy::searchExcludes() const {
  QStringList excludes{
      QStringLiteral(".git, .hg, .svn, .lightpad, .vscode, .idea")};
  // Included build folders must be searched, so they are filtered afterwards
  // by isExcluded() instead.
  if (m_include.isEmpty())
    excludes << QStringLiteral("node_modules, build, dist, .venv, venv, "
                               "__pycache__, .cache, .mypy_cache, "
                               ".pytest_cache, .tox, target");
  if (!m_options.exclude.trimmed().isEmpty())
    excludes << m_options.exclude;
  return excludes.join(QStringLiteral(", "));
}
