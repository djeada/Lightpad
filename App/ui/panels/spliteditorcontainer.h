#ifndef SPLITEDITORCONTAINER_H
#define SPLITEDITORCONTAINER_H

#include <QList>
#include <QPointer>
#include <QSplitter>
#include <QWidget>

class LightpadTabWidget;
class MainWindow;

enum class SplitOrientation { Horizontal, Vertical };

class SplitEditorContainer : public QWidget {
  Q_OBJECT

public:
  explicit SplitEditorContainer(QWidget *parent = nullptr,
                                LightpadTabWidget *initial = nullptr);

  void setMainWindow(MainWindow *window);

  LightpadTabWidget *currentTabWidget() const;

  QList<LightpadTabWidget *> allTabWidgets() const;

  int groupCount() const;

  LightpadTabWidget *split(SplitOrientation orientation);

  LightpadTabWidget *splitHorizontal();

  LightpadTabWidget *splitVertical();

  bool closeCurrentGroup();

  void focusNextGroup();

  void focusPreviousGroup();

  bool hasSplits() const;

  bool unsplitAll();

  void setCurrentTabWidget(LightpadTabWidget *tabWidget);

signals:

  void currentGroupChanged(LightpadTabWidget *tabWidget);

  void splitCountChanged(int count);

private:
  LightpadTabWidget *createTabWidget();
  void removeGroup(LightpadTabWidget *tabs);
  void focusRelativeGroup(int delta);
  void updateSidebarHosting();

  MainWindow *m_mainWindow = nullptr;
  QSplitter *m_rootSplitter;
  QList<QPointer<LightpadTabWidget>> m_tabWidgets;
  QPointer<LightpadTabWidget> m_currentTabWidget;
  int m_tabWidgetCounter = 0;
};

#endif
