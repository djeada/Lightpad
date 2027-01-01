#include "terminaltabwidget.h"
#include "../../python/pythonprojectenvironment.h"
#include "../../run_templates/runtemplatemanager.h"
#include "../../settings/theme.h"
#include "../../theme/themeengine.h"
#include "../dialogs/themedmessagebox.h"
#include "../uistylehelper.h"
#include "shellprofile.h"
#include "terminal.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QIcon>
#include <QMenu>
#include <QPointer>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSplitter>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace {
bool hasRunningProgram(Terminal *terminal) {
  return terminal->hasActiveRunProcess() || terminal->hasShellJob();
}

QString rgba(const QColor &color, qreal alpha) {
  if (!color.isValid())
    return QStringLiteral("transparent");
  const QColor &c = color;
  return QString("rgba(%1, %2, %3, %4)")
      .arg(c.red())
      .arg(c.green())
      .arg(c.blue())
      .arg(qBound(0.0, alpha, 1.0), 0, 'f', 3);
}
} // namespace

TerminalTabWidget::TerminalTabWidget(QWidget *parent)
    : QWidget(parent), m_splitter(nullptr), m_tabWidget(nullptr),
      m_splitTabWidget(nullptr), m_activeTabWidget(nullptr), m_toolbar(nullptr),
      m_newTerminalButton(nullptr), m_clearButton(nullptr),
      m_killButton(nullptr), m_closeButton(nullptr),
      m_shellProfileMenu(nullptr), m_terminalCounter(0) {
  setObjectName("TerminalTabWidget");
  setContentsMargins(0, 0, 0, 0);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  m_currentWorkingDirectory = QDir::currentPath();

  setupUI();

  addNewTerminal();
}

TerminalTabWidget::~TerminalTabWidget() { closeAllTerminals(); }

void TerminalTabWidget::setupUI() {
  QVBoxLayout *mainLayout = new QVBoxLayout(this);
  mainLayout->setContentsMargins(0, 0, 0, 0);
  mainLayout->setSpacing(0);

  m_splitter = new QSplitter(Qt::Horizontal, this);
  m_splitter->setObjectName("terminalSplitter");
  m_splitter->setContentsMargins(0, 0, 0, 0);
  m_splitter->setFrameShape(QFrame::NoFrame);
  m_splitter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

  m_tabWidget = createTabWidget();
  m_tabWidget->setObjectName("terminalTabs");
  m_activeTabWidget = m_tabWidget;
  setupToolbar();

  m_splitter->addWidget(m_tabWidget);
  mainLayout->addWidget(m_splitter, 1);

  // Clicking into the other split does not change either pane's tab index.
  // The shared toolbar belongs to the left pane but targets the focused one.
  connect(qApp, &QApplication::focusChanged, this,
          [this](QWidget *, QWidget *now) {
            if (!now || !isAncestorOf(now))
              return;
            for (QTabWidget *tabs : {m_tabWidget, m_splitTabWidget}) {
              if (!tabs || !tabs->currentWidget())
                continue;
              if (tabs->currentWidget()->isAncestorOf(now) ||
                  tabs->tabBar() == now) {
                m_activeTabWidget = tabs;
                updateRunningState();
                break;
              }
            }
          });
}

QTabWidget *TerminalTabWidget::createTabWidget() {
  QTabWidget *tabWidget = new QTabWidget(this);
  tabWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  tabWidget->setAttribute(Qt::WA_StyledBackground, true);

  tabWidget->setTabsClosable(false);
  tabWidget->setMovable(true);
  tabWidget->setDocumentMode(true);
  tabWidget->setUsesScrollButtons(true);
  tabWidget->setElideMode(Qt::ElideRight);
  tabWidget->tabBar()->setDrawBase(false);
  tabWidget->tabBar()->setExpanding(false);

  connect(tabWidget, &QTabWidget::tabCloseRequested, this,
          &TerminalTabWidget::onTabCloseRequested);
  connect(tabWidget, &QTabWidget::currentChanged, this,
          &TerminalTabWidget::onCurrentTabChanged);
  connect(tabWidget, &QTabWidget::tabBarClicked, this,
          [this, tabWidget](int i) {
            setCurrentTerminal(qobject_cast<Terminal *>(tabWidget->widget(i)));
          });
  return tabWidget;
}

