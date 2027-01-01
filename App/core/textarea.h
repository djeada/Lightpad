#ifndef CODEEDITOR_H
#define CODEEDITOR_H

#include <QHash>
#include <QList>
#include <QMap>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSet>
#include <QTextCursor>
#include <functional>

#include "../editor/vimmode.h"
#include "../lsp/lspclient.h"
#include "editor/codefolding.h"
#include "editor/multicursor.h"

class MainWindow;
class QSyntaxHighlighter;
struct SemanticToken;
class QMimeData;
class CompletionEngine;
class CompletionWidget;
class LineNumberArea;
class GitIntegration;
struct GitBlameLineInfo;
struct CompletionItem;
struct TextAreaSettings;
struct Theme;

class TextArea : public QPlainTextEdit {

  Q_OBJECT

  friend class TestMainWindow;
  friend class LineNumberArea;

public:
  static constexpr int kMinFontSize = 6;
  static constexpr int kMaxFontSize = 72;

  TextArea(QWidget *parent = nullptr);
  void lineNumberAreaPaintEvent(QPaintEvent *event);

  void setSearchPattern(const QRegularExpression &pattern);

  void updateSyntaxHighlightTags(QString searchKey = QString(),
                                 QString chosenLang = QString());
  void increaseFontSize();
  void decreaseFontSize();
  void setFontSize(int size);
  void setFont(QFont font);
  void setPlainText(const QString &text);
  void setFilePreview(const QByteArray &bytes, bool truncated = false);
  bool isFilePreview() const { return m_filePreview; }
  void setMainWindow(MainWindow *window);
  void setTabWidth(int width);
  void removeIconUnsaved();
  void setAutoIdent(bool flag);
  void showLineNumbers(bool flag);
  void highlihtCurrentLine(bool flag);
  void highlihtMatchingBracket(bool flag);
  void loadSettings(const TextAreaSettings settings);
  void applyTheme(const Theme &theme);
  void applySelectionPalette(const Theme &theme);

  void setCompletionEngine(CompletionEngine *engine);
  CompletionEngine *completionEngine() const;
  void setLanguage(const QString &languageId);
  QString language() const;
  void triggerCompletion();
  bool isCompletionPopupVisible() const;

  int lineNumberAreaWidth();
  int fontSize();
  QString getSearchWord();
  bool changesUnsaved();

  QString getDocumentUri() const;
  QString resolveFilePath() const;
  void setDocumentUriOverride(const QString &uri) {
    m_documentUriOverride = uri;
  }
  void toggleLineComment();
  void moveLines(bool up);
  void duplicateLines(bool up);

  void addCursorAbove();
  void addCursorBelow();
  void addCursorAtNextOccurrence();
  void addCursorsToAllOccurrences();
  void clearExtraCursors();
  void cut();
  void copy();
  bool hasMultipleCursors() const;
  int cursorCount() const;
  void applyToAllCursors(const std::function<void(QTextCursor &)> &operation);
  void splitSelectionIntoLines();
  void startColumnSelection(const QPoint &pos);
  void updateColumnSelection(const QPoint &pos);
  void endColumnSelection();

  void foldCurrentBlock();
  void unfoldCurrentBlock();
  void foldAll();
  void unfoldAll();
  void toggleFoldAtLine(int line);
  void foldToLevel(int level);
  void foldComments();
  void unfoldComments();
  // Opens the folds that hide the line of the caret.
  void revealCursorLine();

  void sortLinesAscending();
  void sortLinesDescending();
  void transformToUppercase();
  void transformToLowercase();
  void transformToTitleCase();

  void setWordWrapEnabled(bool enabled);
  bool wordWrapEnabled() const;

  void setShowWhitespace(bool show);
  bool showWhitespace() const;

  void setShowIndentGuides(bool show);
  bool showIndentGuides() const;

  void setVimModeEnabled(bool enabled);
  bool isVimModeEnabled() const;
  VimMode *vimMode() const;

  void setGitDiffLines(const QList<QPair<int, int>> &diffLines);
  void clearGitDiffLines();
  void setGitBlameLines(const QMap<int, QString> &blameLines);
  void clearGitBlameLines();
  void markGitBlameOutdated();

  void setRichBlameData(const QMap<int, GitBlameLineInfo> &blameData);
  void setGutterGitIntegration(GitIntegration *git);

  void setHeatmapData(const QMap<int, qint64> &timestamps);
  void setHeatmapEnabled(bool enabled);
  bool isHeatmapEnabled() const;

  struct CodeLensEntry {
    int line;
    QString text;
    QString symbolName;
  };
  void setCodeLensEntries(const QList<CodeLensEntry> &entries);
  void clearCodeLensEntries();
  void setCodeLensEnabled(bool enabled);
  bool isCodeLensEnabled() const;

  void setInlineBlameData(const QMap<int, QString> &blameData);
  void clearInlineBlameData();
  void setInlineBlameEnabled(bool enabled);
  bool isInlineBlameEnabled() const;

  // Shows the stopped frame's variable values after the lines of its
  // function that use them, from the function's first line to the stop line.
  void setDebugInlineValues(const QString &filePath, int stopLine,
                            const QString &functionName,
                            const QHash<QString, QString> &values);
  void clearDebugInlineValues();
  bool hasDebugInlineValues() const { return !m_debugInlineValues.isEmpty(); }
  static QString debugInlineTextForLine(const QString &lineText,
                                        const QHash<QString, QString> &values);

