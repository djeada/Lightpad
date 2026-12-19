#ifndef LIGHTPADPAGE_H
#define LIGHTPADPAGE_H

#include "../filetree/filedirtreecontroller.h"
#include "../filetree/filedirtreemodel.h"
#include "../filetree/gitfilesystemmodel.h"
#include "../filetree/lightpadtreeview.h"
#include "../filetree/projectsearch.h"
#include "textarea.h"

#include <QFileSystemModel>
#include <QTreeView>
#include <QWidget>

class Minimap;
class GitIntegration;
class QLabel;
class QToolButton;
class ExplorerSearchWidget;
class QSplitter;
struct Theme;
class ThemeDefinition;

class LightpadPage : public QWidget {

  Q_OBJECT

public:
  explicit LightpadPage(QWidget *parent = nullptr, QWidget *viewer = nullptr);
  QTreeView *getTreeView();
  // Viewer pages have the same explorer as an editor, but no text buffer.
  TextArea *getTextArea();
  bool isEmptyUntitledEditor() const;
  Minimap *getMinimap();
  void setTreeViewVisible(bool flag);
  void refreshTreeVisibility();
  void setMinimapVisible(bool flag);
  bool isMinimapVisible() const;
  void setModelRootIndex(QString path);
  void setMainWindow(MainWindow *window);
  void setSharedFileSystemModel(GitFileSystemModel *sharedModel);
  void setFilePath(QString path);
  void closeTabPage(QString path);
  void updateModel();
  QString getFilePath();
  QString getFilePath(const QModelIndex &index);

  bool hasRunTemplate() const;

  QString getAssignedTemplateId() const;

  void setProjectRootPath(const QString &path);

  QString getProjectRootPath() const;

  void setGitIntegration(GitIntegration *git);

  void setGitStatusEnabled(bool enabled);

  void refreshGitStatus();
  void setTreeFilterText(const QString &text);
  QString getTreeFilterText() const;
  void setTreeSearchOptions(const ProjectSearch::Options &options);
  void setExplorerWidth(int width);
  int visibleExplorerWidth() const;
  void activateTreeIndex(const QModelIndex &index);

  void revealPath(const QString &path);
  void applyTheme(const Theme &theme);
  void applyTheme(const ThemeDefinition &theme);
  MainWindow *getMainWindow() const;

private:
  MainWindow *mainWindow = nullptr;
  QWidget *treeContainer = nullptr;
  QWidget *treeHeader = nullptr;
  QLabel *treeTitleLabel = nullptr;
  QLabel *treePathLabel = nullptr;

  void updateTreePathLabel();
  ExplorerSearchWidget *treeSearch = nullptr;
  QToolButton *treeSearchButton = nullptr;
  QToolButton *treeNewFileButton = nullptr;
  QToolButton *treeNewFolderButton = nullptr;
  QToolButton *treeMoreButton = nullptr;
  QTreeView *treeView = nullptr;
  QSplitter *m_explorerSplitter = nullptr;
  TextArea *textArea = nullptr;
  Minimap *minimap = nullptr;
  GitFileSystemModel *model = nullptr;
  bool m_ownsModel = true;
  GitIntegration *m_gitIntegration = nullptr;
  QString m_treeFilterText;
  bool m_treeWanted = false;
  QString filePath;
  QString projectRootPath;
};

#endif