void TerminalTabWidget::setupToolbar() {
  m_toolbar = new QWidget(m_tabWidget);
  m_toolbar->setObjectName("terminalToolbar");
  m_toolbar->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
  m_toolbar->setFixedHeight(30);
  QHBoxLayout *toolbarLayout = new QHBoxLayout(m_toolbar);
  toolbarLayout->setContentsMargins(8, 0, 0, 0);
  toolbarLayout->setSpacing(8);
  toolbarLayout->setAlignment(Qt::AlignVCenter);

  m_newTerminalButton = new QToolButton(m_toolbar);
  m_newTerminalButton->setObjectName("newTerminalButton");
  m_newTerminalButton->setText(tr("+ New"));
  m_newTerminalButton->setToolTip(
      tr("New Terminal (Ctrl+Shift+`) or choose a shell or split pane"));
  m_newTerminalButton->setIcon(QIcon());
  m_newTerminalButton->setAutoRaise(false);
  m_newTerminalButton->setCursor(Qt::PointingHandCursor);
  m_newTerminalButton->setPopupMode(QToolButton::MenuButtonPopup);
  m_newTerminalButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  m_newTerminalButton->setFixedHeight(26);

  auto *newTab = new QShortcut(
      QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_QuoteLeft), this);
  newTab->setContext(Qt::WidgetWithChildrenShortcut);
  connect(newTab, &QShortcut::activated, this,
          &TerminalTabWidget::onNewTerminalClicked);

  setupShellProfileMenu();
  m_newTerminalButton->setMenu(m_shellProfileMenu);

  connect(m_newTerminalButton, &QToolButton::clicked, this,
          &TerminalTabWidget::onNewTerminalClicked);

  m_clearButton = new QToolButton(m_toolbar);
  m_clearButton->setObjectName("clearTerminalButton");
  m_clearButton->setText(tr("Clear"));
  m_clearButton->setToolTip(tr("Clear Terminal (Ctrl+L)"));
  m_clearButton->setIcon(QIcon());
  m_clearButton->setAutoRaise(false);
  m_clearButton->setCursor(Qt::PointingHandCursor);
  m_clearButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  m_clearButton->setFixedHeight(26);
  connect(m_clearButton, &QToolButton::clicked, this,
          &TerminalTabWidget::onClearTerminalClicked);

  m_killButton = new QToolButton(m_toolbar);
  m_killButton->setObjectName("killTerminalButton");
  m_killButton->setText(tr("Stop"));
  m_killButton->setToolTip(
      tr("Stop running program or interrupt the terminal (Ctrl+C)"));
  m_killButton->setIcon(QIcon());
  m_killButton->setAutoRaise(false);
  m_killButton->setCursor(Qt::PointingHandCursor);
  m_killButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  m_killButton->setEnabled(false);
  m_killButton->setFixedHeight(26);
  connect(m_killButton, &QToolButton::clicked, this,
          &TerminalTabWidget::onKillProcessClicked);

  m_closeButton = new QToolButton(m_toolbar);
  m_closeButton->setObjectName("closeTerminalPanelButton");
  m_closeButton->setToolTip(tr("Close Terminal Panel"));
  m_closeButton->setText(QStringLiteral("\u00D7"));
  m_closeButton->setAutoRaise(true);
  m_closeButton->setCursor(Qt::ArrowCursor);
  m_closeButton->setFixedSize(QSize(22, 22));
  m_closeButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
  connect(m_closeButton, &QToolButton::clicked, this,
          &TerminalTabWidget::onCloseButtonClicked);

  toolbarLayout->addWidget(m_newTerminalButton);
  toolbarLayout->addWidget(m_clearButton);
  toolbarLayout->addWidget(m_killButton);
  toolbarLayout->addWidget(m_closeButton);

  m_tabWidget->setCornerWidget(m_toolbar, Qt::TopRightCorner);
}

