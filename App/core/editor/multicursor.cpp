#include "multicursor.h"
#include <QHash>
#include <QKeyEvent>
#include <QKeySequence>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextDocument>
#include <algorithm>

MultiCursorHandler::MultiCursorHandler(QPlainTextEdit *editor)
    : m_editor(editor) {}

void MultiCursorHandler::addCursorAbove() {
  if (!m_editor)
    return;

  QTextCursor cursor = m_editor->textCursor();
  int col = cursor.positionInBlock();

  if (cursor.blockNumber() > 0) {
    QTextCursor newCursor = cursor;
    newCursor.movePosition(QTextCursor::PreviousBlock);

    int lineLength = newCursor.block().text().length();
    int targetCol = qMin(col, lineLength);
    newCursor.movePosition(QTextCursor::StartOfBlock);
    newCursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor,
                           targetCol);

    moveMainCursor(newCursor);
  }
}

void MultiCursorHandler::addCursorBelow() {
  if (!m_editor)
    return;

  QTextCursor cursor = m_editor->textCursor();
  int col = cursor.positionInBlock();

  if (cursor.blockNumber() < m_editor->document()->blockCount() - 1) {
    QTextCursor newCursor = cursor;
    newCursor.movePosition(QTextCursor::NextBlock);

    int lineLength = newCursor.block().text().length();
    int targetCol = qMin(col, lineLength);
    newCursor.movePosition(QTextCursor::StartOfBlock);
    newCursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor,
                           targetCol);

    moveMainCursor(newCursor);
  }
}

void MultiCursorHandler::addCursorAtNextOccurrence() {
  if (!m_editor)
    return;

  const QString word = selectSearchWord();
  if (word.isEmpty())
    return;

  QTextDocument *doc = m_editor->document();
  const QTextCursor main = m_editor->textCursor();
  const auto held = [&](const QTextCursor &match) {
    const auto same = [&match](const QTextCursor &cursor) {
      return cursor.selectionStart() == match.selectionStart();
    };
    return same(main) ||
           std::any_of(m_extraCursors.begin(), m_extraCursors.end(), same);
  };

  // Forward to the end, then from the top back to here.
  int from = main.selectionEnd();
  bool wrapped = false;
  while (true) {
    const QTextCursor found = doc->find(word, from, m_findFlags);
    if (found.isNull()) {
      if (wrapped)
        return;
      wrapped = true;
      from = 0;
    } else if (!held(found)) {
      moveMainCursor(found);
      return;
    } else if (wrapped && found.selectionStart() >= main.selectionStart()) {
      return;
    } else {
      from = found.selectionEnd();
    }
  }
}

void MultiCursorHandler::addCursorsToAllOccurrences() {
  if (!m_editor)
    return;

  const QString word = selectSearchWord();
  if (word.isEmpty())
    return;

  m_extraCursors.clear();

  QTextDocument *doc = m_editor->document();
  QTextCursor found = doc->find(word, 0, m_findFlags);
  if (found.isNull())
    return;
  m_editor->setTextCursor(found);
  while (!(found = doc->find(word, found.selectionEnd(), m_findFlags)).isNull())
    m_extraCursors.append(found);
}

QString MultiCursorHandler::selectSearchWord() {
  QTextCursor cursor = m_editor->textCursor();
  if (!cursor.hasSelection()) {
    // Picked up from under the caret, so only whole words are meant; that holds
    // for as long as the same word is being extended.
    cursor.select(QTextCursor::WordUnderCursor);
    m_editor->setTextCursor(cursor);
    m_findFlags =
        QTextDocument::FindCaseSensitively | QTextDocument::FindWholeWords;
  } else if (cursor.selectedText() != m_lastSelectedWord) {
    m_findFlags = QTextDocument::FindCaseSensitively;
  }
  m_lastSelectedWord = cursor.selectedText();
  return m_lastSelectedWord;
}

void MultiCursorHandler::moveMainCursor(const QTextCursor &cursor) {
  const QTextCursor previous = m_editor->textCursor();
  for (int i = m_extraCursors.size() - 1; i >= 0; --i) {
    if (m_extraCursors.at(i) == cursor)
      m_extraCursors.removeAt(i);
  }
  m_extraCursors.append(previous);
  m_editor->setTextCursor(cursor);
}

void MultiCursorHandler::clearExtraCursors() {
  m_extraCursors.clear();
  m_lastSelectedWord.clear();
}

bool MultiCursorHandler::hasMultipleCursors() const {
  return !m_extraCursors.isEmpty();
}

int MultiCursorHandler::cursorCount() const {
  return m_extraCursors.size() + 1;
}

bool MultiCursorHandler::isTextInput(Qt::KeyboardModifiers modifiers,
                                     const QString &text) {
  const Qt::KeyboardModifiers extraModifiers =
      modifiers & ~(Qt::ShiftModifier | Qt::KeypadModifier);
  if (extraModifiers != Qt::NoModifier || text.isEmpty()) {
    return false;
  }
  for (const QChar c : text) {
    if (!c.isPrint() && c != QLatin1Char('\r') && c != QLatin1Char('\t')) {
      return false;
    }
  }
  return true;
}

void MultiCursorHandler::applyToAllCursors(
    const std::function<void(QTextCursor &)> &operation) {
  if (!m_editor)
    return;

  QTextCursor mainCursor = m_editor->textCursor();
  mainCursor.beginEditBlock();
  operation(mainCursor);

  for (QTextCursor &cursor : m_extraCursors) {
    operation(cursor);
  }

  mainCursor.endEditBlock();
  m_editor->setTextCursor(mainCursor);

  mergeOverlappingCursors();
}

