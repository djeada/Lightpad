#include "aighosttext.h"

#include "../core/editor/documenttext.h"
#include "../core/textarea.h"
#include "../editor/vimmode.h"
#include "aifim.h"
#include "airedactor.h"

#include <QKeyEvent>
#include <QPainter>
#include <QTextBlock>

namespace {

constexpr int kMaxFailures = 3;
constexpr int kCooldownMs = 60000;

} // namespace

// Draws the suggestion. It lies over the editor's viewport and lets every
// event through.
class AiGhostOverlay : public QWidget {
public:
  AiGhostOverlay(TextArea *editor, const AiGhostText *ghost)
      : QWidget(editor->viewport()), m_editor(editor), m_ghost(ghost) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    hide();
  }

protected:
  void paintEvent(QPaintEvent *) override {
    if (!m_ghost->isShowing())
      return;
    QPainter painter(this);
    painter.setFont(m_editor->font());
    const QFontMetrics metrics(m_editor->font());
    const QTextCursor cursor = m_editor->textCursor();
    const QRect caret = m_editor->cursorRect();
    QStringList lines = m_ghost->text().split('\n');
    QString tab(m_editor->tabStopDistance() > 0
                    ? qMax(1, qRound(m_editor->tabStopDistance() /
                                     metrics.horizontalAdvance(' ')))
                    : 4,
                ' ');
    for (QString &line : lines)
      line.replace('\t', tab);
    QColor ghost = m_editor->palette().color(QPalette::Text);
    ghost.setAlpha(120);
    const QColor background = m_editor->palette().color(QPalette::Base);

    const int x = caret.left() + 1;
    const QString rest = cursor.block().text().mid(cursor.positionInBlock());
    const int width = metrics.horizontalAdvance(lines.first());
    if (!rest.isEmpty())
      painter.fillRect(QRect(x, caret.top(), this->width() - x, caret.height()),
                       background);
    const int baseline = caret.top() + metrics.ascent();
    painter.setPen(ghost);
    painter.drawText(x, baseline, lines.first());
    if (!rest.isEmpty()) {
      // What follows the cursor moves after the end of the suggestion.
      painter.setPen(m_editor->palette().color(QPalette::Text));
      if (lines.size() == 1)
        painter.drawText(x + width, baseline, rest);
      else
        lines.last() += rest;
    }
    if (lines.size() == 1)
      return;
    int widest = 0;
    for (const QString &line : lines.mid(1))
      widest = qMax(widest, metrics.horizontalAdvance(line));
    QTextCursor start(cursor.block());
    const int left = m_editor->cursorRect(start).left();
    const QRect box(left, caret.bottom() + 1, widest + 12,
                    metrics.lineSpacing() * int(lines.size() - 1) + 4);
    painter.fillRect(box, background);
    QColor border = ghost;
    border.setAlpha(70);
    painter.setPen(border);
    painter.drawRect(box.adjusted(-3, 0, 0, 0));
    painter.setPen(ghost);
    for (qsizetype i = 1; i < lines.size(); ++i)
      painter.drawText(left,
                       box.top() + 2 + metrics.ascent() +
                           metrics.lineSpacing() * int(i - 1),
                       lines[i]);
  }

private:
  TextArea *m_editor;
  const AiGhostText *m_ghost;
};

AiGhostText::AiGhostText(TextArea *editor, AiService &service)
    : QObject(editor), m_editor(editor), m_service(service),
      m_overlay(new AiGhostOverlay(editor, this)) {
  m_debounce.setSingleShot(true);
  connect(&m_debounce, &QTimer::timeout, this, [this]() { request(false); });
  connect(editor->document(), &QTextDocument::contentsChange, this,
          &AiGhostText::onChange);
  connect(editor, &QPlainTextEdit::cursorPositionChanged, this,
          &AiGhostText::onCursorMoved);
  connect(editor, &QPlainTextEdit::updateRequest, this, [this]() {
    if (isShowing())
      m_overlay->update();
  });
  connect(&service, &AiService::settingsChanged, this, [this]() {
    m_failures = 0;
    cancelRequest();
    dismiss();
  });
  editor->installEventFilter(this);
  editor->viewport()->installEventFilter(this);
}

AiGhostText::~AiGhostText() { cancelRequest(); }

AiGhostText::Place AiGhostText::place() const {
  const auto model = m_service.taskModel(AiTask::Completion);
  return {m_editor->textCursor().position(), m_editor->textVersion(),
          m_editor->getDocumentUri(), model.connectionId + '\n' + model.model};
}

