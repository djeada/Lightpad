#ifndef TERMINALTABWIDGET_H
#define TERMINALTABWIDGET_H

#include <QList>
#include <QMap>
#include <QWidget>

class Terminal;
class QTabWidget;
class QToolButton;
class QHBoxLayout;
class QSplitter;
class QMenu;
struct ShellProfile;
struct Theme;

class TerminalTabWidget : public QWidget {
  Q_OBJECT

public:
  explicit TerminalTabWidget(QWidget *parent = nullptr);
  ~TerminalTabWidget();

  Terminal *addNewTerminal(const QString &workingDirectory = QString(),
                           const QString &title = QString());

  Terminal *
  addNewTerminalWithProfile(const QString &profileName,
                            const QString &workingDirectory = QString());

  Terminal *currentTerminal() const;
  bool setCurrentTerminal(Terminal *terminal);

  QString currentRunTranscript() const;
  void appendNotice(const QString &text, bool isError = false);

  Terminal *terminalAt(int index);

  int terminalCount() const;

  void closeTerminal(int index);

  void closeAllTerminals();

  void clearCurrentTerminal();

  bool runFile(const QString &filePath, const QString &languageId = QString());

  void
  executeCommand(const QString &command, const QStringList &args,
                 const QString &workingDirectory,
                 const QMap<QString, QString> &env = QMap<QString, QString>());

  void stopCurrentProcess();

  void setWorkingDirectory(const QString &directory);

  void resetForWorkspace(const QString &directory);

  void applyTheme(const Theme &theme);

  void sendTextToTerminal(const QString &text, bool appendNewline = false);

  void splitHorizontal();

  bool isSplit() const;

  void unsplit();

  QStringList availableShellProfiles() const;

signals:

  void closeRequested();

  void processStarted();

  void processFinished(int exitCode);

  void errorOccurred(const QString &errorMessage);

  void linkClicked(const QString &link);

private slots:
  void onNewTerminalClicked();
  void onClearTerminalClicked();
  void onCloseButtonClicked();
  void onTabCloseRequested(int index);
  void onCurrentTabChanged(int index);
  void onKillProcessClicked();
  void onShellProfileSelected(const QString &profileName);
  void onTerminalLinkClicked(const QString &link);
  void updateRunningState();

private:
  void setupUI();
  void setupToolbar();
  void setupShellProfileMenu();
  QTabWidget *createTabWidget();
  QTabWidget *paneFor(Terminal *terminal) const;
  void requestCloseTerminal(Terminal *terminal);
  void removeTerminal(Terminal *terminal);
  void connectTerminal(Terminal *terminal);
  void installTabCloseButton(QTabWidget *tabWidget, Terminal *terminal);
  Terminal *addTerminalToTabWidget(QTabWidget *tabWidget,
                                   const QString &workingDirectory,
                                   const QString &tabName,
                                   const ShellProfile &profile);
  void applyTabStyle(QTabWidget *tabWidget, const QString &borderColor,
                     const QString &bgColor, const QString &raisedColor,
                     const QString &textColor, const QString &accentColor);
  QString generateTerminalName();
  QString generateTerminalName(const QString &profileName);

  QSplitter *m_splitter;
  QTabWidget *m_tabWidget;
  QTabWidget *m_splitTabWidget;
  QTabWidget *m_activeTabWidget;
  QWidget *m_toolbar;
  QToolButton *m_newTerminalButton;
  QToolButton *m_clearButton;
  QToolButton *m_killButton;
  QToolButton *m_closeButton;
  QMenu *m_shellProfileMenu;
  int m_terminalCounter;
  QString m_currentWorkingDirectory;
  QString m_tabCloseButtonStyle;
  QString m_terminalBackground;
  QString m_terminalForeground;
};

#endif