  void setDebugExecutionLine(int line);
  int debugExecutionLine() const { return m_debugExecutionLine; }

  void setDiagnostics(const QList<LspDiagnostic> &diagnostics);
  void clearDiagnostics();
  const QList<LspDiagnostic> &diagnostics() const { return m_diagnostics; }

  // Changes with the text. QTextDocument::revision() also changes with
  // colours, which say nothing about whether an answer is still valid.
  int textVersion() const { return m_textVersion; }

  void setSemanticTokens(const QVector<SemanticToken> &tokens);
  // Marks the uses of the name at the cursor.
  void setOccurrences(const QList<LspRange> &ranges);
  // Text to show after lines. It follows them when lines are added above.
  void setInlayHints(const QMap<int, QString> &hints);
  QStringList inlayHints() const;

signals:
  // Tokens from a language server have to be set again.
  void highlighterReplaced();

protected:
  void resizeEvent(QResizeEvent *event) override;
  void focusOutEvent(QFocusEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void wheelEvent(QWheelEvent *event) override;
  bool event(QEvent *event) override;
  void contextMenuEvent(QContextMenuEvent *event) override;
  void paintEvent(QPaintEvent *event) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  bool viewportEvent(QEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void insertFromMimeData(const QMimeData *source) override;
  QMimeData *createMimeDataFromSelection() const override;
  void inputMethodEvent(QInputMethodEvent *event) override;

private:
  MainWindow *mainWindow = nullptr;
  LineNumberArea *lineNumberArea;
  QColor highlightColor = QColor(Qt::green).darker(250);
  QColor lineNumberAreaPenColor = QColor(Qt::gray).lighter(150);
  QColor defaultPenColor = QColor(Qt::white);
  QColor backgroundColor = QColor(Qt::gray).darker(200);
  QString highlightLang;
  QFont mainFont;
  QSyntaxHighlighter *syntaxHighlighter = nullptr;
  bool m_filePreview = false;
  CompletionEngine *m_completionEngine = nullptr;
  CompletionWidget *m_completionWidget = nullptr;
  QString m_languageId = "plaintext";
  bool m_updatingLineNumberLayout = false;
  int m_lineNumberMarginWidth = -1;
  QString searchWord;
  bool autoIndent = true;
  int m_tabWidth = 4;
  bool showLineNumberArea = true;
  bool lineHighlighted = true;
  bool matchingBracketsHighlighted = true;

  static QIcon s_unsavedIcon;
  static bool s_iconsInitialized;
  static void initializeIconCache();

  MultiCursorHandler m_multiCursor;

  CodeFoldingManager m_codeFolding;

  bool m_columnSelectionActive = false;
  QPoint m_columnSelectionStart;
  QPoint m_columnSelectionEnd;

  bool m_showWhitespace = false;

  bool m_showIndentGuides = false;

  VimMode *m_vimMode = nullptr;

  QMap<int, QString> m_gitBlameLines;

  QMap<int, QString> m_inlineBlameData;
  bool m_inlineBlameEnabled = false;

  QList<CodeLensEntry> m_codeLensEntries;
  bool m_codeLensEnabled = false;

  int m_debugExecutionLine = 0;
  QString m_debugInlineFile;
  int m_debugInlineStopLine = 0;
  int m_debugInlineFirstLine = 0;
  QHash<QString, QString> m_debugInlineValues;

  QString diagnosticMessageAt(const QPoint &viewportPos) const;

  bool m_highlighterViewportRefreshScheduled = false;
  int m_wheelZoomRemainder = 0;

  QRegularExpression m_searchPattern;

  QList<LspDiagnostic> m_diagnostics;
  QList<LspRange> m_occurrences;
  int m_textVersion = 0;
  bool m_knownTabFree = true;
  int m_pairScanStart = 0;
  int m_lastBlockCount = 1;
  void moveBreakpoints(int position, int added);
  QVector<QPair<QTextCursor, QString>> m_inlayHints;

  void setupTextArea();
  void setTabWidgetIcon(QIcon icon);
  bool handleAutoPairKey(QKeyEvent *event);
  bool handleAutoPairBackspace(QKeyEvent *event);
  void closeParentheses(QString startStr, QString endStr);
  void clearLineHighlight();
  void updateRowColDisplay();
  void updateExtraSelections();
  void updateCursorPositionChangedCallbacks();
  void scheduleExtraSelectionsRefresh();
  void foldsChanged();
  void insertCompletionItem(const CompletionItem &item);
  QString textUnderCursor() const;
  void showCompletionPopup();
  void hideCompletionPopup();
  void applyLineSpacing(int percent);
  void updateHighlighterViewport();
  void scheduleHighlighterViewportRefresh();
  void updateLineNumberAreaLayout();
  void invalidateCompletionRequest();
  int effectiveTabWidth() const;
  bool shouldExpandTabsToSpaces() const;
  void expandTabsToSpacesInDocument();

private slots:
  void onCompletionsReady(const QList<CompletionItem> &items);
  void onCompletionAccepted(const CompletionItem &item);

private:
  void drawExtraCursors();
  int m_lastCompletionRequestPosition = -1;
  int m_lastCompletionRequestRevision = -1;
  QString m_documentUriOverride;
  bool m_extraSelectionRefreshPending = false;
  QMetaObject::Connection m_cursorRefreshConnection;
  QMetaObject::Connection m_selectionRefreshConnection;
};

#endif