void TerminalTabWidget::setupShellProfileMenu() {
  m_shellProfileMenu = new QMenu(this);

  connect(m_shellProfileMenu, &QMenu::aboutToShow, this, [this]() {
    m_shellProfileMenu->clear();
    QAction *layout = m_shellProfileMenu->addAction(
        isSplit() ? tr("Merge Terminal Tabs") : tr("Split Terminal Right"));
    layout->setObjectName("toggleTerminalSplit");
    connect(layout, &QAction::triggered, this, [this]() {
      if (isSplit())
        unsplit();
      else
        splitHorizontal();
    });
    m_shellProfileMenu->addSeparator();
    for (const QString &name : availableShellProfiles()) {
      QAction *action = m_shellProfileMenu->addAction(name);
      connect(action, &QAction::triggered, this,
              [this, name]() { onShellProfileSelected(name); });
    }
  });
}

Terminal *TerminalTabWidget::addNewTerminal(const QString &workingDirectory,
                                            const QString &title) {
  QString workDir =
      workingDirectory.isEmpty() ? m_currentWorkingDirectory : workingDirectory;
  return addTerminalToTabWidget(
      m_activeTabWidget, workDir,
      title.isEmpty() ? generateTerminalName() : title,
      ShellProfileManager::instance().defaultProfile());
}

Terminal *
TerminalTabWidget::addNewTerminalWithProfile(const QString &profileName,
                                             const QString &workingDirectory) {
  const ShellProfile profile =
      ShellProfileManager::instance().profileByName(profileName);
  if (!profile.isValid()) {
    emit errorOccurred(tr("Unknown shell profile: %1").arg(profileName));
    return nullptr;
  }
  return addTerminalToTabWidget(
      m_activeTabWidget,
      workingDirectory.isEmpty() ? m_currentWorkingDirectory : workingDirectory,
      generateTerminalName(profileName), profile);
}

void TerminalTabWidget::connectTerminal(Terminal *terminal) {
  connect(terminal, &Terminal::processStarted, this,
          &TerminalTabWidget::processStarted);
  connect(terminal, &Terminal::processFinished, this,
          &TerminalTabWidget::processFinished);
  connect(terminal, &Terminal::processError, this,
          &TerminalTabWidget::errorOccurred);
  connect(terminal, &Terminal::linkClicked, this,
          &TerminalTabWidget::onTerminalLinkClicked);
  connect(terminal, &Terminal::processStarted, this,
          &TerminalTabWidget::updateRunningState);
  connect(terminal, &Terminal::processFinished, this,
          [this](int) { updateRunningState(); });
  connect(terminal, &Terminal::processError, this,
          [this](const QString &) { updateRunningState(); });
  connect(terminal, &Terminal::shellStarted, this,
          &TerminalTabWidget::updateRunningState);
  connect(terminal, &Terminal::shellFinished, this,
          [this](int) { updateRunningState(); });
}

Terminal *TerminalTabWidget::addTerminalToTabWidget(
    QTabWidget *tabWidget, const QString &workingDirectory,
    const QString &tabName, const ShellProfile &profile) {
  Terminal *terminal = new Terminal(this, workingDirectory, profile,
                                    Terminal::ProfileMode::InteractiveShell);
  if (!m_terminalBackground.isEmpty())
    terminal->applyTheme(m_terminalBackground, m_terminalForeground);
  connectTerminal(terminal);

  int index = tabWidget->addTab(terminal, tabName);
  installTabCloseButton(tabWidget, terminal);
  tabWidget->setCurrentIndex(index);
  m_activeTabWidget = tabWidget;
  QTimer::singleShot(0, terminal,
                     [terminal]() { terminal->refreshTerminalSize(); });
  return terminal;
}

