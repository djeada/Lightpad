#include "commandpalette.h"
#include "../uistylehelper.h"
#include <QApplication>
#include <QMenu>
#include <QScreen>
#include <QSettings>
#include <algorithm>

namespace {
QString withoutMnemonics(const QString &text) {
  if (!text.contains('&'))
    return text;

  QString label;
  label.reserve(text.size());
  for (qsizetype i = 0; i < text.size(); ++i) {
    // Keep the character after a mnemonic marker, including '&' in "&&".
    if (text.at(i) == '&')
      ++i;
    if (i < text.size())
      label += text.at(i);
  }
  return label;
}

// Keys that the window handles itself are written after a tab in the text.
void describeAction(CommandItem &item) {
  const QString text = item.action->text();
  const QString name = withoutMnemonics(text.section('\t', 0, 0));
  item.name = item.category.isEmpty() ? name : item.category + ": " + name;
  item.shortcut = item.action->shortcut().toString(QKeySequence::NativeText);
  if (item.shortcut.isEmpty())
    item.shortcut = text.section('\t', 1);
}
} // namespace

CommandPalette::CommandPalette(QWidget *parent)
    : StyledPopupDialog(parent), m_searchBox(nullptr), m_resultsList(nullptr),
      m_layout(nullptr) {
  setupUI();
  loadRecentCommands();
}

CommandPalette::~CommandPalette() {}

void CommandPalette::setupUI() {
  setMinimumWidth(500);
  setMaximumHeight(400);

  m_layout = new QVBoxLayout(this);
  m_layout->setContentsMargins(8, 8, 8, 8);
  m_layout->setSpacing(4);

  m_searchBox = new QLineEdit(this);
  m_searchBox->setObjectName("commandPaletteSearch");
  m_searchBox->setAccessibleName(tr("Search commands"));
  m_searchBox->setPlaceholderText(tr("Type a command..."));
  m_layout->addWidget(m_searchBox);

  m_resultsList = new QListWidget(this);
  m_resultsList->setObjectName("commandPaletteResults");
  m_resultsList->setAccessibleName(tr("Available commands"));
  m_resultsList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_layout->addWidget(m_resultsList);
  m_emptyState = new QLabel(this);
  m_emptyState->setObjectName("commandPaletteEmptyState");
  m_emptyState->setWordWrap(true);
  m_emptyState->hide();
  m_layout->addWidget(m_emptyState);

  connect(m_searchBox, &QLineEdit::textChanged, this,
          &CommandPalette::onSearchTextChanged);
  connect(m_resultsList, &QListWidget::itemClicked, this,
          &CommandPalette::onItemClicked);

  m_searchBox->installEventFilter(this);
}

void CommandPalette::registerAction(QAction *action, const QString &category) {
  if (!action || action->text().isEmpty())
    return;
  for (const auto &command : std::as_const(m_commands)) {
    if (command.action == action)
      return;
  }

  CommandItem item;
  item.id =
      action->objectName().isEmpty() ? action->text() : action->objectName();
  item.category = category;
  item.action = action;
  describeAction(item);

  m_commands.append(item);
}

void CommandPalette::registerMenu(QMenu *menu, const QString &category) {
  if (!menu)
    return;

  const QString cat =
      category.isEmpty() ? withoutMnemonics(menu->title()) : category;

  for (QAction *action : menu->actions()) {
    if (action->isSeparator())
      continue;

    if (action->menu()) {
      registerMenu(action->menu(), cat);
    } else {
      registerAction(action, cat);
    }
  }
}

void CommandPalette::clearCommands() {
  m_commands.clear();
  m_filteredIndices.clear();
  m_resultsList->clear();
}

void CommandPalette::showPalette() {
  m_searchBox->clear();
  updateResults(QString());

  showCentered();
  m_searchBox->setFocus();

  if (m_resultsList->count() > 0) {
    m_resultsList->setCurrentRow(0);
  }
}

void CommandPalette::keyPressEvent(QKeyEvent *event) {
  switch (event->key()) {
  case Qt::Key_Return:
  case Qt::Key_Enter:
    if (m_resultsList->currentRow() >= 0) {
      executeCommand(m_resultsList->currentRow());
    }
    break;
  case Qt::Key_Up:
    selectPrevious();
    break;
  case Qt::Key_Down:
    selectNext();
    break;
  default:
    StyledPopupDialog::keyPressEvent(event);
  }
}

bool CommandPalette::eventFilter(QObject *obj, QEvent *event) {
  if (obj == m_searchBox && event->type() == QEvent::KeyPress) {
    QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);
    switch (keyEvent->key()) {
    case Qt::Key_Up:
      selectPrevious();
      return true;
    case Qt::Key_Down:
      selectNext();
      return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
      if (m_resultsList->currentRow() >= 0) {
        executeCommand(m_resultsList->currentRow());
      }
      return true;
    }
  }
  return QDialog::eventFilter(obj, event);
}

void CommandPalette::onSearchTextChanged(const QString &text) {
  updateResults(text);
}

void CommandPalette::onItemActivated(QListWidgetItem *item) {
  int row = m_resultsList->row(item);
  if (row >= 0) {
    executeCommand(row);
  }
}

