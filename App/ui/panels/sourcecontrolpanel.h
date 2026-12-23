#ifndef SOURCECONTROLPANEL_H
#define SOURCECONTROLPANEL_H

#include "../../git/gitintegration.h"
#include "../../git/gittimetravel.h"
#include "../../settings/theme.h"
#include "../uistylehelper.h"
#include "../widgets/repositorystatemapwidget.h"
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QStackedWidget>
#include <QTextEdit>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>
class QAction;

class GitInitDialog;
class GitRemoteDialog;
class GitStashDialog;

class SourceControlPanel : public QWidget {
  Q_OBJECT

public:
  explicit SourceControlPanel(QWidget *parent = nullptr);
  ~SourceControlPanel();

  void setGitIntegration(GitIntegration *git);

  void setWorkingPath(const QString &path);

  void refresh();

  void applyTheme(const Theme &theme);

signals:

  void fileOpenRequested(const QString &filePath);

  void diffRequested(const QString &filePath, bool staged);

  void repositoryInitialized(const QString &path);

  void openWorktreeRequested(const QString &path);

  void conflictCenterRequested();
  void inspectObjectRequested(const QString &hash);

  void commitDiffRequested(const QString &commitHash, const QString &shortHash);

  void compareRequested(const QString &baseRef, const QString &compareRef,
                        const QString &filePath);

private slots:
  void onStageAllClicked();
  void onUnstageAllClicked();
  void onCommitClicked();
  void onRefreshClicked();
  void onItemDoubleClicked(QTreeWidgetItem *item, int column);
  void onItemContextMenu(const QPoint &pos);
  void onStatusChanged();
  void onBranchChanged(const QString &branchName);
  void onOperationCompleted(const QString &message);
  void onErrorOccurred(const QString &error);
  void onBranchSelectorChanged(int index);
  void onCreateBranchClicked();
  void onDeleteBranchClicked();
  void onCommitMessageChanged();
  void onItemCheckChanged(QTreeWidgetItem *item, int column);
  void onHistoryContextMenu(const QPoint &pos);

  void onInitRepositoryClicked();
  void onPushClicked();
  void onPullClicked();
  void onFetchClicked();
  void onStashClicked();
  void onMergeConflictsDetected(const QStringList &files);
  void onResolveConflictsClicked();
  void onMergeClicked();
  void onHistorySearchChanged(const QString &text);
  void onStateMapLayerActivated(RepositoryStateMapWidget::Layer layer);
  void onStagingCanvasClicked();

private:
  void setupUI();
  void setupNoRepoUI();
  void setupRepoUI();
  void setupMergeConflictUI();
  void updateTree();
  void updateBranchSelector();
  void updateBranchLabel();
  void updateUIState();
  void updateHistory();
  void resetChangeCounts();
  void stageOrUnstageSelectedFiles(QTreeWidget *tree, bool stage);
  QString statusIcon(GitFileStatus status) const;
  QString statusText(GitFileStatus status) const;
  QColor statusColor(GitFileStatus status) const;
  void addEmptyStateItem(QTreeWidget *tree, const QString &text);
  void recolorItems();
  void updateCounts();
  bool showsRepository() const;
  void showStatusMessage(const QString &text, const QString &toolTip,
                         UIStyleHelper::Tone tone, int duration);
  void updateHeaderTitle();
  void updateStateMap();
  void openStagingCanvas(const QString &filePath);
  void openSyncRadar();
  void openCommitCrafting();
  void openIntegrationAdvisor();
  void openUndoWizard(const QString &commit, const QStringList &paths);
  void openTimeTravel(const QString &commitHash);
  void openRebaseTimeline();
  void openRecoveryCenter();
  void openCommandMirror();
  void openBranchHygiene();
  void openWorktreeMap();
  void openBisect(const QString &goodRef, const QString &badRef);
  void openWhatIfSandbox();
  void setupDetachedHeadCard();
  void updateDetachedHeadCard();

