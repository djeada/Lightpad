#ifndef SHORTCUTS_H
#define SHORTCUTS_H

#include "styleddialog.h"
#include <QKeySequence>

class QMainWindow;
class QMenu;
class QTreeWidget;
class QTreeWidgetItem;

// Every keyboard shortcut, read from the window's menus so that the list
// cannot drift from them, plus the keys the editor handles itself.
class ShortcutsDialog : public StyledDialog {
  Q_OBJECT

public:
  explicit ShortcutsDialog(QMainWindow *window);

private:
  void addMenu(const QMenu *menu, const QString &category);
  QTreeWidgetItem *addShortcut(const QString &category, const QString &name,
                               const QKeySequence &keys);
  void filter(const QString &text);
  void activate(QTreeWidgetItem *item);

  QMainWindow *m_window;
  QLineEdit *m_search;
  QTreeWidget *m_tree;
  QLabel *m_emptyState;
};

#endif
