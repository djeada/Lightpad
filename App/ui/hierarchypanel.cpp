#include "hierarchypanel.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFontDatabase>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSplitter>
#include <QTextBlock>
#include <QTextStream>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <climits>
#include <utility>

namespace {
QJsonObject symbol(QTreeWidgetItem *item) {
  return item->data(0, Qt::UserRole).toJsonObject();
}

LspPosition position(const QJsonObject &item) {
  const auto start = item["selectionRange"].toObject()["start"].toObject();
  return {start["line"].toInt(-1), start["character"].toInt(-1)};
}

QString fileKey(const QUrl &url) {
  if (!url.isLocalFile())
    return url.toString();
  const QString path = QDir::cleanPath(url.toLocalFile());
#ifdef Q_OS_WIN
  return path.toCaseFolded();
#else
  return path;
#endif
}

bool isAncestor(QTreeWidgetItem *parent, const QString &file,
                LspPosition location) {
  for (; parent; parent = parent->parent()) {
    const auto ancestor = symbol(parent);
    const auto at = position(ancestor);
    if (at.line == location.line && at.character == location.character &&
        fileKey(QUrl(ancestor["uri"].toString())) == file)
      return true;
  }
  return false;
}

// Keep server-provided names inside a quoted label, even with HTML labels
// enabled. Escape '#' first to keep literal entity codes literal.
QString mermaidLabel(QString label) {
  return label.replace('#', "#35;")
      .replace('"', "#34;")
      .replace('&', "#38;")
      .replace('<', "#60;")
      .replace('>', "#62;")
      .replace('\\', "#92;")
      .replace('`', "#96;");
}

// Thousands of callers can live in thousands of different files. Let the
// view process input between batches of filesystem registrations.
void watchFiles(QFileSystemWatcher *watcher, QStringList files, QLabel *notice) {
  constexpr int batch = 32;
  constexpr int limit = 256;
  const auto remaining = limit - watcher->files().size();
  if (files.size() > remaining) {
    notice->show();
    files.resize(remaining);
  }
  if (files.isEmpty())
    return;
  const auto group = files.first(qMin<qsizetype>(batch, files.size()));
  if (!watcher->addPaths(group).isEmpty())
    notice->show();
  if (files.size() > batch) {
    files.remove(0, batch);
    QTimer::singleShot(
        0, watcher, [watcher, notice, files = std::move(files)]() mutable {
          watchFiles(watcher, std::move(files), notice);
        });
  }
}
} // namespace