void CommandPalette::onItemClicked(QListWidgetItem *item) {
  onItemActivated(item);
}

void CommandPalette::updateResults(const QString &query) {
  m_resultsList->clear();
  m_filteredIndices.clear();

  QList<QPair<int, int>> scored;

  for (int i = 0; i < m_commands.size(); ++i) {
    CommandItem &command = m_commands[i];
    if (!command.action || !command.action->isEnabled() ||
        !command.action->isVisible())
      continue;
    describeAction(command);
    int score = 0;
    if (query.isEmpty()) {

      int recentBonus = getRecentBonus(m_commands[i].id);
      score = 1000 - i + recentBonus;
    } else {
      score = fuzzyMatch(query.toLower(), m_commands[i].name.toLower());

      if (score > 0) {
        score += getRecentBonus(m_commands[i].id) / 2;
      }
    }

    if (score > 0) {
      scored.append(qMakePair(score, i));
    }
  }

  std::sort(scored.begin(), scored.end(),
            [](const QPair<int, int> &a, const QPair<int, int> &b) {
              return a.first > b.first;
            });

  int maxResults = 15;
  for (int i = 0; i < qMin(scored.size(), maxResults); ++i) {
    int idx = scored[i].second;
    m_filteredIndices.append(idx);

    const CommandItem &cmd = m_commands[idx];
    QListWidgetItem *item = new QListWidgetItem();

    QString displayText = cmd.name;
    if (!cmd.shortcut.isEmpty()) {
      displayText += "  [" + cmd.shortcut + "]";
    }

    if (m_recentCommands.contains(cmd.id) && query.isEmpty()) {
      displayText = "⏱ " + displayText;
    }
    item->setText(displayText);
    item->setToolTip(cmd.action->statusTip().isEmpty()
                         ? cmd.action->toolTip()
                         : cmd.action->statusTip());
    item->setData(Qt::UserRole, idx);
    m_resultsList->addItem(item);
  }

  if (m_resultsList->count() > 0) {
    m_resultsList->setCurrentRow(0);
  }
  const bool empty = m_resultsList->count() == 0;
  m_resultsList->setVisible(!empty);
  m_emptyState->setVisible(empty);
  m_emptyState->setText(query.isEmpty()
                            ? tr("No commands are available in this context.")
                            : tr("No matching commands. Try another search."));

  int itemHeight = 35;
  int newHeight = qBound(110, m_resultsList->count() * itemHeight + 60, 400);
  setFixedHeight(newHeight);
}

int CommandPalette::fuzzyMatch(const QString &pattern, const QString &text) {
  if (pattern.isEmpty())
    return 1000;

  if (text.contains(pattern))
    return 2000 + (1000 - text.indexOf(pattern));

  int patternIdx = 0;
  int score = 0;
  int lastMatchIdx = -1;

  for (int i = 0; i < text.length() && patternIdx < pattern.length(); ++i) {
    if (text[i] == pattern[patternIdx]) {

      if (lastMatchIdx == i - 1) {
        score += 15;
      }

      if (i == 0 || text[i - 1] == ' ' || text[i - 1] == ':') {
        score += 10;
      }
      score += 10;
      lastMatchIdx = i;
      patternIdx++;
    }
  }

  if (patternIdx != pattern.length())
    return 0;

  return score;
}

void CommandPalette::executeCommand(int row) {
  if (row < 0 || row >= m_filteredIndices.size())
    return;

  int cmdIdx = m_filteredIndices[row];
  if (cmdIdx < 0 || cmdIdx >= m_commands.size())
    return;

  QPointer<QAction> action = m_commands[cmdIdx].action;
  if (!action || !action->isEnabled() || !action->isVisible()) {
    updateResults(m_searchBox->text());
    return;
  }

  addToRecentCommands(m_commands[cmdIdx].id);
  hide();

  if (action) {
    action->trigger();
  }
}

void CommandPalette::selectNext() {
  int current = m_resultsList->currentRow();
  if (current < m_resultsList->count() - 1) {
    m_resultsList->setCurrentRow(current + 1);
  }
}

void CommandPalette::selectPrevious() {
  int current = m_resultsList->currentRow();
  if (current > 0) {
    m_resultsList->setCurrentRow(current - 1);
  }
}

void CommandPalette::addToRecentCommands(const QString &commandId) {

  m_recentCommands.removeAll(commandId);

  m_recentCommands.prepend(commandId);

  while (m_recentCommands.size() > MAX_RECENT_COMMANDS) {
    m_recentCommands.removeLast();
  }

  saveRecentCommands();
}

void CommandPalette::loadRecentCommands() {
  QSettings settings("Lightpad", "Lightpad");
  m_recentCommands =
      settings.value("commandPalette/recentCommands").toStringList();
}

void CommandPalette::saveRecentCommands() {
  QSettings settings("Lightpad", "Lightpad");
  settings.setValue("commandPalette/recentCommands", m_recentCommands);
}

int CommandPalette::getRecentBonus(const QString &commandId) const {
  int index = m_recentCommands.indexOf(commandId);
  if (index < 0) {
    return 0;
  }

  return (MAX_RECENT_COMMANDS - index) * 100;
}
