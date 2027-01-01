#include "terminalsearch.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStyle>
#include <QTextEdit>
#include <QToolButton>

TerminalSearch::TerminalSearch(QPlainTextEdit *view, QWidget *parent)
    : QWidget(parent), m_view(view), m_query(new QLineEdit(this)),
      m_case(new QToolButton(this)), m_status(new QLabel(this)) {
  hide();
  auto *layout = new QHBoxLayout(this);
  layout->setContentsMargins(6, 4, 6, 4);
  layout->setSpacing(4);
  m_query->setObjectName("terminalFindEdit");
  m_query->setPlaceholderText(tr("Find in terminal"));
  m_query->setAccessibleName(tr("Find in terminal"));
  m_query->setClearButtonEnabled(true);
  m_query->installEventFilter(this);
  m_view->installEventFilter(this);
  layout->addWidget(m_query, 1);
  layout->addWidget(m_status);

  auto addButton = [&](QToolButton *button, const QString &label) {
    button->setAccessibleName(label);
    button->setToolTip(label);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::TabFocus);
    button->installEventFilter(this);
    layout->addWidget(button);
  };
  m_case->setCheckable(true);
  m_case->setObjectName("terminalFindCase");
  m_case->setText("Aa");
  addButton(m_case, tr("Match case"));
  auto *previous = new QToolButton(this);
  previous->setIcon(style()->standardIcon(QStyle::SP_ArrowUp));
  addButton(previous, tr("Previous match (Shift+Enter)"));
  auto *next = new QToolButton(this);
  next->setIcon(style()->standardIcon(QStyle::SP_ArrowDown));
  addButton(next, tr("Next match (Enter)"));
  auto *close = new QToolButton(this);
  close->setIcon(style()->standardIcon(QStyle::SP_DialogCloseButton));
  addButton(close, tr("Close search (Esc)"));

  connect(close, &QToolButton::clicked, this, &TerminalSearch::dismiss);
  connect(next, &QToolButton::clicked, this, [this] { find(Step::Next); });
  connect(previous, &QToolButton::clicked, this,
          [this] { find(Step::Previous); });
  connect(m_case, &QToolButton::toggled, this, [this] { find(Step::Restart); });
  connect(m_query, &QLineEdit::textChanged, this,
          [this] { find(Step::Restart); });

  // A running program can overwrite a match or scroll it out of history.
  // Avoid rescanning the entire transcript on every chunk of PTY output.
  m_refresh.setSingleShot(true);
  connect(view->document(), &QTextDocument::contentsChange, this,
          [this](int, int removed, int added) {
            if ((removed || added) && !m_refresh.isActive() && !isHidden() &&
                !m_query->text().isEmpty())
              m_refresh.start(120);
          });
  connect(&m_refresh, &QTimer::timeout, this, [this] {
    const auto sensitivity =
        m_case->isChecked() ? Qt::CaseSensitive : Qt::CaseInsensitive;
    if (m_match.selectedText().compare(m_query->text(), sensitivity) != 0)
      find(Step::Restart);
  });
}

void TerminalSearch::open() {
  if (isHidden()) {
    const auto cursor = m_view->textCursor();
    if (cursor.hasSelection() &&
        cursor.selectionEnd() - cursor.selectionStart() <=
            m_query->maxLength() &&
        !cursor.selectedText().contains(QChar::ParagraphSeparator)) {
      const QSignalBlocker blocker(m_query);
      m_query->setText(cursor.selectedText());
    }
    show();
    emit visibilityChanged();
    find(Step::Restart);
  }
  m_query->setFocus(Qt::ShortcutFocusReason);
  m_query->selectAll();
}

void TerminalSearch::dismiss() {
  m_refresh.stop();
  highlight({});
  hide();
  emit visibilityChanged();
  m_view->setFocus(Qt::ShortcutFocusReason);
}

bool TerminalSearch::eventFilter(QObject *object, QEvent *event) {
  if (event->type() != QEvent::ShortcutOverride &&
      event->type() != QEvent::KeyPress)
    return false;
  const auto *key = static_cast<QKeyEvent *>(event);
  const bool pressed = event->type() == QEvent::KeyPress;
  if (key->key() == Qt::Key_F &&
      key->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)) {
    if (pressed)
      open();
  } else if (object != m_view && key->key() == Qt::Key_Escape) {
    if (pressed)
      dismiss();
  } else if (object == m_query &&
             (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)) {
    if (pressed)
      find(key->modifiers() & Qt::ShiftModifier ? Step::Previous : Step::Next);
  } else {
    return false;
  }
  event->accept();
  return true;
}

void TerminalSearch::find(Step step) {
  const QString query = m_query->text();
  auto *doc = m_view->document();
  QTextDocument::FindFlags flags;
  if (m_case->isChecked())
    flags |= QTextDocument::FindCaseSensitively;
  const bool backwards = step == Step::Previous;
  if (backwards)
    flags |= QTextDocument::FindBackward;
  const int boundary = backwards ? doc->characterCount() - 1 : 0;
  int from = boundary;
  if (step != Step::Restart && m_match.hasSelection())
    from = backwards ? m_match.selectionStart() : m_match.selectionEnd();
  else if (step == Step::Restart && m_view->textCursor().hasSelection())
    from = m_view->textCursor().selectionStart();
  QTextCursor match;
  if (!query.isEmpty()) {
    match = doc->find(query, from, flags);
    if (match.isNull() && from != boundary)
      match = doc->find(query, boundary, flags);
  }
  m_status->setText(!query.isEmpty() && match.isNull() ? tr("No matches")
                                                       : QString());
  highlight(match);
}

void TerminalSearch::highlight(const QTextCursor &match) {
  // A separate selection keeps the prompt, shell cursor and user selection
  // intact. QPlainTextEdit::find would move the live insertion point.
  m_match = match;
  if (match.isNull()) {
    m_view->setExtraSelections({});
    return;
  }
  QTextEdit::ExtraSelection selection;
  selection.cursor = match;
  selection.format.setBackground(m_query->palette().highlight());
  selection.format.setForeground(m_query->palette().highlightedText());
  m_view->setExtraSelections({selection});
  const QRect area = m_view->viewport()->rect();
  const QRect rect = m_view->cursorRect(match);
  if (rect.top() < 0 || rect.bottom() > area.bottom()) {
    auto *bar = m_view->verticalScrollBar();
    bar->setValue(match.blockNumber() - bar->pageStep() / 2);
  }
  if (rect.left() < 0 || rect.right() > area.right()) {
    auto *bar = m_view->horizontalScrollBar();
    bar->setValue(bar->value() + rect.left() - area.width() / 2);
  }
}
