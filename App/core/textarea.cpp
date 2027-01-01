#include <QApplication>
#include <QBoxLayout>
#include <QClipboard>
#include <QDialog>
#include <QFileInfo>
#include <QHelpEvent>
#include <QInputDialog>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextDocumentLayout>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSet>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextCursor>
#include <QTextEdit>
#include <QTimer>
#include <QToolTip>
#include <QWheelEvent>
#include <QtGlobal>
#include <algorithm>
#include <functional>
#include <utility>

#include "../completion/completioncontext.h"
#include "../completion/completionengine.h"
#include "../completion/completioninsertion.h"
#include "../completion/completionitem.h"
#include "../completion/completionwidget.h"
#include "../completion/snippetregistry.h"
#include "../dap/breakpointmanager.h"
#include "../dap/debuginlinescope.h"
#include "../diagnostics/diagnosticutils.h"
#include "../git/gitintegration.h"
#include "../language/languagecatalog.h"
#include "../settings/settingsmanager.h"
#include "../settings/textareasettings.h"
#include "../syntax/pluginbasedsyntaxhighlighter.h"
#include "../syntax/syntaxpluginregistry.h"
#include "../test_templates/testfileclassifier.h"
#include "../theme/colorcontrast.h"
#include "../theme/themeengine.h"
#include "../ui/mainwindow.h"
#include "editor/documenttext.h"
#include "editor/indentation.h"
#include "editor/linenumberarea.h"
#include "editor/texttransforms.h"
#include "io/filemanager.h"
#include "io/fileopenguard.h"
#include "lightpadpage.h"
#include "lightpadtabwidget.h"
#include "logging/logger.h"
#include "textarea.h"

QMap<QChar, QChar> brackets = {{'{', '}'}, {'(', ')'}, {'[', ']'}};
constexpr int defaultLineSpacingPercent = 130;
constexpr qreal editorDocumentMargin = 4.0;

static bool isCompletionEnabledForLanguage(const QString &languageId) {
  QString normalized = LanguageCatalog::normalize(languageId);
  QString effectiveId =
      normalized.isEmpty() ? languageId.trimmed().toLower() : normalized;
  return !effectiveId.isEmpty() && effectiveId != "plaintext";
}

static QString editorFontStyleSheet(const QFont &font) {
  QString family = font.family();
  family.replace("\\", "\\\\");
  family.replace("\"", "\\\"");

  QString style =
      QString("TextArea, QPlainTextEdit { font-family: \"%1\"; ").arg(family);
  if (font.pointSize() > 0) {
    style += QString("font-size: %1pt; ").arg(font.pointSize());
  }
  style += "}";
  return style;
}

class LineSpacingLayout : public QPlainTextDocumentLayout {
public:
  explicit LineSpacingLayout(QTextDocument *doc)
      : QPlainTextDocumentLayout(doc), m_spacing(0) {}

  void setLineSpacing(int pixels) {
    if (m_spacing != pixels) {
      m_spacing = qMax(0, pixels);
      requestUpdate();
    }
  }

  QRectF blockBoundingRect(const QTextBlock &block) const override {
    QRectF rect = QPlainTextDocumentLayout::blockBoundingRect(block);
    if (m_spacing > 0 && block.isVisible()) {
      rect.setHeight(rect.height() + m_spacing);
    }
    return rect;
  }

private:
  int m_spacing;
};

QIcon TextArea::s_unsavedIcon;
bool TextArea::s_iconsInitialized = false;

static int findClosingParentheses(const QString &text, int pos, QChar startStr,
                                  QChar endStr) {

  int counter = 1;

  while (counter > 0 && pos < text.size() - 1) {
    auto chr = text[++pos];
    if (chr == startStr)
      counter++;

    else if (chr == endStr)
      counter--;
  }

  if (counter != 0)
    return -1;

  return pos;
}

static int findOpeningParentheses(const QString &text, int pos, QChar startStr,
                                  QChar endStr) {

  int counter = 1;
  pos--;

  while (counter > 0 && pos > 0) {
    auto chr = text[--pos];
    if (chr == startStr)
      counter--;

    else if (chr == endStr)
      counter++;
  }

  if (counter != 0)
    return -1;

  return ++pos;
}

static int expandedPositionForTabs(const QString &text, int position,
                                   int tabWidth) {
  const int width = qMax(1, tabWidth);
  int column = 0;
  int expandedPosition = 0;
  const int limit = qMin(position, text.size());

  for (int i = 0; i < limit; ++i) {
    const QChar ch = text.at(i);
    if (ch == '\t') {
      const int spaces = width - (column % width);
      expandedPosition += spaces;
      column += spaces;
    } else {
      ++expandedPosition;
      if (ch == '\n' || ch == '\r') {
        column = 0;
      } else {
        ++column;
      }
    }
  }

  return expandedPosition;
}

static bool isBacktabKey(const QKeyEvent *event) {
  return event->key() == Qt::Key_Backtab ||
         (event->key() == Qt::Key_Tab &&
          (event->modifiers() & Qt::ShiftModifier));
}

static bool hasCompletionDisallowedModifiers(const QKeyEvent *event) {
  return event->modifiers() &
         (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier);
}

static bool endsWithCompletionTrigger(const QString &textBeforeCursor,
                                      const QStringList &triggers) {
  if (textBeforeCursor.isEmpty()) {
    return false;
  }

  for (const QString &trigger : triggers) {
    if (!trigger.isEmpty() && textBeforeCursor.endsWith(trigger)) {
      return true;
    }
  }
  return false;
}

static bool isTextInsertionKeyEvent(const QKeyEvent *event) {
  if (hasCompletionDisallowedModifiers(event)) {
    return false;
  }

  const QString text = event->text();
  if (text.isEmpty()) {
    return false;
  }

  const QChar first = text.at(0);
  return first.isLetterOrNumber() || first == '_';
}

struct AutoPairCharacters {
  QString open;
  QString close;
};

struct AutoPairContext {
  bool languageSupportsPairing = true;
  bool inString = false;
  bool inComment = false;
};

static QString normalizedPairingLanguage(const QString &languageId) {
  QString normalized = LanguageCatalog::normalize(languageId);
  if (!normalized.isEmpty()) {
    return normalized;
  }
  return languageId.trimmed().toLower();
}

static bool isAutoPairLanguage(const QString &languageId) {
  static const QSet<QString> supported = {
      "bazel", "c",     "cmake", "cpp",  "css",  "dockerfile", "go",   "glsl",
      "hlsl",  "html",  "java",  "js",   "json", "latex",      "make", "metal",
      "meson", "ninja", "py",    "rust", "sh",   "ts",         "wgsl", "yaml"};
  return supported.contains(normalizedPairingLanguage(languageId));
}

static bool supportsApostrophePairing(const QString &languageId) {
  const QString language = normalizedPairingLanguage(languageId);
  return language != "plaintext" && language != "md" && language != "make" &&
         language != "ninja" && language != "cmake";
}

static bool supportsQuotePairing(const QString &languageId) {
  const QString language = normalizedPairingLanguage(languageId);
  return language != "plaintext" && language != "md";
}

static bool isLikelyRawTextLanguage(const QString &languageId) {
  const QString language = normalizedPairingLanguage(languageId);
  return language == "plaintext" || language == "md";
}

static bool isEscapedAt(const QString &text, int index) {
  int slashCount = 0;
  for (int pos = index - 1; pos >= 0 && text.at(pos) == '\\'; --pos) {
    ++slashCount;
  }
  return slashCount % 2 == 1;
}

static AutoPairCharacters autoPairForKey(int key) {
  switch (key) {
  case Qt::Key_BraceLeft:
    return {"{", "}"};
  case Qt::Key_ParenLeft:
    return {"(", ")"};
  case Qt::Key_BracketLeft:
    return {"[", "]"};
  case Qt::Key_QuoteDbl:
    return {"\"", "\""};
  case Qt::Key_Apostrophe:
    return {"'", "'"};
  default:
    return {};
  }
}

static QString autoPairClosingForKey(int key) {
  switch (key) {
  case Qt::Key_BraceRight:
    return "}";
  case Qt::Key_ParenRight:
    return ")";
  case Qt::Key_BracketRight:
    return "]";
  case Qt::Key_QuoteDbl:
    return "\"";
  case Qt::Key_Apostrophe:
    return "'";
  default:
    return {};
  }
}

static bool isPairBoundaryAfter(const QTextCursor &cursor) {
  QTextCursor next = cursor;
  if (!next.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor)) {
    return true;
  }

  const QString selected = next.selectedText();
  if (selected.isEmpty()) {
    return true;
  }

  const QChar ch = selected.at(0);
  return ch.isSpace() || QStringLiteral(")]};,.:+-*/%&|^!?<>").contains(ch);
}

static bool isPairBoundaryBefore(const QTextCursor &cursor) {
  QTextCursor previous = cursor;
  if (!previous.movePosition(QTextCursor::PreviousCharacter,
                             QTextCursor::KeepAnchor)) {
    return true;
  }

  const QString selected = previous.selectedText();
  if (selected.isEmpty()) {
    return true;
  }

  const QChar ch = selected.at(0);
  return ch.isSpace() || QStringLiteral("([{=,:+-*/%&|^!<>").contains(ch);
}

// False for apostrophes that open no string: "don't", 10'000 and, in Rust, the
// lifetime 'a.
static bool isOpeningApostrophe(const QString &text, int position,
                                const QString &language) {
  if (language == "rust") {
    return position + 1 >= text.size() || text.at(position + 1) == '\\' ||
           (position + 2 < text.size() && text.at(position + 2) == '\'');
  }
  int wordStart = position;
  while (wordStart > 0 && (text.at(wordStart - 1).isLetterOrNumber() ||
                           text.at(wordStart - 1) == '_'))
    --wordStart;
  if (wordStart == position)
    return true;
  if (language != "py")
    return false;
  static const QRegularExpression prefix(
      QStringLiteral("^([bBuUfFtT]|[rR][bBfFtT]?|[bBfFtT][rR])$"));
  return prefix.match(text.mid(wordStart, position - wordStart)).hasMatch();
}

static AutoPairContext autoPairContext(QTextCursor cursor,
                                       const QString &languageId,
                                       int &scanStart) {
  AutoPairContext context;
  context.languageSupportsPairing = isAutoPairLanguage(languageId);
  if (!context.languageSupportsPairing || isLikelyRawTextLanguage(languageId)) {
    return context;
  }

  // Resume at the last line known to start outside a multiline construct.
  if (cursor.position() < scanStart)
    scanStart = 0;
  const int base = scanStart;
  cursor.clearSelection();
  cursor.setPosition(base, QTextCursor::KeepAnchor);
  QString text = cursor.selectedText();
  text.replace(QChar::ParagraphSeparator, '\n');
  text.replace(QChar::LineSeparator, '\n');

  const QString language = normalizedPairingLanguage(languageId);
  const QString lineComment = TextTransforms::lineCommentPrefix(language);
  const bool hasBlockComments = language != "py" && language != "sh" &&
                                language != "yaml" && language != "latex";
  const auto startsWith = [&text](int at, QLatin1String sign) {
    return !sign.isEmpty() &&
           QStringView(text).mid(at, sign.size()).compare(sign) == 0;
  };
  const QByteArray lineCommentSign = lineComment.toLatin1();
  QChar stringQuote;
  bool inLineComment = false;
  bool inBlockComment = false;
  bool inTriplePythonString = false;
  QChar triplePythonQuote;

  for (int i = 0; i < text.size(); ++i) {
    const QChar ch = text.at(i);

    if (ch == '\n' && !inBlockComment && !inTriplePythonString &&
        stringQuote != '`')
      scanStart = base + i + 1;

    if (inLineComment) {
      if (ch == '\n') {
        inLineComment = false;
      }
      continue;
    }

    if (inBlockComment) {
      if (startsWith(i, QLatin1String("*/"))) {
        inBlockComment = false;
        ++i;
      } else if (language == "html" && startsWith(i, QLatin1String("-->"))) {
        inBlockComment = false;
        i += 2;
      }
      continue;
    }

    if (inTriplePythonString) {
      if (i + 2 < text.size() && text.at(i) == triplePythonQuote &&
          text.at(i + 1) == triplePythonQuote &&
          text.at(i + 2) == triplePythonQuote && !isEscapedAt(text, i)) {
        inTriplePythonString = false;
        i += 2;
      }
      continue;
    }

    if (!stringQuote.isNull()) {
      // Only template literals continue on the next line.
      if ((ch == stringQuote && !isEscapedAt(text, i)) ||
          (ch == '\n' && stringQuote != '`')) {
        stringQuote = QChar();
      }
      continue;
    }

    if (startsWith(i, QLatin1String(lineCommentSign)) &&
        !isEscapedAt(text, i)) {
      inLineComment = true;
      continue;
    }

    if (hasBlockComments && startsWith(i, QLatin1String("/*"))) {
      inBlockComment = true;
      ++i;
      continue;
    }

    if (language == "html" && startsWith(i, QLatin1String("<!--"))) {
      inBlockComment = true;
      i += 3;
      continue;
    }

    if (language == "py" && i + 2 < text.size() && (ch == '\'' || ch == '"') &&
        text.at(i + 1) == ch && text.at(i + 2) == ch && !isEscapedAt(text, i)) {
      inTriplePythonString = true;
      triplePythonQuote = ch;
      i += 2;
      continue;
    }

    if ((ch == '"' || (ch == '\'' && isOpeningApostrophe(text, i, language))) &&
        !isEscapedAt(text, i)) {
      stringQuote = ch;
      continue;
    }

    if (ch == '`' && (language == "js" || language == "ts") &&
        !isEscapedAt(text, i)) {
      stringQuote = ch;
      continue;
    }
  }

  context.inString = !stringQuote.isNull() || inTriplePythonString;
  context.inComment = inLineComment || inBlockComment;
  return context;
}

void TextArea::initializeIconCache() {
  if (!s_iconsInitialized) {
    s_unsavedIcon = QIcon(":/resources/icons/unsaved.png");
    s_iconsInitialized = true;
  }
}

