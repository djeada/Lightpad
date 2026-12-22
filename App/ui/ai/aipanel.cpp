#include "aipanel.h"

#include "../../ai/aidatabase.h"
#include "../../ai/aimarkdown.h"
#include "../../ai/airedactor.h"
#include "../../database/databasemanager.h"
#include "../../theme/themeengine.h"
#include "../dialogs/themedmessagebox.h"
#include "../uistylehelper.h"
#include "aidialogs.h"
#include "aidiffview.h"
#include "aitranscript.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QtMath>
#include <algorithm>

namespace {

// What a step does and to what, in a few words. The full call is in the
// activity list.
struct Step {
  QString action;
  QString object;
  QString path; // If the object is a file of the project.
  int line = 0;
};

Step describeStep(const AiEntry &entry) {
  const QString &tool = entry.tool;
  const QJsonDocument document = QJsonDocument::fromJson(entry.detail.toUtf8());
  const QJsonObject arguments = document.object();
  const auto text = [&arguments](const char *key) {
    return arguments[QLatin1String(key)].toString().simplified();
  };
  const auto file = [&](const QString &action) {
    Step step{action, text("path"), text("path")};
    step.line = arguments["start_line"].toInt();
    if (step.line > 0 && arguments["end_line"].toInt() > 0)
      step.object += QStringLiteral(":%1-%2").arg(step.line).arg(
          arguments["end_line"].toInt());
    return step;
  };
  const QString folder = text("folder");
  if (tool == QLatin1String("read_file"))
    return file(AiPanel::tr("Read"));
  if (tool == QLatin1String("get_symbols"))
    return file(AiPanel::tr("Outline of"));
  if (tool == QLatin1String("get_diagnostics"))
    return file(AiPanel::tr("Problems"));
  if (tool == QLatin1String("list_files"))
    return {AiPanel::tr("List files"), folder, {}};
  if (tool == QLatin1String("search_project")) {
    QStringList where{folder, text("files")};
    where.removeAll(QString());
    return {AiPanel::tr("Search"),
            text("query") + (where.isEmpty()
                                 ? QString()
                                 : AiPanel::tr(" in %1").arg(
                                       where.join(QLatin1String(", ")))),
            {}};
  }
  if (tool == QLatin1String("propose_edit"))
    return {AiPanel::tr("Edit"), text("summary"), {}};
  if (tool == QLatin1String("run_command"))
    return {AiPanel::tr("Run"), text("command"), {}};
  if (tool == QLatin1String("update_plan"))
    return {AiPanel::tr("Update the plan"), {}, {}};
  // Tests, databases and extensions. Long calls are cut, which leaves no
  // valid JSON.
  Step step{tool == QLatin1String("run_tests") ? AiPanel::tr("Run tests")
                                               : tool,
            {},
            {}};
  if (!document.isObject()) {
    step.object = entry.detail.startsWith('{') ? QString() : entry.detail;
    return step;
  }
  QStringList parts;
  for (const QJsonValue &value : arguments) {
    if (value.isString())
      parts << value.toString().simplified();
    else if (value.isDouble() || value.isBool())
      parts << value.toVariant().toString();
  }
  step.object = parts.join(QLatin1String(", "));
  return step;
}

QColor mixed(const QColor &a, const QColor &b, qreal share) {
  return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * share,
                          a.greenF() + (b.greenF() - a.greenF()) * share,
                          a.blueF() + (b.blueF() - a.blueF()) * share);
}

// 950, 12.3k, 240k, 1.2M
QString shortCount(qint64 count) {
  if (count < 1000)
    return QString::number(count);
  const bool millions = count >= 999500;
  const double value = count / (millions ? 1e6 : 1e3);
  return QString::number(value, 'f', value < 99.95 ? 1 : 0) +
         QLatin1Char(millions ? 'M' : 'k');
}

QString seconds(qint64 ms) {
  return QStringLiteral("%1 s").arg(ms / 1000.0, 0, 'f', 1);
}

QToolButton *toolButton(const QString &text, const QString &name,
                        QWidget *parent) {
  auto *button = new QToolButton(parent);
  button->setObjectName(name);
  button->setText(text);
  button->setAutoRaise(true);
  button->setToolButtonStyle(Qt::ToolButtonTextOnly);
  return button;
}

} // namespace

AiPanel::AiPanel(AiService &service, AiWorkspace &workspace, Hooks hooks,
                 QWidget *parent)
    : QWidget(parent), m_service(service), m_workspace(workspace),
      m_hooks(std::move(hooks)), m_runner(new AiTestRunner(this)),
      m_host(new AiToolHost([this]() { return policy(); }, this)),
      m_chat(new AiConversation(service, m_host, this)),
      m_extensions(new AiExtensions(
          service.providers(), *m_host, [this]() { return policy().root(); },
          this)),
      m_toolServices(std::make_shared<AiToolServices>()),
      m_root(workspace.root()), m_chatId(AiChatHistory::newId()) {
  m_toolServices->workspace = &m_workspace;
  m_toolServices->policy = [this]() { return policy(); };
  m_toolServices->checkpoints = &m_store;
  m_toolServices->tests = m_runner;
  m_toolServices->applied = [this](const QString &id,
                                   const AiChangeSet &changes) {
    if (m_host->wasAutoApproved())
      m_unseenDiffs[id] = changes.diff();
    m_chat->noteApplied(id);
  };
  m_toolServices->planChanged = [this](const QJsonArray &steps) {
    setPlan(steps);
  };
  AiBuiltinTools::add(*m_host, m_toolServices);
  if (m_hooks.databases)
    AiDatabase::addTools(*m_host, m_hooks.databases);

  buildUi();
  buildMenus();

  connect(m_host, &AiToolHost::approvalRequested, this, &AiPanel::showApproval);
  connect(m_host, &AiToolHost::approvalClosed, this, &AiPanel::hideApproval);
  connect(m_chat, &AiConversation::entryAdded, this, &AiPanel::appendEntry);
  connect(m_chat, &AiConversation::entryChanged, this, [this](int index) {
    if (index == m_chat->entries().size() - 1)
      redrawLast();
    else
      redrawAll();
  });
  connect(m_chat, &AiConversation::entryRemoved, this, &AiPanel::redrawAll);
  connect(m_chat, &AiConversation::textStreamed, this, [this]() {
    if (!m_redraw->isActive())
      m_redraw->start();
  });
  connect(m_chat, &AiConversation::cleared, this, [this]() {
    setNotice({});
    m_expanded.clear();
    redrawAll();
    updateState();
  });
  connect(m_chat, &AiConversation::stateChanged, this, &AiPanel::updateState);
  connect(m_chat, &AiConversation::finished, this, [this]() {
    saveChat();
    updateState();
  });

  const auto applySettings = [this]() {
    const AiSettings &settings = m_service.settings();
    m_host->setPermissions(settings.toolPermissions);
    m_host->setAutoApprove(settings.autoApprove);
    m_toolServices->maxFileKb = settings.maxFileKb;
    m_extensions->apply(settings);
    updateState();
    updateCounts();
  };
  connect(m_extensions, &AiExtensions::providersChanged, this,
          [this]() { m_service.resetProviders(); });
  connect(&m_service, &AiService::settingsChanged, this, applySettings);
  connect(&m_service, &AiService::statusChanged, this, [this]() {
    updateState();
    // The models arrive while the list is open.
    if (m_modelButton->menu()->isVisible())
      fillModelMenu();
  });
  applySettings();
  redrawAll();
}

AiPanel::~AiPanel() {
  m_chat->disconnect(this);
  m_host->disconnect(this);
  m_service.disconnect(this);
  m_extensions->disconnect(this);
  m_chat->stop();
  saveChat();
  // The service must not keep providers whose plugin objects go away here.
  m_service.resetProviders();
}

AiPathPolicy AiPanel::policy() const {
  const AiSettings &settings = m_service.settings();
  AiPathPolicy::Options options;
  options.exclude = settings.contextExclude;
  options.include = settings.contextInclude;
  options.allowSensitive = settings.allowedSensitive;
  return AiPathPolicy(m_workspace.root(), options);
}

AiContextBuilder AiPanel::builder(const AiPathPolicy &policy) const {
  return AiContextBuilder(m_workspace, policy, m_service.settings().maxFileKb);
}

// --- Building --------------------------------------------------------------

