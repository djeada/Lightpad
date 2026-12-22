#ifndef AIWORKSPACE_H
#define AIWORKSPACE_H

#include "../lsp/lspclient.h"

#include <QByteArray>
#include <QList>
#include <QString>

// The current text of a file: the editor's if it is open, else the disk's.
struct AiDocument {
  QString path;
  QString text; // With '\n' line endings.
  QByteArray revision;
  bool exists = false;
  bool open = false;
  bool modified = false; // Has unsaved changes.
  QString error;         // Why it cannot be read as text.
  bool ok() const { return error.isEmpty(); }
};

// The project as the AI code sees it. The base class works on files alone;
// the main window adds open editors and diagnostics. Paths must have passed
// the path policy.
class AiWorkspace {
public:
  explicit AiWorkspace(const QString &root = QString()) : m_root(root) {}
  virtual ~AiWorkspace() = default;

  virtual QString root() const { return m_root; }
  virtual AiDocument document(const QString &path) const;

  // Both refuse when the file is no longer at `expected`; an empty revision
  // means the file must not exist yet.
  virtual bool write(const QString &path, const QString &text,
                     const QByteArray &expected, QString *error);
  virtual bool remove(const QString &path, const QByteArray &expected,
                      QString *error);

  virtual QList<LspDiagnostic> diagnostics(const QString &) const { return {}; }
  virtual QStringList filesWithDiagnostics() const { return {}; }
  virtual QString languageOf(const QString &path) const;

  static constexpr qint64 MaxFileBytes = 8 * 1024 * 1024;

protected:
  // Compares, for write() and remove().
  static bool isAt(const AiDocument &document, const QByteArray &expected,
                   QString *error);

private:
  QString m_root;
};

#endif