TextArea::TextArea(QWidget *parent)
    : QPlainTextEdit(parent), m_multiCursor(this), m_codeFolding(document()) {
  initializeIconCache();
  m_vimMode = new VimMode(this, this);
  connect(m_vimMode, &VimMode::visualSelectionChanged, this,
          &TextArea::scheduleExtraSelectionsRefresh);
  connect(document(), &QTextDocument::contentsChange, this,
          [this](int position, int removed, int added) {
            if (removed || added)
              ++m_textVersion;
            if (position < m_pairScanStart)
              m_pairScanStart = 0;
            // Deleting text cannot add tabs. Check ordinary typing here and
            // conservatively rescan after a paste, undo or document reset.
            if (m_knownTabFree && added > 0)
              m_knownTabFree =
                  added == 1 && document()->characterAt(position) != '\t';
            moveBreakpoints(position, added);
          });
  // Enter on the first line of a fold, or undoing it, can part that line from
  // the lines it hides. Wait for the edit to finish before showing them.
  connect(document(), &QTextDocument::blockCountChanged, this, [this]() {
    // Vim mode hides lines of its own.
    if (m_codeFolding.mayHideLines() && !isVimModeEnabled())
      QTimer::singleShot(0, this, [this]() {
        if (m_codeFolding.releaseSplitFolds())
          foldsChanged();
      });
  });
  mainFont = QApplication::font();
  QPlainTextEdit::setFont(mainFont);
  QPlainTextEdit::setStyleSheet(editorFontStyleSheet(mainFont));
  setupTextArea();
  setTabWidth(m_tabWidth);
  document()->setDefaultFont(mainFont);
  document()->setDocumentMargin(editorDocumentMargin);

  auto *layout = new LineSpacingLayout(document());
  document()->setDocumentLayout(layout);
  document()->setDocumentMargin(editorDocumentMargin);
  applyLineSpacing(defaultLineSpacingPercent);
  QTimer::singleShot(0, this, [this]() {
    updateLineNumberAreaLayout();
    if (lineNumberArea) {
      lineNumberArea->update();
    }
  });
  show();
}

void TextArea::setupTextArea() {
  lineNumberArea = new LineNumberArea(this, this);
  lineNumberArea->setFont(mainFont);

  connect(this, &TextArea::blockCountChanged, this,
          [this] { updateLineNumberAreaLayout(); });

  connect(this, &TextArea::updateRequest, this, [this](const QRect &rect, int) {
    lineNumberArea->update(0, rect.y(), lineNumberArea->width(), rect.height());

    if (rect.contains(viewport()->rect())) {
      updateLineNumberAreaLayout();
    }
  });

  connect(document(), &QTextDocument::modificationChanged, this,
          [this](bool modified) {
            setTabWidgetIcon(modified ? s_unsavedIcon : QIcon());
            if (!modified)
              BreakpointManager::instance().keepMovedLines(resolveFilePath());
            if (modified) {
              if (!m_gitBlameLines.isEmpty())
                markGitBlameOutdated();
              clearInlineBlameData();
            }
          });

  connect(verticalScrollBar(), &QScrollBar::valueChanged, this,
          [this](int) { scheduleHighlighterViewportRefresh(); });

  connect(this, &TextArea::blockCountChanged, this,
          [this](int) { scheduleHighlighterViewportRefresh(); });

  auto &breakpointManager = BreakpointManager::instance();
  auto refreshBreakpoints = [this](const QString &filePath) {
    const QString editorPath = resolveFilePath();
    const QString canonicalPath = QFileInfo(filePath).canonicalFilePath();
    if (!filePath.isEmpty() &&
        (filePath == editorPath ||
         (!canonicalPath.isEmpty() &&
          canonicalPath == QFileInfo(editorPath).canonicalFilePath()))) {
      updateExtraSelections();
      if (lineNumberArea) {
        lineNumberArea->update();
      }
    }
  };

  connect(&breakpointManager, &BreakpointManager::fileBreakpointsChanged, this,
          refreshBreakpoints);
  connect(&breakpointManager, &BreakpointManager::breakpointsMoved, this,
          refreshBreakpoints);
  connect(&breakpointManager, &BreakpointManager::breakpointChanged, this,
          [refreshBreakpoints](const Breakpoint &bp) {
            refreshBreakpoints(bp.filePath);
          });
  connect(&breakpointManager, &BreakpointManager::allBreakpointsCleared, this,
          [this]() {
            if (!resolveFilePath().isEmpty()) {
              updateExtraSelections();
              if (lineNumberArea) {
                lineNumberArea->update();
              }
            }
          });

  updateLineNumberAreaLayout();
  updateCursorPositionChangedCallbacks();
  clearLineHighlight();
}

void TextArea::applyLineSpacing(int percent) {
  if (auto *layout =
          dynamic_cast<LineSpacingLayout *>(document()->documentLayout())) {
    QFontMetrics fm(mainFont);
    int extraPixels = fm.height() * (percent - 100) / 100;
    layout->setLineSpacing(extraPixels);
  }
}

int TextArea::lineNumberAreaWidth() {
  if (showLineNumberArea && lineNumberArea) {
    return lineNumberArea->calculateWidth();
  }

  return 0;
}

void TextArea::increaseFontSize() { setFontSize(mainFont.pointSize() + 1); }

void TextArea::decreaseFontSize() { setFontSize(mainFont.pointSize() - 1); }

void TextArea::setFontSize(int size) {
  size = qBound(kMinFontSize, size, kMaxFontSize);
  auto doc = document();

  if (doc) {
    mainFont.setPointSize(size);
    QPlainTextEdit::setFont(mainFont);
    setTabWidth(m_tabWidth);
    if (viewport()) {
      viewport()->setFont(mainFont);
    }
    QPlainTextEdit::setStyleSheet(editorFontStyleSheet(mainFont));
    doc->setDefaultFont(mainFont);
    doc->setDocumentMargin(editorDocumentMargin);
    applyLineSpacing(defaultLineSpacingPercent);
  }
  if (lineNumberArea) {
    lineNumberArea->setFont(mainFont);
    updateLineNumberAreaLayout();
  }
}

void TextArea::setFont(QFont font) {
  mainFont = font;
  QPlainTextEdit::setFont(mainFont);
  setTabWidth(m_tabWidth);
  if (viewport()) {
    viewport()->setFont(mainFont);
  }
  QPlainTextEdit::setStyleSheet(editorFontStyleSheet(mainFont));
  auto doc = document();

  if (doc) {
    doc->setDefaultFont(mainFont);
    doc->setDocumentMargin(editorDocumentMargin);
  }
  if (lineNumberArea) {
    lineNumberArea->setFont(mainFont);
    updateLineNumberAreaLayout();
  }
  applyLineSpacing(defaultLineSpacingPercent);
}

void TextArea::setPlainText(const QString &text) {
  QPlainTextEdit::setPlainText(text);
  applyLineSpacing(defaultLineSpacingPercent);
}

void TextArea::setFilePreview(const QByteArray &bytes, bool truncated) {
  m_filePreview = true;
  setReadOnly(true);
  truncated = truncated || bytes.size() > FileOpenGuard::PreviewBytes;
  setPlainText(FileOpenGuard::decodeText(
      bytes.left(FileOpenGuard::PreviewBytes), nullptr, truncated));
  setToolTip(truncated ? tr("Read-only preview of the first %1.")
                             .arg(FileOpenGuard::formatSize(
                                 FileOpenGuard::PreviewBytes))
                       : tr("Read-only preview."));
}

void TextArea::setMainWindow(MainWindow *window) {
  mainWindow = window;
  if (m_completionWidget && mainWindow) {
    m_completionWidget->applyTheme(ThemeEngine::instance().activeTheme());
  }
  if (mainWindow) {
    applySelectionPalette(mainWindow->getTheme());
  }
}

int TextArea::fontSize() { return mainFont.pointSize(); }

void TextArea::setTabWidth(int width) {
  m_tabWidth = qMax(1, width);
  setTabStopDistance(QFontMetricsF(mainFont).horizontalAdvance(' ') *
                     m_tabWidth);
  viewport()->update();
}

void TextArea::removeIconUnsaved() {
  document()->setModified(false);
  setTabWidgetIcon(QIcon());
}

void TextArea::setAutoIdent(bool flag) { autoIndent = flag; }

void TextArea::showLineNumbers(bool flag) {
  showLineNumberArea = flag;
  LOG_DEBUG(QString("Show line numbers: %1").arg(flag ? "true" : "false"));
  if (lineNumberArea) {
    lineNumberArea->setVisible(showLineNumberArea);
  }
  updateLineNumberAreaLayout();
}

void TextArea::highlihtCurrentLine(bool flag) {
  lineHighlighted = flag;
  updateCursorPositionChangedCallbacks();
}

void TextArea::highlihtMatchingBracket(bool flag) {
  matchingBracketsHighlighted = flag;
  updateCursorPositionChangedCallbacks();
}

void TextArea::loadSettings(const TextAreaSettings settings) {
  const Theme theme = mainWindow ? mainWindow->getTheme()
                                 : ThemeEngine::instance().classicTheme();
  highlightColor = theme.highlightColor;
  lineNumberAreaPenColor = theme.lineNumberAreaColor;
  defaultPenColor = theme.foregroundColor;
  backgroundColor = theme.backgroundColor;
  if (m_completionWidget) {
    m_completionWidget->applyTheme(ThemeEngine::instance().activeTheme());
  }
  applySelectionPalette(theme);
  setAutoIdent(settings.autoIndent);
  setTabWidth(settings.tabWidth);
  showLineNumbers(settings.showLineNumberArea);
  highlihtCurrentLine(settings.lineHighlighted);
  highlihtMatchingBracket(settings.matchingBracketsHighlighted);
  setFont(settings.mainFont);
  setVimModeEnabled(settings.vimModeEnabled);
}

void TextArea::applySelectionPalette(const Theme &theme) {
  QPalette pal = palette();
  pal.setColor(QPalette::Base, theme.backgroundColor);
  pal.setColor(QPalette::Text, theme.foregroundColor);
  pal.setColor(QPalette::Highlight, theme.accentSoftColor);
  pal.setColor(QPalette::HighlightedText, theme.foregroundColor);
  setPalette(pal);
  if (viewport()) {
    viewport()->setPalette(pal);
  }

  if (lineNumberArea) {
    lineNumberArea->setBackgroundColor(theme.lineNumberAreaColor);
    lineNumberArea->setTextColor(theme.foregroundColor);
  }

  if (m_completionWidget) {
    m_completionWidget->applyTheme(theme);
  }
}

void TextArea::applyTheme(const Theme &theme) {
  highlightColor = theme.highlightColor;
  lineNumberAreaPenColor = theme.lineNumberAreaColor;
  defaultPenColor = theme.foregroundColor;
  backgroundColor = theme.backgroundColor;
  applySelectionPalette(theme);

  delete syntaxHighlighter;
  syntaxHighlighter = nullptr;
  if (mainWindow)
    updateSyntaxHighlightTags(searchWord, highlightLang);
  updateExtraSelections();
  viewport()->update();
  if (lineNumberArea) {
    lineNumberArea->setBlameTheme(theme);
    lineNumberArea->update();
  }
}

QString TextArea::getSearchWord() { return searchWord; }

bool TextArea::changesUnsaved() { return document()->isModified(); }

void TextArea::resizeEvent(QResizeEvent *e) {
  // Enlarging the Debug dock can push the paused statement below the
  // viewport. Keep it in view only while the user is still looking at it.
  const int stop = m_debugExecutionLine - 1;
  const QPoint oldBottom(0, e->oldSize().height() - 1);
  const bool followPause =
      stop >= 0 && e->size().height() < e->oldSize().height() &&
      textCursor().blockNumber() == stop && !textCursor().hasSelection() &&
      firstVisibleBlock().blockNumber() <= stop &&
      cursorForPosition(oldBottom).blockNumber() >= stop;
  QPlainTextEdit::resizeEvent(e);
  updateLineNumberAreaLayout();
  if (followPause && cursorRect().bottom() >= viewport()->height())
    centerCursor();
}

void TextArea::focusOutEvent(QFocusEvent *event) {
  invalidateCompletionRequest();
  hideCompletionPopup();
  QPlainTextEdit::focusOutEvent(event);
}

void TextArea::wheelEvent(QWheelEvent *event) {
  if (!(event->modifiers() & Qt::ControlModifier)) {
    m_wheelZoomRemainder = 0;
    QPlainTextEdit::wheelEvent(event);
    return;
  }

  m_wheelZoomRemainder += event->angleDelta().y();
  const int steps = m_wheelZoomRemainder / QWheelEvent::DefaultDeltasPerStep;
  m_wheelZoomRemainder -= steps * QWheelEvent::DefaultDeltasPerStep;
  if (steps != 0) {
    if (mainWindow) {
      mainWindow->stepEditorFontSize(steps);
    } else {
      setFontSize(fontSize() + steps);
    }
  }
  event->accept();
}