void AiPanel::buildUi() {
  setObjectName("aiPanel");
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(8, 4, 8, 8);
  layout->setSpacing(6);

  auto *top = new QHBoxLayout;
  top->setSpacing(2);
  m_titleLabel = new QLabel(this);
  m_titleLabel->setObjectName("aiTitle");
  m_titleLabel->setTextFormat(Qt::PlainText);
  m_titleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  m_newButton = toolButton(tr("New"), "aiNewChat", this);
  m_newButton->setToolTip(tr("Start a new chat"));
  m_historyButton = toolButton(tr("History"), "aiHistory", this);
  m_historyButton->setPopupMode(QToolButton::InstantPopup);
  m_moreButton = toolButton(QStringLiteral("⋯"), "aiMore", this);
  m_moreButton->setAccessibleName(tr("More"));
  m_moreButton->setPopupMode(QToolButton::InstantPopup);
  top->addWidget(m_titleLabel, 1);
  top->addWidget(m_newButton);
  top->addWidget(m_historyButton);
  top->addWidget(m_moreButton);
  layout->addLayout(top);

  m_banner = new QFrame(this);
  m_banner->setObjectName("aiBanner");
  auto *bannerLayout = new QHBoxLayout(m_banner);
  bannerLayout->setContentsMargins(8, 6, 8, 6);
  m_bannerText = new QLabel(m_banner);
  m_bannerText->setTextFormat(Qt::PlainText);
  m_bannerText->setWordWrap(true);
  m_bannerButton = new QPushButton(m_banner);
  m_bannerButton->setObjectName("aiBannerButton");
  bannerLayout->addWidget(m_bannerText, 1);
  bannerLayout->addWidget(m_bannerButton);
  layout->addWidget(m_banner);

  m_notice = new QLabel(this);
  m_notice->setObjectName("aiNotice");
  m_notice->setTextFormat(Qt::PlainText);
  m_notice->setWordWrap(true);
  m_notice->hide();
  layout->addWidget(m_notice);

  m_plan = new QLabel(this);
  m_plan->setObjectName("aiPlan");
  m_plan->setTextFormat(Qt::PlainText);
  m_plan->setWordWrap(true);
  m_plan->hide();
  layout->addWidget(m_plan);

  m_transcript = new AiTranscript(this);
  m_transcript->setObjectName("aiTranscript");
  m_transcript->setAccessibleName(tr("Conversation"));
  connect(m_transcript, &QTextBrowser::anchorClicked, this, &AiPanel::openLink);
  layout->addWidget(m_transcript, 1);

  m_approvalCard = new QFrame(this);
  m_approvalCard->setObjectName("aiApproval");
  auto *card = new QVBoxLayout(m_approvalCard);
  card->setContentsMargins(8, 8, 8, 8);
  m_approvalTitle = new QLabel(m_approvalCard);
  m_approvalTitle->setObjectName("aiApprovalTitle");
  m_approvalTitle->setTextFormat(Qt::PlainText);
  m_approvalTitle->setWordWrap(true);
  QFont bold = m_approvalTitle->font();
  bold.setBold(true);
  m_approvalTitle->setFont(bold);
  m_approvalWarning = new QLabel(m_approvalCard);
  m_approvalWarning->setTextFormat(Qt::PlainText);
  m_approvalWarning->setWordWrap(true);
  m_approvalDetail = new QPlainTextEdit(m_approvalCard);
  m_approvalDetail->setObjectName("aiApprovalDetail");
  m_approvalDetail->setAccessibleName(tr("What will run"));
  m_approvalDetail->setReadOnly(true);
  m_approvalDetail->setMaximumHeight(120);
  m_approvalDiff = new AiDiffView(m_approvalCard);
  m_approvalDiff->setMaximumHeight(220);
  auto *approvalButtons = new QHBoxLayout;
  m_reviewButton = new QPushButton(tr("Review Files…"), m_approvalCard);
  m_refuseButton = new QPushButton(tr("Refuse"), m_approvalCard);
  m_refuseButton->setObjectName("aiRefuse");
  m_approveButton = new QPushButton(m_approvalCard);
  m_approveButton->setObjectName("aiApprove");
  approvalButtons->addWidget(m_reviewButton);
  approvalButtons->addStretch();
  approvalButtons->addWidget(m_refuseButton);
  approvalButtons->addWidget(m_approveButton);
  card->addWidget(m_approvalTitle);
  card->addWidget(m_approvalWarning);
  card->addWidget(m_approvalDetail);
  card->addWidget(m_approvalDiff);
  card->addLayout(approvalButtons);
  m_approvalCard->hide();
  layout->addWidget(m_approvalCard);
  connect(m_reviewButton, &QPushButton::clicked, this, &AiPanel::reviewPending);
  connect(m_refuseButton, &QPushButton::clicked, this,
          [this]() { m_host->refuse(m_approval.id); });
  connect(m_approveButton, &QPushButton::clicked, this, [this]() {
    const AiApproval approval = m_approval;
    if (approval.elevated) {
      ThemedMessageBox box(this);
      box.setWindowTitle(tr("Confirm"));
      box.setIcon(ThemedMessageBox::Warning);
      box.setText(approval.warning.toHtmlEscaped());
      box.setInformativeText(tr("This may not be possible to undo. Run it "
                                "anyway?"));
      box.setDetailedText(approval.detail);
      box.setStandardButtons(ThemedMessageBox::Yes | ThemedMessageBox::No);
      box.setButtonText(ThemedMessageBox::Yes, tr("Run Anyway"));
      box.setDefaultButton(ThemedMessageBox::No);
      if (box.exec() != ThemedMessageBox::Yes)
        return;
    }
    m_host->approve(approval.id, {}, approval.elevated);
  });

  // What is going on, and what goes along with the message.
  auto *status = new QHBoxLayout;
  status->setSpacing(2);
  m_stateLabel = new QLabel(this);
  m_stateLabel->setObjectName("aiState");
  m_stateLabel->setTextFormat(Qt::PlainText);
  m_stateLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_regenerateButton = toolButton(tr("Ask Again"), "aiRegenerate", this);
  m_previewButton = toolButton(QString(), "aiPreviewContext", this);
  m_usageLabel = new QLabel(this);
  m_usageLabel->setObjectName("aiUsage");
  m_usageLabel->setTextFormat(Qt::PlainText);
  status->addWidget(m_stateLabel, 1);
  status->addWidget(m_usageLabel);
  status->addWidget(m_regenerateButton);
  status->addWidget(m_previewButton);
  layout->addLayout(status);

  // The message and everything that decides what happens with it.
  m_composer = new QFrame(this);
  m_composer->setObjectName("aiComposer");
  auto *composer = new QVBoxLayout(m_composer);
  composer->setContentsMargins(8, 6, 8, 6);
  composer->setSpacing(4);
  m_chips = new QWidget(m_composer);
  m_chips->setObjectName("aiChips");
  m_chipLayout = new QHBoxLayout(m_chips);
  m_chipLayout->setContentsMargins(0, 0, 0, 0);
  m_chipLayout->setSpacing(4);
  composer->addWidget(m_chips);
  m_input = new QPlainTextEdit(m_composer);
  m_input->setObjectName("aiInput");
  m_input->setAccessibleName(tr("Message"));
  m_input->setFrameShape(QFrame::NoFrame);
  m_input->setTabChangesFocus(true);
  m_input->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  m_input->installEventFilter(this);
  composer->addWidget(m_input);

  auto *bottom = new QHBoxLayout;
  bottom->setSpacing(2);
  m_addButton = toolButton(QStringLiteral("+"), "aiAddContext", m_composer);
  m_addButton->setAccessibleName(tr("Add"));
  m_addButton->setToolTip(
      tr("Add a file, the selection or problems to the message"));
  m_addButton->setPopupMode(QToolButton::InstantPopup);
  m_modeCombo = new QComboBox(m_composer);
  m_modeCombo->setObjectName("aiMode");
  m_modeCombo->setAccessibleName(tr("Mode"));
  m_modeCombo->addItem(tr("Chat"));
  m_modeCombo->addItem(tr("Agent"));
  m_modeCombo->setItemData(
      0, tr("Answers questions. Cannot change or run anything."),
      Qt::ToolTipRole);
  m_modeCombo->setItemData(
      1, tr("Works on the project: changes files and runs commands."),
      Qt::ToolTipRole);
  m_autoButton = toolButton(QString(), "aiAutoApprove", m_composer);
  m_autoButton->setPopupMode(QToolButton::InstantPopup);
  m_modelButton = toolButton(QString(), "aiModelButton", m_composer);
  m_modelButton->setPopupMode(QToolButton::InstantPopup);
  m_modelButton->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_modelButton->installEventFilter(this);
  m_pauseButton = toolButton(tr("Pause"), "aiPause", m_composer);
  m_sendButton = new QPushButton(tr("Send"), m_composer);
  m_sendButton->setObjectName("aiSend");
  bottom->addWidget(m_addButton);
  bottom->addWidget(m_modeCombo);
  bottom->addWidget(m_modelButton, 100);
  bottom->addWidget(m_autoButton);
  bottom->addStretch(1);
  bottom->addWidget(m_pauseButton);
  bottom->addWidget(m_sendButton);
  composer->addLayout(bottom);
  layout->addWidget(m_composer);

  m_redraw = new QTimer(this);
  m_redraw->setSingleShot(true);
  m_redraw->setInterval(50);
  connect(m_redraw, &QTimer::timeout, this, &AiPanel::redrawLast);
  m_count = new QTimer(this);
  m_count->setSingleShot(true);
  m_count->setInterval(300);
  connect(m_count, &QTimer::timeout, this, &AiPanel::updateCounts);
  connect(m_input, &QPlainTextEdit::textChanged, this, [this]() {
    m_count->start();
    fitInput();
    updateState();
  });
  connect(m_modeCombo, &QComboBox::currentIndexChanged, this, [this]() {
    updateState();
    updateCounts();
    if (m_chat->entries().isEmpty())
      redrawAll();
  });
  connect(m_newButton, &QToolButton::clicked, this, &AiPanel::newChat);
  connect(m_previewButton, &QToolButton::clicked, this,
          &AiPanel::previewContext);
  connect(m_regenerateButton, &QToolButton::clicked, m_chat,
          &AiConversation::regenerate);
  connect(m_pauseButton, &QToolButton::clicked, this, [this]() {
    if (m_chat->state() == AiConversation::State::Paused || m_chat->isPausing())
      m_chat->resume();
    else
      m_chat->pause();
  });
  connect(m_sendButton, &QPushButton::clicked, this, [this]() {
    if (m_chat->isBusy() && m_input->toPlainText().trimmed().isEmpty())
      m_chat->stop();
    else
      send();
  });
  connect(m_bannerButton, &QPushButton::clicked, this, [this]() {
    if (m_service.settings().connections.isEmpty())
      emit setupRequested();
    else
      emit settingsRequested();
  });
}

