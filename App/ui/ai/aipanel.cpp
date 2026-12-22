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
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QStyle>
#include <QTextBrowser>
#include <QTimer>
#include <QToolButton>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace {

// Answers must not make the transcript load anything.
class Transcript : public QTextBrowser {
public:
  using QTextBrowser::QTextBrowser;

protected:
  QVariant loadResource(int, const QUrl &) override { return {}; }
  // Keeps the end in view when a card below takes up space.
  void resizeEvent(QResizeEvent *event) override {
    QScrollBar *bar = verticalScrollBar();
    const bool follow = bar->value() >= bar->maximum() - 30;
    QTextBrowser::resizeEvent(event);
    if (follow)
      bar->setValue(bar->maximum());
  }
};

// The arguments of a tool call in a few words. The full call is in the
// activity list.
QString callSummary(const AiEntry &entry) {
  const QJsonDocument document = QJsonDocument::fromJson(entry.detail.toUtf8());
  // Long calls are cut, which leaves no valid JSON.
  if (!document.isObject())
    return entry.detail.startsWith('{') ? QString() : entry.detail;
  const QJsonObject arguments = document.object();
  if (entry.tool == QLatin1String("update_plan"))
    return {};
  if (entry.tool == QLatin1String("propose_edit"))
    return arguments["summary"].toString();
  QStringList parts;
  for (const QJsonValue &value : arguments) {
    if (value.isString())
      parts << value.toString().simplified();
    else if (value.isDouble() || value.isBool())
      parts << value.toVariant().toString();
  }
  return parts.join(QLatin1String(", "));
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
  connect(m_chat, &AiConversation::textStreamed, this, [this]() {
    if (!m_redraw->isActive())
      m_redraw->start();
  });
  connect(m_chat, &AiConversation::cleared, this, [this]() {
    setNotice({});
    redrawAll();
  });
  connect(m_chat, &AiConversation::stateChanged, this, &AiPanel::updateState);
  connect(m_chat, &AiConversation::finished, this, [this]() {
    saveChat();
    updateState();
  });

  const auto applySettings = [this]() {
    const AiSettings &settings = m_service.settings();
    m_host->setPermissions(settings.toolPermissions);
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
  layout->setContentsMargins(6, 4, 6, 6);
  layout->setSpacing(5);

  auto *top = new QHBoxLayout;
  m_modeCombo = new QComboBox(this);
  m_modeCombo->setObjectName("aiMode");
  m_modeCombo->setAccessibleName(tr("Mode"));
  m_modeCombo->addItem(tr("Chat"));
  m_modeCombo->addItem(tr("Agent"));
  m_modeCombo->setItemData(
      0, tr("Answers questions. Cannot change or run anything."),
      Qt::ToolTipRole);
  m_modeCombo->setItemData(1,
                           tr("Works on the project with tools. Asks before it "
                              "changes a file or runs something."),
                           Qt::ToolTipRole);
  m_modelButton = toolButton(QString(), "aiModelButton", this);
  m_modelButton->setPopupMode(QToolButton::InstantPopup);
  m_modelButton->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_modelButton->installEventFilter(this);
  m_newButton = toolButton(tr("New"), "aiNewChat", this);
  m_newButton->setToolTip(tr("Start a new chat"));
  m_historyButton = toolButton(tr("History"), "aiHistory", this);
  m_historyButton->setPopupMode(QToolButton::InstantPopup);
  m_moreButton = toolButton(QStringLiteral("⋯"), "aiMore", this);
  m_moreButton->setAccessibleName(tr("More"));
  m_moreButton->setPopupMode(QToolButton::InstantPopup);
  top->addWidget(m_modeCombo);
  top->addWidget(m_modelButton, 1);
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

  m_transcript = new Transcript(this);
  m_transcript->setObjectName("aiTranscript");
  m_transcript->setAccessibleName(tr("Conversation"));
  m_transcript->setOpenLinks(false);
  m_transcript->setFrameShape(QFrame::NoFrame);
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

  m_chips = new QWidget(this);
  m_chipLayout = new QHBoxLayout(m_chips);
  m_chipLayout->setContentsMargins(0, 0, 0, 0);
  m_chipLayout->setSpacing(4);
  layout->addWidget(m_chips);

  m_input = new QPlainTextEdit(this);
  m_input->setObjectName("aiInput");
  m_input->setAccessibleName(tr("Message"));
  m_input->setPlaceholderText(
      tr("Ask a question. Use @path or @path:10-20 to add a file."));
  m_input->setTabChangesFocus(true);
  m_input->setFixedHeight(84);
  m_input->installEventFilter(this);
  layout->addWidget(m_input);

  auto *bottom = new QHBoxLayout;
  m_addButton = toolButton(tr("Add"), "aiAddContext", this);
  m_addButton->setToolTip(tr("Add context to the message"));
  m_addButton->setPopupMode(QToolButton::InstantPopup);
  m_previewButton = toolButton(QString(), "aiPreviewContext", this);
  m_previewButton->setToolTip(tr("Show exactly what is sent"));
  m_autoButton = toolButton(QString(), "aiAutoApprove", this);
  m_autoButton->setPopupMode(QToolButton::InstantPopup);
  m_stateLabel = new QLabel(this);
  m_stateLabel->setObjectName("aiState");
  m_stateLabel->setTextFormat(Qt::PlainText);
  m_stateLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_regenerateButton = toolButton(tr("Ask Again"), "aiRegenerate", this);
  m_pauseButton = toolButton(tr("Pause"), "aiPause", this);
  m_sendButton = new QPushButton(tr("Send"), this);
  m_sendButton->setObjectName("aiSend");
  bottom->addWidget(m_addButton);
  bottom->addWidget(m_previewButton);
  bottom->addWidget(m_autoButton);
  bottom->addWidget(m_stateLabel, 1);
  bottom->addWidget(m_regenerateButton);
  bottom->addWidget(m_pauseButton);
  bottom->addWidget(m_sendButton);
  layout->addLayout(bottom);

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
    updateState();
  });
  connect(m_modeCombo, &QComboBox::currentIndexChanged, this,
          &AiPanel::updateState);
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
    connect(action, &QAction::triggered, this, [this, what]() {
      if (what == Auto::EditsAndCommands && m_host->autoApprove() != what &&
          ThemedMessageBox::question(
              this, tr("Approve Automatically"),
              tr("The agent will change files and run commands without asking "
                 "you. Commands are not confined to the project and may not "
                 "be possible to undo, and a text the model reads may try to "
                 "mislead it.\n\nUse this only in a project you could restore. "
                 "It ends when you open another project or close Lightpad."),
              ThemedMessageBox::Yes | ThemedMessageBox::No,
              ThemedMessageBox::No) != ThemedMessageBox::Yes)
        return;
      setAutoApprove(what);
    });
    connect(menu, &QMenu::aboutToShow, action, [this, action, what]() {
      action->setChecked(m_host->autoApprove() == what);
    });
  };
  add(Auto::Nothing, tr("Ask First"),
      tr("Shows every change and command before it happens."));
  add(Auto::Edits, tr("Approve Edits"),
      tr("Changes files right away. Each change can be reverted. Asks before "
         "it runs something."));
  add(Auto::EditsAndCommands, tr("Approve Edits and Commands…"),
      tr("Also runs tests and commands right away. Still asks for database "
         "access and tools of extensions."));
  m_autoButton->setMenu(menu);
}

