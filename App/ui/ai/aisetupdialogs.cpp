#include "aisetupdialogs.h"

#include "../dialogs/themedmessagebox.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QUuid>
#include <QVBoxLayout>

namespace {

QString newConnectionId() {
  return QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
}

QString yesNo(AiSupport support) {
  switch (support) {
  case AiSupport::Yes:
    return QObject::tr("Yes");
  case AiSupport::No:
    return QObject::tr("No");
  case AiSupport::Unknown:
    break;
  }
  return QObject::tr("Unknown");
}

} // namespace

// --- Connection ------------------------------------------------------------

AiConnectionDialog::AiConnectionDialog(AiService &service,
                                       const AiConnection &connection,
                                       QWidget *parent)
    : StyledDialog(parent), m_service(service), m_connection(connection) {
  setObjectName("aiConnectionDialog");
  setWindowTitle(connection.id.isEmpty() ? tr("Add Model Server")
                                         : tr("Edit Model Server"));
  setMinimumWidth(520);
  if (m_connection.id.isEmpty())
    m_connection.id = newConnectionId();
  auto *layout = new QVBoxLayout(this);
  auto *form = new QFormLayout;
  m_type = new QComboBox(this);
  m_type->setObjectName("aiConnectionType");
  for (const AiProviderType &type : m_service.providers().types())
    m_type->addItem(type.displayName, type.id);
  m_name = new QLineEdit(connection.name, this);
  m_name->setObjectName("aiConnectionName");
  m_url = new QLineEdit(connection.url.toString(), this);
  m_url->setObjectName("aiConnectionUrl");
  m_keyVariable = new QLineEdit(connection.apiKeyEnv, this);
  m_keyVariable->setPlaceholderText(tr("Usually empty for local servers"));
  m_sessionKey = new QLineEdit(connection.sessionKey, this);
  m_sessionKey->setEchoMode(QLineEdit::Password);
  m_sessionKey->setPlaceholderText(tr("Forgotten when Lightpad closes"));
  form->addRow(tr("Type"), m_type);
  form->addRow(tr("Name"), m_name);
  form->addRow(tr("Address"), m_url);
  form->addRow(tr("API key from environment variable"), m_keyVariable);
  form->addRow(tr("Or API key for this session"), m_sessionKey);
  layout->addLayout(form);
  m_approve = new QCheckBox(this);
  m_approve->setObjectName("aiConnectionApprove");
  layout->addWidget(m_approve);
  m_message = new QLabel(this);
  m_message->setObjectName("aiConnectionMessage");
  m_message->setTextFormat(Qt::PlainText);
  m_message->setWordWrap(true);
  layout->addWidget(m_message);

  auto *buttons = new QHBoxLayout;
  m_test = new QPushButton(tr("Test"), this);
  auto *cancel = new QPushButton(tr("Cancel"), this);
  m_save = new QPushButton(tr("Save"), this);
  m_save->setObjectName("aiConnectionSave");
  styleSecondaryButton(m_test);
  styleSecondaryButton(cancel);
  stylePrimaryButton(m_save);
  buttons->addWidget(m_test);
  buttons->addStretch();
  buttons->addWidget(cancel);
  buttons->addWidget(m_save);
  layout->addLayout(buttons);
  connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
  connect(m_save, &QPushButton::clicked, this, &QDialog::accept);
  connect(m_test, &QPushButton::clicked, this, &AiConnectionDialog::test);

  if (!connection.provider.isEmpty()) {
    const int row = m_type->findData(connection.provider);
    if (row < 0)
      m_type->addItem(tr("%1 (not available)").arg(connection.provider),
                      connection.provider);
    m_type->setCurrentIndex(m_type->findData(connection.provider));
  }
  const auto useDefaults = [this]() {
    const AiProviderType *type =
        m_service.providers().find(m_type->currentData().toString());
    if (!type)
      return;
    bool untouched = m_url->text().isEmpty();
    for (const AiProviderType &other : m_service.providers().types())
      untouched = untouched || m_url->text() == other.defaultUrl.toString();
    if (untouched)
      m_url->setText(type->defaultUrl.toString());
  };
  connect(m_type, &QComboBox::currentIndexChanged, this, useDefaults);
  if (connection.provider.isEmpty())
    useDefaults();
  m_approve->setChecked(!connection.approvedOrigin.isEmpty() &&
                        connection.approvedOrigin ==
                            AiNetworkPolicy::origin(connection.url));
  connect(m_url, &QLineEdit::textChanged, this, [this]() {
    // Consent is for one address.
    m_approve->setChecked(false);
    update();
  });
  connect(m_approve, &QCheckBox::toggled, this, &AiConnectionDialog::update);
  update();
}