void AiPanel::buildMenus() {
  auto *add = new QMenu(m_addButton);
  add->addAction(tr("Selection"), this, &AiPanel::attachSelection);
  const auto withCurrentFile = [this](Attachment::Kind kind,
                                      const QString &title) {
    const Selection current = m_hooks.selection();
    if (current.document.path.isEmpty())
      return;
    attach({kind,
            title.arg(QFileInfo(current.document.path).fileName()),
            current.document.path,
            {},
            {}});
  };
  add->addAction(tr("Current File"), this, [=]() {
    withCurrentFile(Attachment::Kind::File, QStringLiteral("%1"));
  });
  add->addAction(tr("Problems in Current File"), this, [=]() {
    withCurrentFile(Attachment::Kind::Diagnostics, tr("Problems: %1"));
  });
  add->addAction(tr("Outline of Current File"), this, [=]() {
    withCurrentFile(Attachment::Kind::Symbols, tr("Outline: %1"));
  });
  add->addAction(tr("File…"), this, [this]() {
    const QStringList files = QFileDialog::getOpenFileNames(
        this, tr("Add Files"), m_workspace.root());
    for (const QString &file : files)
      attachFile(file);
  });
  add->addAction(tr("Search Results…"), this, &AiPanel::search);
  if (m_hooks.databases)
    add->addAction(tr("Database Schema"), this, [this]() {
      const DbConnection *database = m_hooks.databases->activeConnection();
      if (!database || database->schema().isEmpty()) {
        ThemedMessageBox::information(
            this, tr("Database Schema"),
            tr("Connect a database in the Database panel first."));
        return;
      }
      attachText(tr("Schema: %1").arg(database->profile().name),
                 AiDatabase::schemaText(database->schema(),
                                        database->profile().engine));
    });
  m_addButton->setMenu(add);

  auto *history = new QMenu(m_historyButton);
  connect(history, &QMenu::aboutToShow, this, &AiPanel::fillHistoryMenu);
  m_historyButton->setMenu(history);
  auto *models = new QMenu(m_modelButton);
  connect(models, &QMenu::aboutToShow, this, [this]() {
    // Models may have been installed since. Servers elsewhere are only
    // contacted when the user connects to them.
    for (const AiConnection &connection : m_service.settings().connections) {
      const auto state = m_service.status(connection.id).state;
      if (connection.isLoopback() && state != AiService::State::Checking &&
          state != AiService::State::Disconnected)
        m_service.check(connection.id);
    }
    fillModelMenu();
  });
  m_modelButton->setMenu(models);
  buildApprovalMenu();

  auto *more = new QMenu(m_moreButton);
  QAction *revert = more->addAction(tr("Revert Changes of This Chat…"), this,
                                    &AiPanel::revertAll);
  more->addAction(tr("Tool Activity…"), this, [this]() {
    StyledDialog dialog(this);
    dialog.setWindowTitle(tr("Tool Activity"));
    dialog.resize(760, 460);
    auto *layout = new QVBoxLayout(&dialog);
    auto *text = new QPlainTextEdit(&dialog);
    text->setObjectName("aiActivity");
    text->setReadOnly(true);
    QStringList lines;
    for (const AiActivity &entry : m_host->activity())
      lines << QStringLiteral("%1  %2 (%3)  %4  %5\n    %6")
                   .arg(entry.time.toString("hh:mm:ss"), entry.tool,
                        entry.source, entry.status, seconds(entry.elapsedMs),
                        entry.detail);
    text->setPlainText(lines.isEmpty() ? tr("No tool has been used yet.")
                                       : lines.join('\n'));
    layout->addWidget(text);
    dialog.exec();
  });
  more->addSeparator();
  more->addAction(tr("AI Preferences…"), this, &AiPanel::settingsRequested);
  connect(more, &QMenu::aboutToShow, this, [this, revert]() {
    revert->setEnabled(!m_chat->checkpoints().isEmpty() && !m_chat->isBusy());
  });
  m_moreButton->setMenu(more);
}

void AiPanel::buildApprovalMenu() {
  using Auto = AiToolHost::AutoApprove;
  auto *menu = new QMenu(m_autoButton);
  menu->setToolTipsVisible(true);
  const auto add = [this, menu](Auto what, const QString &name,
                                const QString &tip) {
    QAction *action = menu->addAction(name);
    action->setCheckable(true);
    action->setToolTip(tip);
    connect(action, &QAction::triggered, this,
            [this, what]() { setAutoApprove(what); });
    connect(menu, &QMenu::aboutToShow, action, [this, action, what]() {
      action->setChecked(m_host->autoApprove() == what);
    });
  };
  add(Auto::EditsAndCommands, tr("Apply Everything"),
      tr("Changes files and runs tests and commands right away. Still asks "
         "for database access and tools of extensions."));
  add(Auto::Edits, tr("Apply Edits, Ask for Commands"),
      tr("Changes files right away. Asks before it runs something."));
  add(Auto::Nothing, tr("Ask First"),
      tr("Shows every change and command before it happens."));
  m_autoButton->setMenu(menu);
}

void AiPanel::setAutoApprove(AiToolHost::AutoApprove what) {
  AiSettings settings = m_service.settings();
  settings.autoApprove = what;
  m_service.setSettings(settings);
}

// --- Appearance ------------------------------------------------------------

