#ifndef DEBUGPANEL_H
#define DEBUGPANEL_H

#include <QButtonGroup>
#include <QColor>
#include <QComboBox>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QPersistentModelIndex>
#include <QPlainTextEdit>
#include <QPointer>
#include <QSet>
#include <QStackedWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

#include "../../dap/breakpointmanager.h"
#include "../../dap/dapclient.h"
#include "../../dap/expressiontranslator.h"
#include "../../dap/watchmanager.h"
#include "../../settings/theme.h"

class DapClient;
class DebugValueInspector;
class DebugConcurrencyPanel;
class DebugGraphicsPanel;

class DebugPanel : public QWidget {
  Q_OBJECT

public:
  explicit DebugPanel(QWidget *parent = nullptr);
  ~DebugPanel();
  QSize sizeHint() const override;

  void setDapClient(DapClient *client);
  void setProgramIoAvailable(bool available);

  DapClient *dapClient() const { return m_dapClient; }

  void clearAll();

  void setCurrentFrame(int frameId);
  int currentFrameId() const { return m_currentFrameId; }
  void applyTheme(const Theme &theme);
  void setContentFont(const QFont &font);

  QList<QAction *> transportActions() const;

  bool requestHoverEvaluation(const QString &expression,
                              const QPoint &globalPos, QWidget *anchor,
                              const QRect &anchorRect);

signals:

  void locationClicked(const QString &filePath, int line, int column);

  void executionLocationChanged(const QString &filePath, int line);

  void startDebugRequested();

  void stopDebugRequested();

  void restartDebugRequested();
  void showProgramIoRequested();

  // Values of the current frame's locals for the editor; `functionName`
  // limits them to that function's lines. Empty values clear them.
  void inlineValuesChanged(const QString &filePath, int line,
                           const QString &functionName,
                           const QHash<QString, QString> &values);

public slots:

  void onStopped(const DapStoppedEvent &event);

  void onContinued();

  void onTerminated();

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

private slots:

  void onContinue();
  void onPause();
  void onStepOver();
  void onStepInto();
  void onStepOut();
  void onRestart();
  void onStop();

  void onThreadsReceived(const QList<DapThread> &threads);
  void onStackTraceReceived(int threadId, const QList<DapStackFrame> &frames,
                            int totalFrames);
  void onScopesReceived(int frameId, const QList<DapScope> &scopes);
  void onVariablesReceived(int variablesReference,
                           const QList<DapVariable> &variables);
  void onEvaluateResult(int requestSeq, const DapVariable &value);
  void onOutputReceived(const DapOutputEvent &event);
  void onExceptionInfoReceived(int threadId, const DapExceptionInfo &info);

  void onCallStackItemClicked(QTreeWidgetItem *item, int column);
  void onVariableItemExpanded(QTreeWidgetItem *item);
  void onBreakpointItemDoubleClicked(QTreeWidgetItem *item, int column);
  void onBreakpointItemChanged(QTreeWidgetItem *item, int column);
  void onBreakpointsContextMenuRequested(const QPoint &pos);
  void onConsoleInput();
  void onThreadSelected(int index);

  void onAddWatch();
  void onRemoveWatch();
  void onWatchAdded(const WatchExpression &watch);
  void onWatchRemoved(int id);
  void onWatchUpdated(const WatchExpression &watch);
  void onWatchItemExpanded(QTreeWidgetItem *item);
  void onWatchChildrenReceived(int watchId, const QList<DapVariable> &children);
  void onEvaluateError(int requestSeq, const QString &expression,
                       const QString &errorMessage);

private:
  void updateToolbarDensity();
  int m_toolbarTextWidth = 0;
  bool m_toolbarCompact = false;
  void setupUI();
  void setupToolbar();
  void setupCallStack();
  void setupVariables();
  void setupWatches();
  void setupBreakpoints();
  void setupConsole();
  void refreshProcessSelector();
  QToolButton *createToolbarButton(QAction *action,
                                   const QString &role = QString());
  QWidget *createToolbarDivider();
  QToolButton *createInspectorTabButton(const QString &label, int index);
  QWidget *createInspectorPage(QWidget *content,
                               QWidget *headerActions = nullptr,
                               QWidget *footer = nullptr,
                               bool scrollable = true);
  void setCurrentInspectorTab(int index);
  void setInspectorTabLabel(int index, const QString &label);