void AiConnectionDialog::update() {
  const QUrl url(m_url->text().trimmed(), QUrl::StrictMode);
  QString reason;
  const bool usable = AiNetworkPolicy::isUsable(url, &reason);
  const bool remote = usable && !AiNetworkPolicy::isLoopback(url);
  const bool offline = m_service.settings().offlineOnly;
  m_approve->setVisible(remote);
  m_approve->setEnabled(!offline);
  m_approve->setText(tr("My code and messages may be sent to %1")
                         .arg(AiNetworkPolicy::origin(url)));
  const bool blocked = remote && (offline || !m_approve->isChecked());
  m_save->setEnabled(usable && !blocked);
  m_test->setEnabled(usable && !blocked);
  if (!usable)
    m_message->setText(reason);
  else if (remote && offline)
    m_message->setText(tr("This server is not on this computer. Turn off "
                          "\"Offline only\" in Preferences > AI first."));
  else if (remote)
    m_message->setText(tr("This server is not on this computer. Prompts, "
                          "with the code they contain, leave your machine."));
  else
    m_message->setText(tr("This server is on this computer."));
  styleToneLabel(m_message, blocked || !usable || remote
                                ? UIStyleHelper::Tone::Warning
                                : UIStyleHelper::Tone::Neutral);
}

AiConnection AiConnectionDialog::connection() const {
  AiConnection result = m_connection;
  result.url = QUrl(m_url->text().trimmed(), QUrl::StrictMode);
  result.provider = m_type->currentData().toString();
  result.name = m_name->text().trimmed();
  if (result.name.isEmpty())
    result.name = m_type->currentText().section(" (", 0, 0);
  result.apiKeyEnv = m_keyVariable->text().trimmed();
  result.sessionKey = m_sessionKey->text();
  result.approvedOrigin =
      !AiNetworkPolicy::isLoopback(result.url) && m_approve->isChecked()
          ? AiNetworkPolicy::origin(result.url)
          : QString();
  return result;
}

void AiConnectionDialog::test() {
  if (m_reply)
    return;
  m_test->setEnabled(false);
  m_message->setText(tr("Asking the server for its models…"));
  m_reply = m_service.probe(connection());
  connect(m_reply, &AiReply::finished, this, [this](const AiResult &result) {
    m_reply = nullptr;
    m_test->setEnabled(true);
    styleToneLabel(m_message, result.ok() ? UIStyleHelper::Tone::Success
                                          : UIStyleHelper::Tone::Error);
    m_message->setText(result.ok() ? tr("It works: %n model(s) found.", nullptr,
                                        int(result.models.size()))
                                   : result.error.message);
  });
}

// --- Setup -----------------------------------------------------------------