void AiPanel::setAutoApprove(AiToolHost::AutoApprove what) {
  m_host->setAutoApprove(what);
  updateState();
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
          "QLabel#aiState { color: %3; }"
          "QToolButton { color: %2; border: none; padding: 3px 7px;"
          " border-radius: 4px; background: transparent; }"
          "QToolButton:hover { background: %4; }"
          "QToolButton:disabled { color: %3; }"
          "QToolButton#aiAutoApprove[automatic=\"true\"] { color: %8;"
          " font-weight: bold; }"
          "QToolButton::menu-indicator { image: none; }"
          "QTextBrowser#aiTranscript, QPlainTextEdit { background: %5;"
          " color: %2; border: 1px solid %6; border-radius: 4px; }"
          "QFrame#aiBanner, QFrame#aiApproval { border: 1px solid %7;"
          " border-radius: 6px; background: %4; }")
          .arg(colors.surfaceBase.name(), colors.textPrimary.name(),
               colors.textMuted.name(), colors.surfaceRaised.name(),
               colors.editorBg.name(), colors.borderDefault.name(),
               colors.accentPrimary.name(), colors.statusWarning.name()));
  for (QPushButton *button : {m_bannerButton, m_reviewButton, m_refuseButton})
    button->setStyleSheet(UIStyleHelper::secondaryButtonStyle(theme));
  for (QPushButton *button : {m_approveButton, m_sendButton})
    button->setStyleSheet(UIStyleHelper::primaryButtonStyle(theme));
  m_approvalWarning->setStyleSheet(
      UIStyleHelper::toneLabelStyle(theme, UIStyleHelper::Tone::Warning));
  redrawAll();
}

