#include "vimsetupdialog.h"
#include "../../settings/settingsmanager.h"
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QVBoxLayout>

void VimSetupDialog::Page::setProfile(const VimProfile &profile) {
  binary->setText(profile.executable);
  startup->setText(profile.startup);
  if (appName)
    appName->setText(profile.appName);
  roots->clear();
  roots->addItems(profile.pluginRoots);
  clean->setChecked(profile.clean);
}

VimProfile VimSetupDialog::Page::profile(bool neovim) const {
  VimProfile p;
  p.neovim = neovim;
  p.executable = binary->text();
  p.startup = startup->text();
  if (appName)
    p.appName = appName->text();
  for (int i = 0; i < roots->count(); ++i)
    p.pluginRoots << roots->item(i)->text();
  p.clean = clean->isChecked();
  return p;
}

VimSetupDialog::VimSetupDialog(QWidget *parent) : StyledDialog(parent) {
  setWindowTitle(tr("Vim and Neovim Setup"));
  resize(620, 510);
  auto *layout = new QVBoxLayout(this);
  auto *intro = new QLabel(tr("Already set up? Leave the fields blank to use "
                              "your usual configuration and plugin manager. "
                              "Only run files and plugins you trust."),
                           this);
  intro->setWordWrap(true);
  layout->addWidget(intro);
  m_tabs = new QTabWidget(this);
  layout->addWidget(m_tabs, 1);
  addPage(false);
  addPage(true);
  auto *keys =
      new QLabel(tr("For built-in Vim mode, <a href='vimrc'>edit Lightpad’s "
                    "vimrc</a> to share mappings and options."),
                 this);
  keys->setObjectName("editLightpadVimrc");
  keys->setWordWrap(true);
  keys->setTextInteractionFlags(Qt::TextBrowserInteraction);
  connect(keys, &QLabel::linkActivated, this,
          &VimSetupDialog::editLightpadVimrc);
  layout->addWidget(keys);
  m_error = new QLabel(this);
  m_error->setTextFormat(Qt::PlainText);
  styleToneLabel(m_error, UIStyleHelper::Tone::Error);
  m_error->setWordWrap(true);
  m_error->hide();
  layout->addWidget(m_error);

  auto *buttons = new QDialogButtonBox(
      QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
  auto *reset =
      buttons->addButton(tr("Reset This Editor"), QDialogButtonBox::ResetRole);
  auto *test = buttons->addButton(tr("Try Once"), QDialogButtonBox::ActionRole);
  test->setObjectName("tryVimProfile");
  test->setToolTip(tr("Start a blank session without saving these settings. "
                      "Plugins run normally."));
  stylePrimaryButton(buttons->button(QDialogButtonBox::Save));
  layout->addWidget(buttons);
  connect(m_tabs, &QTabWidget::currentChanged, m_error, &QLabel::hide);
  for (const Page &page : m_pages) {
    for (auto *field : {page.binary, page.startup, page.appName}) {
      if (field)
        connect(field, &QLineEdit::textChanged, m_error, &QLabel::hide);
    }
    connect(page.clean, &QCheckBox::toggled, m_error, &QLabel::hide);
    connect(page.roots->model(), &QAbstractItemModel::rowsRemoved, m_error,
            &QLabel::hide);
    connect(page.roots->model(), &QAbstractItemModel::rowsInserted, m_error,
            &QLabel::hide);
  }
  connect(reset, &QPushButton::clicked, this, [this]() {
    m_pages[m_tabs->currentIndex()].setProfile({});
    m_error->hide();
  });
  connect(test, &QPushButton::clicked, this, [this]() {
    const int index = m_tabs->currentIndex();
    ShellProfile launch;
    const auto error = m_pages[index].profile(index == 1).prepare(launch);
    m_error->setText(error);
    m_error->setVisible(!error.isEmpty());
    if (error.isEmpty())
      emit tryProfile(launch);
  });
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, this,
          &VimSetupDialog::saveProfiles);
}

void VimSetupDialog::selectEditor(bool neovim, const QString &error) {
  m_tabs->setCurrentIndex(neovim ? 1 : 0);
  m_error->setText(error);
  m_error->setVisible(!error.isEmpty());
}

