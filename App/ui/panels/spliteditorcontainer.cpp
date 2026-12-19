#include "spliteditorcontainer.h"
#include "../../core/lightpadpage.h"
#include "../../core/lightpadtabwidget.h"
#include <QApplication>
#include <QVBoxLayout>

namespace {
QSplitter *makeSplitter(Qt::Orientation orientation, QWidget *parent) {
  auto *splitter = new QSplitter(orientation, parent);
  splitter->setHandleWidth(6);
  splitter->setChildrenCollapsible(false);
  return splitter;
}
} // namespace

SplitEditorContainer::SplitEditorContainer(QWidget *parent,
                                           LightpadTabWidget *initial)
    : QWidget(parent), m_rootSplitter(makeSplitter(Qt::Horizontal, this)) {
  setObjectName("splitEditorContainer");
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  m_rootSplitter->setObjectName("splitEditorRootSplitter");
  layout->addWidget(m_rootSplitter);

  m_currentTabWidget = initial ? initial : createTabWidget();
  m_rootSplitter->addWidget(m_currentTabWidget);
  m_tabWidgets.append(m_currentTabWidget);
  updateSidebarHosting();

  // Observe focus after Qt has given it to the child. Moving focus to the
  // tab bar during FocusIn would steal the first click from the editor.
  connect(qApp, &QApplication::focusChanged, this,
          [this](QWidget *, QWidget *now) {
            for (QWidget *widget = now; widget && widget != this;
                 widget = widget->parentWidget()) {
              if (auto *tabs = qobject_cast<LightpadTabWidget *>(widget)) {
                setCurrentTabWidget(tabs);
                return;
              }
            }
          });
}

void SplitEditorContainer::setMainWindow(MainWindow *window) {
  m_mainWindow = window;
  for (auto *tabs : allTabWidgets())
    tabs->setMainWindow(window);
}

LightpadTabWidget *SplitEditorContainer::currentTabWidget() const {
  return m_currentTabWidget;
}

QList<LightpadTabWidget *> SplitEditorContainer::allTabWidgets() const {
  QList<LightpadTabWidget *> result;
  for (const auto &tabs : m_tabWidgets) {
    if (tabs)
      result.append(tabs);
  }
  return result;
}

int SplitEditorContainer::groupCount() const { return allTabWidgets().size(); }

LightpadTabWidget *SplitEditorContainer::split(SplitOrientation orientation) {
  auto *current = currentTabWidget();
  if (!current)
    return nullptr;
  auto *parent = qobject_cast<QSplitter *>(current->parentWidget());
  if (!parent)
    return nullptr;

  const auto direction = orientation == SplitOrientation::Horizontal
                             ? Qt::Horizontal
                             : Qt::Vertical;
  const int index = parent->indexOf(current);
  // Divide the document area evenly. Only the original pane has to make
  // room for the explorer.
  const bool horizontal = direction == Qt::Horizontal;
  const int extent = horizontal ? current->width() : current->height();
  const auto *page = current->getCurrentPage();
  const int sidebar = horizontal && page ? page->visibleExplorerWidth() : 0;
  const int available = extent - parent->handleWidth();
  const int second = qMax(1, (available - sidebar) / 2);
  const int first = qMax(1, available - second);
  auto *next = createTabWidget();
  // Keep the list in the same order as the splitter tree, including when
  // splitting a pane in the middle of the workspace.
  m_tabWidgets.insert(m_tabWidgets.indexOf(current) + 1, next);

  if (parent->orientation() == direction) {
    auto sizes = parent->sizes();
    parent->insertWidget(index + 1, next);
    sizes[index] = first;
    sizes.insert(index + 1, second);
    parent->setSizes(sizes);
  } else {
    auto *nested = makeSplitter(direction, this);
    parent->replaceWidget(index, nested);
    nested->addWidget(current);
    nested->addWidget(next);
    nested->setSizes({first, second});
  }

  updateSidebarHosting();
  emit splitCountChanged(groupCount());
  setCurrentTabWidget(next);
  return next;
}