void TextArea::keyPressEvent(QKeyEvent *keyEvent) {

  if (mainWindow && (keyEvent->matches(QKeySequence::ZoomOut) ||
                     keyEvent->matches(QKeySequence::ZoomIn))) {
    mainWindow->keyPressEvent(keyEvent);
    return;
  }

  // Custom editing commands use QTextCursor, which bypasses the widget's
  // read-only flag. Leave selection, navigation and copying to Qt here.
  if (isReadOnly()) {
    QPlainTextEdit::keyPressEvent(keyEvent);
    return;
  }

  // Selection editing and Shift+Tab must not accept a completion.
  if (textCursor().hasSelection() || isBacktabKey(keyEvent))
    hideCompletionPopup();

  const int revision = document()->revision();
  const bool completionPopupVisible =
      m_completionWidget && m_completionWidget->isVisible();
  const bool completionKey =
      keyEvent->key() == Qt::Key_Tab || keyEvent->key() == Qt::Key_Return ||
      keyEvent->key() == Qt::Key_Enter || keyEvent->key() == Qt::Key_Up ||
      keyEvent->key() == Qt::Key_Down || keyEvent->key() == Qt::Key_PageUp ||
      keyEvent->key() == Qt::Key_PageDown;
  const bool vimInsert = m_vimMode && m_vimMode->isEnabled() &&
                         (m_vimMode->mode() == VimEditMode::Insert ||
                          m_vimMode->mode() == VimEditMode::Replace);
  // Vim's Insert-mode CTRL-N / CTRL-P: open the completion popup, or move
  // through it when it is already showing.
  if (vimInsert && keyEvent->modifiers() == Qt::ControlModifier &&
      (keyEvent->key() == Qt::Key_N || keyEvent->key() == Qt::Key_P)) {
    const bool next = keyEvent->key() == Qt::Key_N;
    if (m_completionWidget && m_completionWidget->isVisible()) {
      if (next)
        m_completionWidget->selectNext();
      else
        m_completionWidget->selectPrevious();
    } else {
      triggerCompletion();
    }
    return;
  }
  if (vimInsert && completionPopupVisible && keyEvent->key() == Qt::Key_Escape)
    hideCompletionPopup();
  if (m_vimMode && m_vimMode->isEnabled() &&
      !(completionPopupVisible && completionKey &&
        m_vimMode->mode() == VimEditMode::Insert)) {
    m_vimMode->setTabWidth(effectiveTabWidth());
    m_vimMode->setAutoIndent(autoIndent);
    if (m_vimMode->processKeyEvent(keyEvent)) {
      if (revision != document()->revision())
        expandTabsToSpacesInDocument();
      return;
    }
  }

  if (keyEvent->modifiers() == (Qt::ControlModifier | Qt::AltModifier)) {
    if (keyEvent->key() == Qt::Key_Up) {
      addCursorAbove();
      return;
    } else if (keyEvent->key() == Qt::Key_Down) {
      addCursorBelow();
      return;
    }
  }

  if (keyEvent->modifiers() == Qt::ControlModifier &&
      keyEvent->key() == Qt::Key_Slash) {
    toggleLineComment();
    return;
  }

  if (keyEvent->modifiers() == Qt::AltModifier &&
      (keyEvent->key() == Qt::Key_Up || keyEvent->key() == Qt::Key_Down)) {
    moveLines(keyEvent->key() == Qt::Key_Up);
    return;
  }

  if (keyEvent->modifiers() == (Qt::ShiftModifier | Qt::AltModifier) &&
      (keyEvent->key() == Qt::Key_Up || keyEvent->key() == Qt::Key_Down)) {
    duplicateLines(keyEvent->key() == Qt::Key_Up);
    return;
  }

  if (keyEvent->modifiers() == Qt::ControlModifier &&
      keyEvent->key() == Qt::Key_D) {
    addCursorAtNextOccurrence();
    return;
  }

  if (keyEvent->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) &&
      keyEvent->key() == Qt::Key_L) {
    addCursorsToAllOccurrences();
    return;
  }

  if (keyEvent->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier) &&
      keyEvent->key() == Qt::Key_I) {
    splitSelectionIntoLines();
    return;
  }

  if (keyEvent->key() == Qt::Key_Escape && hasMultipleCursors()) {
    clearExtraCursors();
    return;
  }

  if (keyEvent->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)) {
    if (keyEvent->key() == Qt::Key_BracketLeft) {
      foldCurrentBlock();
      return;
    } else if (keyEvent->key() == Qt::Key_BracketRight) {
      unfoldCurrentBlock();
      return;
    }
  }

  if (m_completionWidget && m_completionWidget->isVisible()) {
    switch (keyEvent->key()) {
    case Qt::Key_Up:
      m_completionWidget->selectPrevious();
      return;
    case Qt::Key_Down:
      m_completionWidget->selectNext();
      return;
    case Qt::Key_PageUp:
      m_completionWidget->selectPageUp();
      return;
    case Qt::Key_PageDown:
      m_completionWidget->selectPageDown();
      return;
    case Qt::Key_Enter:
    case Qt::Key_Return:
    case Qt::Key_Tab:
      onCompletionAccepted(m_completionWidget->selectedItem());
      return;
    case Qt::Key_Escape:
      hideCompletionPopup();
      return;
    default:
      break;
    }
  }

  const bool isBacktab = isBacktabKey(keyEvent);
  const bool isPlainTab = keyEvent->key() == Qt::Key_Tab && !isBacktab;
  const Qt::KeyboardModifiers disallowedTabModifiers =
      Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;

  const bool plainEditingKey =
      !(keyEvent->modifiers() & disallowedTabModifiers);
  if (plainEditingKey &&
      (keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)) {
    EditorIndentation::Options options;
    options.language = normalizedPairingLanguage(m_languageId);
    if ((options.language.isEmpty() || options.language == "plaintext") &&
        shouldExpandTabsToSpaces())
      options.language = "py";
    options.width = effectiveTabWidth();
    options.enabled = autoIndent;
    options.expandTabs =
        shouldExpandTabsToSpaces() ||
        EditorIndentation::useSpaces(LanguageCatalog::normalize(m_languageId),
                                     SettingsManager::instance()
                                         .getValue("insertSpaces", true)
                                         .toBool());
    options.preferTabs = !options.expandTabs;
    applyToAllCursors([&options](QTextCursor &cursor) {
      EditorIndentation::insertNewline(cursor, options);
    });
    ensureCursorVisible();
    invalidateCompletionRequest();
    hideCompletionPopup();
    keyEvent->accept();
    return;
  }

  if (keyEvent->key() == Qt::Key_Backspace &&
      keyEvent->modifiers() == Qt::NoModifier) {
    if (hasMultipleCursors()) {
      const int width = effectiveTabWidth();
      applyToAllCursors([width](QTextCursor &cursor) {
        if (cursor.hasSelection())
          cursor.removeSelectedText();
        else if (!EditorIndentation::backspace(cursor, width))
          cursor.deletePreviousChar();
      });
      ensureCursorVisible();
      invalidateCompletionRequest();
      hideCompletionPopup();
      keyEvent->accept();
      return;
    }
    QTextCursor cursor = textCursor();
    if (EditorIndentation::backspace(cursor, effectiveTabWidth())) {
      setTextCursor(cursor);
      ensureCursorVisible();
      invalidateCompletionRequest();
      hideCompletionPopup();
      keyEvent->accept();
      return;
    }
  }

  // Ctrl+] and Ctrl+[ change the indentation wherever the caret is in the line.
  const bool indentLine = keyEvent->modifiers() == Qt::ControlModifier &&
                          keyEvent->key() == Qt::Key_BracketRight;
  const bool unindentLine = keyEvent->modifiers() == Qt::ControlModifier &&
                            keyEvent->key() == Qt::Key_BracketLeft;
  if (indentLine || unindentLine ||
      ((isPlainTab || isBacktab) &&
       !(keyEvent->modifiers() & disallowedTabModifiers))) {
    const int width = effectiveTabWidth();
    const bool expand =
        shouldExpandTabsToSpaces() ||
        EditorIndentation::useSpaces(LanguageCatalog::normalize(m_languageId),
                                     SettingsManager::instance()
                                         .getValue("insertSpaces", true)
                                         .toBool());
    applyToAllCursors([=](QTextCursor &cursor) {
      if ((!indentLine && !unindentLine) || cursor.hasSelection()) {
        EditorIndentation::tab(cursor, width, expand,
                               isBacktab || unindentLine);
        return;
      }
      QTextCursor line(cursor.block());
      line.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
      if (line.hasSelection())
        EditorIndentation::tab(line, width, expand, unindentLine);
    });
    invalidateCompletionRequest();
    hideCompletionPopup();
    ensureCursorVisible();
    keyEvent->accept();
    return;
  }

  if (hasMultipleCursors()) {
    if (m_multiCursor.handleMoveKey(keyEvent)) {
      drawExtraCursors();
      ensureCursorVisible();
      return;
    }
    if (keyEvent->matches(QKeySequence::Cut)) {
      cut();
      return;
    }
    if (keyEvent->matches(QKeySequence::Copy)) {
      copy();
      return;
    }
    const bool wordBack = keyEvent->matches(QKeySequence::DeleteStartOfWord);
    const bool wordForward = keyEvent->matches(QKeySequence::DeleteEndOfWord);
    if (wordBack || wordForward || keyEvent->key() == Qt::Key_Delete) {
      applyToAllCursors([wordBack, wordForward](QTextCursor &cursor) {
        if (!cursor.hasSelection()) {
          cursor.movePosition(wordBack      ? QTextCursor::PreviousWord
                              : wordForward ? QTextCursor::NextWord
                                            : QTextCursor::NextCharacter,
                              QTextCursor::KeepAnchor);
        }
        cursor.removeSelectedText();
      });
      return;
    }
  }

  if (hasMultipleCursors() && MultiCursorHandler::isTextInput(
                                  keyEvent->modifiers(), keyEvent->text())) {

    QString text = keyEvent->text();
    applyToAllCursors(
        [&text](QTextCursor &cursor) { cursor.insertText(text); });
    expandTabsToSpacesInDocument();
    return;
  }

  if (handleAutoPairBackspace(keyEvent)) {
    return;
  }

  if (handleAutoPairKey(keyEvent)) {
    return;
  }

  bool isShortcut = ((keyEvent->modifiers() & Qt::ControlModifier) &&
                     keyEvent->key() == Qt::Key_Space);

  if (!isShortcut) {
    const int caret = textCursor().position();
    QPlainTextEdit::keyPressEvent(keyEvent);
    // A key that moves one caret, such as Page Down, leaves the others behind.
    if (hasMultipleCursors() && caret != textCursor().position() &&
        !keyEvent->matches(QKeySequence::Paste))
      clearExtraCursors();
    if (revision != document()->revision())
      expandTabsToSpacesInDocument();
  }

  if (m_completionEngine) {
    if (!isCompletionEnabledForLanguage(m_languageId)) {
      invalidateCompletionRequest();
      hideCompletionPopup();
      return;
    }

    static QString eow("~!@#$%^&*()_+{}|:\"<>?,./;'[]\\-=");
    const bool isTypingEvent = isTextInsertionKeyEvent(keyEvent);
    QString completionPrefix = textUnderCursor();

    QTextCursor triggerCursor = textCursor();
    triggerCursor.movePosition(QTextCursor::StartOfBlock,
                               QTextCursor::KeepAnchor);
    const bool isTriggerEvent =
        !isShortcut && !keyEvent->text().isEmpty() &&
        !hasCompletionDisallowedModifiers(keyEvent) &&
        endsWithCompletionTrigger(
            triggerCursor.selectedText(),
            m_completionEngine->triggerCharacters(m_languageId));

    if (!isShortcut && !isTriggerEvent &&
        (!isTypingEvent || completionPrefix.length() < 2 ||
         eow.contains(keyEvent->text().right(1)))) {
      invalidateCompletionRequest();
      hideCompletionPopup();
      return;
    }

    QTextCursor cursor = textCursor();
    m_lastCompletionRequestPosition = cursor.position();
    m_lastCompletionRequestRevision = textVersion();
    CompletionContext ctx;
    ctx.documentUri = getDocumentUri();
    ctx.languageId = m_languageId;
    ctx.prefix = isTriggerEvent ? QString() : completionPrefix;
    ctx.line = cursor.blockNumber();
    ctx.column = cursor.positionInBlock();
    ctx.lineText = cursor.block().text();
    ctx.triggerKind = isShortcut ? CompletionTriggerKind::Invoked
                                 : CompletionTriggerKind::TriggerCharacter;

    ctx.isAutoComplete = !isShortcut && !isTriggerEvent;

    if (mainWindow) {
      mainWindow->flushPendingLanguageServerChanges(resolveFilePath());
    }

    m_completionEngine->requestCompletions(ctx);
  }
}

void TextArea::contextMenuEvent(QContextMenuEvent *event) {
  auto menu = createStandardContextMenu();
  menu->addSeparator();

  QAction *goToDefAction = menu->addAction(tr("Go to Definition"));
  goToDefAction->setShortcut(QKeySequence(Qt::Key_F12));
  connect(goToDefAction, &QAction::triggered, this, [this]() {
    if (mainWindow) {
      mainWindow->goToDefinitionAtCursor();
    }
  });

  if (mainWindow) {
    for (QAction *action : mainWindow->codeActions())
      menu->addAction(action);
  }

  menu->addSeparator();

  if (mainWindow && !isFilePreview()) {
    const bool selected = textCursor().hasSelection();
    QMenu *ai = menu->addMenu(tr("AI"));
    ai->addAction(selected ? tr("Edit Selection…") : tr("Edit File…"), this,
                  [this]() { mainWindow->editWithAi(); })
        ->setEnabled(!isReadOnly());
    ai->addAction(tr("Explain Selection"), this, [this]() {
        mainWindow->explainSelectionWithAi();
      })->setEnabled(selected);
    ai->addAction(tr("Add Selection to Chat"), this, [this]() {
        mainWindow->addSelectionToAiChat();
      })->setEnabled(selected);
    menu->addSeparator();
  }

  const QString contextFilePath = resolveFilePath();
  const QString contextFileName = QFileInfo(contextFilePath).fileName();

  QAction *runFileAction = menu->addAction(
      contextFileName.isEmpty() ? tr("Run File")
                                : tr("Run %1").arg(contextFileName));
  runFileAction->setEnabled(!contextFilePath.isEmpty());
  connect(runFileAction, &QAction::triggered, this, [this, contextFilePath]() {
    if (mainWindow && !contextFilePath.isEmpty()) {
      mainWindow->runFileByPath(contextFilePath);
    }
  });

  QAction *debugFileAction = menu->addAction(
      contextFileName.isEmpty() ? tr("Debug File")
                                : tr("Debug %1").arg(contextFileName));
  debugFileAction->setEnabled(!contextFilePath.isEmpty());
  connect(debugFileAction, &QAction::triggered, this,
          [this, contextFilePath]() {
            if (mainWindow && !contextFilePath.isEmpty()) {
              mainWindow->debugFileByPath(contextFilePath);
            }
          });

  const QString currentFilePath = contextFilePath;
  if (!currentFilePath.isEmpty()) {
    bool isTest = TestFileClassifier::instance().isTestFile(currentFilePath);
    QAction *runAsTestAction = menu->addAction(tr("Run as Test"));
    connect(runAsTestAction, &QAction::triggered, this,
            [this, currentFilePath]() {
              if (mainWindow) {

                mainWindow->runTestsForPath(currentFilePath);
              }
            });

    QString markLabel =
        isTest ? tr("Unmark as Test File") : tr("Mark as Test File");
    QAction *markTestAction = menu->addAction(markLabel);
    connect(markTestAction, &QAction::triggered, this,
            [currentFilePath, isTest]() {
              TestFileClassifier::instance().setTestOverride(currentFilePath,
                                                             !isTest);
            });
  }

  if (mainWindow) {
    auto *gitIntegration = mainWindow->getGitIntegration();
    QString filePath = resolveFilePath();
    if (gitIntegration && gitIntegration->isValidRepository() &&
        !filePath.isEmpty()) {
      menu->addSeparator();

      QTextCursor cursor = textCursor();
      int startLine = cursor.blockNumber() + 1;
      int endLine = startLine;
      if (cursor.hasSelection()) {
        QTextCursor startCursor(document());
        startCursor.setPosition(cursor.selectionStart());
        startLine = startCursor.blockNumber() + 1;
        QTextCursor endCursor(document());
        endCursor.setPosition(cursor.selectionEnd());
        endLine = endCursor.blockNumber() + 1;
      }

      QAction *lineHistoryAction = menu->addAction(
          startLine == endLine
              ? tr("Line History (line %1)").arg(startLine)
              : tr("Line History (lines %1-%2)").arg(startLine).arg(endLine));

      connect(
          lineHistoryAction, &QAction::triggered, this,
          [this, gitIntegration, filePath, startLine, endLine]() {
            QList<GitCommitInfo> commits =
                gitIntegration->getLineHistory(filePath, startLine, endLine);
            if (commits.isEmpty()) {
              return;
            }

            QString html =
                QStringLiteral("<html><body style='font-family: monospace;'>"
                               "<h3>Line History: lines %1-%2</h3>")
                    .arg(startLine)
                    .arg(endLine);
            for (const auto &c : commits) {
              html += QStringLiteral(
                          "<div style='margin: 6px 0; padding: 4px; "
                          "border-left: 3px solid #4caf50;'>"
                          "<b>%1</b> %2<br>"
                          "<span style='color:#888;'>%3 — %4</span></div>")
                          .arg(c.shortHash.toHtmlEscaped())
                          .arg(c.subject.toHtmlEscaped())
                          .arg(c.author.toHtmlEscaped())
                          .arg(c.relativeDate.toHtmlEscaped());
            }
            html += "</body></html>";

            QDialog dlg(this);
            dlg.setWindowTitle(tr("Line History"));
            dlg.resize(500, 400);
            auto *layout = new QVBoxLayout(&dlg);
            auto *view = new QTextEdit(&dlg);
            view->setReadOnly(true);
            view->setHtml(html);
            layout->addWidget(view);
            auto *closeBtn = new QPushButton(tr("Close"), &dlg);
            connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
            layout->addWidget(closeBtn);
            dlg.exec();
          });

      QAction *fileHistoryAction = menu->addAction(tr("File History"));
      connect(fileHistoryAction, &QAction::triggered, this, [this]() {
        if (mainWindow) {
          mainWindow->showFileHistory();
        }
      });

      QAction *openAtRevisionAction =
          menu->addAction(tr("Open File at Revision..."));
      connect(
          openAtRevisionAction, &QAction::triggered, this,
          [this, gitIntegration, filePath]() {
            QList<GitCommitInfo> commits =
                gitIntegration->getFileLog(filePath, 20);
            if (commits.isEmpty())
              return;

            QStringList items;
            for (const auto &c : commits) {
              items << QString("%1 — %2 (%3)")
                           .arg(c.shortHash)
                           .arg(c.subject)
                           .arg(c.relativeDate);
            }

            bool ok;
            QString selected = QInputDialog::getItem(
                this, tr("Open File at Revision"), tr("Select a revision:"),
                items, 0, false, &ok);
            if (!ok || selected.isEmpty())
              return;

            int idx = items.indexOf(selected);
            if (idx < 0 || idx >= commits.size())
              return;

            QString content =
                gitIntegration->getFileAtRevision(filePath, commits[idx].hash);
            if (content.isEmpty())
              return;

            if (mainWindow) {
              mainWindow->openReadOnlyTab(content,
                                          QFileInfo(filePath).fileName() +
                                              " @ " + commits[idx].shortHash,
                                          filePath);
            }
          });
    }
  }

  menu->exec(event->globalPos());
  delete menu;
}

