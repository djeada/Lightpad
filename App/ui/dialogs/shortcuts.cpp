#include "shortcuts.h"
#include <QAction>
#include <QCoreApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
constexpr int KeysRole = Qt::UserRole;
constexpr int ActionRole = Qt::UserRole + 1;

struct EditorShortcut {
  const char *category;
  const char *name;
  const char *keys;
};

// Handled by key events, so no menu action knows about them.
const EditorShortcut editorShortcuts[] = {
    {"General", "Command Palette", "Ctrl+Shift+P"},
    {"General", "Go to File", "Ctrl+P"},
    {"General", "Recent Files", "Ctrl+E"},
    {"General", "New Tab", "Ctrl+T"},
    {"General", "Close Tab", "Ctrl+W"},
    {"General", "Save", "Ctrl+S"},
    {"General", "Save As", "Ctrl+Shift+S"},
    {"General", "Increase Font Size", "Ctrl++"},
    {"General", "Decrease Font Size", "Ctrl+-"},
    {"Navigation", "Go to Symbol", "Ctrl+Shift+O"},
    {"Navigation", "Go to Definition", "F12"},
    {"Navigation", "Go Back", "Alt+Left"},
    {"Navigation", "Go Forward", "Alt+Right"},
    {"Navigation", "Find Next", "F3"},
    {"Navigation", "Find Previous", "Shift+F3"},
    {"Editing", "Rename Symbol", "F2"},
    {"Editing", "Undo", "Ctrl+Z"},
    {"Editing", "Redo", "Ctrl+Y"},
    {"Editing", "Cut", "Ctrl+X"},
    {"Editing", "Copy", "Ctrl+C"},
    {"Editing", "Paste", "Ctrl+V"},
    {"Editing", "Toggle Line Comment", "Ctrl+/"},
    {"Editing", "Indent Line", "Ctrl+]"},
    {"Editing", "Unindent Line", "Ctrl+["},
    {"Editing", "Move Line Up", "Alt+Up"},
    {"Editing", "Move Line Down", "Alt+Down"},
    {"Editing", "Duplicate Line Up", "Shift+Alt+Up"},
    {"Editing", "Duplicate Line Down", "Shift+Alt+Down"},
    {"Editing", "Add Cursor at Next Match", "Ctrl+D"},
    {"View", "Show Whitespace", "Ctrl+Shift+W"},
    {"View", "Show Indent Guides", "Ctrl+Shift+I"},
    {"Cursor", "Next Word", "Ctrl+Right"},
    {"Cursor", "Previous Word", "Ctrl+Left"},
    {"Cursor", "Start of Line", "Home"},
    {"Cursor", "End of Line", "End"},
    {"Cursor", "Start of Document", "Ctrl+Home"},
    {"Cursor", "End of Document", "Ctrl+End"},
    {"Selection", "Extend by Word", "Ctrl+Shift+Right"},
    {"Selection", "Extend Back by Word", "Ctrl+Shift+Left"},
    {"Selection", "Extend to Start of Line", "Shift+Home"},
    {"Selection", "Extend to End of Line", "Shift+End"},
};

QString plainText(QString text) {
  return text.remove(QChar('&')).remove(QChar(0x2026)).remove("...").trimmed();
}
} // namespace

ShortcutsDialog::ShortcutsDialog(QMainWindow *window)
    : StyledDialog(window), m_window(window), m_search(new QLineEdit(this)),
      m_tree(new QTreeWidget(this)), m_emptyState(new QLabel(this)) {
  setWindowTitle(tr("Keyboard Shortcuts"));
  setAttribute(Qt::WA_DeleteOnClose);
  resize(560, 640);

  m_search->setObjectName("shortcutsSearch");
  m_search->setPlaceholderText(tr("Search by command or keys…"));
  m_search->setClearButtonEnabled(true);

  m_tree->setObjectName("shortcutsList");
  m_tree->setColumnCount(2);
  m_tree->setHeaderHidden(true);
  m_tree->setRootIsDecorated(false);
  m_tree->setIndentation(12);
  m_tree->header()->setStretchLastSection(false);
  m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
  m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);

  m_emptyState->setText(tr("No matching shortcuts"));
  m_emptyState->setAlignment(Qt::AlignCenter);
  m_emptyState->hide();
  styleEmptyState(m_emptyState);

  auto *hint =
      new QLabel(tr("Double-click a command or press Enter to run it."), this);
  styleSubduedLabel(hint);

  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(16, 16, 16, 16);
  layout->setSpacing(10);
  layout->addWidget(m_search);
  layout->addWidget(m_tree, 1);
  layout->addWidget(m_emptyState, 1);
  layout->addWidget(hint);

  for (const QAction *action : window->menuBar()->actions()) {
    if (const QMenu *menu = action->menu())
      addMenu(menu, plainText(action->text()));
  }
  for (const EditorShortcut &entry : editorShortcuts)
    addShortcut(tr(entry.category), tr(entry.name), QKeySequence(entry.keys));
  m_tree->expandAll();

  connect(m_search, &QLineEdit::textChanged, this, &ShortcutsDialog::filter);
  connect(m_search, &QLineEdit::returnPressed, this, [this]() {
    QTreeWidgetItem *item = m_tree->currentItem();
    for (int i = 0; !item && i < m_tree->topLevelItemCount(); ++i) {
      QTreeWidgetItem *group = m_tree->topLevelItem(i);
      for (int j = 0; !item && j < group->childCount(); ++j) {
        if (!group->child(j)->isHidden())
          item = group->child(j);
      }
    }
    activate(item);
  });
  connect(m_tree, &QTreeWidget::itemActivated, this,
          [this](QTreeWidgetItem *item) { activate(item); });
  m_search->setFocus();
}