bool AiGhostText::canSuggest(bool manual) const {
  const AiSettings &settings = m_service.settings();
  if (!manual && (!settings.completionEnabled ||
                  settings.completionDisabledLanguages.contains(
                      m_editor->language(), Qt::CaseInsensitive) ||
                  !m_editor->hasFocus() ||
                  (m_failures >= kMaxFailures && m_cooldown.isValid() &&
                   m_cooldown.elapsed() < kCooldownMs)))
    return false;
  if (m_editor->isReadOnly() || m_editor->isFilePreview() ||
      m_editor->hasMultipleCursors() || m_editor->textCursor().hasSelection() ||
      m_editor->isCompletionPopupVisible() ||
      !m_service.isReady(AiTask::Completion))
    return false;
  const VimMode *vim = m_editor->vimMode();
  if (vim && vim->isEnabled() && vim->mode() != VimEditMode::Insert)
    return false;
  if (!manual) {
    // In the middle of code a suggestion would mostly be in the way.
    const QTextCursor cursor = m_editor->textCursor();
    const QString rest =
        cursor.block().text().mid(cursor.positionInBlock()).trimmed();
    for (const QChar ch : rest) {
      if (!QStringLiteral(")]};,:\"'`>").contains(ch))
        return false;
    }
  }
  return !m_allowed || m_allowed(m_editor->resolveFilePath());
}

void AiGhostText::onChange(int position, int removed, int added) {
  if (m_inserting)
    return;
  // Typing the suggestion itself keeps the rest of it.
  if (isShowing() && removed == 0 && added > 0 &&
      position == m_shownAt.position && added < m_text.size()) {
    QString typed;
    for (int i = 0; i < added; ++i)
      typed += m_editor->document()->characterAt(position + i);
    typed.replace(QChar::ParagraphSeparator, '\n');
    if (m_text.startsWith(typed)) {
      m_text.remove(0, added);
      m_shownAt.position += added;
      // The revision is only final once the edit block has ended.
      QTimer::singleShot(0, this, [this]() {
        if (!isShowing())
          return;
        Place now = place();
        if (now.position != m_shownAt.position)
          return dismiss();
        m_shownAt = now;
        refresh();
      });
      return;
    }
  }
  cancelRequest();
  dismiss();
  if (m_typed)
    m_debounce.start(m_service.settings().completionDebounceMs);
}

void AiGhostText::onCursorMoved() {
  if (m_inserting)
    return;
  const int position = m_editor->textCursor().position();
  if (isShowing() && position != m_shownAt.position)
    dismiss();
  if (m_reply && position != m_requested.position)
    cancelRequest();
}

void AiGhostText::cancelRequest() {
  m_debounce.stop();
  if (!m_reply)
    return;
  AiReply *reply = m_reply;
  m_reply = nullptr;
  ++m_stats.cancelled;
  reply->disconnect(this);
  reply->cancel();
}

void AiGhostText::trigger() {
  cancelRequest();
  dismiss();
  m_failures = 0;
  if (!m_service.isReady(AiTask::Completion)) {
    emit failed(m_service.problem(AiTask::Completion));
    return;
  }
  request(true);
}

void AiGhostText::request(bool manual) {
  if (m_reply || !canSuggest(manual))
    return;
  const int position = m_editor->textCursor().position();
  const QString text = documentText(m_editor->document());
  AiCompletionRequest completion;
  completion.languageId = m_editor->language();
  completion.prefix =
      text.mid(qMax(0, position - MaxPrefix), qMin(position, MaxPrefix));
  completion.suffix = text.mid(position, MaxSuffix);
  if (completion.prefix.trimmed().isEmpty() && !manual)
    return;
  completion.prefix = AiRedactor::redact(completion.prefix);
  completion.suffix = AiRedactor::redact(completion.suffix);

  m_requested = place();
  const Place wanted = m_requested;
  if (!m_service.isWarm(AiTask::Completion)) {
    if (manual)
      emit loading();
    m_service.warmUp(AiTask::Completion, this,
                     [this, wanted, manual](const AiResult &result) {
                       if (!result.ok()) {
                         noteFailure(result.error.message, manual);
                         return;
                       }
                       if (place() == wanted)
                         request(manual);
                     });
    return;
  }
  m_clock.start();
  // What the model supports is asked once and then remembered.
  m_service.ensureModelInfo(
      AiTask::Completion, this,
      [this, wanted, completion, manual](const AiModelInfo &) {
        if (m_reply || !(place() == wanted))
          return;
        ++m_stats.requests;
        m_reply = m_service.complete(completion);
        connect(m_reply, &AiReply::finished, this,
                [this, wanted, completion, manual](const AiResult &result) {
                  m_reply = nullptr;
                  m_stats.lastLatencyMs = m_clock.elapsed();
                  if (!result.ok()) {
                    noteFailure(result.error.message, manual);
                    return;
                  }
                  m_failures = 0;
                  if (!(place() == wanted) ||
                      m_editor->isCompletionPopupVisible()) {
                    ++m_stats.discarded;
                    return;
                  }
                  const QString text =
                      AiFim::clean(AiRedactor::stripControls(result.text),
                                   completion.prefix, completion.suffix);
                  if (text.isEmpty() || text.contains(AiRedactor::Marker))
                    return;
                  m_text = text;
                  m_shownAt = wanted;
                  ++m_stats.shown;
                  refresh();
                  emit shown(text);
                });
      });
}