void TextArea::moveBreakpoints(int position, int added) {
  const int blocks = document()->blockCount();
  const int delta = blocks - std::exchange(m_lastBlockCount, blocks);
  // Loading or reloading replaces everything and says nothing about lines.
  const bool wholeText =
      position == 0 && added >= document()->characterCount() - 1;
  if (delta == 0 || wholeText)
    return;
  const QString filePath = resolveFilePath();
  if (filePath.isEmpty())
    return;
  const QTextBlock first = document()->findBlock(position);
  const QTextBlock last = document()->findBlock(position + added);
  const int lastLine = (last.isValid() ? last.blockNumber() : blocks - 1) + 1;
  BreakpointManager::instance().shiftLines(filePath, first.blockNumber() + 1,
                                           position == first.position(),
                                           lastLine - delta, delta);
}

void TextArea::insertFromMimeData(const QMimeData *source) {
  if (hasMultipleCursors() && source->hasText() && !isReadOnly()) {
    m_multiCursor.insertText(source->text());
    drawExtraCursors();
  } else {
    QPlainTextEdit::insertFromMimeData(source);
  }
  expandTabsToSpacesInDocument();
}

QMimeData *TextArea::createMimeDataFromSelection() const {
  if (!hasMultipleCursors())
    return QPlainTextEdit::createMimeDataFromSelection();
  auto *data = new QMimeData;
  data->setText(m_multiCursor.selectedText());
  return data;
}

void TextArea::cut() {
  if (!hasMultipleCursors()) {
    QPlainTextEdit::cut();
    return;
  }
  copy();
  applyToAllCursors([](QTextCursor &cursor) { cursor.removeSelectedText(); });
}

void TextArea::copy() {
  // The base class looks at the main caret only, which may select nothing.
  if (!hasMultipleCursors()) {
    QPlainTextEdit::copy();
  } else if (const QString text = m_multiCursor.selectedText();
             !text.isEmpty()) {
    QApplication::clipboard()->setText(text);
  }
}

void TextArea::inputMethodEvent(QInputMethodEvent *event) {
  if (hasMultipleCursors() && !event->commitString().isEmpty() &&
      event->replacementLength() == 0 && !isReadOnly()) {
    const QString text = event->commitString();
    // Let the base class only end the composition.
    QInputMethodEvent cleared;
    QPlainTextEdit::inputMethodEvent(&cleared);
    applyToAllCursors(
        [&text](QTextCursor &cursor) { cursor.insertText(text); });
    event->accept();
    return;
  }
  QPlainTextEdit::inputMethodEvent(event);
}

void TextArea::setTabWidgetIcon(QIcon icon) {
  LightpadPage *page = nullptr;
  for (auto *owner = parentWidget(); owner; owner = owner->parentWidget()) {
    if (!page)
      page = qobject_cast<LightpadPage *>(owner);
    if (auto *tabs = qobject_cast<LightpadTabWidget *>(owner)) {
      const int index = page ? tabs->indexOf(page) : -1;
      if (index >= 0)
        tabs->setTabIcon(index, icon);
      return;
    }
  }
}

bool TextArea::handleAutoPairKey(QKeyEvent *event) {
  if (!event || (event->modifiers() &
                 (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
    return false;
  }

  const AutoPairCharacters pair = autoPairForKey(event->key());
  const QString closing = autoPairClosingForKey(event->key());
  if (pair.open.isEmpty() && closing.isEmpty()) {
    return false;
  }

  QTextCursor cursor = textCursor();
  const AutoPairContext context =
      autoPairContext(cursor, m_languageId, m_pairScanStart);

  if (!closing.isEmpty() && context.languageSupportsPairing &&
      !context.inComment &&
      (!context.inString || closing == "\"" || closing == "'") &&
      !cursor.hasSelection()) {
    QTextCursor next = cursor;
    if (next.movePosition(QTextCursor::NextCharacter,
                          QTextCursor::KeepAnchor) &&
        next.selectedText() == closing) {
      cursor.movePosition(QTextCursor::NextCharacter);
      setTextCursor(cursor);
      event->accept();
      return true;
    }
  }

  if (pair.open.isEmpty()) {
    return false;
  }

  if (!context.languageSupportsPairing || context.inComment ||
      context.inString) {
    return false;
  }

  const bool isQuotePair = pair.open == pair.close;
  if (pair.open == "\"" && !supportsQuotePairing(m_languageId)) {
    return false;
  }
  if (pair.open == "'" && !supportsApostrophePairing(m_languageId)) {
    return false;
  }
  if (isQuotePair && !cursor.hasSelection() &&
      (!isPairBoundaryBefore(cursor) || !isPairBoundaryAfter(cursor))) {
    return false;
  }
  if (!isQuotePair && !cursor.hasSelection() && !isPairBoundaryAfter(cursor)) {
    return false;
  }

  closeParentheses(pair.open, pair.close);
  event->accept();
  return true;
}

bool TextArea::handleAutoPairBackspace(QKeyEvent *event) {
  if (!event || event->key() != Qt::Key_Backspace ||
      event->modifiers() != Qt::NoModifier) {
    return false;
  }

  QTextCursor cursor = textCursor();
  if (cursor.hasSelection()) {
    return false;
  }

  QTextCursor previous = cursor;
  QTextCursor next = cursor;
  if (!previous.movePosition(QTextCursor::PreviousCharacter,
                             QTextCursor::KeepAnchor) ||
      !next.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor)) {
    return false;
  }

  const QString open = previous.selectedText();
  const QString close = next.selectedText();
  if (!((open == "{" && close == "}") || (open == "(" && close == ")") ||
        (open == "[" && close == "]") || (open == "\"" && close == "\"") ||
        (open == "'" && close == "'"))) {
    return false;
  }

  cursor.beginEditBlock();
  cursor.deletePreviousChar();
  cursor.deleteChar();
  cursor.endEditBlock();
  setTextCursor(cursor);
  event->accept();
  return true;
}

void TextArea::closeParentheses(QString startStr, QString endStr) {
  auto cursor = textCursor();

  if (cursor.hasSelection()) {
    auto start = cursor.selectionStart();
    auto end = cursor.selectionEnd();
    cursor.setPosition(start, QTextCursor::MoveAnchor);
    cursor.insertText(startStr);
    cursor.setPosition(end + startStr.size(), QTextCursor::MoveAnchor);
    cursor.insertText(endStr);
  }

  else {
    auto pos = cursor.position();
    cursor.setPosition(pos, QTextCursor::MoveAnchor);
    cursor.insertText(startStr + endStr);
    cursor.movePosition(QTextCursor::PreviousCharacter, QTextCursor::MoveAnchor,
                        endStr.size());
  }

  setTextCursor(cursor);
}

void TextArea::clearLineHighlight() {
  QList<QTextEdit::ExtraSelection> extraSelections;
  setExtraSelections(extraSelections);
}

void TextArea::updateRowColDisplay() {
  if (mainWindow)
    mainWindow->setRowCol(textCursor().blockNumber() + 1,
                          textCursor().positionInBlock() + 1);
}

namespace {
QColor bracketMatchForeground() {
  const ThemeColors &c = ThemeEngine::instance().activeTheme().colors;
  return ColorContrast::ensureOnAll(
      c.syntaxConstant.isValid() ? c.syntaxConstant : c.accentPrimary,
      {c.editorBg, ColorContrast::flatten(c.editorLineHighlight, c.editorBg)});
}
} // namespace

void TextArea::updateExtraSelections() {
  QList<QTextEdit::ExtraSelection> extraSelections;
  QTextCursor cursor = textCursor();
  QString filePath = resolveFilePath();

  QMap<int, Breakpoint> breakpointsByLine;
  if (!filePath.isEmpty()) {
    const QList<Breakpoint> breakpoints =
        BreakpointManager::instance().breakpointsForFile(filePath);
    for (const Breakpoint &bp : breakpoints) {
      const int displayLine = bp.displayLine();
      if (displayLine <= 0) {
        continue;
      }
      if (!breakpointsByLine.contains(displayLine) || bp.enabled) {
        breakpointsByLine[displayLine] = bp;
      }
    }
  }

  if (!breakpointsByLine.isEmpty()) {
    QColor baseColor(231, 76, 60);
    if (mainWindow) {
      baseColor = mainWindow->getTheme().debugBreakpointColor;
    }

    for (auto it = breakpointsByLine.cbegin(); it != breakpointsByLine.cend();
         ++it) {
      // The gutter already shows the breakpoint. Stacking both background
      // tints on the execution line makes the source hard to read.
      if (it.key() == m_debugExecutionLine)
        continue;
      QTextBlock block = document()->findBlockByNumber(it.key() - 1);
      if (!block.isValid()) {
        continue;
      }

      QTextEdit::ExtraSelection selection;
      QColor breakpointHighlight = baseColor;
      if (!it.value().enabled) {
        breakpointHighlight = QColor(140, 140, 140);
      } else if (!it.value().verified) {
        breakpointHighlight = baseColor.lighter(115);
      }
      breakpointHighlight.setAlpha(60);

      selection.format.setBackground(breakpointHighlight);
      selection.format.setProperty(QTextFormat::FullWidthSelection, true);
      selection.cursor = QTextCursor(block);
      selection.cursor.clearSelection();
      extraSelections.append(selection);
    }
  }

  if (m_debugExecutionLine > 0) {
    QTextBlock debugBlock =
        document()->findBlockByNumber(m_debugExecutionLine - 1);
    if (debugBlock.isValid()) {
      QTextEdit::ExtraSelection selection;
      QColor debugColor = mainWindow
                              ? mainWindow->getTheme().debugCurrentLineColor
                              : QColor(255, 193, 7);
      debugColor.setAlpha(55);
      selection.format.setBackground(debugColor);
      selection.format.setProperty(QTextFormat::FullWidthSelection, true);
      selection.cursor = QTextCursor(debugBlock);
      selection.cursor.clearSelection();
      extraSelections.append(selection);
    }
  }

  QList<QTextEdit::ExtraSelection> diagnosticSelections;
  for (const LspDiagnostic &diag : m_diagnostics) {
    int startLine = diag.range.start.line;
    int startCol = diag.range.start.character;
    int endLine = diag.range.end.line;
    int endCol = diag.range.end.character;

    QTextBlock startBlock = document()->findBlockByNumber(startLine);
    QTextBlock endBlock = document()->findBlockByNumber(endLine);
    if (!startBlock.isValid())
      continue;
    if (!endBlock.isValid())
      endBlock = startBlock;

    QTextEdit::ExtraSelection selection;

    QColor underlineColor;
    switch (diag.severity) {
    case LspDiagnosticSeverity::Error:
      underlineColor = mainWindow ? mainWindow->getTheme().diagnosticErrorColor
                                  : QColor(231, 76, 60);
      break;
    case LspDiagnosticSeverity::Warning:
      underlineColor = mainWindow
                           ? mainWindow->getTheme().diagnosticWarningColor
                           : QColor(241, 196, 15);
      break;
    case LspDiagnosticSeverity::Information:
      underlineColor = mainWindow ? mainWindow->getTheme().diagnosticInfoColor
                                  : QColor(52, 152, 219);
      break;
    case LspDiagnosticSeverity::Hint:
      underlineColor = mainWindow ? mainWindow->getTheme().diagnosticHintColor
                                  : QColor(149, 165, 166);
      break;
    }

    QTextCharFormat fmt;
    if (diag.severity == LspDiagnosticSeverity::Hint) {
      fmt.setUnderlineStyle(QTextCharFormat::DotLine);
    } else {
      fmt.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    }
    fmt.setUnderlineColor(underlineColor);
    selection.format = fmt;

    QTextCursor diagCursor(startBlock);
    int maxStartCol = qMax(0, startBlock.length() - 1);
    diagCursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor,
                            qMin(startCol, maxStartCol));
    if (startLine == endLine && endCol > startCol) {
      diagCursor.movePosition(
          QTextCursor::Right, QTextCursor::KeepAnchor,
          qMin(endCol - startCol, qMax(0, startBlock.length() - 1 - startCol)));
    } else if (endLine > startLine) {
      diagCursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    } else {
      diagCursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    }

    selection.cursor = diagCursor;
    diagnosticSelections.append(selection);
  }

  const bool cursorOnExecutionLine =
      m_debugExecutionLine > 0 &&
      m_debugExecutionLine == cursor.blockNumber() + 1;
  if (lineHighlighted && !cursor.hasSelection() && !cursorOnExecutionLine) {
    QTextEdit::ExtraSelection selection;
    QColor color =
        mainWindow ? mainWindow->getTheme().highlightColor : highlightColor;
    if (breakpointsByLine.contains(cursor.blockNumber() + 1)) {
      color.setAlpha(qMin(color.alpha(), 160));
    }
    selection.format.setBackground(color);
    selection.format.setProperty(QTextFormat::FullWidthSelection, true);
    selection.cursor = cursor;
    selection.cursor.clearSelection();
    extraSelections.append(selection);
  }

  for (const LspRange &range : std::as_const(m_occurrences)) {
    const QTextBlock block = document()->findBlockByNumber(range.start.line);
    if (!block.isValid() || range.end.line != range.start.line)
      continue;
    const int length = block.length() - 1;
    QTextEdit::ExtraSelection selection;
    QColor color = mainWindow ? mainWindow->getTheme().accentColor
                              : palette().color(QPalette::Text);
    color.setAlpha(48);
    selection.format.setBackground(color);
    selection.cursor = QTextCursor(block);
    selection.cursor.setPosition(block.position() +
                                 qMin(range.start.character, length));
    selection.cursor.setPosition(block.position() +
                                     qMin(range.end.character, length),
                                 QTextCursor::KeepAnchor);
    extraSelections.append(selection);
  }

  constexpr int kBracketScanCharacterLimit = 200000;
  const bool canScanBrackets =
      document() && document()->characterCount() <= kBracketScanCharacterLimit;
  if (matchingBracketsHighlighted && canScanBrackets) {
    auto addBracketSelection =
        [&](QTextCursor::MoveOperation op, const QChar &startStr,
            const QChar &endStr,
            std::function<int(const QString &, int, QChar, QChar)> function) {
          QTextEdit::ExtraSelection selection;
          selection.format.setForeground(bracketMatchForeground());

          QTextCursor current = textCursor();
          current.clearSelection();
          current.movePosition(op, QTextCursor::KeepAnchor);
          if (current.selectedText().isEmpty())
            return;

          selection.cursor = current;
          extraSelections.append(selection);

          auto plainText = toPlainText();
          auto pos =
              function(plainText, textCursor().position(), startStr, endStr);
          if (pos != -1) {
            QTextCursor match = textCursor();
            match.setPosition(pos);
            match.movePosition(op, QTextCursor::KeepAnchor);
            selection.cursor = match;
            extraSelections.append(selection);
          }
        };

    auto nextCursor = textCursor();
    auto nextResult = nextCursor.movePosition(QTextCursor::NextCharacter,
                                              QTextCursor::KeepAnchor);
    auto startStr = nextResult ? nextCursor.selectedText().front() : QChar(' ');

    auto prevCursor = textCursor();
    auto prevResult = prevCursor.movePosition(QTextCursor::PreviousCharacter,
                                              QTextCursor::KeepAnchor);
    auto endStr = prevResult ? prevCursor.selectedText().front() : QChar(' ');

    if (brackets.contains(startStr))
      addBracketSelection(QTextCursor::NextCharacter, startStr,
                          brackets[startStr], &findClosingParentheses);
    else if (brackets.values().contains(endStr))
      addBracketSelection(QTextCursor::PreviousCharacter, brackets.key(endStr),
                          endStr, &findOpeningParentheses);
  }

  if (m_vimMode && m_vimMode->isEnabled()) {
    const QVector<QPair<int, int>> blockRanges = m_vimMode->visualBlockRanges();
    for (const auto &range : blockRanges) {
      QTextEdit::ExtraSelection selection;
      selection.format.setBackground(palette().highlight());
      selection.format.setForeground(palette().highlightedText());
      selection.cursor = QTextCursor(document());
      selection.cursor.setPosition(range.first);
      selection.cursor.setPosition(range.second, QTextCursor::KeepAnchor);
      extraSelections.append(selection);
    }
  }

  extraSelections.append(m_multiCursor.extraSelections(
      palette().highlight(), palette().highlightedText()));
  extraSelections.append(diagnosticSelections);

  setExtraSelections(extraSelections);
}