void TerminalTabWidget::installTabCloseButton(QTabWidget *tabWidget,
                                              Terminal *terminal) {

  QToolButton *button = new QToolButton(tabWidget->tabBar());
  button->setObjectName("terminalTabCloseButton");
  button->setText(QStringLiteral("\u00D7"));
  button->setToolTip(tr("Close Terminal"));
  button->setAutoRaise(true);
  button->setCursor(Qt::ArrowCursor);
  button->setFocusPolicy(Qt::NoFocus);
  button->setFixedSize(QSize(18, 18));
  button->setStyleSheet(m_tabCloseButtonStyle);
  connect(button, &QToolButton::clicked, terminal,
          [this, terminal]() { requestCloseTerminal(terminal); });
  tabWidget->tabBar()->setTabButton(tabWidget->indexOf(terminal),
                                    QTabBar::RightSide, button);
}

Terminal *TerminalTabWidget::currentTerminal() const {
  return qobject_cast<Terminal *>(m_activeTabWidget->currentWidget());
}

QTabWidget *TerminalTabWidget::paneFor(Terminal *terminal) const {
  for (QTabWidget *tabs : {m_tabWidget, m_splitTabWidget}) {
    if (terminal && tabs && tabs->indexOf(terminal) >= 0)
      return tabs;
  }
  return nullptr;
}

bool TerminalTabWidget::setCurrentTerminal(Terminal *terminal) {
  QTabWidget *tabs = paneFor(terminal);
  if (!tabs)
    return false;
  tabs->setCurrentWidget(terminal);
  m_activeTabWidget = tabs;
  terminal->refreshTerminalSize();
  terminal->setFocus(Qt::OtherFocusReason);
  updateRunningState();
  return true;
}

Terminal *TerminalTabWidget::terminalAt(int index) {
  if (index < 0) {
    return nullptr;
  }
  if (index < m_tabWidget->count()) {
    return qobject_cast<Terminal *>(m_tabWidget->widget(index));
  }
  index -= m_tabWidget->count();
  if (m_splitTabWidget && index < m_splitTabWidget->count()) {
    return qobject_cast<Terminal *>(m_splitTabWidget->widget(index));
  }
  return nullptr;
}

int TerminalTabWidget::terminalCount() const {
  return m_tabWidget->count() +
         (m_splitTabWidget ? m_splitTabWidget->count() : 0);
}

void TerminalTabWidget::requestCloseTerminal(Terminal *terminal) {
  QTabWidget *tabs = paneFor(terminal);
  if (!tabs)
    return;

  // Only an explicit UI close asks. A process may finish or tabs may move
  // while the dialog is open, so resolve the original terminal again.
  if (hasRunningProgram(terminal)) {
    const QString title = tabs->tabText(tabs->indexOf(terminal));
    QPointer<Terminal> guard(terminal);
    if (ThemedMessageBox::question(
            this, tr("Close Terminal"),
            tr("Closing “%1” will stop its running program. Close it?")
                .arg(title)) != ThemedMessageBox::Yes ||
        !guard)
      return;
    tabs = paneFor(terminal);
    if (!tabs)
      return;
  }
  closeTerminal(tabs->indexOf(terminal) +
                (tabs == m_tabWidget ? 0 : m_tabWidget->count()));
}

void TerminalTabWidget::removeTerminal(Terminal *terminal) {
  QTabWidget *tabs = paneFor(terminal);
  if (!tabs)
    return;
  {
    // Removing a tab in the background must not activate its pane.
    const QSignalBlocker blocker(tabs);
    tabs->removeTab(tabs->indexOf(terminal));
  }
  terminal->shutdown();
  terminal->deleteLater();
}

void TerminalTabWidget::closeTerminal(int index) {
  Terminal *terminal = terminalAt(index);
  if (!terminal)
    return;

  const bool hadFocus = terminal->isAncestorOf(QApplication::focusWidget());
  removeTerminal(terminal);
  if (m_splitTabWidget && (!m_tabWidget->count() || !m_splitTabWidget->count()))
    unsplit();
  if (!terminalCount())
    addNewTerminal();
  if (hadFocus)
    setCurrentTerminal(currentTerminal());
  updateRunningState();
}

