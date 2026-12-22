#ifndef REFERENCESDIALOG_H
#define REFERENCESDIALOG_H

#include "../../lsp/lspclient.h"
#include "styledpopupdialog.h"
#include <QLabel>
#include <QLineEdit>
#include <QTreeWidget>

// The places where a name is used, by file.
class ReferencesDialog : public StyledPopupDialog {
  Q_OBJECT

public:
  struct Entry {
    QString filePath;
    int line = 0; // From 0.
    int column = 0;
    QString text;
  };

  explicit ReferencesDialog(QWidget *parent = nullptr);

  void showEntries(const QString &title, const QList<Entry> &entries,
                   const QString &projectRoot);

signals:
  void entryChosen(const QString &filePath, int line, int column);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  void filter(const QString &text);
  void choose(QTreeWidgetItem *item);
  void step(int by);

  QLabel *m_title;
  QLineEdit *m_search;
  QTreeWidget *m_tree;
};

#endif
