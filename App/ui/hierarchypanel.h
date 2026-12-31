#ifndef HIERARCHYPANEL_H
#define HIERARCHYPANEL_H

#include "../lsp/lspclient.h"
#include <QHash>
#include <QSet>
#include <QWidget>

class QFileSystemWatcher;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTextDocument;
class QTreeWidget;
class QTreeWidgetItem;

class HierarchyPanel : public QWidget {
  Q_OBJECT

public:
  explicit HierarchyPanel(QWidget *parent = nullptr);
  ~HierarchyPanel() override;
  void setClientProvider(std::function<LspClient *(LspClient *)> provider);
  void setDocumentProvider(
      std::function<QTextDocument *(const QString &)> provider);
  void start(LspClient *client, bool types, const QString &uri,
             LspPosition position);
  void markChanged(const QString &uri);
  QString exportTree(bool mermaid) const;

signals:
  void openLocation(const QString &uri, int line, int character);

private:
  void changeEvent(QEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;
  void cancelRequests();
  void openItem(QTreeWidgetItem *item);
  void reload(LspClient *client);
  void load(QTreeWidgetItem *parent, bool retry = true);
  void populate(QTreeWidgetItem *parent, const QJsonArray &entries);
  void preview(QTreeWidgetItem *item);
  void save(bool mermaid);

  QTreeWidget *m_tree;
  QPlainTextEdit *m_preview;
  QPushButton *m_direction;
  QPushButton *m_export;
  QLabel *m_status;
  QLabel *m_changed;
  QLabel *m_watchLimit;
  QFileSystemWatcher *m_watcher = nullptr;
  QSet<QString> m_files;
  QHash<QTreeWidgetItem *, int> m_pending;
  std::function<QTextDocument *(const QString &)> m_document;
  std::function<LspClient *(LspClient *)> m_clientProvider;
  QPointer<LspClient> m_client;
  QString m_uri;
  LspPosition m_position{};
  bool m_types = false;
  bool m_outgoing = false;
};

#endif