bool MultiCursorHandler::handleMoveKey(QKeyEvent *event) {
  struct Move {
    QKeySequence::StandardKey move;
    QKeySequence::StandardKey select;
    QTextCursor::MoveOperation operation;
  };
  static const Move moves[] = {
      {QKeySequence::MoveToPreviousChar, QKeySequence::SelectPreviousChar,
       QTextCursor::Left},
      {QKeySequence::MoveToNextChar, QKeySequence::SelectNextChar,
       QTextCursor::Right},
      {QKeySequence::MoveToPreviousLine, QKeySequence::SelectPreviousLine,
       QTextCursor::Up},
      {QKeySequence::MoveToNextLine, QKeySequence::SelectNextLine,
       QTextCursor::Down},
      {QKeySequence::MoveToPreviousWord, QKeySequence::SelectPreviousWord,
       QTextCursor::WordLeft},
      {QKeySequence::MoveToNextWord, QKeySequence::SelectNextWord,
       QTextCursor::WordRight},
      {QKeySequence::MoveToStartOfLine, QKeySequence::SelectStartOfLine,
       QTextCursor::StartOfLine},
      {QKeySequence::MoveToEndOfLine, QKeySequence::SelectEndOfLine,
       QTextCursor::EndOfLine},
  };
  for (const Move &move : moves) {
    const bool select = event->matches(move.select);
    if (!select && !event->matches(move.move))
      continue;
    const auto operation = move.operation;
    applyToAllCursors([select, operation](QTextCursor &cursor) {
      // As with one caret, an arrow key first leaves the selection.
      if (!select && cursor.hasSelection() &&
          (operation == QTextCursor::Left || operation == QTextCursor::Right)) {
        cursor.setPosition(operation == QTextCursor::Left
                               ? cursor.selectionStart()
                               : cursor.selectionEnd());
        return;
      }
      cursor.movePosition(operation, select ? QTextCursor::KeepAnchor
                                            : QTextCursor::MoveAnchor);
    });
    return true;
  }
  return false;
}

QString MultiCursorHandler::selectedText() const {
  QStringList texts;
  for (const QTextCursor &cursor : sortedCursors()) {
    if (cursor.hasSelection())
      texts << cursor.selectedText().replace(QChar::ParagraphSeparator, '\n');
  }
  return texts.join('\n');
}

void MultiCursorHandler::insertText(const QString &text) {
  QString normalized = text;
  normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
  QStringList lines = normalized.split('\n');
  if (lines.size() == cursorCount() + 1 && lines.last().isEmpty())
    lines.removeLast();
  if (lines.size() != cursorCount()) {
    applyToAllCursors(
        [&normalized](QTextCursor &cursor) { cursor.insertText(normalized); });
    return;
  }

  QHash<int, QString> byPosition;
  const QList<QTextCursor> cursors = sortedCursors();
  for (int i = 0; i < cursors.size(); ++i)
    byPosition.insert(cursors.at(i).selectionStart(), lines.at(i));
  // Insertions move the carets after them, so look up the texts beforehand.
  QStringList texts{byPosition.value(m_editor->textCursor().selectionStart())};
  for (const QTextCursor &cursor : std::as_const(m_extraCursors))
    texts << byPosition.value(cursor.selectionStart());
  int next = 0;
  applyToAllCursors([&texts, &next](QTextCursor &cursor) {
    cursor.insertText(texts.at(next++));
  });
}

QList<QTextEdit::ExtraSelection>
MultiCursorHandler::extraSelections(const QBrush &background,
                                    const QBrush &foreground) const {
  QList<QTextEdit::ExtraSelection> selections;
  for (const QTextCursor &cursor : m_extraCursors) {
    if (!cursor.hasSelection())
      continue;
    QTextEdit::ExtraSelection selection;
    selection.cursor = cursor;
    selection.format.setBackground(background);
    selection.format.setForeground(foreground);
    selections.append(selection);
  }
  return selections;
}

QList<QTextCursor> MultiCursorHandler::sortedCursors() const {
  QList<QTextCursor> cursors = m_extraCursors;
  cursors.append(m_editor->textCursor());
  std::sort(cursors.begin(), cursors.end(),
            [](const QTextCursor &a, const QTextCursor &b) {
              return a.selectionStart() < b.selectionStart();
            });
  return cursors;
}

void MultiCursorHandler::mergeOverlappingCursors() {
  if (m_extraCursors.isEmpty() || !m_editor)
    return;

  QTextCursor mainCursor = m_editor->textCursor();
  QList<QTextCursor> allCursors;
  allCursors.append(mainCursor);
  allCursors.append(m_extraCursors);

  std::sort(allCursors.begin(), allCursors.end(),
            [](const QTextCursor &a, const QTextCursor &b) {
              return a.position() < b.position();
            });

  QList<QTextCursor> unique;
  for (const QTextCursor &cursor : allCursors) {
    bool duplicate = false;
    for (const QTextCursor &existing : unique) {
      if (cursor.position() == existing.position()) {
        duplicate = true;
        break;
      }
    }
    if (!duplicate) {
      unique.append(cursor);
    }
  }

  if (unique.size() > 0) {
    m_editor->setTextCursor(unique.first());
    m_extraCursors = unique.mid(1);
  }
}
