#include "codefolding.h"
#include <QJsonArray>
#include <QStringList>
#include <QTextBlock>
#include <QTextDocument>

namespace {
int indentation(const QString &text) {
  int spaces = 0;
  for (QChar ch : text) {
    if (ch == ' ')
      ++spaces;
    else if (ch == '\t')
      spaces += 4;
    else
      break;
  }
  return spaces;
}

int braceDelta(const QString &text) {
  return text.count('{') - text.count('}');
}
} // namespace

CodeFoldingManager::CodeFoldingManager(QTextDocument *document)
    : m_document(document) {}

const QSet<int> &CodeFoldingManager::foldedBlocks() const {
  syncFolds();
  return m_foldedBlocks;
}

bool CodeFoldingManager::isFolded(int blockNumber) const {
  syncFolds();
  return m_foldedBlocks.contains(blockNumber);
}

void CodeFoldingManager::addFold(int blockNumber) {
  m_mayHideLines = true;
  if (!m_document || m_foldedBlocks.contains(blockNumber))
    return;

  QTextBlock block = m_document->findBlockByNumber(blockNumber);
  if (!block.isValid())
    return;

  m_foldAnchors.append(QTextCursor(block));
  m_foldedBlocks.insert(blockNumber);
}

void CodeFoldingManager::removeFold(int blockNumber) {
  m_foldedBlocks.remove(blockNumber);
  for (int i = m_foldAnchors.size() - 1; i >= 0; --i) {
    if (m_foldAnchors.at(i).block().blockNumber() == blockNumber) {
      m_foldAnchors.removeAt(i);
    }
  }
}

void CodeFoldingManager::clearFolds() {
  m_foldedBlocks.clear();
  m_foldAnchors.clear();
  m_mayHideLines = false;
}

void CodeFoldingManager::syncFolds() const {
  m_foldedBlocks.clear();
  if (!m_document) {
    m_foldAnchors.clear();
    return;
  }

  QList<QTextCursor> kept;
  for (const QTextCursor &anchor : m_foldAnchors) {
    const QTextBlock block = anchor.block();
    const QTextBlock next = block.next();
    if (!block.isValid() || !next.isValid() || next.isVisible() ||
        m_foldedBlocks.contains(block.blockNumber())) {
      continue;
    }
    m_foldedBlocks.insert(block.blockNumber());
    kept.append(anchor);
  }
  m_foldAnchors = kept;
}

bool CodeFoldingManager::releaseSplitFolds() {
  const QSet<int> &folded = foldedBlocks();
  bool released = false;
  int header = -1;
  for (QTextBlock block = m_document->begin(); block.isValid();
       block = block.next()) {
    if (!block.isVisible()) {
      if (folded.contains(header))
        continue;
      block.setVisible(true);
      block.setLineCount(1);
      released = true;
    }
    header = block.blockNumber();
  }
  return released;
}

bool CodeFoldingManager::isSingleLineComment(const QString &trimmedText) {
  if (trimmedText.startsWith("//")) {
    return true;
  }
  if (trimmedText.startsWith("#") && !trimmedText.startsWith("#include") &&
      !trimmedText.startsWith("#define") &&
      !trimmedText.startsWith("#pragma") && !trimmedText.startsWith("#if") &&
      !trimmedText.startsWith("#else") && !trimmedText.startsWith("#endif") &&
      !trimmedText.startsWith("#region") &&
      !trimmedText.startsWith("#endregion")) {
    return true;
  }
  return false;
}

bool CodeFoldingManager::isFoldable(int blockNumber) const {
  if (!m_document)
    return false;

  QTextBlock block = m_document->findBlockByNumber(blockNumber);
  if (!block.isValid())
    return false;

  QString text = block.text();
  QString trimmed = text.trimmed();
  if (trimmed.isEmpty())
    return false;

  if (isRegionStart(blockNumber))
    return true;

  if (isCommentBlockStart(blockNumber))
    return true;

  if (trimmed.endsWith('{') || trimmed.endsWith(':'))
    return true;

  const QTextBlock next = block.next();
  if (!next.isValid())
    return false;
  const QString nextText = next.text();
  return indentation(nextText) > indentation(text) &&
         !nextText.trimmed().isEmpty();
}