void AiPanel::setContentFont(const QFont &font) {
  m_font = font;
  m_approvalDetail->setFont(font);
  m_approvalDiff->setFont(font);
  redrawAll();
}

QString AiPanel::entryHtml(int index) const {
  const AiEntry &entry = m_chat->entries()[index];
  const ThemeColors &colors = ThemeEngine::instance().activeTheme().colors;
  AiMarkdown::Style style;
  style.codeBackground = colors.surfaceRaised;
  style.link = colors.accentPrimary;
  style.muted = colors.textMuted;
  style.codeFont = m_font.family();
  const auto span = [](const QColor &color, const QString &html) {
    return QStringLiteral("<span style=\"color:%1\">%2</span>")
        .arg(color.name(), html);
  };
  const auto link = [&](const QString &target, const QString &label) {
    return QStringLiteral("<a href=\"%1\" style=\"color:%2\">%3</a>")
        .arg(target, colors.accentPrimary.name(), label.toHtmlEscaped());
  };
  QString html;
  switch (entry.kind) {
  case AiEntry::Kind::User: {
    html = QStringLiteral("<p><b>%1</b></p><p>%2</p>")
               .arg(tr("You"), entry.text.toHtmlEscaped().replace(
                                   '\n', QLatin1String("<br>")));
    QStringList sources;
    for (const AiContextItem &item : entry.references) {
      if (!item.included)
        continue;
      sources << (item.relative.isEmpty()
                      ? item.title.toHtmlEscaped()
                      : link(QStringLiteral("lightpad:open?path=%1&line=%2")
                                 .arg(QString::fromLatin1(
                                     QUrl::toPercentEncoding(item.relative)))
                                 .arg(qMax(1, item.startLine)),
                             item.kind == AiContextItem::Kind::File
                                 ? item.location()
                                 : item.title));
    }
    if (!sources.isEmpty())
      html += QStringLiteral("<p><small>%1</small></p>")
                  .arg(span(colors.textMuted,
                            tr("With: %1").arg(sources.join(", "))));
    break;
  }
  case AiEntry::Kind::Assistant: {
    html = QStringLiteral("<p><b>%1</b> <small>%2</small></p>")
               .arg(tr("Assistant"),
                    span(colors.textMuted, entry.model.toHtmlEscaped()));
    if (entry.text.isEmpty() && entry.status == AiEntry::Status::Running)
      html += span(colors.textMuted, tr("Thinking…"));
    else
      html += AiMarkdown::toHtml(entry.text, style, index, true);
    if (entry.status == AiEntry::Status::Cancelled)
      html += QStringLiteral("<p>%1</p>")
                  .arg(span(colors.textMuted, tr("(stopped)")));
    break;
  }
  case AiEntry::Kind::Tool: {
    const QColor color =
        entry.status == AiEntry::Status::Ok        ? colors.statusSuccess
        : entry.status == AiEntry::Status::Running ? colors.textMuted
                                                   : colors.statusWarning;
    static const char *states[] = {QT_TR_NOOP("running"), QT_TR_NOOP("done"),
                                   QT_TR_NOOP("failed"), QT_TR_NOOP("refused"),
                                   QT_TR_NOOP("stopped")};
    QString state = tr(states[int(entry.status)]);
    if (entry.elapsedMs > 0)
      state += QStringLiteral(", ") + seconds(entry.elapsedMs);
    html =
        QStringLiteral("<p><small>%1 <b>%2</b> %3</small></p>")
            .arg(span(color, QStringLiteral("●")), entry.tool.toHtmlEscaped(),
                 span(colors.textMuted, AiRedactor::redact(callSummary(entry))
                                                .left(160)
                                                .toHtmlEscaped() +
                                            QStringLiteral(" — ") + state));
    // Results matter to the user when something went wrong or was tested.
    if (!entry.text.isEmpty() && (entry.status == AiEntry::Status::Failed ||
                                  entry.tool == QLatin1String("run_tests") ||
                                  entry.tool == QLatin1String("run_command")))
      html += AiMarkdown::toHtml(
          entry.tool == QLatin1String("run_command")
              ? QStringLiteral("~~~~~~\n%1\n~~~~~~").arg(entry.text.right(3000))
              : entry.text.left(3000),
          style, index, false);
    if (const QString diff = m_unseenDiffs.value(entry.checkpointId);
        !diff.isEmpty())
      html += AiMarkdown::diffToHtml(diff, style, colors.statusSuccess,
                                     colors.statusError);
    if (!entry.checkpointId.isEmpty())
      html += QStringLiteral("<p><small>%1</small></p>")
                  .arg(link(QStringLiteral("lightpad:revert?id=%1")
                                .arg(entry.checkpointId),
                            tr("Revert this change")));
    break;
  }
  case AiEntry::Kind::Note:
    html = QStringLiteral("<p>%1</p>")
               .arg(span(entry.status == AiEntry::Status::Failed
                             ? colors.statusError
                             : colors.textMuted,
                         entry.text.toHtmlEscaped()));
    break;
  }
  return html;
}

