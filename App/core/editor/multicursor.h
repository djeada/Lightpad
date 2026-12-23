#ifndef MULTICURSOR_H
#define MULTICURSOR_H

#include <QBrush>
#include <QList>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <functional>

class QKeyEvent;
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

  // Moves every caret for the arrow, word, Home and End keys, with or without
  // Shift. False if the event is not one of them.
  bool handleMoveKey(QKeyEvent *event);

  // The selected texts from top to bottom, one per line.
  QString selectedText() const;

  // Gives each caret its own line of the text if their numbers match, and all
  // of the text otherwise.
  void insertText(const QString &text);

  QList<QTextEdit::ExtraSelection>
  extraSelections(const QBrush &background, const QBrush &foreground) const;

  QString lastSelectedWord() const { return m_lastSelectedWord; }

  static bool isTextInput(Qt::KeyboardModifiers modifiers, const QString &text);

private:
  void mergeOverlappingCursors();
  QList<QTextCursor> sortedCursors() const;

  QPlainTextEdit *m_editor;
  QList<QTextCursor> m_extraCursors;
  // The selection, or the word under the caret, which becomes selected.
  QString selectSearchWord();
  void moveMainCursor(const QTextCursor &cursor);

  QString m_lastSelectedWord;
  QTextDocument::FindFlags m_findFlags = QTextDocument::FindCaseSensitively;
};

#endif