  bool confirmLeavingDetachedHead();
  void scheduleRefresh();
  bool confirmDestructive(const QString &title, const QString &text);

  GitIntegration *m_git = nullptr;
  QString m_workingPath;
  Theme m_theme;
  bool m_themeInitialized = false;

  QStackedWidget *m_stackedWidget = nullptr;

  QWidget *m_noRepoWidget = nullptr;
  QPushButton *m_initRepoButton = nullptr;
  QLabel *m_noRepoLabel = nullptr;
  QLabel *m_headerTitleLabel = nullptr;

  QWidget *m_conflictWidget = nullptr;
  QLabel *m_conflictLabel = nullptr;
  QListWidget *m_conflictFilesList = nullptr;
  QPushButton *m_resolveConflictsButton = nullptr;
  QPushButton *m_abortMergeButton = nullptr;

  QWidget *m_repoWidget = nullptr;
  QLabel *m_branchLabel = nullptr;
  QLabel *m_statusLabel = nullptr;
  QComboBox *m_branchSelector = nullptr;
  QPushButton *m_newBranchButton = nullptr;
  QPushButton *m_deleteBranchButton = nullptr;
  QTextEdit *m_commitMessage = nullptr;
  QPushButton *m_commitButton = nullptr;
  QCheckBox *m_amendCheckbox = nullptr;
  QPushButton *m_stageAllButton = nullptr;
  QPushButton *m_unstageAllButton = nullptr;
  QPushButton *m_refreshButton = nullptr;
  QAction *m_pushAction = nullptr;
  QAction *m_pullAction = nullptr;
  QPushButton *m_fetchButton = nullptr;
  QPushButton *m_stashButton = nullptr;
  QAction *m_mergeAction = nullptr;
  QLabel *m_stagedLabel = nullptr;
  QTreeWidget *m_stagedTree = nullptr;
  QLabel *m_changesLabel = nullptr;
  QTreeWidget *m_changesTree = nullptr;

  QWidget *m_historyHeader = nullptr;
  QLabel *m_historyLabel = nullptr;
  QTreeWidget *m_historyTree = nullptr;
  QPushButton *m_historyToggleButton = nullptr;
  QLineEdit *m_historySearchEdit = nullptr;
  QPushButton *m_historyRebaseBtn = nullptr;
  QPushButton *m_historyGraphBtn;

  QWidget *m_headerWidget = nullptr;
  RepositoryStateMapWidget *m_stateMap = nullptr;
  QWidget *m_detachedCard;
  QLabel *m_detachedLabel;
  QPushButton *m_detachedBranchButton;
  QPushButton *m_detachedListButton;
  GitDetachedHeadState m_detachedState;
  QWidget *m_branchSection = nullptr;
  QLabel *m_branchIcon = nullptr;
  QWidget *m_commitSection = nullptr;
  QLabel *m_commitHeaderLabel = nullptr;
  QWidget *m_stagedHeader = nullptr;
  QWidget *m_changesHeader = nullptr;
  QLabel *m_noRepoDescLabel = nullptr;
  QWidget *m_conflictWarningHeader = nullptr;
  QLabel *m_conflictFilesHeaderLabel = nullptr;
  QAction *m_compareAction = nullptr;
  QAction *m_worktreeAction = nullptr;
  QAction *m_repoToolsAction = nullptr;
  QPushButton *m_discardAllBtn = nullptr;
  QPushButton *m_stagingCanvasBtn = nullptr;
  QPushButton *m_syncRadarBtn = nullptr;
  QPushButton *m_craftBtn = nullptr;
  QAction *m_integrateAction = nullptr;

  bool m_historyExpanded = false;
  bool m_updatingBranchSelector = false;
  bool m_updatingTree = false;
  int m_stagedCount = 0;
  int m_changesCount = 0;
  QTimer *m_refreshTimer;
  QTimer *m_messageTimer = nullptr;
};

#endif