int CodeFoldingManager::getFoldingLevel(int blockNumber) const {
  if (!m_document)
    return 0;

  QTextBlock block = m_document->findBlockByNumber(blockNumber);
  if (!block.isValid())
    return 0;

  int braceLevel = 0;
  for (auto prev = m_document->begin(); prev != block; prev = prev.next())
    braceLevel += braceDelta(prev.text());
  return qMax(indentation(block.text()) / 4, braceLevel);
}

int CodeFoldingManager::findFoldEndBlock(int startBlock) const {
  if (!m_document)
    return startBlock;

  QTextBlock block = m_document->findBlockByNumber(startBlock);
  if (!block.isValid())
    return startBlock;

  QString text = block.text();

  if (isRegionStart(startBlock)) {
    return findRegionEndBlock(startBlock);
  }

  if (isCommentBlockStart(startBlock)) {
    return findCommentBlockEnd(startBlock);
  }

  const int startIndent = indentation(text);
  const bool braceStyle = text.contains('{');
  int braceCount = braceStyle ? braceDelta(text) : 0;

  block = block.next();
  int lastNonEmpty = startBlock;

  while (block.isValid()) {
    text = block.text();
    if (braceStyle) {
      braceCount += braceDelta(text);
      if (braceCount <= 0)
        return block.blockNumber();
    } else if (!text.trimmed().isEmpty()) {
      if (indentation(text) <= startIndent)
        return lastNonEmpty;
      lastNonEmpty = block.blockNumber();
    }

    block = block.next();
  }

  return lastNonEmpty;
}

bool CodeFoldingManager::foldBlock(int blockNumber) {
  if (!m_document)
    return false;

  syncFolds();
  if (isFoldable(blockNumber) && !m_foldedBlocks.contains(blockNumber)) {
    addFold(blockNumber);

    int endBlock = findFoldEndBlock(blockNumber);
    QTextBlock block = m_document->findBlockByNumber(blockNumber + 1);

    while (block.isValid() && block.blockNumber() <= endBlock) {
      block.setVisible(false);
      block.setLineCount(0);
      block = block.next();
    }

    return true;
  }
  return false;
}

bool CodeFoldingManager::unfoldBlock(int blockNumber) {
  if (!m_document)
    return false;

  syncFolds();
  // Of nested folds, only the outermost has a visible first line.
  int outermost = blockNumber;
  for (int foldedBlock : std::as_const(m_foldedBlocks)) {
    if (foldedBlock < outermost && blockNumber <= findFoldEndBlock(foldedBlock))
      outermost = foldedBlock;
  }
  if (!m_foldedBlocks.contains(outermost))
    return false;
  openFold(outermost);
  return true;
}

void CodeFoldingManager::openFold(int blockNumber) {
  removeFold(blockNumber);
  const int endBlock = findFoldEndBlock(blockNumber);
  QTextBlock block = m_document->findBlockByNumber(blockNumber + 1);
  while (block.isValid() && block.blockNumber() <= endBlock) {
    block.setVisible(true);
    block.setLineCount(1);
    // Folds inside stay closed.
    const int number = block.blockNumber();
    block = m_foldedBlocks.contains(number)
                ? m_document->findBlockByNumber(
                      qMax(number, findFoldEndBlock(number)) + 1)
                : block.next();
  }
}

void CodeFoldingManager::toggleFoldAtLine(int line) {
  if (!m_document)
    return;

  syncFolds();
  if (m_foldedBlocks.contains(line)) {
    openFold(line);
  } else if (isFoldable(line)) {
    addFold(line);

    int endBlock = findFoldEndBlock(line);
    QTextBlock block = m_document->findBlockByNumber(line + 1);

    while (block.isValid() && block.blockNumber() <= endBlock) {
      block.setVisible(false);
      block.setLineCount(0);
      block = block.next();
    }
  }
}