HierarchyPanel::HierarchyPanel(QWidget *parent)
    : QWidget(parent), m_tree(new QTreeWidget(this)),
      m_preview(new QPlainTextEdit(this)), m_direction(new QPushButton(this)),
      m_export(new QPushButton(tr("Export"), this)),
      m_status(new QLabel(this)), m_changed(new QLabel(this)) {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(6, 4, 6, 4);
  auto *actions = new QHBoxLayout;
  layout->addLayout(actions);
  m_direction->setObjectName("hierarchyDirection");
  actions->addWidget(m_direction);
  auto *refresh = new QPushButton(tr("Refresh"), this);
  actions->addWidget(refresh);
  actions->addStretch();
  actions->addWidget(m_export);
  auto *menu = new QMenu(m_export);
  m_export->setMenu(menu);
  m_export->setEnabled(false);
  menu->addAction(tr("Copy as Text"), this, [this] {
    QApplication::clipboard()->setText(exportTree(false));
  });
  menu->addAction(tr("Copy as Mermaid"), this, [this] {
    QApplication::clipboard()->setText(exportTree(true));
  });
  menu->addSeparator();
  menu->addAction(tr("Save as Text..."), this, [this] { save(false); });
  menu->addAction(tr("Save as Mermaid..."), this, [this] { save(true); });

  m_changed->setObjectName("hierarchyChanged");
  m_changed->setTextFormat(Qt::PlainText);
  m_changed->setWordWrap(true);
  m_changed->hide();
  layout->addWidget(m_changed);
  m_watchLimit = new QLabel(tr("Some files cannot be monitored for external "
                               "changes. Refresh to check them."), this);
  m_watchLimit->setWordWrap(true);
  m_watchLimit->hide();
  layout->addWidget(m_watchLimit);
  auto *splitter = new QSplitter(Qt::Vertical, this);
  splitter->addWidget(m_tree);
  splitter->addWidget(m_preview);
  splitter->setStretchFactor(0, 2);
  splitter->setStretchFactor(1, 1);
  layout->addWidget(splitter);
  m_tree->setObjectName("hierarchyTree");
  m_tree->setAccessibleDescription(
      tr("Use the arrow keys to explore. Press Enter to open a symbol."));
  m_tree->setUniformRowHeights(true);
  m_tree->setColumnCount(2);
  m_tree->header()->setStretchLastSection(false);
  m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  m_tree->header()->setResizeContentsPrecision(50);
  setFocusProxy(m_tree);
  m_preview->setObjectName("hierarchyPreview");
  m_preview->setAccessibleName(tr("Code preview"));
  m_preview->setReadOnly(true);
  m_preview->setLineWrapMode(QPlainTextEdit::NoWrap);
  m_preview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  m_status->setObjectName("hierarchyStatus");
  m_status->setTextFormat(Qt::PlainText);
  m_status->setWordWrap(true);
  layout->addWidget(m_status);

  connect(m_direction, &QPushButton::clicked, this, [this] {
    m_outgoing = !m_outgoing;
    reload(m_client);
  });
  connect(refresh, &QPushButton::clicked, this, [this] { reload(m_client); });
  connect(m_tree, &QTreeWidget::itemExpanded, this,
          [this](QTreeWidgetItem *item) { load(item); });
  connect(m_tree, &QTreeWidget::currentItemChanged, this,
          &HierarchyPanel::preview);
  // itemActivated can fire on a single click on some desktops. A single
  // click must only select and preview, regardless of the desktop style.
  m_tree->setExpandsOnDoubleClick(false);
  connect(m_tree, &QTreeWidget::itemDoubleClicked, this,
          &HierarchyPanel::openItem);
  m_tree->installEventFilter(this);
}

bool HierarchyPanel::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_tree && event->type() == QEvent::KeyPress) {
    const int key = static_cast<QKeyEvent *>(event)->key();
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
      openItem(m_tree->currentItem());
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void HierarchyPanel::openItem(QTreeWidgetItem *item) {
  if (!item)
    return;
  const auto entry = symbol(item);
  const auto at = position(entry);
  emit openLocation(entry["uri"].toString(), at.line, at.character);
}

void HierarchyPanel::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::PaletteChange && m_tree->currentItem())
    preview(m_tree->currentItem());
}

void HierarchyPanel::setClientProvider(
    std::function<LspClient *(LspClient *)> provider) {
  m_clientProvider = std::move(provider);
}

void HierarchyPanel::setDocumentProvider(
    std::function<QTextDocument *(const QString &)> provider) {
  m_document = std::move(provider);
}

void HierarchyPanel::start(LspClient *client, bool types, const QString &uri,
                           LspPosition position) {
  m_types = types;
  m_outgoing = false;
  m_uri = uri;
  m_position = position;
  reload(client);
}

HierarchyPanel::~HierarchyPanel() { cancelRequests(); }

void HierarchyPanel::cancelRequests() {
  if (m_client) {
    for (int id : std::as_const(m_pending))
      m_client->cancelRequest(id);
  }
  m_pending.clear();
  // The watcher is also the callback context for exactly one tree. Destroy it
  // before clearing the rows so a late reply can never touch a deleted item.
  delete m_watcher;
  m_watcher = nullptr;
}

void HierarchyPanel::reload(LspClient *client) {
  cancelRequests();
  m_watcher = new QFileSystemWatcher(this);
  connect(m_watcher, &QFileSystemWatcher::fileChanged, m_watcher,
          [this](const QString &path) {
            markChanged(QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded));
          });
  m_client = m_clientProvider ? m_clientProvider(client) : client;
  const QUrl source(m_uri);
  m_files = {fileKey(source)};
  m_watchLimit->hide();
  if (source.isLocalFile() && !m_watcher->addPath(source.toLocalFile()))
    m_watchLimit->show();
  m_tree->clear();
  m_preview->clear();
  m_changed->hide();
  m_export->setEnabled(false);
  const QString incoming = m_types ? tr("Base classes") : tr("Callers");
  const QString outgoing = m_types ? tr("Derived classes") : tr("Callees");
  const QString title = m_outgoing ? outgoing : incoming;
  if (m_types)
    m_direction->setText(m_outgoing ? tr("Show Base Classes")
                                    : tr("Show Derived Classes"));
  else
    m_direction->setText(m_outgoing ? tr("Show Callers") : tr("Show Callees"));
  m_tree->setHeaderLabels({title, tr("Location")});
  m_tree->setAccessibleName(title);
  load(nullptr);
}