void AiPanel::appendEntry(int index) {
  QScrollBar *bar = m_transcript->verticalScrollBar();
  const bool follow = bar->value() >= bar->maximum() - 30;
  if (index == 0)
    m_transcript->clear();
  QTextCursor cursor(m_transcript->document());
  cursor.movePosition(QTextCursor::End);
  if (index > 0)
    cursor.insertBlock(QTextBlockFormat(), QTextCharFormat());
  m_lastStart = cursor.position();
  cursor.insertHtml(entryHtml(index));
  if (follow)
    bar->setValue(bar->maximum());
}

void AiPanel::redrawLast() {
  const int last = m_chat->entries().size() - 1;
  if (last < 0)
    return;
  m_redraw->stop();
  QScrollBar *bar = m_transcript->verticalScrollBar();
  const bool follow = bar->value() >= bar->maximum() - 30;
  const int before = bar->value();
  QTextCursor cursor(m_transcript->document());
  cursor.beginEditBlock();
  cursor.setPosition(
      qMin(m_lastStart, m_transcript->document()->characterCount() - 1));
  cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
  cursor.removeSelectedText();
  cursor.setBlockFormat(QTextBlockFormat());
  cursor.insertHtml(entryHtml(last));
  cursor.endEditBlock();
  bar->setValue(follow ? bar->maximum() : before);
}

void AiPanel::redrawAll() {
  m_redraw->stop();
  m_transcript->clear();
  m_lastStart = 0;
  const int count = m_chat->entries().size();
  if (count == 0) {
    m_transcript->setHtml(
        QStringLiteral("<p style=\"color:%1\">%2</p>")
            .arg(ThemeEngine::instance().activeTheme().colors.textMuted.name(),
                 tr("Ask about your code. Only what is listed below the "
                    "conversation is sent along with your message.")
                     .toHtmlEscaped()));
    return;
  }
  for (int i = 0; i < count; ++i)
    appendEntry(i);
}

// --- State -----------------------------------------------------------------

AiConversation::Mode AiPanel::mode() const {
  return m_modeCombo->currentIndex() == 1 ? AiConversation::Mode::Agent
                                          : AiConversation::Mode::Chat;
}

AiTask AiPanel::task() const {
  return mode() == AiConversation::Mode::Agent ? AiTask::Agent : AiTask::Chat;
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
  const bool highlight = automatic != AiToolHost::AutoApprove::Nothing;
  if (m_autoButton->property("automatic").toBool() != highlight) {
    m_autoButton->setProperty("automatic", highlight);
    m_autoButton->style()->unpolish(m_autoButton);
    m_autoButton->style()->polish(m_autoButton);
  }
  const QString model = m_service.describeTask(task());
  m_modelButton->setText(m_modelButton->fontMetrics().elidedText(
      model, Qt::ElideRight, qMax(60, m_modelButton->width() - 16)));
  m_modelButton->setToolTip(model + '\n' + m_service.model(task()).summary());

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
  // The question itself and some of the earlier chat need room too.
  const int budget = m_service.promptBudget(task());
  return context.build(
      qMax(256, budget - AiContextBuilder::estimateTokens(message) - 400));
}

void AiPanel::updateCounts() {
  const AiContextBundle bundle = buildContext(m_input->toPlainText());
  int left = 0;
  for (const AiContextItem &item : bundle.items)
    left += !item.included || item.truncated;
  QString text =
      bundle.isEmpty() ? tr("No context") : tr("~%1 tokens").arg(bundle.used);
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
         "I approve, the test is run again and you get the result (at most "
         "%2 times).")
          .arg(target.describe())
          .arg(attempts),
      context.build(m_service.promptBudget(AiTask::Agent) / 2),
      AiConversation::Mode::Agent);
}

bool AiPanel::eventFilter(QObject *object, QEvent *event) {
  if (object == m_modelButton && event->type() == QEvent::Resize)
    QMetaObject::invokeMethod(this, &AiPanel::updateState,
                              Qt::QueuedConnection);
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
  // It was allowed for the other project.
  setAutoApprove(AiToolHost::AutoApprove::Nothing);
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
