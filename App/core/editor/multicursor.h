#ifndef MULTICURSOR_H
#define MULTICURSOR_H

#include <QColor>
#include <QList>
#include <QTextCursor>
#include <QTextDocument>
#include <functional>

class QPlainTextEdit;
class QTextDocument;

class MultiCursorHandler {
public:
  explicit MultiCursorHandler(QPlainTextEdit *editor);

  void addCursorAbove();

  void addCursorBelow();

  void addCursorAtNextOccurrence();

  void addCursorsToAllOccurrences();

  void clearExtraCursors();

  bool hasMultipleCursors() const;

  int cursorCount() const;

  const QList<QTextCursor> &extraCursors() const { return m_extraCursors; }

  QList<QTextCursor> &extraCursorsRef() { return m_extraCursors; }

  void applyToAllCursors(const std::function<void(QTextCursor &)> &operation);

  void updateExtraSelections(const QColor &highlightColor);

  QString lastSelectedWord() const { return m_lastSelectedWord; }

  static bool isTextInput(Qt::KeyboardModifiers modifiers, const QString &text);

private:
  void mergeOverlappingCursors();

  QPlainTextEdit *m_editor;
  QList<QTextCursor> m_extraCursors;
  // The selection, or the word under the caret, which becomes selected.
  QString selectSearchWord();
  void moveMainCursor(const QTextCursor &cursor);

  QString m_lastSelectedWord;
  QTextDocument::FindFlags m_findFlags = QTextDocument::FindCaseSensitively;
};

#endif