AiSetupDialog::AiSetupDialog(AiService &service, QWidget *parent)
    : StyledDialog(parent), m_service(service),
      m_candidates(defaultCandidates()) {
  setObjectName("aiSetupDialog");
  setWindowTitle(tr("Set Up Local AI"));
  resize(620, 560);
  auto *layout = new QVBoxLayout(this);
  auto *title = new QLabel(tr("AI that runs on your computer"), this);
  styleTitleLabel(title);
  layout->addWidget(title);
  auto *intro = new QLabel(
      tr("Lightpad works with a model server that you run yourself. No "
         "account is needed, and in offline-only mode, which is on by "
         "default, prompts are only sent to this computer.\n\n"
         "1. Install a server, such as Ollama from ollama.com.\n"
         "2. Download a model, for example:  ollama pull qwen2.5-coder:7b\n"
         "3. Let Lightpad look for it. It asks ports 11434, 1234 and 8080 on "
         "this computer and nothing else."),
      this);
  intro->setWordWrap(true);
  intro->setTextInteractionFlags(Qt::TextSelectableByMouse);
  layout->addWidget(intro);
  m_search = new QPushButton(tr("Look for Local Servers"), this);
  m_search->setObjectName("aiSetupSearch");
  styleSecondaryButton(m_search);
  layout->addWidget(m_search, 0, Qt::AlignLeft);
  m_message = new QLabel(this);
  m_message->setObjectName("aiSetupMessage");
  m_message->setTextFormat(Qt::PlainText);
  m_message->setWordWrap(true);
  layout->addWidget(m_message);
  auto *form = new QFormLayout;
  m_model = new QComboBox(this);
  m_model->setObjectName("aiSetupModel");
  m_completionModel = new QComboBox(this);
  m_completionModel->setObjectName("aiSetupCompletionModel");
  m_completionModel->addItem(tr("Off"));
  form->addRow(tr("Model for chat, edits and the agent"), m_model);
  form->addRow(tr("Model for suggestions while typing"), m_completionModel);
  layout->addLayout(form);
  m_output = new QPlainTextEdit(this);
  m_output->setObjectName("aiSetupOutput");
  m_output->setReadOnly(true);
  m_output->setPlaceholderText(tr("\"Try It\" shows an answer here."));
  layout->addWidget(m_output, 1);
  auto *buttons = new QHBoxLayout;
  m_try = new QPushButton(tr("Try It"), this);
  m_try->setObjectName("aiSetupTry");
  auto *close = new QPushButton(tr("Close"), this);
  m_save = new QPushButton(tr("Use This Model"), this);
  m_save->setObjectName("aiSetupSave");
  styleSecondaryButton(m_try);
  styleSecondaryButton(close);
  stylePrimaryButton(m_save);
  buttons->addWidget(m_try);
  buttons->addStretch();
  buttons->addWidget(close);
  buttons->addWidget(m_save);
  layout->addLayout(buttons);
  m_try->setEnabled(false);
  m_save->setEnabled(false);
  connect(m_search, &QPushButton::clicked, this, &AiSetupDialog::search);
  connect(m_try, &QPushButton::clicked, this, &AiSetupDialog::tryIt);
  connect(m_save, &QPushButton::clicked, this, [this]() {
    save();
    accept();
  });
  connect(close, &QPushButton::clicked, this, &QDialog::reject);
}

AiSetupDialog::~AiSetupDialog() { cancelReplies(); }

QList<AiSetupDialog::Candidate> AiSetupDialog::defaultCandidates() {
  return {{"Ollama", "ollama", QUrl("http://127.0.0.1:11434")},
          {"LM Studio", "openai-compatible", QUrl("http://127.0.0.1:1234/v1")},
          {"llama.cpp", "openai-compatible", QUrl("http://127.0.0.1:8080/v1")}};
}

void AiSetupDialog::cancelReplies() {
  const auto replies = std::exchange(m_replies, {});
  for (const QPointer<AiReply> &reply : replies) {
    if (reply) {
      reply->disconnect(this);
      reply->cancel();
    }
  }
}

void AiSetupDialog::setMessage(const QString &text, bool error) {
  m_message->setText(text);
  styleToneLabel(m_message, error ? UIStyleHelper::Tone::Warning
                                  : UIStyleHelper::Tone::Neutral);
}

void AiSetupDialog::search() {
  cancelReplies();
  m_model->clear();
  m_completionModel->clear();
  m_completionModel->addItem(tr("Off"));
  m_found = 0;
  m_open = m_candidates.size();
  m_search->setEnabled(false);
  setMessage(tr("Looking…"));
  for (const Candidate &candidate : std::as_const(m_candidates)) {
    AiConnection connection;
    connection.provider = candidate.provider;
    connection.url = candidate.url;
    AiReply *reply = m_service.probe(connection);
    m_replies.append(reply);
    connect(reply, &AiReply::finished, this,
            [this, candidate](const AiResult &result) {
              if (result.ok()) {
                ++m_found;
                found(candidate, result.models);
              }
              if (--m_open > 0)
                return;
              m_search->setEnabled(true);
              if (m_found == 0)
                setMessage(tr("No model server answered. Start one, then look "
                              "again. For another address, use Preferences > "
                              "AI."),
                           true);
              else if (m_model->count() == 0)
                setMessage(tr("A server is running but has no models yet. "
                              "Download one, for example with:  ollama pull "
                              "qwen2.5-coder:7b"),
                           true);
              else
                setMessage(tr("Found %n model(s).", nullptr, m_model->count()));
            });
  }
}