  void updateToolbarState();
  void updateSectionSummaries();
  void rebuildExceptionBreakpointMenu();
  QJsonArray currentExceptionBreakpointFilters() const;
  int activeThreadId() const;
  void resetVariablesTree();
  void forgetVariableChildren(QTreeWidgetItem *parent);
  void refreshBreakpointList();
  void appendConsoleLine(const QString &text, const QColor &color,
                         bool bold = false);
  void appendConsoleText(const QString &text, const QColor &color, bool bold,
                         bool endLine);
  bool m_consoleLineOpen = false;
  void followConsoleOutput();
  int findPendingConsoleEvaluationIndex(int requestSeq) const;
  void dispatchPendingConsoleEvaluation(int pendingIndex);
  void fitVariablesNameColumn();
  void applyDebugStatusText();
  void setupConsoleToolbar();
  void toggleConsoleDetached();
  void reattachConsole();
  void applyTransportIcons();
  QString emptyStateTextFor(const QTreeWidget *tree) const;
  void showVariablesContextMenu(const QPoint &pos);
  void inspectVariableItem(QTreeWidgetItem *item, bool watch = false,
                           bool array = false);
  void openValueInspector(const DapVariable &value, int frameId, int threadId,
                          bool array);
  void rememberVariableExpansion();
  static QString variableItemPath(const QTreeWidgetItem *item);
  QString expressionForVariableItem(const QTreeWidgetItem *item) const;
  bool supportsNativeBuffers() const;
  QString nativeChildExpression(const QString &parent, const QString &type,
                                const QString &name) const;
  QString arrayLengthExpression(const DapVariable &value) const;
  void projectNativePointerArrays();
  bool paintTreeEmptyState(QTreeWidget *tree);
  void recallConsoleHistory(int direction);
  void findInConsole(bool backwards);
  void showConsoleContextMenu(const QPoint &pos);
  void navigateToConsoleLocation(const QString &lineText);
  void updateConsoleInputAffordances();
  void requestAggregatePreviews(const QList<DapVariable> &variables,
                                QTreeWidgetItem *parentItem);
  static QString previewForVariables(const QList<DapVariable> &variables);
  bool canSetVariable(const QTreeWidgetItem *item) const;
  // Asks for a new value and sends it to the debugger.
  void editVariableValue(const QTreeWidgetItem *item);
  // Reads variables and watches again after the program's data changed.
  void refreshAfterChange();
  bool hasLocalsFallbackCommand() const;
  void requestLocalsFallback(int scopeVariablesReference);
  void populateLocalsFromGdbEvaluate(int scopeVariablesReference,
                                     const QString &rawResult);
  void showLocalsFallbackMessage(int scopeVariablesReference,
                                 const QString &message, bool isError = false);
  void clearLocalsFallbackState();
  void clearSessionState();
  void recoverExecutionRequest();
  void resetWatchValues();
  void clearWatchChildren(QTreeWidgetItem *item);
  void populateWatchChildren(QTreeWidgetItem *parentItem,
                             const QList<DapVariable> &children, bool expand);
  QColor consoleErrorColor() const;
  QColor consoleMutedColor() const;
  QColor consoleInfoColor() const;

  QIcon variableIcon(const DapVariable &var) const;

  QPointer<DapClient> m_dapClient;

  QWidget *m_toolbar = nullptr;
  QAction *m_continueAction = nullptr;
  QAction *m_pauseAction = nullptr;
  QAction *m_stepOverAction = nullptr;
  QAction *m_stepIntoAction = nullptr;
  QAction *m_stepOutAction = nullptr;
  QAction *m_restartAction = nullptr;
  QAction *m_stopAction = nullptr;
  QLabel *m_debugStatusLabel = nullptr;

  QWidget *m_inspectorShell = nullptr;
  QWidget *m_inspectorTabBar = nullptr;
  QButtonGroup *m_inspectorTabGroup = nullptr;
  QList<QToolButton *> m_inspectorTabButtons;
  QStackedWidget *m_inspectorStack = nullptr;
  QToolButton *m_programIoButton = nullptr;

  QTreeWidget *m_callStackTree = nullptr;

  QTreeWidget *m_variablesTree = nullptr;
  QMap<int, QTreeWidgetItem *> m_variableRefToItem;
  QSet<QString> m_expandedVariablePaths;