void CodeFoldingManager::foldAll() {
  if (!m_document)
    return;

  syncFolds();

  QTextBlock block = m_document->begin();
  while (block.isValid()) {
    if (isFoldable(block.blockNumber())) {
      int blockNum = block.blockNumber();
      if (!m_foldedBlocks.contains(blockNum)) {
        addFold(blockNum);

        int endBlock = findFoldEndBlock(blockNum);
        QTextBlock innerBlock = block.next();

        while (innerBlock.isValid() && innerBlock.blockNumber() <= endBlock) {
          innerBlock.setVisible(false);
          innerBlock.setLineCount(0);
          innerBlock = innerBlock.next();
        }
      }
    }
    block = block.next();
  }
}

void CodeFoldingManager::unfoldAll() {
  if (!m_document)
    return;

  clearFolds();

  QTextBlock block = m_document->begin();
  while (block.isValid()) {
    block.setVisible(true);
    block.setLineCount(1);
    block = block.next();
  }
}

void CodeFoldingManager::foldToLevel(int level) {
  if (!m_document)
    return;

  unfoldAll();

  // Count every line, including hidden lines and closing braces. The level
  // of a header depends only on the braces before it and its own indent.
  int braceLevel = 0;
  for (auto block = m_document->begin(); block.isValid(); block = block.next()) {
    const QString text = block.text();
    const int blockLevel = qMax(indentation(text) / 4, braceLevel);
    braceLevel += braceDelta(text);
    const int number = block.blockNumber();
    if (blockLevel < level || !isFoldable(number))
      continue;

    addFold(number);
    const int end = findFoldEndBlock(number);
    for (auto inner = block.next(); inner.isValid() && inner.blockNumber() <= end;
         inner = inner.next()) {
      inner.setVisible(false);
      inner.setLineCount(0);
    }
  }
}

bool CodeFoldingManager::isRegionStart(int blockNumber) const {
  if (!m_document)
    return false;

  QTextBlock block = m_document->findBlockByNumber(blockNumber);
  if (!block.isValid())
    return false;

  QString text = block.text().trimmed();

  static const QStringList regionPatterns = {
      "#region",    "// region", "//region",      "//#region",
      "// #region", "/* region", "/*region",      "/* #region",
      "/*#region",  "# region",  "#pragma region"};

  QString lowerText = text.toLower();
  for (const QString &pattern : regionPatterns) {
    if (lowerText.startsWith(pattern.toLower())) {
      return true;
    }
  }

  return false;
}

bool CodeFoldingManager::isRegionEnd(int blockNumber) const {
  if (!m_document)
    return false;

  QTextBlock block = m_document->findBlockByNumber(blockNumber);
  if (!block.isValid())
    return false;

  QString text = block.text().trimmed();

  static const QStringList endregionPatterns = {
      "#endregion",    "// endregion", "//endregion",      "//#endregion",
      "// #endregion", "/* endregion", "/*endregion",      "/* #endregion",
      "/*#endregion",  "# endregion",  "#pragma endregion"};

  QString lowerText = text.toLower();
  for (const QString &pattern : endregionPatterns) {
    if (lowerText.startsWith(pattern.toLower())) {
      return true;
    }
  }

  return false;
}

int CodeFoldingManager::findRegionEndBlock(int startBlock) const {
  if (!m_document)
    return startBlock;

  int depth = 1;
  QTextBlock block = m_document->findBlockByNumber(startBlock + 1);

  while (block.isValid()) {
    int blockNum = block.blockNumber();

    if (isRegionStart(blockNum)) {
      depth++;
    } else if (isRegionEnd(blockNum)) {
      depth--;
      if (depth == 0) {
        return blockNum;
      }
    }

    block = block.next();
  }

  return m_document->blockCount() - 1;
}