void AiSetupDialog::found(const Candidate &candidate,
                          const QList<AiModelInfo> &models) {
  const int server = int(std::find_if(m_candidates.begin(), m_candidates.end(),
                                      [&](const Candidate &other) {
                                        return other.url == candidate.url;
                                      }) -
                         m_candidates.begin());
  for (const AiModelInfo &model : models) {
    const QString label = tr("%1 on %2").arg(model.id, candidate.name);
    const QStringList data{QString::number(server), model.id};
    m_model->addItem(label, data);
    m_completionModel->addItem(label, data);
  }
  m_try->setEnabled(m_model->count() > 0);
  m_save->setEnabled(m_model->count() > 0);
}

void AiSetupDialog::save() {
  AiSettings settings = m_service.settings();
  const auto use = [&](const QComboBox *combo, const QList<AiTask> &tasks) {
    const QStringList data = combo->currentData().toStringList();
    if (data.size() != 2)
      return;
    const Candidate candidate = m_candidates[data[0].toInt()];
    QString id;
    for (const AiConnection &known : std::as_const(settings.connections)) {
      if (known.url == candidate.url && known.provider == candidate.provider)
        id = known.id;
    }
    if (id.isEmpty()) {
      AiConnection connection;
      connection.id = id = newConnectionId();
      connection.name = candidate.name;
      connection.provider = candidate.provider;
      connection.url = candidate.url;
      settings.connections.append(connection);
    }
    for (AiTask task : tasks)
      settings.tasks[task] = {id, data[1]};
  };
  use(m_model, {AiTask::Chat, AiTask::Edit, AiTask::Agent});
  use(m_completionModel, {AiTask::Completion});
  settings.completionEnabled = m_completionModel->currentIndex() > 0;
  m_service.setSettings(settings);
  for (const AiConnection &connection :
       std::as_const(m_service.settings().connections)) {
    if (m_service.status(connection.id).state == AiService::State::Unknown &&
        connection.isLoopback())
      m_service.check(connection.id);
  }
}

void AiSetupDialog::tryIt() {
  save();
  m_output->clear();
  m_try->setEnabled(false);
  setMessage(tr("Loading the model can take a while the first time…"));
  AiChatRequest request;
  request.messages = {
      AiMessage::user("In two short sentences: what is a hash map good for?")};
  request.sampling.maxTokens = 160;
  AiReply *reply = m_service.chat(AiTask::Chat, request);
  m_replies.append(reply);
  connect(reply, &AiReply::textReceived, this, [this](const QString &text) {
    m_output->moveCursor(QTextCursor::End);
    m_output->insertPlainText(text);
  });
  connect(reply, &AiReply::finished, this, [this](const AiResult &result) {
    m_try->setEnabled(true);
    setMessage(result.ok() ? tr("It works. This answer came from your own "
                                "computer.")
                           : result.error.message,
               !result.ok());
  });
}

// --- Workbench -------------------------------------------------------------