void AiPanel::applyTheme(const Theme &theme) {
  m_theme = theme;
  const ThemeColors &colors = ThemeEngine::instance().activeTheme().colors;
  setStyleSheet(
      UIStyleHelper::comboBoxStyle(theme) +
      UIStyleHelper::scrollBarStyle(theme) +
      QStringLiteral(
          "QWidget#aiPanel { background: %1; }"
          "QLabel { color: %2; background: transparent; }"
          "QLabel#aiState, QLabel#aiTitle, QLabel#aiUsage { color: %3; }"
          "QToolButton { color: %2; border: none; padding: 4px 8px;"
          " border-radius: 5px; background: transparent; }"
          "QToolButton:hover { background: %4; }"
          "QToolButton:disabled { color: %3; }"
          "QToolButton#aiPreviewContext, QToolButton#aiRegenerate {"
          " color: %3; }"
          "QToolButton#aiAddContext { font-size: 17px; padding: 1px 8px; }"
          "QToolButton#aiAutoApprove[asks=\"true\"] { color: %6; }"
          "QToolButton#aiChip { background: %4; border: 1px solid %5; }"
          "QToolButton::menu-indicator { image: none; }"
          "QToolButton#aiModelButton, QToolButton#aiAutoApprove {"
          " padding-right: 20px; }"
          "QToolButton#aiModelButton::menu-indicator,"
          "QToolButton#aiAutoApprove::menu-indicator { %7"
          " subcontrol-origin: padding; subcontrol-position: center right;"
          " right: 7px; width: 9px; height: 6px; }")
          .arg(colors.surfaceBase.name(), colors.textPrimary.name(),
               quietColor().name(), colors.surfaceRaised.name(),
               colors.borderDefault.name(), colors.accentPrimary.name(),
               UIStyleHelper::comboArrowImageRule(quietColor())) +
      QStringLiteral(
          "QTextBrowser#aiTranscript { background: transparent; color: %1;"
          " border: none; font-size: %2px; }"
          "QPlainTextEdit { background: %3; color: %1;"
          " border: 1px solid %4; border-radius: 4px; }"
          "QFrame#aiComposer { background: %3; border: 1px solid %4;"
          " border-radius: 9px; }"
          "QWidget#aiChips { background: transparent; }"
          "QFrame#aiComposer[focused=\"true\"] { border-color: %5; }"
          "QPlainTextEdit#aiInput { background: transparent; border: none;"
          " font-family: \"%6\"; font-size: %2px; }"
          "QFrame#aiComposer QComboBox { background: transparent;"
          " border: none; padding: 3px 6px; min-height: 18px; }"
          "QFrame#aiComposer QComboBox:hover { background: %7;"
          " border-radius: 5px; }"
          "QFrame#aiBanner, QFrame#aiApproval { border: 1px solid %5;"
          " border-radius: 8px; background: %7; }")
          .arg(colors.textPrimary.name())
          .arg(m_textSize)
          .arg(colors.inputBg.name(), colors.borderDefault.name(),
               colors.accentPrimary.name(), font().family(),
               colors.surfaceRaised.name()));
  QPalette palette = m_input->palette();
  palette.setColor(QPalette::PlaceholderText, quietColor());
  m_input->setPalette(palette);
  m_transcript->setCardBorder(colors.borderSubtle);
  m_highlighted.clear();
  for (QPushButton *button : {m_bannerButton, m_reviewButton, m_refuseButton})
    button->setStyleSheet(UIStyleHelper::secondaryButtonStyle(theme));
  for (QPushButton *button : {m_approveButton, m_sendButton})
    button->setStyleSheet(UIStyleHelper::primaryButtonStyle(theme));
  m_approvalWarning->setStyleSheet(
      UIStyleHelper::toneLabelStyle(theme, UIStyleHelper::Tone::Warning));
  fitInput();
  redrawAll();
}

void AiPanel::setContentFont(const QFont &font) {
  m_font = font;
  // Follows the editor's size, but text takes less room than code.
  const int size = qBound(13, qRound(QFontInfo(font).pixelSize() * 0.68), 20);
  if (size != m_textSize) {
    m_textSize = size;
    applyTheme(m_theme);
  }
  m_approvalDetail->setFont(font);
  m_approvalDiff->setFont(font);
  redrawAll();
}

// The muted colour of some themes is hard to read in small text.
QColor AiPanel::quietColor() {
  const ThemeColors &colors = ThemeEngine::instance().activeTheme().colors;
  return mixed(colors.textMuted, colors.textPrimary, 0.35);
}

AiMarkdown::Style AiPanel::textStyle() const {
  const ThemeColors &colors = ThemeEngine::instance().activeTheme().colors;
  AiMarkdown::Style style;
  style.codeBackground = mixed(colors.surfaceBase, colors.surfaceRaised, 0.8);
  style.link = colors.accentPrimary;
  style.muted = quietColor();
  style.codeFont = m_font.family();
  style.size = m_textSize;
  style.highlight = [this](const QString &code, const QString &language) {
    const QString key = language + '\n' + code;
    const auto known = m_highlighted.constFind(key);
    if (known != m_highlighted.constEnd())
      return *known;
    // A block that is being written makes a new text each time.
    if (m_highlighted.size() > 200)
      m_highlighted.clear();
    return *m_highlighted.insert(
        key, AiTranscript::highlight(code, language, m_theme));
  };
  return style;
}