bool CodeFoldingManager::isCommentBlockStart(int blockNumber) const {
  if (!m_document)
    return false;

  QTextBlock block = m_document->findBlockByNumber(blockNumber);
  if (!block.isValid())
    return false;

  QString text = block.text().trimmed();

  if (text.startsWith("/*") && !text.contains("*/")) {
    return true;
  }

  if (isSingleLineComment(text)) {
    QTextBlock prevBlock = block.previous();
    if (prevBlock.isValid()) {
      QString prevText = prevBlock.text().trimmed();
      if (isSingleLineComment(prevText)) {
        return false;
      }
    }

    int consecutiveComments = 1;
    QTextBlock nextBlock = block.next();
    while (nextBlock.isValid() && consecutiveComments < 3) {
      QString nextText = nextBlock.text().trimmed();
      if (isSingleLineComment(nextText)) {
        consecutiveComments++;
        nextBlock = nextBlock.next();
      } else {
        break;
      }
    }

    return consecutiveComments >= 3;
  }

  return false;
}

int CodeFoldingManager::findCommentBlockEnd(int startBlock) const {
  if (!m_document)
    return startBlock;

  QTextBlock block = m_document->findBlockByNumber(startBlock);
  if (!block.isValid())
    return startBlock;

  QString text = block.text().trimmed();

  if (text.startsWith("/*")) {
    QTextBlock searchBlock = block;
    while (searchBlock.isValid()) {
      if (searchBlock.text().contains("*/")) {
        return searchBlock.blockNumber();
      }
      searchBlock = searchBlock.next();
    }
    return m_document->blockCount() - 1;
  }

  int lastCommentBlock = startBlock;
  QTextBlock nextBlock = block.next();

  while (nextBlock.isValid()) {
    QString nextText = nextBlock.text().trimmed();

    if (isSingleLineComment(nextText)) {
      lastCommentBlock = nextBlock.blockNumber();
      nextBlock = nextBlock.next();
    } else {
      break;
    }
  }

  return lastCommentBlock;
}

void CodeFoldingManager::foldComments() {
  if (!m_document)
    return;

  syncFolds();

  QTextBlock block = m_document->begin();
  while (block.isValid()) {
    int blockNum = block.blockNumber();
    if (isCommentBlockStart(blockNum) && !m_foldedBlocks.contains(blockNum)) {
      addFold(blockNum);

      int endBlock = findCommentBlockEnd(blockNum);
      QTextBlock innerBlock = block.next();

      while (innerBlock.isValid() && innerBlock.blockNumber() <= endBlock) {
        innerBlock.setVisible(false);
        innerBlock.setLineCount(0);
        innerBlock = innerBlock.next();
      }
    }
    block = block.next();
  }
}

void CodeFoldingManager::unfoldComments() {
  if (!m_document)
    return;

  syncFolds();
  QList<int> commentBlocks;
  for (int blockNum : m_foldedBlocks) {
    if (isCommentBlockStart(blockNum)) {
      commentBlocks.append(blockNum);
    }
  }

  for (int blockNum : commentBlocks) {
    removeFold(blockNum);

    int endBlock = findCommentBlockEnd(blockNum);
    QTextBlock block = m_document->findBlockByNumber(blockNum + 1);

    while (block.isValid() && block.blockNumber() <= endBlock) {
      block.setVisible(true);
      block.setLineCount(1);
      block = block.next();
    }
  }
}

QJsonObject CodeFoldingManager::saveFoldState() const {
  QJsonObject state;
  QJsonArray foldedArray;
  syncFolds();
  for (int blockNum : m_foldedBlocks) {
    foldedArray.append(blockNum);
  }
  state["foldedBlocks"] = foldedArray;
  return state;
}

void CodeFoldingManager::restoreFoldState(const QJsonObject &state) {
  if (!m_document)
    return;

  unfoldAll();

  QJsonArray foldedArray = state["foldedBlocks"].toArray();
  for (const QJsonValue &val : foldedArray) {
    int blockNum = val.toInt();
    if (isFoldable(blockNum)) {
      foldBlock(blockNum);
    }
  }
}
