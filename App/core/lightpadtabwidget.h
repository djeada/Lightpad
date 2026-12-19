#ifndef LIGHTPADTABWIDGET_H
#define LIGHTPADTABWIDGET_H

#include <QPlainTextEdit>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <functional>

class MainWindow;
class LightpadPage;

class LightpadTabBar : public QTabBar {
  Q_OBJECT

public:
  explicit LightpadTabBar(QWidget *parent = nullptr);

protected:
  void contextMenuEvent(QContextMenuEvent *event) override;
  QSize tabSizeHint(int index) const override;
  QSize minimumTabSizeHint(int index) const override;

signals:
  void closeTab(int index);
  void closeOtherTabs(int index);
  void closeTabsToTheRight(int index);
  void closeAllTabs();
  void copyAbsolutePath(int index);
  void copyRelativePath(int index);
  void copyFileName(int index);
  void revealInFileExplorer(int index);
  void runTab(int index);
  void debugTab(int index);
  void pinRunTab(int index, bool pin);
  void configureRunTab(int index);
};

class LightpadTabWidget : public QTabWidget {
  Q_OBJECT

public:
  using CloseGuard = std::function<bool(LightpadTabWidget *, int)>;

  LightpadTabWidget(QWidget *parent = nullptr);
  void addNewTab(const QString &title = {});
  void addViewerTab(QWidget *viewer, const QString &filePath,
                    const QString &projectRootPath = {});
  void setMainWindow(MainWindow *window);
  void setTheme(const QString &backgroundColor, const QString &foregroundColor,
                const QString &surfaceColor, const QString &hoverColor,
                const QString &accentColor, const QString &borderColor);
  void setFilePath(int index, QString filePath);
  void setCloseGuard(CloseGuard guard);
  bool requestCloseTab(int index);
  void forceCloseTab(int index);
  bool closeAllTabs();
  bool closeCurrentTab();
  LightpadPage *getPage(int index) const;
  LightpadPage *getCurrentPage() const;
  QString getFilePath(int index) const;
  bool isViewerTab(int index) const;
  bool isPinnedRunFile(const QString &filePath) const;

signals:
  void editorClosed(QPlainTextEdit *editor);
  void tabClosed(const QString &filePath);

protected:
  void tabRemoved(int index) override;
  void tabInserted(int index) override;

private slots:
  void onCloseTab(int index);
  void onCloseOtherTabs(int index);
  void onCloseTabsToTheRight(int index);
  void onCloseAllTabs();
  void onCopyAbsolutePath(int index);
  void onCopyRelativePath(int index);
  void onCopyFileName(int index);
  void onRevealInFileExplorer(int index);
  void onRunTab(int index);
  void onDebugTab(int index);
  void onPinRunTab(int index, bool pin);
  void onConfigureRunTab(int index);

private:
  void addPage(LightpadPage *page, const QString &title,
               const QString &projectRootPath);
  void updateCloseButtons();
  void setupTabBar();
  MainWindow *mainWindow = nullptr;
  QToolButton *newTabButton;
  CloseGuard m_closeGuard;
  QString m_foregroundColor;
  QString m_backgroundColor;
  QString m_hoverColor;
  QString m_accentColor;
};

#endif