LightpadTabWidget *SplitEditorContainer::splitHorizontal() {
  return split(SplitOrientation::Horizontal);
}

LightpadTabWidget *SplitEditorContainer::splitVertical() {
  return split(SplitOrientation::Vertical);
}

bool SplitEditorContainer::closeCurrentGroup() {
  auto *current = currentTabWidget();
  const auto groups = allTabWidgets();
  const int index = groups.indexOf(current);
  if (index < 0 || groups.size() <= 1 || !current->closeAllTabs())
    return false;

  removeGroup(current);
  setCurrentTabWidget(
      groups.at(index + 1 < groups.size() ? index + 1 : index - 1));
  updateSidebarHosting();
  emit splitCountChanged(groupCount());
  return true;
}

void SplitEditorContainer::removeGroup(LightpadTabWidget *tabs) {
  auto *splitter = qobject_cast<QSplitter *>(tabs->parentWidget());
  m_tabWidgets.removeAll(tabs);
  // Deferred deletion is safe for actions invoked from a tab. Detach now so
  // both the layout and explorer ownership are correct before the next event.
  tabs->setParent(this);
  tabs->deleteLater();
  if (!splitter || splitter == m_rootSplitter || splitter->count() != 1)
    return;

  // Only the immediate parent can have lost a child. Promote its remaining
  // subtree intact, preserving the orientation and sizes of the other panes.
  auto *outer = qobject_cast<QSplitter *>(splitter->parentWidget());
  const int index = outer->indexOf(splitter);
  const auto sizes = outer->sizes();
  splitter->setParent(this);
  outer->insertWidget(index, splitter->widget(0));
  outer->setSizes(sizes);
  splitter->deleteLater();
}

void SplitEditorContainer::focusNextGroup() { focusRelativeGroup(1); }

void SplitEditorContainer::focusPreviousGroup() { focusRelativeGroup(-1); }

void SplitEditorContainer::focusRelativeGroup(int delta) {
  const auto groups = allTabWidgets();
  if (groups.size() <= 1)
    return;
  const int index = groups.indexOf(m_currentTabWidget);
  setCurrentTabWidget(
      groups.at((index + delta + groups.size()) % groups.size()));
}

bool SplitEditorContainer::hasSplits() const { return groupCount() > 1; }

bool SplitEditorContainer::unsplitAll() {
  const auto groups = allTabWidgets();
  if (groups.size() <= 1)
    return true;

  for (int i = 1; i < groups.size(); ++i) {
    if (!groups.at(i)->closeAllTabs())
      return false;
  }
  for (int i = 1; i < groups.size(); ++i)
    removeGroup(groups.at(i));

  setCurrentTabWidget(groups.first());
  updateSidebarHosting();
  emit splitCountChanged(groupCount());
  return true;
}

void SplitEditorContainer::setCurrentTabWidget(LightpadTabWidget *tabs) {
  if (!tabs || tabs == m_currentTabWidget || !m_tabWidgets.contains(tabs))
    return;
  m_currentTabWidget = tabs;

  QWidget *focus = QApplication::focusWidget();
  if (focus != tabs && !tabs->isAncestorOf(focus)) {
    auto *page = tabs->getCurrentPage();
    if (page && page->getTextArea())
      page->getTextArea()->setFocus();
    else
      tabs->setFocus();
  }
  emit currentGroupChanged(tabs);
}

LightpadTabWidget *SplitEditorContainer::createTabWidget() {
  auto *tabs = new LightpadTabWidget(this);
  tabs->setObjectName(
      QString("splitEditorTabWidget%1").arg(++m_tabWidgetCounter));
  if (m_mainWindow)
    tabs->setMainWindow(m_mainWindow);
  return tabs;
}

void SplitEditorContainer::updateSidebarHosting() {
  const auto groups = allTabWidgets();
  for (auto *tabs : groups) {
    tabs->setProperty("lightpadSidebarHost", tabs == groups.first());
    for (int i = 0; i < tabs->count(); ++i) {
      if (auto *page = tabs->getPage(i))
        page->refreshTreeVisibility();
    }
  }
}
