#include "aisettingspage.h"

#include "../../ai/aichanges.h"
#include "../../ai/aichathistory.h"
#include "../../ai/aiextensions.h"
#include "../../ai/aitools.h"
#include "../dialogs/themedmessagebox.h"
#include "aisetupdialogs.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {

QLabel *heading(const QString &text, QWidget *parent) {
  auto *label = new QLabel(text, parent);
  QFont font = label->font();
  font.setBold(true);
  label->setFont(font);
  return label;
}

QLabel *note(const QString &text, QWidget *parent) {
  auto *label = new QLabel(text, parent);
  label->setWordWrap(true);
  return label;
}

QSpinBox *spin(int low, int high, const QString &suffix, QWidget *parent) {
  auto *box = new QSpinBox(parent);
  box->setRange(low, high);
  box->setSuffix(suffix);
  // Typing "4096" should not apply 4, 40 and 409 on the way.
  box->setKeyboardTracking(false);
  return box;
}

QTableWidget *table(const QStringList &headers, QWidget *parent) {
  auto *widget = new QTableWidget(0, headers.size(), parent);
  widget->setHorizontalHeaderLabels(headers);
  widget->verticalHeader()->hide();
  widget->setSelectionBehavior(QAbstractItemView::SelectRows);
  widget->setSelectionMode(QAbstractItemView::SingleSelection);
  widget->setEditTriggers(QAbstractItemView::NoEditTriggers);
  widget->horizontalHeader()->setStretchLastSection(true);
  widget->setFixedHeight(150);
  return widget;
}

QStringList list(const QString &text) {
  QStringList result;
  for (const QString &part : text.split(',', Qt::SkipEmptyParts)) {
    if (!part.trimmed().isEmpty())
      result << part.trimmed();
  }
  return result;
}

} // namespace

