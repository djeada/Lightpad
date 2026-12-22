#ifndef AIPATHPOLICY_H
#define AIPATHPOLICY_H

#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>

// Which project files AI features may read or change. Every path that comes
// from a model, a chat message or a tool goes through resolve(), which works
// on the real location of the file: links and ".." cannot lead outside.
class AiPathPolicy {
public:
  enum class Access { Read, Write };
  enum class Reason {
    Ok,
    NoProject,
    Invalid,
    OutsideProject,
    Sensitive, // Likely to hold credentials.
    Protected, // Git metadata or Lightpad's own launch settings.
    Excluded,  // By the user's patterns or an ignore file.
    Missing,
    NotAFile
  };

  struct Options {
    // Comma-separated globs; "*" stays within a folder, "**" does not.
    QString exclude;
    // Wins over ignore files and the built-in list of build folders, never
    // over the sensitive patterns.
    QString include;
    // Exceptions to the sensitive patterns, chosen by the user.
    QString allowSensitive;
    bool useIgnoreFiles = true;
  };

  struct Result {
    Reason reason = Reason::Invalid;
    QString path;     // Canonical and absolute.
    QString relative; // To the project, with '/'.
    QString message;
    bool ok() const { return reason == Reason::Ok; }
  };

  AiPathPolicy() = default;
  explicit AiPathPolicy(const QString &root) : AiPathPolicy(root, Options()) {}
  AiPathPolicy(const QString &root, const Options &options);

  QString root() const { return m_root; }
  bool hasProject() const { return !m_root.isEmpty(); }

  // Relative paths start at the project folder. Reading needs an existing
  // file; writing also accepts one that does not exist yet.
  Result resolve(const QString &path, Access access) const;
  // The same rules for a folder, for listing and searching.
  Result resolveFolder(const QString &path) const;

  // By name only; also used for files outside a project.
  bool isSensitive(const QString &relativePath) const;
  static bool isProtected(const QString &relativePath);
  // Ignore files and patterns, for a path inside the project.
  bool isExcluded(const QString &relativePath, bool directory) const;

  static QString defaultSensitivePatterns();
  // For ProjectSearch: everything that can be told from a name alone.
  QString searchExcludes() const;

private:
  struct Rule {
    QRegularExpression expression;
    bool negated = false;
    bool directoryOnly = false;
  };
  using Rules = QVector<Rule>;

  Result resolveAny(const QString &path, bool mustExist) const;
  const Rules &ignoreRules(const QString &folder) const;
  static Rules parseIgnoreFile(const QString &path, const QString &folder);
  static QVector<QRegularExpression> parsePatterns(const QString &patterns);
  static bool matches(const QVector<QRegularExpression> &patterns,
                      const QString &relativePath);

  QString m_root;
  Options m_options;
  QVector<QRegularExpression> m_exclude;
  QVector<QRegularExpression> m_include;
  QVector<QRegularExpression> m_sensitive;
  QVector<QRegularExpression> m_allowSensitive;
  QVector<QRegularExpression> m_buildFolders;
  // Read once per policy object; a new one is made for each operation.
  mutable QHash<QString, Rules> m_ignoreCache;
};

#endif