void AiGhostText::noteFailure(const QString &message, bool manual) {
  m_cooldown.start();
  if (manual)
    emit failed(message);
  else if (++m_failures == kMaxFailures)
    emit failed(tr("Suggestions are paused for a minute: %1").arg(message));
}

void AiGhostText::refresh() {
  m_overlay->setGeometry(m_editor->viewport()->rect());
  m_overlay->setVisible(isShowing());
  m_overlay->raise();
  m_overlay->update();
}

void AiGhostText::dismiss() {
  if (m_text.isEmpty())
    return;
  m_text.clear();
  refresh();
}

void AiGhostText::insert(const QString &text) {
  // The last check: nothing is inserted anywhere but where it was shown.
  if (!(place() == m_shownAt) || m_editor->isReadOnly())
    return dismiss();
  const QString rest = m_text.mid(text.size());
  m_inserting = true;
  QTextCursor cursor = m_editor->textCursor();
  cursor.beginEditBlock();
  cursor.insertText(text);
  cursor.endEditBlock();
  m_editor->setTextCursor(cursor);
  m_inserting = false;
  ++m_stats.accepted;
  m_text = rest;
  m_shownAt = place();
  refresh();
}

void AiGhostText::accept() {
  if (isShowing())
    insert(m_text);
}

void AiGhostText::acceptWord() {
  if (!isShowing())
    return;
  qsizetype end = 0;
  while (end < m_text.size() && m_text.at(end).isSpace())
    ++end;
  const auto word = [](QChar ch) { return ch.isLetterOrNumber() || ch == '_'; };
  if (end < m_text.size()) {
    if (word(m_text.at(end))) {
      while (end < m_text.size() && word(m_text.at(end)))
        ++end;
    } else {
      ++end;
    }
  }
  insert(m_text.left(end));
}

bool AiGhostText::eventFilter(QObject *object, QEvent *event) {
  // An editor that is being destroyed still gets events, such as losing the
  // focus, when it is only a QWidget any more.
  if (!qobject_cast<QPlainTextEdit *>(static_cast<QObject *>(m_editor)))
    return false;
  if (object == m_editor->viewport()) {
    if (event->type() == QEvent::Resize && isShowing())
      refresh();
    return false;
  }
  switch (event->type()) {
  case QEvent::FocusOut:
    cancelRequest();
    dismiss();
    break;
  case QEvent::ShortcutOverride:
  case QEvent::KeyPress: {
    auto *key = static_cast<QKeyEvent *>(event);
    const bool popup = m_editor->isCompletionPopupVisible();
    if (isShowing() && !popup) {
      const bool plain = key->modifiers() == Qt::NoModifier;
      const bool all = plain && key->key() == Qt::Key_Tab;
      const bool word =
          key->key() == Qt::Key_Right &&
          (key->modifiers() & ~Qt::KeypadModifier) == Qt::ControlModifier;
      const bool escape = plain && key->key() == Qt::Key_Escape;
      if (event->type() == QEvent::ShortcutOverride) {
        if (all || word || escape) {
          event->accept();
          return true;
        }
        return false;
      }
      if (all) {
        accept();
        return true;
      }
      if (word) {
        acceptWord();
        return true;
      }
      if (escape) {
        dismiss();
        // In Vim's Insert mode, Escape also has its own meaning.
        const VimMode *vim = m_editor->vimMode();
        return !(vim && vim->isEnabled());
      }
    }
    // Only typing starts a request: not undo, paste or another program's
    // changes to the file.
    if (event->type() == QEvent::KeyPress)
      m_typed = !(key->modifiers() &
                  (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) &&
                (!key->text().isEmpty() || key->key() == Qt::Key_Return);
    break;
  }
  default:
    break;
  }
  return false;
}
