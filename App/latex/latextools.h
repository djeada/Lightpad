#ifndef LATEXTOOLS_H
#define LATEXTOOLS_H

#include "../lsp/lspclient.h"
#include <QList>
#include <QPair>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

struct LatexSection {
  int level;
  QString text;
  int lineNumber;
  QString label;
};

struct LatexLabel {
  QString name;
  int lineNumber;
  QString type;
};

struct LatexInclude {
  QString path;
  int lineNumber;
  QString type;
};

struct LatexLogEntry {
  int lineNumber;
  int severity;
  QString message;
  QString file;
};

class LatexTools {
public:
  static QList<LatexSection> extractSections(const QString &text);

  static QList<LatexLabel> extractLabels(const QString &text);

  static QList<LatexLabel> extractReferences(const QString &text);

  static QList<LatexLabel> extractCitations(const QString &text);

  static QList<LatexInclude> extractIncludes(const QString &text);

  static QString detectDocumentClass(const QString &text);

  static QStringList detectPackages(const QString &text);

  static QString detectMainFile(const QString &dirPath);

  // The document to build for a file: itself, or the one that includes it.
  // An invalid root directive returns the original path and sets error.
  static QString mainFileFor(const QString &filePath, QString *error = nullptr);

  // Relative directories where \include will write its chapter .aux files.
  static QStringList auxiliaryDirectories(const QString &mainFile);

  // The program directive is data. Callers must select a known engine.
  static QString programFor(const QString &filePath);

  static QList<LatexLogEntry> parseLatexLog(const QString &logContent);

  static QList<LspDiagnostic> lint(const QString &text,
                                   const QString &filePath = QString());

  static bool isLatexFile(const QString &extension);

  static QString generateOutline(const QString &text, int maxDepth = 4);

  static QPair<int, int> findMatchingEnvironment(const QString &text,
                                                 int position);

  static QString resolveIncludePath(const QString &includePath,
                                    const QString &basePath);

private:
  static QList<LspDiagnostic> checkUnclosedEnvironments(const QString &text);
  static QList<LspDiagnostic> checkDuplicateLabels(const QString &text);
  static QList<LspDiagnostic> checkUndefinedReferences(const QString &text);
  static QList<LspDiagnostic>
  checkMissingDocumentClass(const QString &text, const QString &filePath);
  static QList<LspDiagnostic> checkUnclosedMath(const QString &text);
  static QList<LspDiagnostic> checkCommonTypos(const QString &text);
};

#endif
