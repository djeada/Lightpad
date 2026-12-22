#ifndef AIPATCH_H
#define AIPATCH_H

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <optional>

// Reading edits out of model answers and applying them to text. Nothing here
// guesses: an edit that does not match its text exactly, or matches more
// than one place, is an error with an explanation the model can act on.
// All text uses '\n'; files keep their own line endings when written.
namespace AiPatch {

struct TextEdit {
  qsizetype start = 0;
  qsizetype length = 0;
  QString text;
};

struct Replacement {
  QString oldText;
  QString newText;
};

struct Hunk {
  int oldStart = 0; // 1-based; a hint, since models miscount lines.
  QStringList oldLines;
  QStringList newLines;
  bool oldLacksFinalNewline = false;
  bool newLacksFinalNewline = false;
};

struct FilePatch {
  QString path;
  bool creates = false;
  bool deletes = false;
  QList<Hunk> hunks;
};

struct CodeBlock {
  QString language;
  QString code;
};

// Identifies the exact text an edit was made against.
QByteArray revision(const QString &text);

// Offsets refer to the original text; overlaps are refused.
std::optional<QString> applyEdits(const QString &text, QList<TextEdit> edits,
                                  QString *error = nullptr);
// Each old text must occur exactly once in the original text.
std::optional<QString> applyReplacements(const QString &text,
                                         const QList<Replacement> &edits,
                                         QString *error = nullptr);

QList<FilePatch> parseUnified(const QString &patch, QString *error = nullptr);
std::optional<QString> applyHunks(const QString &text, const QList<Hunk> &hunks,
                                  QString *error = nullptr);

// Empty when the texts are equal.
QString unifiedDiff(const QString &before, const QString &after,
                    const QString &path, int context = 3, bool created = false,
                    bool deleted = false);
QList<Hunk> diffHunks(const QString &before, const QString &after,
                      int context = 3);

// Reasoning that some models put before their answer.
QString withoutReasoning(const QString &answer);
QList<CodeBlock> codeBlocks(const QString &markdown);
// The new text for a rewritten selection: the only code block, or the whole
// answer when it has none. The original's final newline is kept.
std::optional<QString> replacementFromAnswer(const QString &answer,
                                             const QString &original,
                                             QString *error = nullptr);

// What the answer may not contain, whatever the format.
bool isAcceptable(const QString &newText, const QString &oldText,
                  QString *error = nullptr);

} // namespace AiPatch

#endif