void TerminalTabWidget::closeAllTerminals() {
  while (terminalCount() > 0)
    removeTerminal(terminalAt(terminalCount() - 1));
  unsplit();
  updateRunningState();
}

void TerminalTabWidget::clearCurrentTerminal() {
  Terminal *terminal = currentTerminal();
  if (terminal) {
    terminal->clear();
  }
}

bool TerminalTabWidget::runFile(const QString &filePath,
                                const QString &languageId) {
  Terminal *terminal = currentTerminal();
  if (!terminal || hasRunningProgram(terminal))
    terminal = addNewTerminal();

  bool result = terminal->runFile(filePath, languageId);

  if (result) {
    const QString ext = QFileInfo(filePath).suffix().toLower();
    if (ext == "py" || ext == "pyw" || ext == "pyi") {
      if (QTabWidget *tabs = paneFor(terminal)) {
        RunTemplateManager &manager = RunTemplateManager::instance();
        FileTemplateAssignment assignment =
            manager.getAssignmentForFile(filePath);
        PythonEnvironmentPreference preference;
        preference.mode = assignment.pythonMode;
        preference.customInterpreter = assignment.pythonInterpreter;
        preference.venvPath = assignment.pythonVenvPath;
        preference.requirementsFile = assignment.pythonRequirementsFile;

        PythonEnvironmentInfo info = PythonProjectEnvironment::resolve(
            preference, manager.workspaceFolder(), filePath,
            QFileInfo(filePath).absolutePath());

        QString tabName;
        if (info.found && info.isVirtualEnvironment()) {
          tabName =
              QString("Python (%1)").arg(QFileInfo(info.venvPath).fileName());
        } else if (info.found) {
          tabName = QString("Python (%1)")
                        .arg(QFileInfo(info.interpreter).fileName());
        } else {
          tabName = tr("Python");
        }
        tabs->setTabText(tabs->indexOf(terminal), tabName);
      }
    }
  }

  return result;
}

void TerminalTabWidget::executeCommand(const QString &command,
                                       const QStringList &args,
                                       const QString &workingDirectory,
                                       const QMap<QString, QString> &env) {
  Terminal *terminal = currentTerminal();
  if (!terminal || hasRunningProgram(terminal))
    terminal = addNewTerminal(workingDirectory);

  terminal->executeCommand(command, args, workingDirectory, env);
}

void TerminalTabWidget::appendNotice(const QString &text, bool isError) {
  if (Terminal *terminal = currentTerminal()) {
    terminal->appendNotice(text, isError);
  }
}

QString TerminalTabWidget::currentRunTranscript() const {
  Terminal *terminal = currentTerminal();
  return terminal ? terminal->runTranscript() : QString();
}

void TerminalTabWidget::stopCurrentProcess() {
  Terminal *terminal = currentTerminal();
  if (terminal) {
    terminal->interruptActiveProcess();
  }
}

void TerminalTabWidget::setWorkingDirectory(const QString &directory) {
  m_currentWorkingDirectory = directory;

  Terminal *terminal = currentTerminal();
  if (terminal && !hasRunningProgram(terminal))
    terminal->setWorkingDirectory(directory);
}

void TerminalTabWidget::resetForWorkspace(const QString &directory) {
  m_currentWorkingDirectory =
      directory.isEmpty() ? QDir::currentPath() : QDir::cleanPath(directory);
  // Keep editors and running programs attached to their original sessions.
  for (int i = terminalCount() - 1; i >= 0; --i) {
    Terminal *terminal = terminalAt(i);
    if (!hasRunningProgram(terminal))
      removeTerminal(terminal);
  }
  if (m_splitTabWidget && (!m_tabWidget->count() || !m_splitTabWidget->count()))
    unsplit();
  if (!terminalCount())
    m_terminalCounter = 0;
  addNewTerminal(m_currentWorkingDirectory);
}