bool TextArea::event(QEvent *event) {
  if (event->type() == QEvent::ShortcutOverride && m_vimMode &&
      m_vimMode->isEnabled()) {
    auto *keyEvent = static_cast<QKeyEvent *>(event);
    if (m_vimMode->shouldOverrideShortcut(keyEvent)) {
      keyEvent->accept();
      return true;
    }
  }
  return QPlainTextEdit::event(event);
}

void TextArea::updateCursorPositionChangedCallbacks() {

  disconnect(m_cursorRefreshConnection);
  disconnect(m_selectionRefreshConnection);

  auto refresh = [this]() {
    invalidateCompletionRequest();
    hideCompletionPopup();
    updateRowColDisplay();
    scheduleExtraSelectionsRefresh();
  };

  m_cursorRefreshConnection =
      connect(this, &TextArea::cursorPositionChanged, this, [this, refresh]() {
        // Searching and jumping open the fold around their target. Selecting
        // across folds, for example with Select All, leaves them closed.
        const QTextCursor cursor = textCursor();
        const auto *doc = document();
        if (!cursor.block().isVisible() && !isVimModeEnabled() &&
            doc->findBlock(cursor.anchor()) == cursor.block())
          revealCursorLine();
        refresh();
      });
  m_selectionRefreshConnection =
      connect(this, &TextArea::selectionChanged, this, refresh);

  refresh();
}

void TextArea::scheduleExtraSelectionsRefresh() {
  if (m_extraSelectionRefreshPending) {
    return;
  }

  m_extraSelectionRefreshPending = true;
  QTimer::singleShot(16, this, [this]() {
    m_extraSelectionRefreshPending = false;
    updateExtraSelections();
  });
}

void TextArea::lineNumberAreaPaintEvent(QPaintEvent *event) {

  Q_UNUSED(event);
  if (lineNumberArea) {
    lineNumberArea->update();
  }
}

void TextArea::setSearchPattern(const QRegularExpression &pattern) {
  m_searchPattern = pattern;
  if (auto *pluginHighlighter =
          qobject_cast<PluginBasedSyntaxHighlighter *>(syntaxHighlighter)) {
    pluginHighlighter->setSearchPattern(m_searchPattern);
  }
}

void TextArea::updateSyntaxHighlightTags(QString searchKey,
                                         QString chosenLang) {
  bool languageChanged = false;
  if (!chosenLang.isNull()) {
    QString normalized = LanguageCatalog::normalize(chosenLang);
    languageChanged = (normalized != highlightLang);
    highlightLang = normalized;
  }

  const bool searchChanged = (searchWord != searchKey);
  searchWord = searchKey;

  auto colors = mainWindow->getTheme();

  if (!languageChanged && syntaxHighlighter) {
    if (auto *pluginHighlighter =
            qobject_cast<PluginBasedSyntaxHighlighter *>(syntaxHighlighter)) {
      if (searchChanged) {
        pluginHighlighter->setSearchKeyword(searchKey);
        pluginHighlighter->setSearchPattern(m_searchPattern);
      }
      updateHighlighterViewport();
      return;
    }

    if (searchChanged) {
      syntaxHighlighter->rehighlight();
    }
    updateHighlighterViewport();
    return;
  }

  if (syntaxHighlighter) {
    delete syntaxHighlighter;
    syntaxHighlighter = nullptr;
  }

  auto &registry = SyntaxPluginRegistry::instance();
  ISyntaxPlugin *plugin = registry.getPluginByLanguageId(highlightLang);

  if (plugin && document()) {

    auto *pluginHighlighter =
        new PluginBasedSyntaxHighlighter(plugin, colors, searchKey, document());
    pluginHighlighter->setSearchPattern(m_searchPattern);
    syntaxHighlighter = pluginHighlighter;
    updateHighlighterViewport();
    emit highlighterReplaced();
    return;
  }

  updateHighlighterViewport();
}

void TextArea::scheduleHighlighterViewportRefresh() {
  if (m_highlighterViewportRefreshScheduled) {
    return;
  }
  m_highlighterViewportRefreshScheduled = true;
  QTimer::singleShot(16, this, [this]() {
    m_highlighterViewportRefreshScheduled = false;
    updateHighlighterViewport();
  });
}

void TextArea::updateHighlighterViewport() {
  if (!syntaxHighlighter) {
    return;
  }

  int firstVisible = firstVisibleBlock().blockNumber();
  int visibleLines = viewport()->height() / fontMetrics().height();
  int lastVisible = firstVisible + visibleLines + 1;

  if (auto *pluginHighlighter =
          qobject_cast<PluginBasedSyntaxHighlighter *>(syntaxHighlighter)) {
    pluginHighlighter->setVisibleBlockRange(firstVisible, lastVisible);
  }
}

QString TextArea::textUnderCursor() const {
  return CompletionInsertion::prefix(textCursor());
}

void TextArea::setCompletionEngine(CompletionEngine *engine) {
  if (m_completionEngine == engine)
    return;

  if (m_completionEngine) {
    disconnect(m_completionEngine, &CompletionEngine::completionsReady, this,
               &TextArea::onCompletionsReady);
  }

  m_completionEngine = engine;

  if (!m_completionEngine)
    return;

  if (!m_completionWidget) {
    m_completionWidget = new CompletionWidget(this);
    if (mainWindow) {
      m_completionWidget->applyTheme(ThemeEngine::instance().activeTheme());
    }
    connect(m_completionWidget, &CompletionWidget::itemAccepted, this,
            &TextArea::onCompletionAccepted);
    connect(m_completionWidget, &CompletionWidget::cancelled, this,
            &TextArea::hideCompletionPopup);
  }

  connect(m_completionEngine, &CompletionEngine::completionsReady, this,
          &TextArea::onCompletionsReady);

  m_completionEngine->setLanguage(m_languageId);
}

CompletionEngine *TextArea::completionEngine() const {
  return m_completionEngine;
}

void TextArea::setLanguage(const QString &languageId) {
  m_pairScanStart = 0;
  m_languageId = LanguageCatalog::normalize(languageId);
  if (m_languageId.isEmpty()) {
    m_languageId = languageId.trimmed().toLower();
  }
  if (m_completionEngine) {
    m_completionEngine->setLanguage(m_languageId);
  }
}

QString TextArea::language() const { return m_languageId; }

QString TextArea::getDocumentUri() const {
  if (!m_documentUriOverride.isEmpty()) {
    return m_documentUriOverride;
  }
  const QString filePath = resolveFilePath();
  if (filePath.isEmpty()) {
    return QString();
  }
  return DiagnosticUtils::filePathToUri(filePath);
}

QString TextArea::resolveFilePath() const {
  for (auto *owner = parentWidget(); owner; owner = owner->parentWidget()) {
    if (auto *page = qobject_cast<LightpadPage *>(owner))
      return page->getFilePath();
  }
  return {};
}

int TextArea::effectiveTabWidth() const { return m_tabWidth; }

bool TextArea::shouldExpandTabsToSpaces() const {
  const QString normalizedLanguage = LanguageCatalog::normalize(m_languageId);
  if (normalizedLanguage == "py") {
    return true;
  }

  if (!normalizedLanguage.isEmpty() && normalizedLanguage != "plaintext") {
    return false;
  }

  const QString filePath = resolveFilePath();
  if (FileManager::isPythonFile(filePath)) {
    return true;
  }

  if (!filePath.isEmpty())
    return false;
  QString firstLine = document()->firstBlock().text();
  firstLine.replace(QChar::LineSeparator, '\n');
  return FileManager::isPythonFile(filePath, firstLine);
}

void TextArea::expandTabsToSpacesInDocument() {
  if (m_knownTabFree || isReadOnly() || !shouldExpandTabsToSpaces()) {
    return;
  }

  const QString text = documentText(document());
  if (!text.contains('\t')) {
    m_knownTabFree = true;
    return;
  }

  const int tabWidth = effectiveTabWidth();
  const QString expanded = FileManager::expandTabsToSpaces(text, tabWidth);
  QTextCursor currentCursor = textCursor();
  const int position = currentCursor.position();
  const int anchor = currentCursor.anchor();

  QTextCursor editCursor(document());
  editCursor.beginEditBlock();
  editCursor.select(QTextCursor::Document);
  editCursor.insertText(expanded);
  editCursor.endEditBlock();
  m_knownTabFree = true;

  QTextCursor restored(document());
  const int restoredAnchor = expandedPositionForTabs(text, anchor, tabWidth);
  const int restoredPosition =
      expandedPositionForTabs(text, position, tabWidth);
  restored.setPosition(qMin(restoredAnchor, expanded.length()));
  restored.setPosition(qMin(restoredPosition, expanded.length()),
                       QTextCursor::KeepAnchor);
  setTextCursor(restored);
}

bool TextArea::isCompletionPopupVisible() const {
  return m_completionWidget && m_completionWidget->isVisible();
}

void TextArea::triggerCompletion() {
  if (isReadOnly() || !m_completionEngine ||
      !isCompletionEnabledForLanguage(m_languageId))
    return;

  QString prefix = textUnderCursor();
  QTextCursor cursor = textCursor();

  CompletionContext ctx;
  m_lastCompletionRequestPosition = cursor.position();
  m_lastCompletionRequestRevision = textVersion();
  ctx.documentUri = getDocumentUri();
  ctx.languageId = m_languageId;
  ctx.prefix = prefix;
  ctx.line = cursor.blockNumber();
  ctx.column = cursor.positionInBlock();
  ctx.lineText = cursor.block().text();
  ctx.triggerKind = CompletionTriggerKind::Invoked;
  ctx.isAutoComplete = false;

  if (mainWindow) {
    mainWindow->flushPendingLanguageServerChanges(resolveFilePath());
  }

  m_completionEngine->requestCompletions(ctx);
}

