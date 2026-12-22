#include "referencesdialog.h"

#include <QDir>
#include <QFileInfo>
#include <QHeaderView>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace {
constexpr int kPathRole = Qt::UserRole;
constexpr int kLineRole = Qt::UserRole + 1;
constexpr int kColumnRole = Qt::UserRole + 2;
} // namespace

ReferencesDialog::ReferencesDialog(QWidget *parent)
    : StyledPopupDialog(parent), m_title(new QLabel(this)),
      m_search(new QLineEdit(this)), m_tree(new QTreeWidget(this)) {
  setFixedSize(760, 460);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(8, 8, 8, 8);
  layout->setSpacing(6);
  layout->addWidget(m_title);
  layout->addWidget(m_search);
  layout->addWidget(m_tree);
  m_search->setPlaceholderText(tr("Filter by file or text"));
  m_search->installEventFilter(this);
  m_tree->setColumnCount(2);
  m_tree->setHeaderHidden(true);
  m_tree->setUniformRowHeights(true);
  m_tree->header()->setStretchLastSection(true);
  m_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
  connect(m_search, &QLineEdit::textChanged, this, &ReferencesDialog::filter);
  connect(m_tree, &QTreeWidget::itemClicked, this,
          [this](QTreeWidgetItem *item) { choose(item); });
}

void ReferencesDialog::showEntries(const QString &title,
                                   const QList<Entry> &entries,
                                   const QString &projectRoot) {
  m_title->setText(title);
  m_search->clear();
  m_tree->clear();
  QMap<QString, QTreeWidgetItem *> files;
  for (const Entry &entry : entries) {
    QTreeWidgetItem *&file = files[entry.filePath];
    if (!file) {
      const QString relative =
          projectRoot.isEmpty()
              ? QString()
              : QDir(projectRoot).relativeFilePath(entry.filePath);
      file = new QTreeWidgetItem(
          m_tree,
          {relative.isEmpty() || relative.startsWith("..") ? entry.filePath
                                                           : relative});
      file->setFirstColumnSpanned(true);
      file->setFlags(Qt::ItemIsEnabled);
      QFont bold = file->font(0);
      bold.setBold(true);
      file->setFont(0, bold);
    }
    auto *item = new QTreeWidgetItem(
        file, {QString::number(entry.line + 1), entry.text.trimmed()});
    item->setData(0, kPathRole, entry.filePath);
    item->setData(0, kLineRole, entry.line);
    item->setData(0, kColumnRole, entry.column);
  }
  m_tree->expandAll();
  showCentered();
  m_search->setFocus();
  filter({});
}

void ReferencesDialog::filter(const QString &text) {
  QTreeWidgetItem *first = nullptr;
  for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
    QTreeWidgetItem *file = m_tree->topLevelItem(i);
    const bool whole = file->text(0).contains(text, Qt::CaseInsensitive);
    bool any = false;
    for (int j = 0; j < file->childCount(); ++j) {
      QTreeWidgetItem *item = file->child(j);
      const bool match =
          whole || item->text(1).contains(text, Qt::CaseInsensitive);
      item->setHidden(!match);
      any = any || match;
      if (match && !first)
        first = item;
    }
    file->setHidden(!any);
  }
  m_tree->setCurrentItem(first);
}

void ReferencesDialog::step(int by) {
  QTreeWidgetItem *item = m_tree->currentItem();
  while (item) {
    item = by > 0 ? m_tree->itemBelow(item) : m_tree->itemAbove(item);
    if (item && item->parent()) {
      m_tree->setCurrentItem(item);
      return;
    }
  }
}

void ReferencesDialog::choose(QTreeWidgetItem *item) {
  if (!item || !item->parent())
    return;
  hide();
  emit entryChosen(item->data(0, kPathRole).toString(),
                   item->data(0, kLineRole).toInt(),
                   item->data(0, kColumnRole).toInt());
}

bool ReferencesDialog::eventFilter(QObject *watched, QEvent *event) {
  if (watched == m_search && event->type() == QEvent::KeyPress) {
    switch (static_cast<QKeyEvent *>(event)->key()) {
    case Qt::Key_Up:
      step(-1);
      return true;
    case Qt::Key_Down:
      step(1);
      return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      choose(m_tree->currentItem());
      return true;
    default:
      break;
    }
  }
  return StyledPopupDialog::eventFilter(watched, event);
}