void HierarchyPanel::markChanged(const QString &uri) {
  const QUrl url(uri);
  if (!m_files.contains(fileKey(url)))
    return;
  m_changed->setText(tr("%1 changed. Refresh to update this hierarchy.")
                         .arg(url.fileName()));
  m_changed->show();
}

void HierarchyPanel::load(QTreeWidgetItem *parent, bool retry) {
  if (m_pending.contains(parent) ||
      (parent &&
       parent->childIndicatorPolicy() != QTreeWidgetItem::ShowIndicator))
    return;
  m_status->setText(tr("Loading..."));
  auto done = [this, parent, retry](const QJsonValue &result,
                                    const QString &error) {
    m_pending.remove(parent);
    // rust-analyzer may invalidate the request while indexing. A new search
    // destroys the timer context along with the old rows.
    if (retry && error == LspClient::outdatedError()) {
      QTimer::singleShot(500, m_watcher, [this, parent] { load(parent, false); });
      return;
    }
    if (!error.isEmpty()) {
      if (parent)
        parent->setExpanded(false);
      m_status->setText(error);
      return;
    }
    populate(parent, result.toArray());
  };
  int id = -1;
  if (m_client) {
    id = parent ? m_client->requestHierarchy(m_types, m_outgoing, symbol(parent),
                                             m_watcher, done)
                : m_client->prepareHierarchy(m_types, m_uri, m_position,
                                             m_watcher, done);
  }
  if (id < 0)
    done({}, tr("The language server is not ready."));
  else
    m_pending.insert(parent, id);
}

void HierarchyPanel::populate(QTreeWidgetItem *parent,
                              const QJsonArray &entries) {
  QList<QTreeWidgetItem *> rows;
  QStringList files;
  for (const auto &value : entries) {
    auto entry = value.toObject();
    if (parent && !m_types)
      entry = entry[m_outgoing ? "to" : "from"].toObject();
    const QUrl url(entry["uri"].toString());
    const LspPosition at = position(entry);
    QString name = entry["name"].toString();
    if (name.isEmpty() || !url.isValid() || url.isRelative() || at.line < 0 ||
        at.line == INT_MAX || at.character < 0)
      continue;
    const QString file = fileKey(url);
    if (!m_files.contains(file)) {
      m_files.insert(file);
      if (url.isLocalFile())
        files.append(url.toLocalFile());
    }
    const bool recursive = isAncestor(parent, file, at);
    if (recursive)
      name += tr(" (recursive)");
    const QString location = url.fileName() + ':' + QString::number(at.line + 1);
    auto *row = new QTreeWidgetItem({name, location});
    row->setData(0, Qt::UserRole, entry);
    const QString detail = entry["detail"].toString();
    if (!detail.isEmpty())
      row->setToolTip(0, "<qt>" + detail.toHtmlEscaped() + "</qt>");
    row->setToolTip(1, "<qt>" + url.toDisplayString(QUrl::PreferLocalFile)
                                    .toHtmlEscaped() + "</qt>");
    if (!recursive)
      row->setChildIndicatorPolicy(QTreeWidgetItem::ShowIndicator);
    rows.append(row);
  }
  if (!files.isEmpty())
    watchFiles(m_watcher, std::move(files), m_watchLimit);
  m_status->setText(m_pending.isEmpty() ? QString() : tr("Loading..."));
  if (parent) {
    parent->addChildren(rows);
    parent->setChildIndicatorPolicy(
        QTreeWidgetItem::DontShowIndicatorWhenChildless);
    if (rows.isEmpty())
      m_status->setText(tr("No results for %1.").arg(parent->text(0)));
    return;
  }
  if (rows.isEmpty()) {
    m_status->setText(m_types ? tr("No type at this position.")
                              : tr("No callable symbol at this position."));
    return;
  }
  m_tree->addTopLevelItems(rows);
  m_export->setEnabled(true);
  m_tree->setCurrentItem(rows.first());
  if (rows.size() == 1)
    rows.first()->setExpanded(true);
}