QString AiPanel::entryHtml(int index) const {
  const AiEntry &entry = m_chat->entries()[index];
  const ThemeColors &colors = ThemeEngine::instance().activeTheme().colors;
  const AiMarkdown::Style style = textStyle();
  const int small = m_textSize - 2;
  const auto span = [](const QColor &color, const QString &html) {
    return QStringLiteral("<span style=\"color:%1\">%2</span>")
        .arg(color.name(), html);
  };
  const auto muted = [&](const QString &html) {
    return QStringLiteral("<span style=\"color:%1; font-size:%2px\">%3</span>")
        .arg(quietColor().name())
        .arg(small)
        .arg(html);
  };
  const auto link = [&](const QString &target, const QString &label) {
    return QStringLiteral("<a href=\"%1\" style=\"color:%2; "
                          "text-decoration:none\">%3</a>")
        .arg(target, colors.accentPrimary.name(), label.toHtmlEscaped());
  };
  const auto openLink = [&](const QString &path, int line,
                            const QString &label) {
    return link(QStringLiteral("lightpad:open?path=%1&line=%2")
                    .arg(QString::fromLatin1(QUrl::toPercentEncoding(path)))
                    .arg(qMax(1, line)),
                label);
  };
  QString html;
  switch (entry.kind) {
  case AiEntry::Kind::User: {
    html = entry.text.toHtmlEscaped().replace('\n', QLatin1String("<br>"));
    QStringList sources;
    for (const AiContextItem &item : entry.references) {
      if (!item.included || item.kind == AiContextItem::Kind::Position)
        continue;
      sources << (item.relative.isEmpty()
                      ? item.title.toHtmlEscaped()
                      : openLink(item.relative, item.startLine,
                                 item.kind == AiContextItem::Kind::File
                                     ? item.location()
                                     : item.title));
    }
    if (!sources.isEmpty())
      html += QStringLiteral("<p style=\"margin:5px 0 0 0\">%1</p>")
                  .arg(muted(tr("With: %1").arg(sources.join(", "))));
    html =
        QStringLiteral("<table width=\"100%\" cellpadding=\"9\" "
                       "cellspacing=\"0\" bgcolor=\"%1\" "
                       "style=\"margin-top:%2px; margin-bottom:10px\">"
                       "<tr><td>%3</td></tr></table>")
            .arg(mixed(colors.surfaceRaised, colors.accentPrimary, 0.12).name())
            .arg(index == 0 ? 0 : 14)
            .arg(html);
    break;
  }
  case AiEntry::Kind::Assistant: {
    // The model is named once per answer, not at each of its steps.
    bool first = true;
    for (int i = index - 1; i >= 0 && first; --i) {
      const AiEntry &before = m_chat->entries()[i];
      if (before.kind == AiEntry::Kind::User)
        break;
      first = before.kind != AiEntry::Kind::Assistant ||
              before.model != entry.model;
    }
    if (first)
      html = QStringLiteral("<p style=\"margin:4px 0 7px 0; font-size:%1px\">"
                            "<b>%2</b></p>")
                 .arg(small)
                 .arg(span(colors.accentPrimary, entry.model.toHtmlEscaped()));
    if (entry.text.isEmpty() && entry.status == AiEntry::Status::Running)
      html += QStringLiteral("<p style=\"margin:0\">%1</p>")
                  .arg(muted(tr("Thinking…")));
    else
      html += AiMarkdown::toHtml(entry.text, style, index, true);
    if (entry.status == AiEntry::Status::Cancelled)
      html += QStringLiteral("<p style=\"margin:0\">%1</p>")
                  .arg(muted(tr("(stopped)")));
    break;
  }
  case AiEntry::Kind::Tool: {
    using Status = AiEntry::Status;
    const Step step = describeStep(entry);
    const QString mark = entry.status == Status::Ok
                             ? span(colors.statusSuccess, "✓")
                         : entry.status == Status::Running
                             ? span(quietColor(), "•")
                             : span(colors.statusWarning,
                                    entry.status == Status::Failed ? "✕" : "–");
    QStringList notes;
    if (entry.status == Status::Running)
      notes << tr("running…");
    else if (entry.status == Status::Failed)
      notes << tr("failed");
    else if (entry.status == Status::Refused)
      notes << tr("refused");
    else if (entry.status == Status::Cancelled)
      notes << tr("stopped");
    if (entry.elapsedMs >= 100)
      notes << seconds(entry.elapsedMs);
    const QString object = AiRedactor::redact(step.object).left(160);
    html =
        QStringLiteral("<p style=\"margin:0 0 4px 2px; font-size:%1px\">"
                       "%2&nbsp; %3 %4%5</p>")
            .arg(m_textSize - 1)
            .arg(mark, span(quietColor(), step.action.toHtmlEscaped()),
                 step.path.isEmpty() ? object.toHtmlEscaped()
                                     : openLink(step.path, step.line, object),
                 notes.isEmpty() ? QString()
                                 : muted(QStringLiteral(" &nbsp;") +
                                         notes.join(QStringLiteral(" · "))));
    // Results matter to the user when something went wrong or was tested.
    const bool command = entry.tool == QLatin1String("run_command") ||
                         entry.tool == QLatin1String("run_tests");
    if (!entry.text.trimmed().isEmpty() &&
        (entry.status == Status::Failed || command)) {
      // The end tells what came of it.
      constexpr int kShown = 12;
      const QStringList lines = entry.text.trimmed().split('\n');
      const bool cut = lines.size() > kShown + 3 && !m_expanded.contains(index);
      html += AiMarkdown::box(
          (cut ? lines.mid(lines.size() - kShown) : lines).join('\n'), style);
      if (cut)
        html +=
            QStringLiteral("<p style=\"margin:0 0 8px 2px; "
                           "font-size:%1px\">%2</p>")
                .arg(small)
                .arg(link(QStringLiteral("lightpad:expand?entry=%1").arg(index),
                          tr("Show all %n lines", nullptr, int(lines.size()))));
    }
    if (const QString diff = m_unseenDiffs.value(entry.checkpointId);
        !diff.isEmpty())
      html += AiMarkdown::diffToHtml(diff, style, colors.statusSuccess,
                                     colors.statusError);
    if (!entry.checkpointId.isEmpty())
      html += QStringLiteral("<p style=\"margin:0 0 8px 2px; font-size:%1px\">"
                             "%2</p>")
                  .arg(small)
                  .arg(link(QStringLiteral("lightpad:revert?id=%1")
                                .arg(entry.checkpointId),
                            tr("Revert this change")));
    break;
  }
  case AiEntry::Kind::Note:
    html = QStringLiteral("<p style=\"margin:4px 0 6px 0\">%1</p>")
               .arg(entry.status == AiEntry::Status::Failed
                        ? span(colors.statusError, entry.text.toHtmlEscaped())
                        : muted(entry.text.toHtmlEscaped()));
    break;
  }
  return html;
}

void AiPanel::appendEntry(int index) {
  if (index == 0)
    m_transcript->reset();
  m_transcript->addEntry(entryHtml(index));
}

void AiPanel::redrawLast() {
  const int last = m_chat->entries().size() - 1;
  if (last < 0)
    return;
  m_redraw->stop();
  m_transcript->replaceLast(entryHtml(last));
}

QStringList AiPanel::suggestions() const {
  if (mode() == AiConversation::Mode::Agent)
    return {tr("Run the tests and fix what fails"),
            tr("Find and fix bugs in the open file"),
            tr("Write tests for the open file")};
  return {tr("What does this project do?"), tr("Explain the open file"),
          tr("Are there bugs in the open file?")};
}

void AiPanel::redrawAll() {
  m_redraw->stop();
  const int count = m_chat->entries().size();
  if (count > 0) {
    m_transcript->reset();
    for (int i = 0; i < count; ++i)
      appendEntry(i);
    return;
  }
  const ThemeColors &colors = ThemeEngine::instance().activeTheme().colors;
  const bool agent = mode() == AiConversation::Mode::Agent;
  const QString text =
      agent ? (m_host->autoApprove() == AiToolHost::AutoApprove::Nothing
                   ? tr("The agent reads the project, changes files and runs "
                        "commands. It asks before each change and command.")
               : m_host->autoApprove() == AiToolHost::AutoApprove::Edits
                   ? tr("The agent reads the project and changes files right "
                        "away. It asks before it runs something.")
                   : tr("The agent reads the project, changes files and runs "
                        "commands without asking. You can revert its edits."))
      : readsProject()
          ? tr("The model finds and reads the files it needs. It cannot "
               "change anything.")
          : tr("Only what you add to a message is sent along with it.");
  QString html =
      QStringLiteral("<p align=\"center\" style=\"margin:48px 0 6px 0; "
                     "font-size:%1px\"><b>%2</b></p>"
                     "<p align=\"center\" style=\"margin:0 12px 18px 12px; "
                     "color:%3; line-height:118%\">%4</p>")
          .arg(m_textSize + 5)
          .arg(agent ? tr("What should be done?") : tr("Ask about your code"),
               quietColor().name(), text.toHtmlEscaped());
  if (agent || readsProject()) {
    const QStringList prompts = suggestions();
    for (qsizetype i = 0; i < prompts.size(); ++i)
      html +=
          QStringLiteral("<p align=\"center\" style=\"margin:0 0 9px 0\">"
                         "<a href=\"lightpad:suggest?n=%1\" style=\"color:%2; "
                         "text-decoration:none\">%3</a></p>")
              .arg(i)
              .arg(colors.accentPrimary.name(), prompts[i].toHtmlEscaped());
  }
  m_transcript->reset(html);
}

// --- State -----------------------------------------------------------------

AiConversation::Mode AiPanel::mode() const {
  return m_modeCombo->currentIndex() == 1 ? AiConversation::Mode::Agent
                                          : AiConversation::Mode::Chat;
}

AiTask AiPanel::task() const {
  return mode() == AiConversation::Mode::Agent ? AiTask::Agent : AiTask::Chat;
}

void AiPanel::setFlag(QWidget *widget, const char *name, bool on) {
  if (widget->property(name).toBool() == on)
    return;
  widget->setProperty(name, on);
  widget->style()->unpolish(widget);
  widget->style()->polish(widget);
}

void AiPanel::fitInput() {
  // Grows with the message, up to a point. The document counts lines.
  const int lines = qBound(2, qRound(m_input->document()->size().height()), 9);
  const int margin = 2 * qCeil(m_input->document()->documentMargin()) + 2;
  m_input->setFixedHeight(lines * m_input->fontMetrics().lineSpacing() +
                          margin);
}

bool AiPanel::isLocal() const {
  const AiConnection *connection =
      m_service.settings().connection(m_service.taskModel(task()).connectionId);
  return connection && connection->isLoopback();
}

bool AiPanel::readsProject() const {
  if (m_workspace.root().isEmpty())
    return false;
  // Who agreed to a server elsewhere agreed to send it what is listed for a
  // chat message, not whatever the model asks for.
  return mode() == AiConversation::Mode::Agent ||
         (isLocal() && m_service.model(AiTask::Chat).tools != AiSupport::No);
}