AiSettingsPage::AiSettingsPage(AiService &service, AiToolHost *tools,
                               AiExtensions *extensions, QWidget *parent)
    : QWidget(parent), m_service(service), m_tools(tools),
      m_extensions(extensions) {
  setObjectName("aiSettingsPage");
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(10);

  // Privacy
  m_offline =
      new QCheckBox(tr("Offline only: never contact another computer"), this);
  m_offline->setObjectName("aiOfflineOnly");
  layout->addWidget(m_offline);
  layout->addWidget(note(
      tr("With this on, AI features can only reach servers on this computer. "
         "With it off, you can also add servers elsewhere, and each one asks "
         "for your consent. This covers Lightpad itself; a server you run may "
         "have network access of its own."),
      this));

  // Servers
  layout->addWidget(heading(tr("Model servers"), this));
  m_servers = table({tr("Name"), tr("Address"), tr("State")}, this);
  m_servers->setObjectName("aiServers");
  m_servers->setAccessibleName(tr("Model servers"));
  layout->addWidget(m_servers);
  auto *serverButtons = new QHBoxLayout;
  auto *add = new QPushButton(tr("Add…"), this);
  add->setObjectName("aiServerAdd");
  m_edit = new QPushButton(tr("Edit…"), this);
  m_remove = new QPushButton(tr("Remove"), this);
  m_connect = new QPushButton(tr("Connect"), this);
  m_connect->setObjectName("aiServerConnect");
  m_disconnect = new QPushButton(tr("Disconnect"), this);
  for (QPushButton *button : {add, m_edit, m_remove, m_connect, m_disconnect})
    serverButtons->addWidget(button);
  serverButtons->addStretch();
  layout->addLayout(serverButtons);
  connect(add, &QPushButton::clicked, this, [this]() { editConnection({}); });
  connect(m_edit, &QPushButton::clicked, this,
          [this]() { editConnection(selectedConnection()); });
  connect(m_remove, &QPushButton::clicked, this, [this]() {
    const QString id = selectedConnection();
    apply([&id](AiSettings &settings) {
      settings.connections.removeIf(
          [&id](const AiConnection &entry) { return entry.id == id; });
    });
  });
  connect(m_connect, &QPushButton::clicked, this,
          [this]() { m_service.check(selectedConnection()); });
  connect(m_disconnect, &QPushButton::clicked, this,
          [this]() { m_service.disconnectConnection(selectedConnection()); });
  connect(m_servers, &QTableWidget::itemSelectionChanged, this, [this]() {
    const bool any = !selectedConnection().isEmpty();
    for (QPushButton *button : {m_edit, m_remove, m_connect, m_disconnect})
      button->setEnabled(any);
  });

  // Models
  layout->addWidget(heading(tr("Models"), this));
  layout->addWidget(note(tr("Connect a server to see its models. Each task "
                            "can use a different one."),
                         this));
  auto *models = new QFormLayout;
  for (AiTask task : AiTasks::all()) {
    auto *combo = new QComboBox(this);
    combo->setObjectName("aiModel_" + AiTasks::id(task));
    combo->setMinimumWidth(280);
    models->addRow(AiTasks::displayName(task), combo);
    m_models[task] = combo;
    connect(combo, &QComboBox::activated, this, [this, task, combo]() {
      const QStringList data = combo->currentData().toStringList();
      apply([&](AiSettings &settings) {
        if (data.size() == 2)
          settings.tasks[task] = {data[0], data[1]};
        else
          settings.tasks.remove(task);
      });
    });
  }
  layout->addLayout(models);
  auto *limits = new QFormLayout;
  m_context = spin(1024, 1 << 20, tr(" tokens"), this);
  m_output = spin(64, 1 << 16, tr(" tokens"), this);
  m_timeout = spin(5, 3600, tr(" s"), this);
  limits->addRow(tr("Context window to use"), m_context);
  limits->addRow(tr("Longest answer"), m_output);
  limits->addRow(tr("Wait for the first words"), m_timeout);
  layout->addLayout(limits);
  const auto bindSpin = [this](QSpinBox *box, int AiSettings::*member) {
    connect(box, &QSpinBox::valueChanged, this, [this, member](int value) {
      apply([&](AiSettings &settings) { settings.*member = value; });
    });
  };
  const auto bindText = [this](QLineEdit *edit, QString AiSettings::*member) {
    connect(edit, &QLineEdit::editingFinished, this, [this, edit, member]() {
      if (m_service.settings().*member != edit->text())
        apply([&](AiSettings &settings) { settings.*member = edit->text(); });
    });
  };
  const auto bindCheck = [this](QCheckBox *check, bool AiSettings::*member) {
    connect(check, &QCheckBox::toggled, this, [this, member](bool on) {
      apply([&](AiSettings &settings) { settings.*member = on; });
    });
  };
  bindCheck(m_offline, &AiSettings::offlineOnly);
  bindSpin(m_context, &AiSettings::contextTokens);
  bindSpin(m_output, &AiSettings::maxOutputTokens);
  bindSpin(m_timeout, &AiSettings::answerTimeoutSeconds);

  // Suggestions
  layout->addWidget(heading(tr("Suggestions while typing"), this));
  m_completion = new QCheckBox(tr("Suggest code at the cursor"), this);
  m_completion->setObjectName("aiCompletionEnabled");
  layout->addWidget(m_completion);
  layout->addWidget(note(tr("Tab accepts, Ctrl+Right accepts one word, Escape "
                            "dismisses. While this is on, the text around the "
                            "cursor goes to the suggestion model as you type."),
                         this));
  auto *suggest = new QFormLayout;
  m_debounce = spin(100, 5000, tr(" ms"), this);
  m_disabledLanguages = new QLineEdit(this);
  m_disabledLanguages->setPlaceholderText(tr("For example: md, plaintext"));
  suggest->addRow(tr("Wait after typing"), m_debounce);
  suggest->addRow(tr("Not in these languages"), m_disabledLanguages);
  layout->addLayout(suggest);
  bindCheck(m_completion, &AiSettings::completionEnabled);
  bindSpin(m_debounce, &AiSettings::completionDebounceMs);
  connect(m_disabledLanguages, &QLineEdit::editingFinished, this, [this]() {
    const QStringList languages = list(m_disabledLanguages->text());
    if (languages != m_service.settings().completionDisabledLanguages)
      apply([&](AiSettings &settings) {
        settings.completionDisabledLanguages = languages;
      });
  });

  // Context
  layout->addWidget(heading(tr("Project files"), this));
  layout->addWidget(note(
      tr("Files ignored by .gitignore or .aiignore, build folders and files "
         "that usually hold credentials are left out. Separate patterns with "
         "commas."),
      this));
  auto *files = new QFormLayout;
  m_exclude = new QLineEdit(this);
  m_exclude->setPlaceholderText("docs/internal/**, *.csv");
  m_include = new QLineEdit(this);
  m_include->setPlaceholderText(tr("Ignored files that may be used"));
  m_sensitive = new QLineEdit(this);
  m_sensitive->setPlaceholderText(
      tr("Files that look like credentials but are not"));
  m_maxFile = spin(1, 8192, tr(" KB"), this);
  files->addRow(tr("Never use"), m_exclude);
  files->addRow(tr("Use anyway"), m_include);
  files->addRow(tr("Not sensitive"), m_sensitive);
  files->addRow(tr("Largest file"), m_maxFile);
  layout->addLayout(files);
  bindText(m_exclude, &AiSettings::contextExclude);
  bindText(m_include, &AiSettings::contextInclude);
  bindText(m_sensitive, &AiSettings::allowedSensitive);
  bindSpin(m_maxFile, &AiSettings::maxFileKb);

  // Data on this computer
  layout->addWidget(heading(tr("Stored on this computer"), this));
  m_history = new QCheckBox(tr("Keep chats when Lightpad closes"), this);
  m_history->setObjectName("aiKeepHistory");
  layout->addWidget(m_history);
  bindCheck(m_history, &AiSettings::keepHistory);
  auto *data = new QHBoxLayout;
  auto *clearChats = new QPushButton(tr("Delete All Chats…"), this);
  auto *clearCheckpoints = new QPushButton(tr("Delete Checkpoints…"), this);
  data->addWidget(clearChats);
  data->addWidget(clearCheckpoints);
  data->addStretch();
  layout->addLayout(data);
  connect(clearChats, &QPushButton::clicked, this, [this]() {
    if (ThemedMessageBox::question(
            this, tr("Delete All Chats"),
            tr("Delete the saved chats of all projects?")) !=
        ThemedMessageBox::Yes)
      return;
    if (!AiChatHistory().clearAll())
      ThemedMessageBox::warning(this, tr("Delete All Chats"),
                                tr("Some chats could not be deleted."));
  });
  connect(clearCheckpoints, &QPushButton::clicked, this, [this]() {
    if (ThemedMessageBox::question(
            this, tr("Delete Checkpoints"),
            tr("Changes made by the agent can then no longer be reverted "
               "from the chat. Delete them?")) == ThemedMessageBox::Yes)
      AiCheckpointStore().clear();
  });

  // Agent
  layout->addWidget(heading(tr("Agent"), this));
  auto *agent = new QFormLayout;
  m_steps = spin(1, 200, tr(" steps"), this);
  m_minutes = spin(1, 240, tr(" minutes"), this);
  m_testRuns = spin(1, 20, tr(" times"), this);
  agent->addRow(tr("Stop after"), m_steps);
  agent->addRow(tr("Or after working for"), m_minutes);
  agent->addRow(tr("Repeat a failing test at most"), m_testRuns);
  layout->addLayout(agent);
  bindSpin(m_steps, &AiSettings::agentMaxSteps);
  bindSpin(m_minutes, &AiSettings::agentMaxMinutes);
  bindSpin(m_testRuns, &AiSettings::agentMaxTestRuns);
  if (m_tools) {
    layout->addWidget(note(tr("Tools that change files, run programs or come "
                              "from an extension always ask."),
                           this));
    m_permissions = table({tr("Tool"), tr("From"), tr("Permission")}, this);
    m_permissions->setObjectName("aiPermissions");
    m_permissions->setAccessibleName(tr("Tool permissions"));
    m_permissions->setFixedHeight(220);
    layout->addWidget(m_permissions);
  }

  // Extensions
  if (m_extensions) {
    layout->addWidget(heading(tr("Extensions"), this));
    m_extensionsEnabled =
        new QCheckBox(tr("Allow plugins and MCP servers"), this);
    m_extensionsEnabled->setObjectName("aiExtensionsEnabled");
    layout->addWidget(m_extensionsEnabled);
    layout->addWidget(
        note(tr("Plugins run inside Lightpad and MCP servers are programs on "
                "your computer, both with your rights. Only add ones you "
                "trust. Offline-only mode does not limit what they do "
                "themselves."),
             this));
    m_extensionList = new QListWidget(this);
    m_extensionList->setAccessibleName(tr("Extensions"));
    m_extensionList->setFixedHeight(110);
    layout->addWidget(m_extensionList);
    auto *buttons = new QHBoxLayout;
    auto *addServer = new QPushButton(tr("Add MCP Server…"), this);
    auto *removeServer = new QPushButton(tr("Remove"), this);
    auto *startServer = new QPushButton(tr("Start"), this);
    auto *stopServer = new QPushButton(tr("Stop"), this);
    for (QPushButton *button :
         {addServer, removeServer, startServer, stopServer})
      buttons->addWidget(button);
    buttons->addStretch();
    layout->addLayout(buttons);
    bindCheck(m_extensionsEnabled, &AiSettings::extensionsEnabled);
    const auto selected = [this]() {
      const auto *item = m_extensionList->currentItem();
      return item ? m_extensions->mcpClient(item->data(Qt::UserRole).toString())
                  : nullptr;
    };
    const auto update = [=]() {
      const AiMcpClient *client = selected();
      const bool running =
          client && (client->state() == AiMcpClient::State::Ready ||
                     client->state() == AiMcpClient::State::Starting);
      addServer->setEnabled(m_service.settings().extensionsEnabled);
      removeServer->setEnabled(client);
      startServer->setEnabled(client && !running);
      stopServer->setEnabled(running);
    };
    connect(m_extensionList, &QListWidget::itemSelectionChanged, this, update);
    connect(m_extensions, &AiExtensions::changed, this, [this, update]() {
      updateExtensions();
      update();
    });
    connect(&m_service, &AiService::settingsChanged, this, update);
    connect(startServer, &QPushButton::clicked, this, [selected]() {
      if (AiMcpClient *client = selected())
        client->start();
    });
    connect(stopServer, &QPushButton::clicked, this, [this, selected]() {
      if (AiMcpClient *client = selected()) {
        client->stop();
        updateExtensions();
      }
    });
    connect(removeServer, &QPushButton::clicked, this, [this, selected]() {
      if (const AiMcpClient *client = selected()) {
        const QString name = client->name();
        apply([&name](AiSettings &settings) {
          settings.mcpServers.removeIf(
              [&name](const auto &server) { return server.name == name; });
        });
      }
    });
    connect(addServer, &QPushButton::clicked, this, [this]() {
      StyledDialog dialog(this);
      dialog.setWindowTitle(tr("Add MCP Server"));
      dialog.setMinimumWidth(480);
      auto *form = new QFormLayout(&dialog);
      auto *name = new QLineEdit(&dialog);
      auto *command = new QLineEdit(&dialog);
      auto *environment = new QLineEdit(&dialog);
      command->setPlaceholderText("python3 /path/to/server.py");
      environment->setPlaceholderText(tr("Variables to pass on, if any"));
      form->addRow(tr("Name"), name);
      form->addRow(tr("Command"), command);
      form->addRow(tr("Environment"), environment);
      auto *box = new QDialogButtonBox(
          QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
      form->addRow(box);
      connect(box, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
      connect(box, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
      if (dialog.exec() != QDialog::Accepted)
        return;
      QStringList parts = QProcess::splitCommand(command->text());
      const QString label = name->text().trimmed();
      if (parts.isEmpty() || label.isEmpty() || m_extensions->mcpClient(label))
        return;
      const QString program = parts.takeFirst();
      apply([&](AiSettings &settings) {
        settings.mcpServers.append(
            {label, program, parts, list(environment->text())});
      });
    });
    update();
  }
  layout->addStretch();

  connect(&m_service, &AiService::settingsChanged, this, &AiSettingsPage::load);
  connect(&m_service, &AiService::statusChanged, this, [this]() {
    updateServers();
    updateModels();
  });
  load();
}

void AiSettingsPage::apply(const std::function<void(AiSettings &)> &change) {
  if (m_loading)
    return;
  AiSettings settings = m_service.settings();
  change(settings);
  m_service.setSettings(settings);
}

void AiSettingsPage::load() {
  m_loading = true;
  const AiSettings &settings = m_service.settings();
  m_offline->setChecked(settings.offlineOnly);
  m_context->setValue(settings.contextTokens);
  m_output->setValue(settings.maxOutputTokens);
  m_timeout->setValue(settings.answerTimeoutSeconds);
  m_completion->setChecked(settings.completionEnabled);
  m_debounce->setValue(settings.completionDebounceMs);
  m_disabledLanguages->setText(
      settings.completionDisabledLanguages.join(QLatin1String(", ")));
  m_exclude->setText(settings.contextExclude);
  m_include->setText(settings.contextInclude);
  m_sensitive->setText(settings.allowedSensitive);
  m_maxFile->setValue(settings.maxFileKb);
  m_history->setChecked(settings.keepHistory);
  m_steps->setValue(settings.agentMaxSteps);
  m_minutes->setValue(settings.agentMaxMinutes);
  m_testRuns->setValue(settings.agentMaxTestRuns);
  if (m_extensionsEnabled)
    m_extensionsEnabled->setChecked(settings.extensionsEnabled);
  updateServers();
  updateModels();
  updateExtensions();
  m_loading = false;
}

QString AiSettingsPage::selectedConnection() const {
  const auto rows = m_servers->selectionModel()->selectedRows();
  return rows.isEmpty() ? QString()
                        : m_servers->item(rows.first().row(), 0)
                              ->data(Qt::UserRole)
                              .toString();
}

void AiSettingsPage::updateServers() {
  const QString selected = selectedConnection();
  m_servers->setRowCount(0);
  for (const AiConnection &connection : m_service.settings().connections) {
    const auto status = m_service.status(connection.id);
    QString state;
    switch (status.state) {
    case AiService::State::Unknown:
      state = tr("Not checked");
      break;
    case AiService::State::Checking:
      state = tr("Connecting…");
      break;
    case AiService::State::Ready:
      state = tr("Connected, %n model(s)", nullptr, int(status.models.size()));
      break;
    case AiService::State::Failed:
    case AiService::State::Disconnected:
      state = status.message;
      break;
    }
    const int row = m_servers->rowCount();
    m_servers->insertRow(row);
    auto *name = new QTableWidgetItem(connection.name);
    name->setData(Qt::UserRole, connection.id);
    m_servers->setItem(row, 0, name);
    m_servers->setItem(
        row, 1,
        new QTableWidgetItem(
            connection.url.toString() +
            (connection.isLoopback() ? QString() : tr(" (remote)"))));
    auto *stateItem = new QTableWidgetItem(state);
    stateItem->setToolTip(state);
    m_servers->setItem(row, 2, stateItem);
    if (connection.id == selected ||
        (selected.isEmpty() && m_service.settings().connections.size() == 1))
      m_servers->selectRow(row);
  }
  m_servers->resizeColumnToContents(0);
  m_servers->resizeColumnToContents(1);
  const bool any = !selectedConnection().isEmpty();
  for (QPushButton *button : {m_edit, m_remove, m_connect, m_disconnect})
    button->setEnabled(any);
}

void AiSettingsPage::updateModels() {
  for (auto it = m_models.begin(); it != m_models.end(); ++it) {
    QComboBox *combo = it.value();
    const QSignalBlocker blocker(combo);
    combo->clear();
    combo->addItem(tr("None"));
    const auto selected = m_service.taskModel(it.key());
    int current = 0;
    for (const AiConnection &connection : m_service.settings().connections) {
      for (const AiModelInfo &model : m_service.status(connection.id).models) {
        if (connection.id == selected.connectionId &&
            model.id == selected.model)
          current = combo->count();
        combo->addItem(tr("%1 on %2").arg(model.id, connection.name),
                       QStringList{connection.id, model.id});
        combo->setItemData(combo->count() - 1, model.summary(),
                           Qt::ToolTipRole);
      }
    }
    if (current == 0 && selected.isSet()) {
      // Kept until the user picks another one.
      const QString problem = m_service.problem(it.key());
      current = combo->count();
      combo->addItem(problem.isEmpty()
                         ? m_service.describeTask(it.key())
                         : tr("%1 (not available)").arg(selected.model),
                     QStringList{selected.connectionId, selected.model});
      combo->setItemData(current, problem, Qt::ToolTipRole);
    }
    combo->setCurrentIndex(current);
    combo->setToolTip(combo->itemData(current, Qt::ToolTipRole).toString());
  }
}

void AiSettingsPage::updateExtensions() {
  if (m_permissions) {
    m_permissions->setRowCount(0);
    for (const AiTool &tool : m_tools->tools()) {
      const int row = m_permissions->rowCount();
      m_permissions->insertRow(row);
      auto *name = new QTableWidgetItem(tool.name);
      name->setToolTip(tool.description);
      m_permissions->setItem(row, 0, name);
      m_permissions->setItem(
          row, 1,
          new QTableWidgetItem(tool.source == QLatin1String("builtin")
                                   ? tr("Lightpad")
                                   : tool.source));
      auto *combo = new QComboBox(m_permissions);
      using Permission = AiSettings::Permission;
      constexpr int kAutomatic = -1; // Follows the choice in the panel.
      const bool automatic = m_tools->canApprove(tool);
      if (automatic)
        combo->addItem(tr("As in the panel"), kAutomatic);
      else if (AiToolHost::defaultPermission(tool) == Permission::Allow)
        combo->addItem(tr("Allow"), int(Permission::Allow));
      combo->addItem(tr("Ask"), int(Permission::Ask));
      combo->addItem(tr("Off"), int(Permission::Deny));
      const bool chosen =
          m_service.settings().toolPermissions.contains(tool.name);
      combo->setCurrentIndex(combo->findData(
          automatic && !chosen ? kAutomatic : int(m_tools->permission(tool))));
      connect(combo, &QComboBox::activated, this,
              [this, combo, tool = tool.name]() {
                const int choice = combo->currentData().toInt();
                // The table is rebuilt; let the combo box finish first.
                QMetaObject::invokeMethod(
                    this,
                    [this, tool, choice]() {
                      apply([&](AiSettings &settings) {
                        if (choice == kAutomatic)
                          settings.toolPermissions.remove(tool);
                        else
                          settings.toolPermissions[tool] = Permission(choice);
                      });
                    },
                    Qt::QueuedConnection);
              });
      m_permissions->setCellWidget(row, 2, combo);
    }
    m_permissions->resizeColumnToContents(0);
  }
  if (!m_extensionList)
    return;
  const QString selected =
      m_extensionList->currentItem()
          ? m_extensionList->currentItem()->data(Qt::UserRole).toString()
          : QString();
  m_extensionList->clear();
  for (const auto &status : m_extensions->status()) {
    auto *item = new QListWidgetItem(
        QStringLiteral("%1: %2").arg(status.name.isEmpty() ? status.source
                                                           : status.name,
                                     status.message),
        m_extensionList);
    item->setToolTip(status.source);
    item->setData(Qt::UserRole, status.name);
    if (!selected.isEmpty() && status.name == selected)
      m_extensionList->setCurrentItem(item);
  }
}

void AiSettingsPage::editConnection(const QString &id) {
  const AiConnection *known = m_service.settings().connection(id);
  AiConnectionDialog dialog(m_service, known ? *known : AiConnection(), this);
  if (dialog.exec() != QDialog::Accepted)
    return;
  const AiConnection edited = dialog.connection();
  apply([&](AiSettings &settings) {
    if (AiConnection *entry = settings.connection(edited.id))
      *entry = edited;
    else
      settings.connections.append(edited);
  });
  // Saving the dialog is the user asking for this server.
  m_service.check(edited.id);
}