void ShortcutsDialog::addMenu(const QMenu *menu, const QString &category) {
  for (QAction *action : menu->actions()) {
    if (const QMenu *submenu = action->menu()) {
      addMenu(submenu, category);
      continue;
    }
    // Keys the editor handles are shown after a tab in the action's text.
    const QKeySequence keys =
        action->shortcut().isEmpty()
            ? QKeySequence(action->text().section('\t', 1))
            : action->shortcut();
    if (QTreeWidgetItem *item = addShortcut(
            category, plainText(action->text().section('\t', 0, 0)), keys)) {
      item->setData(0, ActionRole,
                    QVariant::fromValue(QPointer<QObject>(action)));
    }
  }
}

QTreeWidgetItem *ShortcutsDialog::addShortcut(const QString &category,
                                              const QString &name,
                                              const QKeySequence &keys) {
  if (keys.isEmpty())
    return nullptr;
  QTreeWidgetItem *group = nullptr;
  for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
    QTreeWidgetItem *candidate = m_tree->topLevelItem(i);
    if (candidate->text(0) == category)
      group = candidate;
    for (int j = 0; j < candidate->childCount(); ++j) {
      if (candidate->child(j)->data(0, KeysRole).value<QKeySequence>() == keys)
        return nullptr;
    }
  }
  if (!group) {
    group = new QTreeWidgetItem(m_tree, {category});
    QFont font = m_tree->font();
    font.setBold(true);
    group->setFont(0, font);
    group->setFlags(Qt::ItemIsEnabled);
  }
  auto *item = new QTreeWidgetItem(
      group, {name, keys.toString(QKeySequence::NativeText)});
  item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
  item->setData(0, KeysRole, QVariant::fromValue(keys));
  return item;
}

void ShortcutsDialog::filter(const QString &text) {
  const QString query = text.simplified();
  const QString keys = QString(query).remove(' ');
  bool any = false;
  m_tree->setCurrentItem(nullptr);
  for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
    QTreeWidgetItem *group = m_tree->topLevelItem(i);
    bool groupVisible = false;
    for (int j = 0; j < group->childCount(); ++j) {
      QTreeWidgetItem *item = group->child(j);
      const bool match =
          item->text(0).contains(query, Qt::CaseInsensitive) ||
          item->text(1).remove(' ').contains(keys, Qt::CaseInsensitive);
      item->setHidden(!match);
      groupVisible |= match;
    }
    group->setHidden(!groupVisible);
    any |= groupVisible;
  }
  m_tree->setVisible(any);
  m_emptyState->setVisible(!any);
}

void ShortcutsDialog::activate(QTreeWidgetItem *item) {
  if (!item || !item->parent())
    return;
  const auto keys = item->data(0, KeysRole).value<QKeySequence>();
  auto *action = qobject_cast<QAction *>(
      item->data(0, ActionRole).value<QPointer<QObject>>().data());
  QWidget *target = m_window->focusWidget() ? m_window->focusWidget()
                                            : static_cast<QWidget *>(m_window);
  close();
  m_window->activateWindow();
  if (action) {
    QMetaObject::invokeMethod(action, &QAction::trigger, Qt::QueuedConnection);
    return;
  }
  // Unhandled keys travel up from the editor to the window.
  const QKeyCombination key = keys[0];
  QCoreApplication::postEvent(target, new QKeyEvent(QEvent::KeyPress, key.key(),
                                                    key.keyboardModifiers()));
}