void AiPanel::updateState() {
  using State = AiConversation::State;
  const State state = m_chat->state();
  const bool busy = m_chat->isBusy();
  const bool agent = busy ? m_chat->mode() == AiConversation::Mode::Agent
                          : mode() == AiConversation::Mode::Agent;
  const bool hasText = !m_input->toPlainText().trimmed().isEmpty();
  m_modeCombo->setEnabled(!busy);
  const auto automatic = m_host->autoApprove();
  m_autoButton->setVisible(agent);
  m_autoButton->setText(
      automatic == AiToolHost::AutoApprove::Nothing ? tr("Asks first")
      : automatic == AiToolHost::AutoApprove::Edits ? tr("Auto: edits")
                                                    : tr("Auto: all"));
  m_autoButton->setToolTip(tr("What the agent may do without asking"));
  setFlag(m_autoButton, "asks", automatic == AiToolHost::AutoApprove::Nothing);
  const QString model = m_service.describeTask(task());
  const QString name = m_service.taskModel(task()).isSet()
                           ? m_service.taskModel(task()).model
                           : tr("Choose a model");
  const QFontMetrics metrics = m_modelButton->fontMetrics();
  m_modelButton->setMaximumWidth(metrics.horizontalAdvance(name) + 34);
  m_modelButton->setText(metrics.elidedText(
      name, Qt::ElideRight, qMax(30, m_modelButton->width() - 30)));
  m_modelButton->setToolTip(model + '\n' + m_service.model(task()).summary());
  m_input->setPlaceholderText(agent ? tr("Say what to do. @path adds a file.")
                                    : tr("Ask a question. @path adds a file."));
  QString title = tr("New chat");
  if (!m_chat->entries().isEmpty())
    title = m_chat->entries().first().text.simplified().left(120);
  m_titleLabel->setText(title);

  QString problem = m_service.problem(task());
  QString button = m_service.settings().connections.isEmpty()
                       ? tr("Set Up…")
                       : tr("Preferences…");
  if (problem.isEmpty()) {
    const auto status =
        m_service.status(m_service.taskModel(task()).connectionId);
    if (status.state == AiService::State::Failed)
      problem = status.message;
  }
  if (problem.isEmpty() && agent && m_workspace.root().isEmpty()) {
    problem = tr("Open a project folder to use the agent.");
    button.clear();
  }
  if (problem.isEmpty() && agent &&
      (m_chat->usesTextTools() ||
       m_service.model(AiTask::Agent).tools == AiSupport::No)) {
    problem = tr("This model has no built-in support for tools. The agent "
                 "asks for them in plain text, which is less reliable.");
    button.clear();
  }
  m_bannerText->setText(problem);
  m_bannerButton->setText(button);
  m_bannerButton->setVisible(!button.isEmpty());
  m_banner->setVisible(!problem.isEmpty());

  // The button stops while there is nothing to send.
  const bool stops = busy && !(agent && hasText);
  m_sendButton->setText(stops ? tr("Stop") : busy ? tr("Correct") : tr("Send"));
  m_sendButton->setEnabled(busy ? (stops ? !hasText || !agent : true)
                                : hasText);
  m_pauseButton->setVisible(busy && agent);
  m_pauseButton->setText(state == State::Paused || m_chat->isPausing()
                             ? tr("Resume")
                             : tr("Pause"));
  m_regenerateButton->setVisible(m_chat->canRegenerate());
  m_newButton->setEnabled(!busy);
  m_historyButton->setEnabled(!busy);

  QString text;
  switch (state) {
  case State::Idle:
    break;
  case State::Answering:
    text =
        m_chat->isPausing() ? tr("Pausing after this step…") : tr("Answering…");
    break;
  case State::RunningTool:
    text = tr("Working…");
    break;
  case State::WaitingForApproval:
    text = tr("Waiting for you");
    break;
  case State::Paused:
    text = tr("Paused");
    break;
  }
  if (agent && m_chat->stepsUsed() > 0 && !m_chat->entries().isEmpty())
    text += (text.isEmpty() ? QString() : QStringLiteral(" · ")) +
            tr("%n step(s)", nullptr, m_chat->stepsUsed()) +
            QStringLiteral(" · ") + seconds(m_chat->workingMs());
  m_stateLabel->setText(text);
  m_stateLabel->setToolTip(text);
  updateUsage();
}

void AiPanel::updateUsage() {
  struct Sum {
    QString model;
    qint64 input = 0;
    qint64 output = 0;
  };
  QList<Sum> models; // In the order of their first answer.
  Sum all;
  bool complete = true;
  for (const AiEntry &entry : m_chat->entries()) {
    if (entry.kind != AiEntry::Kind::Assistant ||
        entry.status == AiEntry::Status::Running)
      continue;
    if (entry.usage.promptTokens < 0 && entry.usage.outputTokens < 0) {
      complete = false;
      continue;
    }
    auto sum = std::find_if(models.begin(), models.end(), [&](const Sum &s) {
      return s.model == entry.model;
    });
    if (sum == models.end())
      sum = models.insert(models.end(), Sum{entry.model});
    for (Sum *target : {&*sum, &all}) {
      target->input += qMax(0, entry.usage.promptTokens);
      target->output += qMax(0, entry.usage.outputTokens);
    }
  }
  m_usageLabel->setVisible(!models.isEmpty());
  if (models.isEmpty())
    return;
  m_usageLabel->setText(
      tr("%1 in · %2 out").arg(shortCount(all.input), shortCount(all.output)));
  const QLocale locale;
  const auto line = [&locale](const QString &name, const Sum &sum) {
    return tr("%1: %2 in, %3 out")
        .arg(name, locale.toString(sum.input), locale.toString(sum.output));
  };
  QStringList lines{line(tr("Tokens in this chat"), all)};
  if (models.size() > 1) {
    for (const Sum &sum : std::as_const(models))
      lines << line(sum.model, sum);
  }
  lines << tr("Each step sends the conversation again, and counts as input "
              "every time.");
  if (!complete)
    lines << tr("Answers without a count from the server, such as stopped "
                "ones, are missing.");
  m_usageLabel->setToolTip(lines.join('\n'));
}

void AiPanel::setPlan(const QJsonArray &steps) {
  QStringList lines;
  for (const QJsonValue &step : steps) {
    const QString status = step["status"].toString();
    lines << (status == QLatin1String("done")     ? QStringLiteral("✓ ")
              : status == QLatin1String("active") ? QStringLiteral("▸ ")
                                                  : QStringLiteral("○ ")) +
                 step["step"].toString().simplified().left(120);
  }
  m_plan->setText(lines.join('\n'));
  m_plan->setVisible(!lines.isEmpty());
}

// --- Context ---------------------------------------------------------------

void AiPanel::attach(const Attachment &attachment) {
  for (const Attachment &other : std::as_const(m_attachments)) {
    if (other.kind == attachment.kind && other.path == attachment.path &&
        other.title == attachment.title && other.text == attachment.text &&
        attachment.kind != Attachment::Kind::Selection)
      return;
  }
  m_attachments.append(attachment);
  updateAttachments();
  updateCounts();
}

void AiPanel::attachSelection() {
  const Selection selection = m_hooks.selection();
  if (selection.text.trimmed().isEmpty()) {
    ThemedMessageBox::information(this, tr("Add Selection"),
                                  tr("Select some text in the editor first."));
    return;
  }
  const QString name = selection.document.path.isEmpty()
                           ? tr("Untitled")
                           : QFileInfo(selection.document.path).fileName();
  attach({Attachment::Kind::Selection,
          QStringLiteral("%1:%2-%3")
              .arg(name)
              .arg(selection.startLine)
              .arg(selection.endLine),
          selection.document.path,
          selection,
          {}});
  focusInput();
}

void AiPanel::attachFile(const QString &path) {
  attach({Attachment::Kind::File, QFileInfo(path).fileName(), path, {}, {}});
  focusInput();
}

void AiPanel::attachText(const QString &title, const QString &text,
                         AiContextItem::Kind kind) {
  attach({Attachment::Kind::Text, title, {}, {}, text, kind});
  focusInput();
}

void AiPanel::updateAttachments() {
  while (QLayoutItem *item = m_chipLayout->takeAt(0)) {
    if (item->widget())
      item->widget()->deleteLater();
    delete item;
  }
  for (int i = 0; i < m_attachments.size(); ++i) {
    auto *chip =
        toolButton(m_attachments[i].title.left(28) + QStringLiteral("  ✕"),
                   "aiChip", m_chips);
    chip->setToolTip(tr("%1. Click to remove.").arg(m_attachments[i].title));
    connect(chip, &QToolButton::clicked, this, [this, i]() {
      m_attachments.removeAt(i);
      updateAttachments();
      updateCounts();
    });
    m_chipLayout->addWidget(chip);
  }
  m_chipLayout->addStretch();
  m_chips->setVisible(!m_attachments.isEmpty());
}