AiWorkbenchDialog::AiWorkbenchDialog(AiService &service, QWidget *parent)
    : StyledDialog(parent), m_service(service), m_benchmark(service) {
  setObjectName("aiWorkbenchDialog");
  setWindowTitle(tr("Model Workbench"));
  resize(980, 640);
  auto *layout = new QVBoxLayout(this);
  auto *intro = new QLabel(
      tr("Runs a few small coding prompts on the models you check, one after "
         "the other, with temperature 0 and a fixed seed. Results stay on "
         "this computer."),
      this);
  intro->setWordWrap(true);
  styleSubduedLabel(intro);
  layout->addWidget(intro);

  m_models = new QTableWidget(this);
  m_models->setObjectName("aiWorkbenchModels");
  m_models->setAccessibleName(tr("Models"));
  m_models->setColumnCount(6);
  m_models->setHorizontalHeaderLabels({tr("Model"), tr("Server"), tr("Size"),
                                       tr("Context (reported)"), tr("Tools"),
                                       tr("Fill-in-the-middle")});
  m_models->verticalHeader()->hide();
  m_models->setEditTriggers(QAbstractItemView::NoEditTriggers);
  layout->addWidget(m_models, 1);

  auto *controls = new QHBoxLayout;
  m_refresh = new QPushButton(tr("Refresh Models"), this);
  m_rounds = new QSpinBox(this);
  m_rounds->setRange(1, 10);
  m_rounds->setPrefix(tr("Rounds: "));
  m_run = new QPushButton(this);
  m_run->setObjectName("aiWorkbenchRun");
  m_clear = new QPushButton(tr("Clear Results"), this);
  styleSecondaryButton(m_refresh);
  stylePrimaryButton(m_run);
  styleSecondaryButton(m_clear);
  m_progress = new QProgressBar(this);
  controls->addWidget(m_refresh);
  controls->addWidget(m_rounds);
  controls->addWidget(m_run);
  controls->addWidget(m_progress, 1);
  controls->addWidget(m_clear);
  layout->addLayout(controls);
  m_message = new QLabel(this);
  m_message->setTextFormat(Qt::PlainText);
  m_message->setWordWrap(true);
  layout->addWidget(m_message);

  m_table = new QTableWidget(this);
  m_table->setObjectName("aiWorkbenchResults");
  m_table->setAccessibleName(tr("Results"));
  m_table->setColumnCount(8);
  m_table->setHorizontalHeaderLabels({tr("Time"), tr("Model"), tr("Prompt"),
                                      tr("First token (measured)"),
                                      tr("Tokens/s"), tr("Total (measured)"),
                                      tr("Memory (reported)"), tr("Answer")});
  m_table->verticalHeader()->hide();
  m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  m_table->horizontalHeader()->setStretchLastSection(true);
  layout->addWidget(m_table, 2);

  connect(m_refresh, &QPushButton::clicked, this, [this]() {
    for (const AiConnection &connection : m_service.settings().connections)
      m_service.check(connection.id);
  });
  connect(&m_service, &AiService::statusChanged, this, [this]() {
    if (!m_benchmark.isRunning())
      rebuildModels();
  });
  connect(m_run, &QPushButton::clicked, this, [this]() {
    if (m_benchmark.isRunning())
      return m_benchmark.cancel();
    QList<AiBenchmark::Target> targets;
    for (int row = 0; row < m_models->rowCount(); ++row) {
      const auto *item = m_models->item(row, 0);
      if (item->checkState() == Qt::Checked)
        targets.append({item->data(Qt::UserRole).toString(), item->text()});
    }
    if (targets.isEmpty()) {
      m_message->setText(tr("Check at least one model."));
      return;
    }
    m_progress->setValue(0);
    m_benchmark.run(targets, m_rounds->value());
    updateButtons();
  });
  connect(m_clear, &QPushButton::clicked, this, [this]() {
    if (ThemedMessageBox::question(this, tr("Clear Results"),
                                   tr("Delete all stored results?")) !=
        ThemedMessageBox::Yes)
      return;
    m_results.clear();
    m_table->setRowCount(0);
    AiBenchmark::saveResults(m_results);
  });
  connect(&m_benchmark, &AiBenchmark::progress, this,
          [this](int done, int total, const QString &what) {
            m_progress->setMaximum(total);
            m_progress->setValue(done);
            m_message->setText(what);
          });
  connect(&m_benchmark, &AiBenchmark::measured, this,
          [this](const AiMeasurement &measurement) {
            m_results.append(measurement);
            addRow(measurement);
            AiBenchmark::saveResults(m_results);
          });
  connect(&m_benchmark, &AiBenchmark::finished, this, [this](bool cancelled) {
    m_message->setText(cancelled ? tr("Stopped.") : tr("Done."));
    if (!cancelled)
      m_progress->setValue(m_progress->maximum());
    updateButtons();
    rebuildModels();
  });
  m_results = AiBenchmark::loadResults();
  for (const AiMeasurement &measurement : std::as_const(m_results))
    addRow(measurement);
  rebuildModels();
  updateButtons();
}

AiWorkbenchDialog::~AiWorkbenchDialog() {
  m_benchmark.disconnect(this);
  m_benchmark.cancel();
}