void TextArea::onCompletionsReady(const QList<CompletionItem> &items) {
  if (isReadOnly() ||
      m_lastCompletionRequestPosition != textCursor().position() ||
      m_lastCompletionRequestRevision != textVersion()) {
    hideCompletionPopup();
    return;
  }

  if (!isCompletionEnabledForLanguage(m_languageId)) {
    hideCompletionPopup();
    return;
  }

  QWidget *focusWidget = QApplication::focusWidget();
  bool isActiveEditor =
      (focusWidget == this) || (focusWidget && isAncestorOf(focusWidget));

  if (!isActiveEditor) {

    hideCompletionPopup();
    return;
  }

  if (items.isEmpty()) {
    hideCompletionPopup();
    return;
  }

  m_completionWidget->setItems(items);
  showCompletionPopup();
}

void TextArea::onCompletionAccepted(const CompletionItem &item) {
  insertCompletionItem(item);
  hideCompletionPopup();
}

void TextArea::insertCompletionItem(const CompletionItem &item) {
  if (isReadOnly())
    return;
  QTextCursor tc = textCursor();
  if (!CompletionInsertion::apply(tc, item))
    return;
  setTextCursor(tc);
  expandTabsToSpacesInDocument();
}

void TextArea::showCompletionPopup() {
  if (!m_completionWidget)
    return;

  QRect cr = cursorRect();
  QPoint pos = mapToGlobal(cr.bottomLeft());
  m_completionWidget->showAt(pos);
}

void TextArea::hideCompletionPopup() {
  if (m_completionWidget) {
    m_completionWidget->hide();
  }
}

void TextArea::invalidateCompletionRequest() {
  m_lastCompletionRequestPosition = -1;
  m_lastCompletionRequestRevision = -1;
}

namespace {
struct BlockRange {
  int first;
  int last;
};

BlockRange selectedBlockRange(const QTextCursor &cursor) {
  QTextDocument *doc = cursor.document();
  const int start = cursor.selectionStart();
  int end = cursor.selectionEnd();
  const int first = doc->findBlock(start).blockNumber();
  QTextBlock lastBlock = doc->findBlock(end);

  if (end > start && lastBlock.position() == end &&
      lastBlock.blockNumber() > first) {
    lastBlock = lastBlock.previous();
  }
  return {first, lastBlock.blockNumber()};
}
} // namespace

void TextArea::toggleLineComment() {
  const QString prefix = TextTransforms::lineCommentPrefix(
      LanguageCatalog::normalize(m_languageId).isEmpty()
          ? m_languageId.trimmed().toLower()
          : LanguageCatalog::normalize(m_languageId));
  if (prefix.isEmpty() || isReadOnly()) {
    return;
  }

  QTextCursor cursor = textCursor();
  const BlockRange range = selectedBlockRange(cursor);
  QStringList lines;
  for (int i = range.first; i <= range.last; ++i) {
    lines << document()->findBlockByNumber(i).text();
  }
  const QStringList toggled = TextTransforms::toggleLineComments(lines, prefix);
  if (toggled == lines) {
    return;
  }

  const bool hadSelection = cursor.hasSelection();
  cursor.beginEditBlock();
  for (int i = range.first; i <= range.last; ++i) {
    if (toggled[i - range.first] == lines[i - range.first]) {
      continue;
    }
    // Touch only the comment sign, so the caret keeps its place in the text.
    const QString &before = lines[i - range.first];
    const QString &after = toggled[i - range.first];
    const int shared = qMin(before.size(), after.size());
    int head = 0;
    while (head < shared && before.at(head) == after.at(head))
      ++head;
    int tail = 0;
    while (tail < shared - head && before.at(before.size() - 1 - tail) ==
                                       after.at(after.size() - 1 - tail))
      ++tail;
    const int start = document()->findBlockByNumber(i).position();
    QTextCursor edit(document());
    edit.setPosition(start + head);
    edit.setPosition(start + before.size() - tail, QTextCursor::KeepAnchor);
    edit.insertText(after.mid(head, after.size() - tail - head));
  }
  cursor.endEditBlock();

  if (hadSelection) {
    QTextCursor sel(document());
    QTextBlock lastBlock = document()->findBlockByNumber(range.last);
    sel.setPosition(document()->findBlockByNumber(range.first).position());
    sel.setPosition(lastBlock.position() + lastBlock.length() - 1,
                    QTextCursor::KeepAnchor);
    setTextCursor(sel);
  }
}

void TextArea::moveLines(bool up) {
  if (isReadOnly()) {
    return;
  }
  QTextCursor cursor = textCursor();
  const BlockRange range = selectedBlockRange(cursor);
  const int neighbour = up ? range.first - 1 : range.last + 1;
  if (neighbour < 0 || neighbour >= document()->blockCount()) {
    return;
  }

  const int anchorOffset =
      cursor.anchor() - document()->findBlock(cursor.anchor()).position();
  const int posOffset =
      cursor.position() - document()->findBlock(cursor.position()).position();
  const int anchorBlock = document()->findBlock(cursor.anchor()).blockNumber();
  const int posBlock = document()->findBlock(cursor.position()).blockNumber();
  const int delta = up ? -1 : 1;

  QStringList lines;
  for (int i = range.first; i <= range.last; ++i) {
    lines << document()->findBlockByNumber(i).text();
  }
  const QString neighbourText = document()->findBlockByNumber(neighbour).text();

  const int top = qMin(range.first, neighbour);
  const int bottom = qMax(range.last, neighbour);
  QStringList replacement;
  if (up) {
    replacement = lines;
    replacement << neighbourText;
  } else {
    replacement << neighbourText;
    replacement += lines;
  }

  QTextCursor edit(document()->findBlockByNumber(top));
  edit.beginEditBlock();
  edit.movePosition(QTextCursor::StartOfBlock);
  QTextBlock bottomBlock = document()->findBlockByNumber(bottom);
  edit.setPosition(bottomBlock.position() + bottomBlock.length() - 1,
                   QTextCursor::KeepAnchor);
  edit.insertText(replacement.join('\n'));
  edit.endEditBlock();

  QTextCursor restored(document());
  QTextBlock a = document()->findBlockByNumber(anchorBlock + delta);
  QTextBlock p = document()->findBlockByNumber(posBlock + delta);
  restored.setPosition(a.position() + qMin(anchorOffset, a.length() - 1));
  restored.setPosition(p.position() + qMin(posOffset, p.length() - 1),
                       QTextCursor::KeepAnchor);
  setTextCursor(restored);
}

void TextArea::duplicateLines(bool up) {
  if (isReadOnly()) {
    return;
  }
  QTextCursor cursor = textCursor();
  const BlockRange range = selectedBlockRange(cursor);
  QStringList lines;
  for (int i = range.first; i <= range.last; ++i) {
    lines << document()->findBlockByNumber(i).text();
  }
  const int count = range.last - range.first + 1;
  const int caretOffset = cursor.positionInBlock();
  const int caretBlock = cursor.blockNumber();

  QTextCursor edit(document());
  edit.beginEditBlock();
  QTextBlock lastBlock = document()->findBlockByNumber(range.last);
  edit.setPosition(lastBlock.position() + lastBlock.length() - 1);
  edit.insertText(QStringLiteral("\n") + lines.join('\n'));
  edit.endEditBlock();

  const int targetBlock = up ? caretBlock : caretBlock + count;
  QTextBlock t = document()->findBlockByNumber(targetBlock);
  QTextCursor restored(document());
  restored.setPosition(t.position() + qMin(caretOffset, t.length() - 1));
  setTextCursor(restored);
}

void TextArea::addCursorAbove() {
  m_multiCursor.addCursorAbove();
  drawExtraCursors();
}

void TextArea::addCursorBelow() {
  m_multiCursor.addCursorBelow();
  drawExtraCursors();
}

void TextArea::addCursorAtNextOccurrence() {
  m_multiCursor.addCursorAtNextOccurrence();
  drawExtraCursors();
}

void TextArea::addCursorsToAllOccurrences() {
  m_multiCursor.addCursorsToAllOccurrences();
  drawExtraCursors();
}

void TextArea::clearExtraCursors() {
  m_multiCursor.clearExtraCursors();
  drawExtraCursors();
}

bool TextArea::hasMultipleCursors() const {
  return m_multiCursor.hasMultipleCursors();
}

int TextArea::cursorCount() const { return m_multiCursor.cursorCount(); }

void TextArea::drawExtraCursors() {
  updateExtraSelections();
  viewport()->update();
}

void TextArea::applyToAllCursors(
    const std::function<void(QTextCursor &)> &operation) {
  if (isReadOnly())
    return;
  m_multiCursor.applyToAllCursors(operation);
  drawExtraCursors();
}