AiContextBundle AiPanel::buildContext(const QString &message) const {
  const AiPathPolicy rules = policy();
  AiContextBuilder context = builder(rules);
  for (const Attachment &attachment : m_attachments) {
    switch (attachment.kind) {
    case Attachment::Kind::Selection:
      context.addSelection(
          attachment.selection.document, attachment.selection.text,
          attachment.selection.startLine, attachment.selection.endLine);
      break;
    case Attachment::Kind::File:
      context.addFile(attachment.path);
      break;
    case Attachment::Kind::Diagnostics:
      context.addDiagnostics(attachment.path);
      break;
    case Attachment::Kind::Symbols:
      context.addSymbols(attachment.path);
      break;
    case Attachment::Kind::Text:
      context.addText(attachment.title, attachment.text, attachment.textKind);
      break;
    }
  }
  for (const AiMention &mention : AiMention::find(message))
    context.addFile(mention.path, mention.startLine, mention.endLine);
  if (readsProject() && isLocal() && m_hooks.position) {
    const auto [path, line] = m_hooks.position();
    if (!path.isEmpty())
      context.addPosition(path, line);
  }
  // The question itself and some of the earlier chat need room too.
  const int budget = m_service.promptBudget(task());
  return context.build(
      qMax(256, budget - AiContextBuilder::estimateTokens(message) - 400));
}

void AiPanel::updateCounts() {
  const AiContextBundle bundle = buildContext(m_input->toPlainText());
  int left = 0;
  bool added = false;
  for (const AiContextItem &item : bundle.items) {
    left += !item.included || item.truncated;
    added =
        added || (item.included && item.kind != AiContextItem::Kind::Position);
  }
  const bool reads = readsProject();
  QString text = added   ? tr("~%1 tokens added").arg(bundle.used)
                 : reads ? tr("Finds files itself")
                         : tr("Nothing added");
  m_previewButton->setToolTip(
      reads ? tr("The model looks up what it needs in the project. Click to "
                 "see what is sent with the message.")
            : tr("Show exactly what is sent"));
  if (left > 0)
    text += QStringLiteral(" · ") + tr("%n left out", nullptr, left);
  m_previewButton->setText(text);
}

void AiPanel::previewContext() {
  const QString message = m_input->toPlainText();
  AiContextDialog dialog(
      [this, message](bool) { return buildContext(message); },
      m_service.describeTask(task()), QString(), false, this);
  dialog.exec();
}

void AiPanel::search() {
  const QString query =
      QInputDialog::getText(this, tr("Add Search Results"),
                            tr("Find this text in the project's files:"));
  if (query.trimmed().isEmpty() || m_host->isBusy())
    return;
  // The agent's search tool, with its limits and exclusions.
  m_host->invoke(
      {QString(), QStringLiteral("search_project"), {{"query", query}}, false},
      [this, query](const AiToolOutcome &outcome) {
        attachText(tr("Search: %1").arg(query), outcome.text,
                   AiContextItem::Kind::Search);
      });
}

// --- Sending ---------------------------------------------------------------

void AiPanel::focusInput() { m_input->setFocus(); }

void AiPanel::setNotice(const QString &text) {
  m_notice->setText(text);
  m_notice->setVisible(!text.isEmpty() && !m_chat->entries().isEmpty());
}

void AiPanel::send() {
  const QString message = m_input->toPlainText().trimmed();
  if (message.isEmpty())
    return;
  if (m_chat->isBusy() && m_chat->mode() != AiConversation::Mode::Agent)
    return;
  const QString problem = m_service.problem(task());
  if (!problem.isEmpty()) {
    updateState();
    return;
  }
  if (mode() == AiConversation::Mode::Agent && m_workspace.root().isEmpty())
    return;
  const AiContextBundle context = buildContext(message);
  m_input->clear();
  m_attachments.clear();
  updateAttachments();
  updateCounts();
  if (!m_chat->isBusy())
    setPlan({});
  m_chat->setChatReads(readsProject());
  m_chat->send(message, context, mode());
}

void AiPanel::ask(const QString &message, const AiContextBundle &context,
                  AiConversation::Mode mode) {
  if (m_chat->isBusy()) {
    ThemedMessageBox::information(
        this, tr("AI Assistant"),
        tr("Wait for the current answer or stop it first."));
    return;
  }
  m_modeCombo->setCurrentIndex(mode == AiConversation::Mode::Agent ? 1 : 0);
  if (!m_service.isReady(task())) {
    m_input->setPlainText(message);
    updateState();
    return;
  }
  setPlan({});
  m_chat->setChatReads(readsProject());
  m_chat->send(message, context, mode);
}

void AiPanel::repairTest(const AiTestTarget &target,
                         const TestResult &failure) {
  if (m_chat->isBusy()) {
    ask({}, {}, AiConversation::Mode::Agent);
    return;
  }
  const AiPathPolicy rules = policy();
  AiContextBuilder context = builder(rules);
  context.addText(tr("Failed test: %1").arg(target.describe()),
                  AiTestRunner::describeFailure(failure, m_workspace.root()));
  const QString file =
      failure.filePath.isEmpty() ? target.filePath : failure.filePath;
  if (!file.isEmpty()) {
    if (failure.line > 0)
      context.addFile(file, qMax(1, failure.line - 40), failure.line + 40);
    else
      context.addFile(file);
    context.addDiagnostics(file);
  }
  const int attempts = m_service.settings().agentMaxTestRuns;
  if (m_service.isReady(AiTask::Agent))
    m_chat->setRepairTarget(m_runner, target, m_workspace.root(), attempts,
                            AiTestRunner::signatureOf({failure}));
  ask(tr("The test %1 fails. Explain why in a few sentences, then fix the "
         "cause with propose_edit. Do not weaken the test. After each change "
         "the test is run again and you get the result (at most %2 times).")
          .arg(target.describe())
          .arg(attempts),
      context.build(m_service.promptBudget(AiTask::Agent) / 2),
      AiConversation::Mode::Agent);
}

bool AiPanel::eventFilter(QObject *object, QEvent *event) {
  if (object == m_modelButton && event->type() == QEvent::Resize)
    QMetaObject::invokeMethod(this, &AiPanel::updateState,
                              Qt::QueuedConnection);
  if (object == m_input &&
      (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut))
    setFlag(m_composer, "focused", event->type() == QEvent::FocusIn);
  if (object == m_input && event->type() == QEvent::Resize)
    QMetaObject::invokeMethod(this, &AiPanel::fitInput, Qt::QueuedConnection);
  if (object == m_input && event->type() == QEvent::KeyPress) {
    auto *key = static_cast<QKeyEvent *>(event);
    if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
        !(key->modifiers() & Qt::ShiftModifier)) {
      send();
      return true;
    }
    if (key->key() == Qt::Key_Escape && m_chat->isBusy()) {
      m_chat->stop();
      return true;
    }
  }
  return QWidget::eventFilter(object, event);
}

// --- Approval --------------------------------------------------------------

void AiPanel::showApproval(const AiApproval &approval) {
  m_approval = approval;
  const bool changes = !approval.changes.isEmpty();
  QString title = approval.title;
  if (approval.source != QLatin1String("builtin"))
    title += tr(" (from %1)").arg(approval.source);
  if (changes) {
    int added = 0;
    int removed = 0;
    approval.changes.lineCounts(&added, &removed);
    title +=
        tr("\n%n file(s), +%1 -%2", nullptr, int(approval.changes.files.size()))
            .arg(added)
            .arg(removed);
    if (m_chat->isRepairing())
      title += '\n' + tr("If you apply this, the test runs again.");
  }
  m_approvalTitle->setText(title);
  m_approvalWarning->setText(approval.warning);
  m_approvalWarning->setVisible(!approval.warning.isEmpty());
  m_approvalDetail->setPlainText(approval.detail);
  m_approvalDetail->setVisible(!changes && !approval.detail.isEmpty());
  m_approvalDiff->setDiff(changes ? approval.changes.diff() : QString());
  m_approvalDiff->setVisible(changes);
  m_reviewButton->setVisible(changes);
  m_approveButton->setText(changes ? tr("Apply") : tr("Allow Once"));
  m_approvalCard->show();
  updateState();
}

void AiPanel::hideApproval() {
  m_approval = AiApproval();
  m_approvalCard->hide();
  m_approvalDiff->clear();
  m_approvalDetail->clear();
}