void VimSetupDialog::addPage(bool neovim) {
  Page &page = m_pages[neovim ? 1 : 0];
  const VimProfile saved = VimProfile::load(neovim);
  page.original = saved.settings();
  auto *tab = new QWidget(m_tabs);
  tab->setObjectName(neovim ? "neovimProfile" : "vimProfile");
  m_tabs->addTab(tab, neovim ? tr("Neovim") : tr("Vim"));
  auto *layout = new QVBoxLayout(tab);
  auto *files = new QFormLayout;
  layout->addLayout(files);
  auto pathRow = [this](QFormLayout *form, const QString &label,
                        const QString &hint, bool allowFolder = false) {
    auto *row = new QHBoxLayout;
    auto *path = new QLineEdit;
    path->setClearButtonEnabled(true);
    path->setPlaceholderText(hint);
    auto *choose = new QPushButton(allowFolder ? tr("File…") : tr("Browse…"));
    connect(choose, &QPushButton::clicked, this, [this, path, label]() {
      const auto file = QFileDialog::getOpenFileName(
          this, label, path->text().isEmpty() ? QDir::homePath() : path->text(),
          QString(), nullptr, QFileDialog::DontResolveSymlinks);
      if (!file.isEmpty())
        path->setText(file);
    });
    row->addWidget(path);
    row->addWidget(choose);
    if (allowFolder) {
      auto *folder = new QPushButton(tr("Folder…"));
      connect(folder, &QPushButton::clicked, this, [this, path]() {
        auto dir = QFileDialog::getExistingDirectory(
            this, tr("Choose a trusted config folder"), QDir::homePath(),
            QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
        if (!dir.isEmpty())
          path->setText(dir);
      });
      row->addWidget(folder);
    }
    form->addRow(label, row);
    return path;
  };
  auto program = saved.detectedExecutable();
  if (program.isEmpty())
    program = tr("%1 missing from PATH").arg(saved.defaultExecutable());
  page.binary = pathRow(files, tr("Executable"), program);
  page.binary->setObjectName("editorExecutable");
  page.clean = new QCheckBox(
      tr("Start clean without user configuration or plugins"), tab);
  layout->addWidget(page.clean);

  auto *options = new QWidget(tab);
  auto *extras = new QVBoxLayout(options);
  extras->setContentsMargins(0, 0, 0, 0);
  auto *config = new QFormLayout;
  extras->addLayout(config);
  page.startup = pathRow(config, tr("Configuration"),
                         neovim ? tr("Optional init.lua or init.vim")
                                : tr("Optional vimrc"),
                         true);
  page.startup->setObjectName("startupFile");
  page.appName = nullptr;
  if (neovim) {
    page.appName = new QLineEdit;
    page.appName->setPlaceholderText(
        tr("NVIM_APPNAME, e.g. nvim-work (Neovim 0.9+)"));
    page.appName->setObjectName("nvimAppName");
    config->addRow(tr("Profile name"), page.appName);
  }
  auto *hint = new QLabel(tr(
      "Selecting a config folder also loads its modules and plugins. Add other "
      "plugin checkouts or folders containing pack/ below. Drag to reorder."));
  hint->setWordWrap(true);
  extras->addWidget(hint);
  auto *row = new QHBoxLayout;
  page.roots = new QListWidget;
  page.roots->setAccessibleName(tr("Local plugin folders"));
  page.roots->setObjectName("pluginFolders");
  page.roots->setDragDropMode(QAbstractItemView::InternalMove);
  page.roots->setDefaultDropAction(Qt::MoveAction);
  row->addWidget(page.roots, 1);
  auto *actions = new QVBoxLayout;
  auto *add = new QPushButton(tr("Add Folder…"));
  auto *remove = new QPushButton(tr("Remove"));
  actions->addWidget(add);
  actions->addWidget(remove);
  actions->addStretch();
  row->addLayout(actions);
  extras->addLayout(row, 1);
  layout->addWidget(options, 1);
  connect(add, &QPushButton::clicked, this, [this, roots = page.roots]() {
    const auto path = QFileDialog::getExistingDirectory(
        this, tr("Choose a plugin folder"), QDir::homePath(),
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (!path.isEmpty() && roots->findItems(path, Qt::MatchExactly).isEmpty()) {
      roots->addItem(path);
      roots->setCurrentRow(roots->count() - 1);
    }
  });
  remove->setEnabled(false);
  connect(page.roots, &QListWidget::currentRowChanged, remove,
          [remove](int index) { remove->setEnabled(index >= 0); });
  connect(remove, &QPushButton::clicked, this, [roots = page.roots]() {
    delete roots->takeItem(roots->currentRow());
  });
  connect(page.clean, &QCheckBox::toggled, options, &QWidget::setDisabled);
  page.setProfile(saved);
}

void VimSetupDialog::saveProfiles() {
  auto &settings = SettingsManager::instance();
  const auto previous = settings.getValue("vimProfiles");
  auto profiles = previous.toMap();
  for (int index = 0; index < 2; ++index) {
    const auto p = m_pages[index].profile(index == 1);
    const auto &original = m_pages[index].original;
    if (p.settings() == original)
      continue;
    if (VimProfile::load(p.neovim).settings() != original) {
      selectEditor(p.neovim, tr("This profile changed in another window. "
                                "Reopen Setup to see the saved version."));
      return;
    }
    // A reset must still work when the old binary was uninstalled.
    if (p.settings() != VimProfile().settings()) {
      ShellProfile launch;
      const auto error = p.prepare(launch);
      if (!error.isEmpty()) {
        selectEditor(p.neovim, error);
        return;
      }
    }
    profiles.insert(p.key(), p.settings());
  }
  if (profiles != previous.toMap()) {
    settings.setValue("vimProfiles", profiles);
    if (!settings.saveSettings()) {
      settings.setValue("vimProfiles", previous);
      m_error->setText(tr("Could not save your settings. Check the settings "
                          "directory permissions."));
      m_error->show();
      return;
    }
  }
  accept();
}