void AiWorkbenchDialog::updateButtons() {
  const bool running = m_benchmark.isRunning();
  m_run->setText(running ? tr("Stop") : tr("Run"));
  m_refresh->setEnabled(!running);
  m_clear->setEnabled(!running);
  m_models->setEnabled(!running);
}

void AiWorkbenchDialog::rebuildModels() {
  QSet<QString> checked;
  for (int row = 0; row < m_models->rowCount(); ++row) {
    const auto *item = m_models->item(row, 0);
    if (item->checkState() == Qt::Checked)
      checked.insert(item->data(Qt::UserRole).toString() + '\n' + item->text());
  }
  m_models->setRowCount(0);
  for (const AiConnection &connection : m_service.settings().connections) {
    const auto status = m_service.status(connection.id);
    for (AiModelInfo model : status.models) {
      for (AiTask task : AiTasks::all()) {
        // Details are only known for models that were used.
        const auto selected = m_service.taskModel(task);
        if (selected.connectionId == connection.id &&
            selected.model == model.id) {
          const AiModelInfo details = m_service.model(task);
          if (details.contextLength > 0)
            model.contextLength = details.contextLength;
          if (details.tools != AiSupport::Unknown)
            model.tools = details.tools;
          if (details.fillInMiddle != AiSupport::Unknown)
            model.fillInMiddle = details.fillInMiddle;
        }
      }
      const int row = m_models->rowCount();
      m_models->insertRow(row);
      auto *name = new QTableWidgetItem(model.id);
      name->setData(Qt::UserRole, connection.id);
      name->setCheckState(checked.contains(connection.id + '\n' + model.id)
                              ? Qt::Checked
                              : Qt::Unchecked);
      m_models->setItem(row, 0, name);
      const QStringList cells{
          connection.name +
              (connection.isLoopback() ? QString() : tr(" (remote)")),
          model.sizeBytes > 0 ? QLocale().formattedDataSize(model.sizeBytes)
                              : tr("Unknown"),
          model.contextLength > 0 ? QString::number(model.contextLength)
                                  : tr("Unknown"),
          yesNo(model.tools), yesNo(model.fillInMiddle)};
      for (int column = 0; column < cells.size(); ++column)
        m_models->setItem(row, column + 1, new QTableWidgetItem(cells[column]));
    }
  }
  m_models->resizeColumnsToContents();
  if (m_models->rowCount() == 0)
    m_message->setText(m_service.settings().connections.isEmpty()
                           ? tr("No model server is set up. Use Set Up Local "
                                "AI in the AI menu.")
                           : tr("Press Refresh Models to ask your servers for "
                                "their models."));
}

void AiWorkbenchDialog::addRow(const AiMeasurement &m) {
  const auto ms = [](double value) {
    return value < 0 ? tr("Unknown") : tr("%1 ms").arg(qRound64(value));
  };
  QString speed = tr("Unknown");
  if (m.tokensPerSecond >= 0)
    speed = QStringLiteral("%1 (%2)").arg(
        QString::number(m.tokensPerSecond, 'f', 1),
        m.tokensEstimated ? tr("estimated")
        : m.speedMeasured ? tr("measured")
                          : tr("reported"));
  const QStringList cells{QLocale().toString(m.time, QLocale::ShortFormat),
                          m.model,
                          m.task,
                          ms(m.firstTokenMs),
                          speed,
                          ms(m.totalMs),
                          m.memoryBytes > 0
                              ? QLocale().formattedDataSize(m.memoryBytes)
                              : tr("Unknown"),
                          !m.error.isEmpty() ? m.error
                          : !m.checked       ? QString()
                          : m.correct        ? tr("Looks right")
                                             : tr("Looks wrong")};
  const QString details =
      tr("%1\nTemperature %2, seed %3, at most %4 tokens, context %5")
          .arg(m.server)
          .arg(m.sampling.temperature)
          .arg(m.sampling.seed)
          .arg(m.sampling.maxTokens)
          .arg(m.sampling.contextTokens);
  m_table->insertRow(0);
  for (int column = 0; column < cells.size(); ++column) {
    auto *item = new QTableWidgetItem(cells[column]);
    item->setToolTip(details);
    m_table->setItem(0, column, item);
  }
  if (m_table->rowCount() <= 20)
    m_table->resizeColumnsToContents();
}