void AiPanel::reviewPending() {
  const AiApproval approval = m_approval;
  if (approval.changes.isEmpty())
    return;
  AiReviewDialog dialog(approval.changes, this);
  // The agent may be stopped while this is open.
  connect(m_host, &AiToolHost::approvalClosed, &dialog, &QDialog::reject);
  if (dialog.exec() == QDialog::Accepted)
    m_host->approve(approval.id, dialog.accepted());
}

void AiPanel::revertCheckpoint(const QString &id) {
  const AiPathPolicy rules = policy();
  AiTransaction transaction(m_workspace, rules, m_store);
  QStringList notes;
  for (const AiRevertOutcome &outcome : transaction.revert(id)) {
    if (!outcome.message.isEmpty())
      notes << (outcome.relative.isEmpty()
                    ? outcome.message
                    : outcome.relative + QLatin1String(": ") + outcome.message);
  }
  if (!notes.isEmpty())
    ThemedMessageBox::information(this, tr("Revert"),
                                  notes.join('\n').toHtmlEscaped());
}

void AiPanel::revertAll() {
  const QStringList ids = m_chat->checkpoints();
  if (ids.isEmpty() ||
      ThemedMessageBox::question(
          this, tr("Revert Changes"),
          tr("Take back all changes the agent made in this chat? Your own "
             "edits are kept.")) != ThemedMessageBox::Yes)
    return;
  // Newest first, so that each one finds the text it left behind.
  for (qsizetype i = ids.size(); i-- > 0;)
    revertCheckpoint(ids[i]);
}

// --- Links -----------------------------------------------------------------

QString AiPanel::codeBlock(int entry, int block) const {
  if (entry < 0 || entry >= m_chat->entries().size())
    return {};
  const auto blocks = AiPatch::codeBlocks(m_chat->entries()[entry].text);
  return block >= 0 && block < blocks.size() ? blocks[block].code : QString();
}

void AiPanel::openLink(const QUrl &url) {
  if (url.scheme() == QLatin1String("http") ||
      url.scheme() == QLatin1String("https")) {
    // A link can carry data out of the project in its address.
    if (ThemedMessageBox::question(
            this, tr("Open Link"),
            tr("Open this address in your browser?\n\n%1")
                .arg(url.toString().left(500))
                .toHtmlEscaped()) == ThemedMessageBox::Yes)
      QDesktopServices::openUrl(url);
    return;
  }
  if (url.scheme() != QLatin1String("lightpad"))
    return;
  const QUrlQuery query(url);
  const auto value = [&query](const char *key) {
    return query.queryItemValue(QLatin1String(key), QUrl::FullyDecoded);
  };
  const QString action = url.path();
  if (action == QLatin1String("open")) {
    const auto target =
        policy().resolve(value("path"), AiPathPolicy::Access::Read);
    if (target.ok())
      emit openLocationRequested(target.path, value("line").toInt());
    else
      m_stateLabel->setText(target.message);
    return;
  }
  if (action == QLatin1String("revert")) {
    if (m_chat->isBusy())
      m_stateLabel->setText(tr("Stop the agent first."));
    else
      revertCheckpoint(value("id"));
    return;
  }
  if (action == QLatin1String("suggest")) {
    m_input->setPlainText(suggestions().value(value("n").toInt()));
    m_input->moveCursor(QTextCursor::End);
    focusInput();
    return;
  }
  if (action == QLatin1String("expand")) {
    m_expanded.insert(value("entry").toInt());
    const int position = m_transcript->verticalScrollBar()->value();
    redrawAll();
    m_transcript->verticalScrollBar()->setValue(position);
    return;
  }
  const QString code =
      codeBlock(value("entry").toInt(), value("block").toInt());
  if (action == QLatin1String("copy"))
    QApplication::clipboard()->setText(code);
  else if (action == QLatin1String("insert"))
    emit insertRequested(code);
  else if (action == QLatin1String("apply"))
    emit editRequested(code);
  else if (action == QLatin1String("sql"))
    emit sqlRequested(code);
}

// --- Chats -----------------------------------------------------------------

void AiPanel::saveChat() {
  if (m_service.settings().keepHistory && !m_chat->entries().isEmpty())
    m_history.save(m_root, m_chatId, m_chat->entries());
}

void AiPanel::newChat() {
  saveChat();
  m_chat->clear();
  m_chatId = AiChatHistory::newId();
  setPlan({});
  updateState();
  focusInput();
}

void AiPanel::openChat(const QString &id) {
  saveChat();
  m_chat->restore(m_history.load(m_root, id));
  updateState();
  m_chatId = id;
  setPlan({});
  updateState();
}

void AiPanel::setProject(const QString &root) {
  if (root == m_root)
    return;
  m_chat->stop();
  saveChat();
  m_root = root;
  m_unseenDiffs.clear();
  m_chat->clear();
  m_chatId = AiChatHistory::newId();
  m_attachments.clear();
  setPlan({});
  updateAttachments();
  updateCounts();
  updateState();
}

void AiPanel::fillHistoryMenu() {
  QMenu *menu = m_historyButton->menu();
  menu->clear();
  const auto chats = m_history.list(m_root);
  for (const auto &chat : chats.mid(0, 20)) {
    const QString id = chat.id;
    QAction *action = menu->addAction(QStringLiteral("%1 — %2").arg(
        chat.changed.toString("d MMM hh:mm"),
        QString(chat.title).replace('&', QLatin1String("&&"))));
    action->setCheckable(true);
    action->setChecked(id == m_chatId);
    connect(action, &QAction::triggered, this, [this, id]() { openChat(id); });
  }
  if (chats.isEmpty())
    menu->addAction(m_service.settings().keepHistory ? tr("No saved chats")
                                                     : tr("Chats are not kept"))
        ->setEnabled(false);
  menu->addSeparator();
  QAction *remove = menu->addAction(tr("Delete This Chat"), this, [this]() {
    m_history.remove(m_root, m_chatId);
    m_chat->clear();
    m_chatId = AiChatHistory::newId();
    setPlan({});
    updateState();
  });
  remove->setEnabled(!m_chat->entries().isEmpty());
  QAction *clear =
      menu->addAction(tr("Delete All Chats of This Project…"), this, [this]() {
        if (ThemedMessageBox::question(
                this, tr("Delete Chats"),
                tr("Delete all chats of this project?")) !=
            ThemedMessageBox::Yes)
          return;
        m_history.clearProject(m_root);
        m_chat->clear();
        m_chatId = AiChatHistory::newId();
        setPlan({});
        updateState();
      });
  clear->setEnabled(!chats.isEmpty());
}

void AiPanel::chooseModel() { m_modelButton->showMenu(); }

void AiPanel::fillModelMenu() {
  QMenu *menu = m_modelButton->menu();
  menu->clear();
  const auto selected = m_service.taskModel(task());
  for (const AiConnection &connection : m_service.settings().connections) {
    menu->addSection(connection.name);
    const auto status = m_service.status(connection.id);
    for (const AiModelInfo &model : status.models) {
      QAction *action = menu->addAction(model.id);
      action->setToolTip(model.summary());
      action->setCheckable(true);
      action->setChecked(selected.connectionId == connection.id &&
                         selected.model == model.id);
      const AiSettings::TaskModel choice{connection.id, model.id};
      connect(action, &QAction::triggered, this, [this, choice]() {
        AiSettings settings = m_service.settings();
        // One model for both modes stays one model.
        const AiTask other =
            task() == AiTask::Agent ? AiTask::Chat : AiTask::Agent;
        const auto before = settings.tasks.value(task());
        const auto also = settings.tasks.value(other);
        if (!also.isSet() || (also.connectionId == before.connectionId &&
                              also.model == before.model))
          settings.tasks[other] = choice;
        settings.tasks[task()] = choice;
        m_service.setSettings(settings);
      });
    }
    if (status.models.isEmpty()) {
      const QString id = connection.id;
      menu->addAction(status.state == AiService::State::Checking
                          ? tr("Connecting…")
                          : tr("Connect to See Models"),
                      this, [this, id]() { m_service.check(id); });
    }
  }
  menu->setToolTipsVisible(true);
  menu->addSeparator();
  menu->addAction(tr("Set Up Local AI…"), this, &AiPanel::setupRequested);
  menu->addAction(tr("AI Preferences…"), this, &AiPanel::settingsRequested);
}