void TerminalTabWidget::applyTheme(const Theme &theme) {
  const ThemeDefinition &td = ThemeEngine::instance().activeTheme();
  const ThemeColors &colors = td.colors;

  QColor bg = colors.termBg.isValid() ? colors.termBg
                                      : (theme.backgroundColor.isValid()
                                             ? theme.backgroundColor
                                             : palette().color(QPalette::Base));
  QColor text =
      colors.termFg.isValid()
          ? colors.termFg
          : (theme.foregroundColor.isValid() ? theme.foregroundColor
                                             : palette().color(QPalette::Text));
  QColor border =
      colors.borderSubtle.isValid()
          ? colors.borderSubtle
          : (theme.borderColor.isValid() ? theme.borderColor
                                         : palette().color(QPalette::Mid));
  QColor raised = colors.surfaceRaised.isValid()
                      ? colors.surfaceRaised
                      : (theme.surfaceColor.isValid() ? theme.surfaceColor
                                                      : bg.lighter(115));
  QColor accent =
      colors.termCursor.isValid()
          ? colors.termCursor
          : (colors.accentPrimary.isValid()
                 ? colors.accentPrimary
                 : (theme.accentColor.isValid() ? theme.accentColor : text));
  const QString chromeBg =
      td.ui.chromeOpacity >= 0.999 ? bg.name() : rgba(bg, td.ui.chromeOpacity);
  const QString splitHandle =
      td.ui.panelBorders ? border.name() : QStringLiteral("transparent");

  setAttribute(Qt::WA_StyledBackground, true);
  setStyleSheet(QString("QWidget#TerminalTabWidget {"
                        "  background-color: %1;"
                        "  border: none;"
                        "  margin: 0;"
                        "  padding: 0;"
                        "}")
                    .arg(chromeBg));

  applyTabStyle(m_tabWidget, border.name(), chromeBg, raised.name(),
                text.name(), accent.name());
  if (m_splitTabWidget) {
    applyTabStyle(m_splitTabWidget, border.name(), chromeBg, raised.name(),
                  text.name(), accent.name());
  }

  m_tabCloseButtonStyle =
      Terminal::closeButtonStyle(text.name(), accent.name());
  for (QToolButton *button :
       findChildren<QToolButton *>("terminalTabCloseButton")) {
    button->setStyleSheet(m_tabCloseButtonStyle);
  }

  m_closeButton->setStyleSheet(
      UIStyleHelper::iconButtonStyle(theme) +
      QStringLiteral("QToolButton { padding: 2px; font-size: 14px; "
                     "font-weight: bold; }"));

  QWidget *toolbar = findChild<QWidget *>("terminalToolbar");
  if (toolbar) {
    toolbar->setAttribute(Qt::WA_StyledBackground, true);
    toolbar->setFixedHeight(30);
    toolbar->setStyleSheet(
        UIStyleHelper::panelStyle(theme, QStringLiteral("terminalToolbar")) +
        QStringLiteral(
            "QWidget#terminalToolbar { background: %1; }"
            "QWidget#terminalToolbar QToolButton { color: %2; background: %1;"
            " border: 1px solid %3; border-radius: 3px; padding: 2px 8px; }"
            "QWidget#terminalToolbar QToolButton:hover { color: %1; "
            "background: %2; border-color: %2; }"
            "QWidget#terminalToolbar QToolButton:disabled { color: %3; }"
            "QToolButton#newTerminalButton { padding-right: 18px; }")
            .arg(raised.name(), accent.name(), border.name()));
  }

  m_splitter->setStyleSheet(QString("QSplitter::handle {"
                                    "  background: %1;"
                                    "  width: 1px;"
                                    "}")
                                .arg(splitHandle));

  m_terminalBackground = bg.name();
  m_terminalForeground = text.name();
  for (int i = 0; i < terminalCount(); ++i) {
    Terminal *terminal = terminalAt(i);
    if (terminal) {
      terminal->applyTheme(bg.name(), text.name());
    }
  }
}