void HierarchyPanel::preview(QTreeWidgetItem *item) {
  m_preview->clear();
  m_preview->setExtraSelections({});
  if (!item)
    return;
  const auto entry = symbol(item);
  const QString uri = entry["uri"].toString();
  const auto at = position(entry);
  const int first = qMax(0, at.line - 4);
  const qint64 last = qint64(at.line) + 4;
  // Selection follows the keyboard. Bound both the disk scan and the text
  // handed to the layout engine, including single-line generated files.
  constexpr int maxLine = 8192;
  constexpr int maxScan = 2 * 1024 * 1024;
  const auto tooLarge = [this] {
    m_preview->setPlainText(tr("Too large to preview. Press Enter in the "
                               "tree to open the file."));
  };
  QStringList lines;
  // Prefer the open buffer: the server's positions include unsaved edits.
  if (const auto *doc = m_document ? m_document(uri) : nullptr) {
    auto block = doc->findBlockByNumber(first);
    while (block.isValid() && block.blockNumber() <= last) {
      if (block.length() > maxLine + 1)
        return tooLarge();
      lines.append(block.text());
      block = block.next();
    }
  } else {
    QFile file(QUrl(uri).toLocalFile());
    if (QFileInfo(file).isFile() && file.open(QIODevice::ReadOnly)) {
      QTextStream in(&file);
      QString line;
      for (qint64 i = 0; i <= last && in.readLineInto(&line, maxLine + 1); ++i) {
        if (line.size() > maxLine || file.pos() > maxScan)
          return tooLarge();
        if (i >= first)
          lines.append(line);
      }
    }
  }
  if (lines.size() <= at.line - first) {
    m_preview->setPlainText(tr("Preview unavailable."));
    return;
  }
  m_preview->setPlainText(lines.join('\n'));
  const auto block = m_preview->document()->findBlockByNumber(at.line - first);
  QTextEdit::ExtraSelection active;
  active.cursor = QTextCursor(block);
  active.cursor.setPosition(block.position() +
                            qMin(at.character, block.length() - 1));
  active.format.setProperty(QTextFormat::FullWidthSelection, true);
  active.format.setBackground(palette().highlight());
  active.format.setForeground(palette().highlightedText());
  m_preview->setExtraSelections({active});
  m_preview->setTextCursor(active.cursor);
  m_preview->centerCursor();
}

QString HierarchyPanel::exportTree(bool mermaid) const {
  QString result;
  if (mermaid)
    result = QStringLiteral("flowchart TD\n");
  int nextId = 0;
  const auto append = [&](const auto &self, QTreeWidgetItem *row, int depth,
                          int parent) -> void {
    const int id = nextId++;
    const QString label =
        (row->text(0) + " (" + row->text(1) + ')').simplified();
    if (mermaid) {
      result += QString("  n%1[\"%2\"]\n").arg(id).arg(mermaidLabel(label));
      if (parent >= 0)
        result += QString("  n%1 --> n%2\n").arg(parent).arg(id);
    } else {
      result += QString(depth * 2, ' ') + label + '\n';
    }
    for (int i = 0; i < row->childCount(); ++i)
      self(self, row->child(i), depth + 1, id);
  };
  for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
    append(append, m_tree->topLevelItem(i), 0, -1);
  return result;
}

void HierarchyPanel::save(bool mermaid) {
  const QByteArray data = exportTree(mermaid).toUtf8();
  const QString path = QFileDialog::getSaveFileName(
      this, tr("Export Hierarchy"), mermaid ? "hierarchy.mmd" : "hierarchy.txt",
      mermaid ? tr("Mermaid diagrams (*.mmd)") : tr("Text files (*.txt)"));
  if (path.isEmpty())
    return;
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() ||
      !file.commit())
    m_status->setText(
        tr("Could not export hierarchy: %1").arg(file.errorString()));
}