void TextArea::paintEvent(QPaintEvent *event) {
  QPlainTextEdit::paintEvent(event);

  if (m_showIndentGuides) {
    QPainter painter(viewport());
    painter.setPen(QPen(QColor(128, 128, 128, 60), 1, Qt::DotLine));

    QFontMetrics fm(mainFont);
    int spaceWidth = fm.horizontalAdvance(' ');
    const int width = effectiveTabWidth();
    int indentWidth = spaceWidth * width;

    QTextBlock block = firstVisibleBlock();
    int top =
        qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());

    while (block.isValid() && top <= event->rect().bottom()) {
      if (block.isVisible() && bottom >= event->rect().top()) {
        QString text = block.text();

        const int indent = EditorIndentation::visualColumn(
            EditorIndentation::leadingWhitespace(text), width);

        QTextCursor blockStart(block);
        blockStart.setPosition(block.position());
        QRect startRect = cursorRect(blockStart);
        int xOffset = startRect.left();

        int numGuides = indent / width;
        for (int i = 1; i <= numGuides; ++i) {
          int x = xOffset + (i * indentWidth) - indentWidth;
          painter.drawLine(x, top, x, bottom);
        }
      }

      block = block.next();
      top = bottom;
      bottom = top + qRound(blockBoundingRect(block).height());
    }
  }

  // A closed fold (Vim's or the editor's own) shows how many lines it hides
  // after its first line.
  {
    QPainter painter(viewport());
    const QFontMetrics fm(mainFont);
    QTextBlock block = firstVisibleBlock();
    while (block.isValid()) {
      const QRectF rect =
          blockBoundingGeometry(block).translated(contentOffset());
      if (rect.top() > event->rect().bottom())
        break;
      QTextBlock next = block.next();
      int hidden = 0;
      while (next.isValid() && !next.isVisible()) {
        ++hidden;
        next = next.next();
      }
      if (hidden > 0 && block.isVisible()) {
        QTextCursor end(block);
        end.movePosition(QTextCursor::EndOfBlock);
        const QRect endRect = cursorRect(end);
        const QString label = hidden == 1
                                  ? tr("\u22ef 1 more line")
                                  : tr("\u22ef %1 more lines").arg(hidden);
        const int padding = fm.horizontalAdvance(' ');
        const QRect box(endRect.right() + 2 * padding, endRect.top() + 1,
                        fm.horizontalAdvance(label) + 2 * padding,
                        endRect.height() - 2);
        QColor text = palette().color(QPalette::Text);
        QColor fill = text;
        fill.setAlpha(32);
        text.setAlpha(170);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(box, 3, 3);
        painter.setPen(text);
        painter.setFont(mainFont);
        painter.drawText(box, Qt::AlignCenter, label);
      }
      block = next;
    }
  }

  if (m_showWhitespace) {
    QPainter painter(viewport());
    painter.setPen(QPen(QColor(128, 128, 128, 80), 1));

    QFontMetrics fm(mainFont);
    int spaceWidth = fm.horizontalAdvance(' ');
    int tabWidth = fm.horizontalAdvance(' ') * 4;

    QTextBlock block = firstVisibleBlock();
    int top =
        qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    int bottom = top + qRound(blockBoundingRect(block).height());

    while (block.isValid() && top <= event->rect().bottom()) {
      if (block.isVisible() && bottom >= event->rect().top()) {
        QString text = block.text();

        QTextCursor blockStart(block);
        blockStart.setPosition(block.position());
        QRect startRect = cursorRect(blockStart);
        int xOffset = startRect.left();
        int yCenter = startRect.center().y();

        int x = xOffset;
        for (int i = 0; i < text.length(); ++i) {
          if (text[i] == ' ') {

            painter.drawPoint(x + spaceWidth / 2, yCenter);
            x += spaceWidth;
          } else if (text[i] == '\t') {

            int arrowEnd = x + 10;
            painter.drawLine(x + 2, yCenter, arrowEnd, yCenter);
            painter.drawLine(arrowEnd - 3, yCenter - 3, arrowEnd, yCenter);
            painter.drawLine(arrowEnd - 3, yCenter + 3, arrowEnd, yCenter);
            x += tabWidth;
          } else {
            x += fm.horizontalAdvance(text[i]);
          }
        }
      }

      block = block.next();
      top = bottom;
      bottom = top + qRound(blockBoundingRect(block).height());
    }
  }

  if (m_codeLensEnabled && !m_codeLensEntries.isEmpty()) {
    QPainter painter(viewport());
    QFont codeLensFont = mainFont;
    codeLensFont.setPointSizeF(mainFont.pointSizeF() * 0.85);
    codeLensFont.setItalic(true);
    painter.setFont(codeLensFont);
    QColor codeLensColor(160, 160, 160, 180);
    painter.setPen(codeLensColor);

    for (const CodeLensEntry &entry : m_codeLensEntries) {
      QTextBlock block = document()->findBlockByNumber(entry.line);
      if (!block.isValid() || !block.isVisible())
        continue;

      QRectF blockGeom =
          blockBoundingGeometry(block).translated(contentOffset());
      if (blockGeom.bottom() < 0 || blockGeom.top() > viewport()->height())
        continue;

      QFontMetrics cfm(codeLensFont);
      int yPos = static_cast<int>(blockGeom.top()) - cfm.height() + 2;
      if (yPos < 0)
        continue;

      QTextCursor blockStart(block);
      blockStart.setPosition(block.position());
      int xPos = cursorRect(blockStart).left();

      painter.drawText(xPos, yPos, viewport()->width() - xPos, cfm.height(),
                       Qt::AlignVCenter | Qt::AlignLeft, entry.text);
    }
  }

  if (!m_debugInlineValues.isEmpty() && m_debugInlineStopLine > 0 &&
      !m_debugInlineFile.isEmpty()) {
    QPainter painter(viewport());
    const QFontMetrics fm(mainFont);
    painter.setFont(mainFont);
    const auto theme = mainWindow ? mainWindow->getTheme()
                                  : ThemeEngine::instance().classicTheme();
    const auto ink = [&](const QColor &accent) {
      const auto fill = ColorContrast::mix(theme.backgroundColor, accent, 0.13);
      return qMakePair(fill, ColorContrast::ensure(accent, fill));
    };
    const auto normal = ink(theme.infoColor);
    const auto paused = ink(theme.debugPausedColor);

    const int firstLine = m_debugInlineFirstLine > 0
                              ? m_debugInlineFirstLine
                              : qMax(1, m_debugInlineStopLine - 40);
    QTextBlock block = firstVisibleBlock();
    while (block.isValid()) {
      const QRectF geom =
          blockBoundingGeometry(block).translated(contentOffset());
      if (geom.top() > event->rect().bottom()) {
        break;
      }
      const int lineNumber = block.blockNumber() + 1;
      if (block.isVisible() && geom.bottom() >= event->rect().top() &&
          lineNumber >= firstLine && lineNumber <= m_debugInlineStopLine) {
        const QString text =
            debugInlineTextForLine(block.text(), m_debugInlineValues);
        if (!text.isEmpty()) {
          // The layout knows about tabs, syntax fonts and the last visual
          // row of a wrapped statement. A raw string width misses all three.
          QTextCursor end(block);
          end.movePosition(QTextCursor::EndOfBlock);
          const QRect caret = cursorRect(end);
          const int gap = fm.horizontalAdvance(QLatin1Char(' ')) * 3;
          const int x = caret.right() + gap;
          const int available = viewport()->width() - x - 12;
          if (available > fm.horizontalAdvance(QStringLiteral("…"))) {
            const QString label =
                fm.elidedText(text, Qt::ElideRight, available);
            const QRect badge(x, caret.top(), fm.horizontalAdvance(label) + 10,
                              caret.height());
            const auto &colors =
                lineNumber == m_debugInlineStopLine ? paused : normal;
            painter.setBrush(colors.first);
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(badge, 3, 3);
            painter.setPen(colors.second);
            painter.drawText(
                badge.adjusted(5, 0, -5, 0),
                Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, label);
          }
        }
      }
      block = block.next();
    }
  }

  if (!m_inlayHints.isEmpty()) {
    QPainter painter(viewport());
    QFont hintFont = mainFont;
    hintFont.setItalic(true);
    painter.setFont(hintFont);
    QColor color = palette().color(QPalette::Text);
    color.setAlpha(110);
    painter.setPen(color);
    const QFontMetrics fm(hintFont);
    const int currentLine = textCursor().blockNumber();
    for (const auto &hint : m_inlayHints) {
      const QTextBlock block = hint.first.block();
      const int line = block.blockNumber();
      // Other notes after a line are more important.
      if (!block.isVisible() || (m_debugInlineStopLine > 0) ||
          (m_inlineBlameEnabled && line == currentLine))
        continue;
      QTextCursor end(block);
      end.movePosition(QTextCursor::EndOfBlock);
      const QRect rect = cursorRect(end);
      if (rect.top() > event->rect().bottom() ||
          rect.bottom() < event->rect().top())
        continue;
      const int x = rect.right() + fm.horizontalAdvance("   ");
      painter.drawText(
          QRect(x, rect.top(), qMax(0, viewport()->width() - x), rect.height()),
          Qt::AlignVCenter | Qt::AlignLeft, hint.second);
    }
  }

  if (m_inlineBlameEnabled && !m_inlineBlameData.isEmpty()) {
    int currentLine = textCursor().blockNumber() + 1;
    auto it = m_inlineBlameData.find(currentLine);
    if (it != m_inlineBlameData.end()) {
      QPainter painter(viewport());
      QTextBlock block = document()->findBlockByNumber(currentLine - 1);
      if (block.isValid() && block.isVisible()) {
        QRectF blockGeom =
            blockBoundingGeometry(block).translated(contentOffset());
        QString lineText = block.text();
        QFontMetrics fm(mainFont);
        int textWidth = fm.horizontalAdvance(lineText);

        QTextCursor blockStart(block);
        blockStart.setPosition(block.position());
        QRect startRect = cursorRect(blockStart);
        int xPos = startRect.left() + textWidth + fm.horizontalAdvance("    ");
        int yPos = static_cast<int>(blockGeom.top());

        QColor ghostColor(128, 128, 128, 140);
        painter.setPen(ghostColor);
        QFont ghostFont = mainFont;
        ghostFont.setItalic(true);
        painter.setFont(ghostFont);
        painter.drawText(xPos, yPos, viewport()->width() - xPos, fm.height(),
                         Qt::AlignVCenter | Qt::AlignLeft, it.value());
      }
    }
  }

  if (hasMultipleCursors()) {
    QPainter painter(viewport());
    painter.setPen(QPen(defaultPenColor, 2));

    for (const QTextCursor &cursor : m_multiCursor.extraCursors()) {
      if (!cursor.hasSelection()) {
        QRect cursorRect = this->cursorRect(cursor);
        painter.drawLine(cursorRect.topLeft(), cursorRect.bottomLeft());
      }
    }
  }

  if (hasFocus()) {
    QPainter glowPainter(viewport());
    glowPainter.setRenderHint(QPainter::Antialiasing, true);
    QRect cr = cursorRect();
    QColor glow = ThemeEngine::instance().activeTheme().colors.accentPrimary;
    glow.setAlpha(50);
    glowPainter.setPen(Qt::NoPen);
    glowPainter.setBrush(glow);
    QRect halo = cr.adjusted(-2, -1, 3, 1);
    glowPainter.drawRoundedRect(halo, 2, 2);
  }
}

void TextArea::mousePressEvent(QMouseEvent *event) {
  invalidateCompletionRequest();
  hideCompletionPopup();

  if (hasMultipleCursors() && !(event->modifiers() & Qt::ControlModifier)) {
    clearExtraCursors();
  }

  if ((event->modifiers() & (Qt::AltModifier | Qt::ShiftModifier)) ==
          (Qt::AltModifier | Qt::ShiftModifier) &&
      event->button() == Qt::LeftButton) {
    startColumnSelection(event->pos());
    return;
  }

  if ((event->modifiers() & (Qt::ControlModifier | Qt::AltModifier)) ==
      (Qt::ControlModifier | Qt::AltModifier)) {
    QTextCursor cursor = cursorForPosition(event->pos());
    m_multiCursor.extraCursorsRef().append(textCursor());
    setTextCursor(cursor);
    drawExtraCursors();
    return;
  }

  if (event->button() == Qt::LeftButton &&
      (event->modifiers() & Qt::ControlModifier) &&
      !(event->modifiers() & Qt::AltModifier)) {
    QTextCursor cursor = cursorForPosition(event->pos());
    setTextCursor(cursor);
    if (mainWindow) {
      mainWindow->goToDefinitionAtCursor();
    }
    return;
  }

  QPlainTextEdit::mousePressEvent(event);
}

void TextArea::mouseMoveEvent(QMouseEvent *event) {

  if (m_columnSelectionActive && (event->buttons() & Qt::LeftButton)) {
    updateColumnSelection(event->pos());
    return;
  }

  QPlainTextEdit::mouseMoveEvent(event);
}

namespace {
QString severityLabel(LspDiagnosticSeverity severity) {
  switch (severity) {
  case LspDiagnosticSeverity::Error:
    return QObject::tr("Error");
  case LspDiagnosticSeverity::Warning:
    return QObject::tr("Warning");
  case LspDiagnosticSeverity::Information:
    return QObject::tr("Info");
  case LspDiagnosticSeverity::Hint:
    return QObject::tr("Hint");
  }
  return QObject::tr("Info");
}
} // namespace

QString TextArea::diagnosticMessageAt(const QPoint &viewportPos) const {
  if (m_diagnostics.isEmpty()) {
    return QString();
  }

  const QTextCursor cursor = cursorForPosition(viewportPos);
  const QTextBlock block = cursor.block();
  if (!block.isValid()) {
    return QString();
  }

  QTextCursor endOfBlock(block);
  endOfBlock.movePosition(QTextCursor::EndOfBlock);
  if (viewportPos.x() > cursorRect(endOfBlock).right()) {
    return QString();
  }

  const int line = block.blockNumber();
  const int column = cursor.positionInBlock();

  QStringList messages;
  for (const LspDiagnostic &diag : m_diagnostics) {
    const int startLine = diag.range.start.line;
    const int endLine = diag.range.end.line;
    if (line < startLine || line > endLine) {
      continue;
    }
    if (line == startLine && column < diag.range.start.character) {
      continue;
    }
    if (line == endLine &&
        diag.range.end.character > diag.range.start.character &&
        column > diag.range.end.character) {
      continue;
    }

    QString entry =
        QString("%1: %2").arg(severityLabel(diag.severity), diag.message);
    QStringList origin;
    if (!diag.source.isEmpty()) {
      origin << diag.source;
    }
    if (!diag.code.isEmpty()) {
      origin << diag.code;
    }
    if (!origin.isEmpty()) {
      entry += QString(" (%1)").arg(origin.join(QLatin1String(": ")));
    }
    messages << entry;
  }

  return messages.join(QLatin1String("\n\n"));
}

bool TextArea::viewportEvent(QEvent *event) {
  if (event->type() != QEvent::ToolTip || !mainWindow) {
    return QPlainTextEdit::viewportEvent(event);
  }

  auto *helpEvent = static_cast<QHelpEvent *>(event);

  const QString diagnosticText = diagnosticMessageAt(helpEvent->pos());
  if (!diagnosticText.isEmpty()) {
    QToolTip::showText(helpEvent->globalPos(), diagnosticText, viewport());
    return true;
  }

  const QTextCursor cursor = cursorForPosition(helpEvent->pos());
  const QTextBlock block = cursor.block();
  const QString text = block.text();
  const auto isIdentifierChar = [](QChar c) {
    return c.isLetterOrNumber() || c == QLatin1Char('_');
  };

  int column = cursor.positionInBlock();
  if (column >= text.size() || !isIdentifierChar(text.at(column))) {
    --column;
  }
  if (column < 0 || column >= text.size() ||
      !isIdentifierChar(text.at(column))) {
    return QPlainTextEdit::viewportEvent(event);
  }

  int start = column;
  int end = column;
  while (start > 0 && (isIdentifierChar(text.at(start - 1)) ||
                       (text.at(start - 1) == QLatin1Char('.') && start > 1 &&
                        isIdentifierChar(text.at(start - 2))))) {
    --start;
  }
  while (end + 1 < text.size() && isIdentifierChar(text.at(end + 1))) {
    ++end;
  }

  const QString expression = text.mid(start, end - start + 1);
  if (expression.isEmpty() || expression.at(0).isDigit()) {
    return QPlainTextEdit::viewportEvent(event);
  }

  QTextCursor startCursor(block);
  startCursor.setPosition(block.position() + start);
  QTextCursor endCursor(block);
  endCursor.setPosition(block.position() + end + 1);
  const QRect wordRect = cursorRect(startCursor)
                             .united(cursorRect(endCursor))
                             .adjusted(0, 0, 1, 0);
  if (!wordRect.contains(helpEvent->pos())) {
    return QPlainTextEdit::viewportEvent(event);
  }

  if (mainWindow->requestDebugHover(expression, helpEvent->globalPos(),
                                    viewport(), wordRect)) {
    return true;
  }

  if (mainWindow->requestLspHover(this, block.blockNumber(), column,
                                  helpEvent->globalPos(), viewport(),
                                  wordRect)) {
    return true;
  }
  return QPlainTextEdit::viewportEvent(event);
}

void TextArea::mouseReleaseEvent(QMouseEvent *event) {

  if (m_columnSelectionActive) {
    endColumnSelection();
    return;
  }

  QPlainTextEdit::mouseReleaseEvent(event);
}

void TextArea::foldsChanged() {
  viewport()->update();
  document()->markContentsDirty(0, document()->characterCount());

  // Typing must not change a line that a fold hides. Vim mode has its own
  // rules for closed folds.
  QTextBlock block = textCursor().block();
  if (block.isVisible() || isVimModeEnabled())
    return;
  while (block.isValid() && !block.isVisible())
    block = block.previous();
  if (block.isValid()) {
    QTextCursor cursor(block);
    cursor.movePosition(QTextCursor::EndOfBlock);
    setTextCursor(cursor);
  }
}

void TextArea::revealCursorLine() {
  bool opened = false;
  while (!textCursor().block().isVisible() &&
         m_codeFolding.unfoldBlock(textCursor().blockNumber()))
    opened = true;
  if (!opened)
    return;
  viewport()->update();
  document()->markContentsDirty(0, document()->characterCount());
  ensureCursorVisible();
}

void TextArea::foldCurrentBlock() {
  int blockNum = textCursor().blockNumber();
  if (m_codeFolding.foldBlock(blockNum))
    foldsChanged();
}

void TextArea::unfoldCurrentBlock() {
  int blockNum = textCursor().blockNumber();
  if (m_codeFolding.unfoldBlock(blockNum))
    foldsChanged();
}

void TextArea::foldAll() {
  m_codeFolding.foldAll();
  foldsChanged();
}

void TextArea::unfoldAll() {
  m_codeFolding.unfoldAll();
  foldsChanged();
}

void TextArea::toggleFoldAtLine(int line) {
  m_codeFolding.toggleFoldAtLine(line);
  foldsChanged();
}

void TextArea::foldToLevel(int level) {
  m_codeFolding.foldToLevel(level);
  foldsChanged();
}

void TextArea::setShowWhitespace(bool show) {
  if (m_showWhitespace != show) {
    m_showWhitespace = show;
    viewport()->update();
  }
}

bool TextArea::showWhitespace() const { return m_showWhitespace; }

void TextArea::setShowIndentGuides(bool show) {
  if (m_showIndentGuides != show) {
    m_showIndentGuides = show;
    viewport()->update();
  }
}

bool TextArea::showIndentGuides() const { return m_showIndentGuides; }

void TextArea::setVimModeEnabled(bool enabled) {
  if (m_vimMode) {
    m_vimMode->setEnabled(enabled);
    if (enabled)
      m_vimMode->loadUserConfig();
  }
}

bool TextArea::isVimModeEnabled() const {
  return m_vimMode && m_vimMode->isEnabled();
}

VimMode *TextArea::vimMode() const { return m_vimMode; }