  QTreeWidget *m_breakpointsTree = nullptr;
  QToolButton *m_addFunctionBreakpointButton = nullptr;
  QToolButton *m_exceptionBreakpointsButton = nullptr;
  QMenu *m_exceptionBreakpointsMenu = nullptr;

  QTreeWidget *m_watchTree = nullptr;
  QLineEdit *m_watchInput = nullptr;
  QMap<int, QTreeWidgetItem *> m_watchIdToItem;
  QHash<int, QTreeWidgetItem *> m_watchChildRequests;
  QSet<int> m_watchPreviewRequests;

  QComboBox *m_threadSelector = nullptr;
  QComboBox *m_processSelector = nullptr;
  DebugConcurrencyPanel *m_concurrencyPanel = nullptr;
  DebugGraphicsPanel *m_graphicsPanel = nullptr;
  QToolButton *m_graphicsTab = nullptr;

  QPlainTextEdit *m_consoleOutput = nullptr;
  QLineEdit *m_consoleInput = nullptr;
  QWidget *m_consoleContent = nullptr;
  DebugValueInspector *m_consoleValueInspector = nullptr;
  QAction *m_consoleInspectorAction = nullptr;

  int m_currentThreadId;
  int m_currentFrameId;
  QList<DapThread> m_threads;
  QList<DapStackFrame> m_stackFrames;
  QSet<int> m_pendingScopeVariableLoads;
  QSet<int> m_pendingVariableRequests;

  bool m_variablesNameColumnUserSized;
  bool m_variablesNameColumnAutofitting;
  bool m_stepInProgress;
  bool m_expectStopEvent;
  bool m_hasLastStopEvent;
  int m_lastStoppedThreadId;
  DapStoppedReason m_lastStoppedReason;
  struct PendingConsoleEvaluation {
    QString userExpression;
    QList<DebugEvaluateRequest> attempts;
    int activeAttemptIndex = 0;
    int activeRequestSeq = 0;
  };
  QList<PendingConsoleEvaluation> m_pendingConsoleEvaluations;

  QHash<int, QTreeWidgetItem *> m_pendingTreeSummaries;
  struct NativeArrayRequest {
    QPersistentModelIndex index;
    bool watch = false;
    int frameId = -1;
    int originalReference = 0;
    QString lengthExpression;
  };
  QHash<int, NativeArrayRequest> m_nativeArrayRequests;

  QHash<QString, QString> m_previousVariableValues;

  QString m_debugStatusText;
  // Why the program stopped, logged with the location once frames arrive.
  QString m_pendingStopMessage;

  QStringList m_consoleHistory;
  int m_consoleHistoryIndex = 0;
  QString m_consoleHistoryDraft;
  QWidget *m_consoleToolbar = nullptr;

  QWidget *m_consolePage = nullptr;
  QWidget *m_consoleWindow = nullptr;
  QAction *m_consoleDetachAction = nullptr;
  QAction *m_consoleClearAction = nullptr;
  QAction *m_consoleWrapAction = nullptr;
  QAction *m_consoleFollowAction = nullptr;
  bool m_consoleFollowQueued = false;
  QLineEdit *m_consoleFindInput = nullptr;

  void clearInlineValues();
  void publishInlineValues();
  QHash<QString, QString> m_inlineValues;

  void requestConsoleCompletions();
  void applyConsoleCompletion(const DapCompletionItem &item);
  void showMemoryViewer(const QString &memoryReference, const QString &title);
  void requestDataBreakpointForVariable(QTreeWidgetItem *item);

  int m_completionRequestSeq = 0;
  QString m_completionText;
  int m_completionColumn = 0;
  QList<DapCompletionItem> m_completionItems;
  int m_completionCycleIndex = -1;
  int m_dataBreakpointRequestSeq = 0;
  QString m_dataBreakpointRequestName;

  bool m_localsFallbackPending;
  int m_localsFallbackFrameId;
  int m_localsFallbackScopeRef;
  int m_localsFallbackRequestSeq;
  Theme m_theme;
  bool m_themeInitialized;
  int m_hoverRequestSeq = 0;
  QString m_hoverExpression;
  QPoint m_hoverGlobalPos;
  QPointer<QWidget> m_hoverAnchor;
  QRect m_hoverAnchorRect;
};

#endif
