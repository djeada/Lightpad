#include "multicursor.h"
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

void MultiCursorHandler::updateExtraSelections(const QColor &highlightColor) {
  if (!m_editor)
    return;

  QList<QTextEdit::ExtraSelection> selections = m_editor->extraSelections();

  for (const QTextCursor &cursor : m_extraCursors) {
    QTextEdit::ExtraSelection selection;
    selection.cursor = cursor;

    if (cursor.hasSelection()) {

      selection.format.setBackground(QColor(38, 79, 120));
    } else {

      selection.format.setBackground(highlightColor.lighter(110));
      selection.format.setProperty(QTextFormat::FullWidthSelection, false);
    }

    selections.append(selection);
  }

  m_editor->setExtraSelections(selections);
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