void TextArea::setGitDiffLines(const QList<QPair<int, int>> &diffLines) {
  if (lineNumberArea) {
    lineNumberArea->setGitDiffLines(diffLines);
  }
}

void TextArea::clearGitDiffLines() {
  if (lineNumberArea) {
    lineNumberArea->clearGitDiffLines();
  }
}

void TextArea::setGitBlameLines(const QMap<int, QString> &blameLines) {
  m_gitBlameLines = blameLines;
  if (lineNumberArea) {
    lineNumberArea->setGitBlameLines(blameLines);
    updateLineNumberAreaLayout();
  }
}

void TextArea::clearGitBlameLines() {
  m_gitBlameLines.clear();
  if (lineNumberArea) {
    lineNumberArea->clearGitBlameLines();
    updateLineNumberAreaLayout();
  }
}

void TextArea::markGitBlameOutdated() {
  m_gitBlameLines.clear();
  if (lineNumberArea) {
    lineNumberArea->markBlameOutdated();
    updateLineNumberAreaLayout();
  }
}

void TextArea::setRichBlameData(const QMap<int, GitBlameLineInfo> &blameData) {
  if (lineNumberArea) {
    lineNumberArea->setRichBlameData(blameData);
    updateLineNumberAreaLayout();
  }
}

void TextArea::setGutterGitIntegration(GitIntegration *git) {
  if (lineNumberArea) {
    lineNumberArea->setGitIntegration(git);
  }
}

void TextArea::setInlineBlameData(const QMap<int, QString> &blameData) {
  m_inlineBlameData = blameData;
  viewport()->update();
}

void TextArea::clearInlineBlameData() {
  m_inlineBlameData.clear();
  viewport()->update();
}

void TextArea::setInlineBlameEnabled(bool enabled) {
  m_inlineBlameEnabled = enabled;
  viewport()->update();
}

bool TextArea::isInlineBlameEnabled() const { return m_inlineBlameEnabled; }

void TextArea::setHeatmapData(const QMap<int, qint64> &timestamps) {
  if (lineNumberArea)
    lineNumberArea->setHeatmapData(timestamps);
}

void TextArea::setHeatmapEnabled(bool enabled) {
  if (lineNumberArea)
    lineNumberArea->setHeatmapEnabled(enabled);
}

bool TextArea::isHeatmapEnabled() const {
  return lineNumberArea ? lineNumberArea->isHeatmapEnabled() : false;
}

void TextArea::setCodeLensEntries(const QList<CodeLensEntry> &entries) {
  m_codeLensEntries = entries;
  viewport()->update();
}

void TextArea::clearCodeLensEntries() {
  m_codeLensEntries.clear();
  viewport()->update();
}

void TextArea::setCodeLensEnabled(bool enabled) {
  m_codeLensEnabled = enabled;
  viewport()->update();
}

bool TextArea::isCodeLensEnabled() const { return m_codeLensEnabled; }

void TextArea::setDebugInlineValues(const QString &filePath, int stopLine,
                                    const QString &functionName,
                                    const QHash<QString, QString> &values) {
  auto canonical = [](const QString &path) {
    const QString resolved = QFileInfo(path).canonicalFilePath();
    return resolved.isEmpty() ? path : resolved;
  };
  const QString own = resolveFilePath();
  m_debugInlineFile = (!own.isEmpty() && canonical(own) == canonical(filePath))
                          ? filePath
                          : QString();
  m_debugInlineStopLine = stopLine;
  m_debugInlineValues = values;
  m_debugInlineFirstLine = 0;
  if (!m_debugInlineFile.isEmpty() && stopLine > 0) {
    QStringList lines;
    const int first = qMax(0, stopLine - 400);
    for (QTextBlock block = document()->findBlockByNumber(first);
         block.isValid() && block.blockNumber() < stopLine;
         block = block.next()) {
      lines << block.text();
    }
    // Lines before `first` were not collected; shift the result back.
    QStringList padded;
    padded.reserve(stopLine);
    for (int i = 0; i < first; ++i) {
      padded << QString();
    }
    padded << lines;
    m_debugInlineFirstLine =
        DebugInlineScope::scopeStartLine(padded, stopLine, functionName);
  }
  viewport()->update();
}

void TextArea::clearDebugInlineValues() {
  if (m_debugInlineValues.isEmpty()) {
    return;
  }
  m_debugInlineValues.clear();
  m_debugInlineFile.clear();
  m_debugInlineStopLine = 0;
  m_debugInlineFirstLine = 0;
  viewport()->update();
}

QString
TextArea::debugInlineTextForLine(const QString &lineText,
                                 const QHash<QString, QString> &values) {
  static const QRegularExpression identifier(
      QStringLiteral("[A-Za-z_][A-Za-z0-9_]*"));
  QStringList seen;
  QStringList parts;
  auto it = identifier.globalMatch(lineText);
  while (it.hasNext()) {
    const QRegularExpressionMatch match = it.next();
    const QString name = match.captured(0);
    if (seen.contains(name) || !values.contains(name)) {
      continue;
    }
    const int start = match.capturedStart(0);
    if (start > 0 && lineText.at(start - 1) == QLatin1Char('.')) {
      continue;
    }
    seen << name;
    QString value = values.value(name).simplified();
    if (value.size() > 48) {
      value = value.left(45) + QStringLiteral("...");
    }
    parts << QStringLiteral("%1 = %2").arg(name, value);
    if (parts.size() >= 4) {
      break;
    }
  }
  return parts.join(QStringLiteral(", "));
}

void TextArea::setDebugExecutionLine(int line) {
  const int normalizedLine = line > 0 ? line : 0;
  if (m_debugExecutionLine == normalizedLine) {
    return;
  }
  m_debugExecutionLine = normalizedLine;
  updateExtraSelections();
}

void TextArea::updateLineNumberAreaLayout() {
  if (!lineNumberArea) {
    return;
  }

  if (m_updatingLineNumberLayout) {
    return;
  }
  m_updatingLineNumberLayout = true;

  const int width = showLineNumberArea ? lineNumberArea->calculateWidth() : 0;
  if (width != m_lineNumberMarginWidth) {
    m_lineNumberMarginWidth = width;
    setViewportMargins(width, 0, 0, 0);
  }
  lineNumberArea->setFixedWidth(width);
  lineNumberArea->setGeometry(0, 0, width, height());
  viewport()->update();

  m_updatingLineNumberLayout = false;
}

void TextArea::startColumnSelection(const QPoint &pos) {
  m_columnSelectionActive = true;
  m_columnSelectionStart = pos;
  m_columnSelectionEnd = pos;

  m_multiCursor.clearExtraCursors();

  QTextCursor cursor = cursorForPosition(pos);
  cursor.clearSelection();
  setTextCursor(cursor);
}

void TextArea::updateColumnSelection(const QPoint &pos) {
  if (!m_columnSelectionActive)
    return;

  m_columnSelectionEnd = pos;

  QTextCursor startCursor = cursorForPosition(m_columnSelectionStart);
  QTextCursor endCursor = cursorForPosition(m_columnSelectionEnd);

  int startLine = startCursor.blockNumber();
  int endLine = endCursor.blockNumber();

  if (startLine > endLine) {
    std::swap(startLine, endLine);
  }

  int startCol = startCursor.positionInBlock();
  int endCol = endCursor.positionInBlock();

  int leftCol = qMin(startCol, endCol);
  int rightCol = qMax(startCol, endCol);

  m_multiCursor.clearExtraCursors();

  bool first = true;
  for (int line = startLine; line <= endLine; ++line) {
    QTextBlock block = document()->findBlockByNumber(line);
    if (!block.isValid())
      continue;

    QTextCursor cursor(block);
    int lineLength = block.text().length();

    int actualLeftCol = qMin(leftCol, lineLength);
    cursor.movePosition(QTextCursor::StartOfBlock);
    cursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor,
                        actualLeftCol);

    int actualRightCol = qMin(rightCol, lineLength);
    int selectionLength = actualRightCol - actualLeftCol;
    if (selectionLength > 0) {
      cursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor,
                          selectionLength);
    }

    if (first) {
      setTextCursor(cursor);
      first = false;
    } else {
      m_multiCursor.extraCursorsRef().append(cursor);
    }
  }

  drawExtraCursors();
}

void TextArea::endColumnSelection() { m_columnSelectionActive = false; }

void TextArea::splitSelectionIntoLines() {
  QTextCursor cursor = textCursor();

  if (!cursor.hasSelection())
    return;

  int selStart = cursor.selectionStart();
  int selEnd = cursor.selectionEnd();

  QTextCursor startCursor(document());
  startCursor.setPosition(selStart);
  int startLine = startCursor.blockNumber();
  int startCol = startCursor.positionInBlock();

  QTextCursor endCursor(document());
  endCursor.setPosition(selEnd);
  int endLine = endCursor.blockNumber();
  int endCol = endCursor.positionInBlock();

  if (startLine == endLine)
    return;

  m_multiCursor.clearExtraCursors();

  bool first = true;
  for (int line = startLine; line <= endLine; ++line) {
    QTextBlock block = document()->findBlockByNumber(line);
    if (!block.isValid())
      continue;

    QTextCursor lineCursor(block);
    lineCursor.movePosition(QTextCursor::StartOfBlock);

    if (line == startLine) {

      lineCursor.movePosition(QTextCursor::Right, QTextCursor::MoveAnchor,
                              startCol);
      lineCursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    } else if (line == endLine) {

      lineCursor.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor,
                              endCol);
    } else {

      lineCursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    }

    if (first) {
      setTextCursor(lineCursor);
      first = false;
    } else {
      m_multiCursor.extraCursorsRef().append(lineCursor);
    }
  }

  drawExtraCursors();
}

void TextArea::foldComments() {
  m_codeFolding.foldComments();
  foldsChanged();
}

void TextArea::unfoldComments() {
  m_codeFolding.unfoldComments();
  foldsChanged();
}

namespace {
void transformText(TextArea *area, QTextCursor cursor,
                   QString (*transform)(const QString &)) {
  const bool hadSelection = area->textCursor().hasSelection();
  QString text = cursor.selectedText();
  text.replace(QChar::ParagraphSeparator, '\n');
  const QString result = transform(text);
  if (result == text)
    return;
  const int start = cursor.selectionStart();
  cursor.insertText(result);
  if (hadSelection) {
    // Keep the text selected, so that another command can follow.
    const int end = cursor.position();
    cursor.setPosition(start);
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    area->setTextCursor(cursor);
  }
}

void transformSelectionOrWord(TextArea *area,
                              QString (*transform)(const QString &)) {
  auto cursor = area->textCursor();
  if (!cursor.hasSelection())
    cursor.select(QTextCursor::WordUnderCursor);
  if (cursor.hasSelection() && !area->isReadOnly())
    transformText(area, cursor, transform);
}

void sortLines(TextArea *area, QString (*sort)(const QString &)) {
  if (area->isReadOnly())
    return;
  const QTextDocument *doc = area->document();
  auto cursor = area->textCursor();
  BlockRange range = cursor.hasSelection()
                         ? selectedBlockRange(cursor)
                         : BlockRange{0, doc->blockCount() - 1};
  // What follows the final line break is not a line to sort.
  if (range.last == doc->blockCount() - 1 && doc->lastBlock().length() == 1)
    --range.last;
  if (range.last <= range.first)
    return;
  const QTextBlock last = doc->findBlockByNumber(range.last);
  cursor.setPosition(doc->findBlockByNumber(range.first).position());
  cursor.setPosition(last.position() + last.length() - 1,
                     QTextCursor::KeepAnchor);
  transformText(area, cursor, sort);
}
} // namespace

void TextArea::sortLinesAscending() {
  ::sortLines(this, TextTransforms::sortLinesAscending);
}

void TextArea::sortLinesDescending() {
  ::sortLines(this, TextTransforms::sortLinesDescending);
}

void TextArea::transformToUppercase() {
  transformSelectionOrWord(this, TextTransforms::toUppercase);
}

void TextArea::transformToLowercase() {
  transformSelectionOrWord(this, TextTransforms::toLowercase);
}

void TextArea::transformToTitleCase() {
  transformSelectionOrWord(this, TextTransforms::toTitleCase);
}

void TextArea::setWordWrapEnabled(bool enabled) {
  if (enabled) {
    setLineWrapMode(QPlainTextEdit::WidgetWidth);
  } else {
    setLineWrapMode(QPlainTextEdit::NoWrap);
  }
}

bool TextArea::wordWrapEnabled() const {
  return lineWrapMode() == QPlainTextEdit::WidgetWidth;
}

void TextArea::setDiagnostics(const QList<LspDiagnostic> &diagnostics) {
  m_diagnostics = diagnostics;

  QMap<int, LspDiagnosticSeverity> diagnosticLines;
  for (const LspDiagnostic &diag : diagnostics) {
    int line = diag.range.start.line + 1;
    if (!diagnosticLines.contains(line) ||
        static_cast<int>(diag.severity) <
            static_cast<int>(diagnosticLines[line])) {
      diagnosticLines[line] = diag.severity;
    }
  }
  if (lineNumberArea) {
    lineNumberArea->setDiagnosticLines(diagnosticLines);
  }

  scheduleExtraSelectionsRefresh();
}

void TextArea::setSemanticTokens(const QVector<SemanticToken> &tokens) {
  if (auto *highlighter =
          qobject_cast<PluginBasedSyntaxHighlighter *>(syntaxHighlighter))
    highlighter->setSemanticTokens(tokens);
}

void TextArea::setOccurrences(const QList<LspRange> &ranges) {
  if (ranges.isEmpty() && m_occurrences.isEmpty())
    return;
  m_occurrences = ranges;
  scheduleExtraSelectionsRefresh();
}

void TextArea::setInlayHints(const QMap<int, QString> &hints) {
  if (hints.isEmpty() && m_inlayHints.isEmpty())
    return;
  m_inlayHints.clear();
  for (auto it = hints.cbegin(); it != hints.cend(); ++it) {
    const QTextBlock block = document()->findBlockByNumber(it.key());
    if (block.isValid())
      m_inlayHints.append({QTextCursor(block), it.value()});
  }
  viewport()->update();
}

QStringList TextArea::inlayHints() const {
  QStringList texts;
  for (const auto &hint : m_inlayHints)
    texts.append(hint.second);
  return texts;
}

void TextArea::clearDiagnostics() {
  m_diagnostics.clear();
  if (lineNumberArea) {
    lineNumberArea->clearDiagnosticLines();
  }
  scheduleExtraSelectionsRefresh();
}