void TerminalTabWidget::sendTextToTerminal(const QString &text,
                                           bool appendNewline) {
  Terminal *terminal = currentTerminal();
  if (terminal) {
    terminal->sendText(text, appendNewline);
  }
}

void TerminalTabWidget::applyTabStyle(QTabWidget *tabWidget,
                                      const QString &borderColor,
                                      const QString &bgColor,
                                      const QString &raisedColor,
                                      const QString &textColor,
                                      const QString &accentColor) {
  if (!tabWidget) {
    return;
  }
  QString tabWidgetStyle =
      QString("QTabWidget::pane {"
              "  border: none;"
              "  background-color: %1;"
              "  top: 0px;"
              "  margin: 0;"
              "  padding: 0;"
              "}"
              "QTabWidget::tab-bar {"
              "  left: 0;"
              "}"
              "QTabWidget::right-corner {"
              "  background-color: %1;"
              "  border: none;"
              "  margin: 0;"
              "  padding: 0;"
              "}"
              "QTabBar {"
              "  background: %1;"
              "  border: none;"
              "  qproperty-drawBase: 0;"
              "}"
              "QTabBar::base {"
              "  height: 0px;"
              "  min-height: 0px;"
              "  max-height: 0px;"
              "  border: none;"
              "  background: transparent;"
              "}"
              "QTabBar::tab {"
              "  background-color: transparent;"
              "  color: %2;"
              "  padding: 8px 16px;"
              "  min-width: 82px;"
              "  max-width: 180px;"
              "  border-bottom: 2px solid transparent;"
              "  margin: 0;"
              "  font-weight: 600;"
              "}"
              "QTabBar::tab:selected {"
              "  color: %3;"
              "  background-color: %4;"
              "  border-bottom: 2px solid %3;"
              "}"
              "QTabBar[inactivePane=\"true\"]::tab:selected {"
              "  color: %2;"
              "  border-bottom-color: transparent;"
              "}"
              "QTabBar::tab:hover {"
              "  color: %3;"
              "  background-color: %4;"
              "}"
              "QTabBar::close-button {"
              "  image: none;"
              "  width: 8px;"
              "  height: 8px;"
              "  border-radius: 4px;"
              "  background: transparent;"
              "  margin-left: 4px;"
              "}"
              "QTabBar::close-button:hover {"
              "  background: %3;"
              "}")
          .arg(bgColor, textColor, accentColor, raisedColor);
  Q_UNUSED(borderColor);
  tabWidget->setStyleSheet(tabWidgetStyle);
}

void TerminalTabWidget::splitHorizontal() {
  if (!m_splitTabWidget) {
    m_splitTabWidget = createTabWidget();
    m_splitTabWidget->setObjectName("terminalSplitTabs");
    m_splitTabWidget->setStyleSheet(m_tabWidget->styleSheet());
    m_splitter->addWidget(m_splitTabWidget);
    m_splitter->setSizes({width() / 2, width() / 2});
  }
  m_activeTabWidget = m_splitTabWidget;
  setCurrentTerminal(addNewTerminal(m_currentWorkingDirectory));
}

bool TerminalTabWidget::isSplit() const {
  return m_splitTabWidget && m_splitTabWidget->count() > 0;
}

void TerminalTabWidget::unsplit() {
  if (!m_splitTabWidget) {
    return;
  }
  Terminal *selected = currentTerminal();
  if (!selected)
    selected = qobject_cast<Terminal *>(m_splitTabWidget->currentWidget());
  const bool hadFocus =
      selected && selected->isAncestorOf(QApplication::focusWidget());
  QTabWidget *split = m_splitTabWidget;
  m_activeTabWidget = m_tabWidget;
  m_splitTabWidget = nullptr;
  {
    const QSignalBlocker left(m_tabWidget);
    const QSignalBlocker right(split);
    while (split->count() > 0) {
      auto *terminal = qobject_cast<Terminal *>(split->widget(0));
      const QString label = split->tabText(0);
      const QIcon icon = split->tabIcon(0);
      const QString tip = split->tabToolTip(0);
      split->removeTab(0);
      const int i = m_tabWidget->addTab(terminal, icon, label);
      m_tabWidget->setTabToolTip(i, tip);
      installTabCloseButton(m_tabWidget, terminal);
    }
    if (selected)
      m_tabWidget->setCurrentWidget(selected);
  }
  split->setParent(nullptr);
  split->deleteLater();
  if (hadFocus)
    setCurrentTerminal(selected);
  updateRunningState();
}

QStringList TerminalTabWidget::availableShellProfiles() const {
  QStringList names;
  for (const ShellProfile &profile :
       ShellProfileManager::instance().availableProfiles()) {
    names.append(profile.name);
  }
  return names;
}

void TerminalTabWidget::onNewTerminalClicked() {
  setCurrentTerminal(addNewTerminal());
}

void TerminalTabWidget::onClearTerminalClicked() { clearCurrentTerminal(); }

void TerminalTabWidget::onCloseButtonClicked() { emit closeRequested(); }

void TerminalTabWidget::onTabCloseRequested(int index) {
  QTabWidget *tabs = qobject_cast<QTabWidget *>(sender());
  if (tabs)
    requestCloseTerminal(qobject_cast<Terminal *>(tabs->widget(index)));
}

void TerminalTabWidget::onCurrentTabChanged(int index) {
  Q_UNUSED(index);
  QTabWidget *tabs = qobject_cast<QTabWidget *>(sender());
  if (tabs) {
    m_activeTabWidget = tabs;
  }
  if (Terminal *terminal = currentTerminal()) {
    QTimer::singleShot(0, terminal,
                       [terminal]() { terminal->refreshTerminalSize(); });
  }
  updateRunningState();
}

void TerminalTabWidget::onKillProcessClicked() {
  Terminal *terminal = currentTerminal();
  if (terminal) {
    terminal->interruptActiveProcess();
    updateRunningState();
  }
}

void TerminalTabWidget::updateRunningState() {
  Terminal *terminal = currentTerminal();
  bool canStopProcess = terminal && terminal->canInterruptActiveProcess();
  m_killButton->setEnabled(canStopProcess);

  auto updateTabs = [this](QTabWidget *tabs) {
    if (!tabs) {
      return;
    }
    // Both panes have a selected tab. Only the toolbar's target gets the
    // accent underline, including while focus is in the editor or toolbar.
    QTabBar *bar = tabs->tabBar();
    const bool inactive = tabs != m_activeTabWidget;
    if (bar->property("inactivePane").toBool() != inactive) {
      bar->setProperty("inactivePane", inactive);
      bar->style()->unpolish(bar);
      bar->style()->polish(bar);
      bar->update();
    }
    for (int i = 0; i < tabs->count(); ++i) {
      Terminal *t = qobject_cast<Terminal *>(tabs->widget(i));
      if (t && t->hasActiveRunProcess()) {
        tabs->setTabIcon(i, qApp->style()->standardIcon(QStyle::SP_MediaPlay));
      } else {
        tabs->setTabIcon(i, QIcon());
      }
    }
  };
  updateTabs(m_tabWidget);
  updateTabs(m_splitTabWidget);
}

void TerminalTabWidget::onShellProfileSelected(const QString &profileName) {
  setCurrentTerminal(addNewTerminalWithProfile(profileName));
}

void TerminalTabWidget::onTerminalLinkClicked(const QString &link) {
  emit linkClicked(link);
}

QString TerminalTabWidget::generateTerminalName() {
  ++m_terminalCounter;
  return tr("Terminal %1").arg(m_terminalCounter);
}

QString TerminalTabWidget::generateTerminalName(const QString &profileName) {
  ++m_terminalCounter;
  return tr("%1 %2").arg(profileName).arg(m_terminalCounter);
}
