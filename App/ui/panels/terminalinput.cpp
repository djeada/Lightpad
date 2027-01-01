#include "terminal.h"
#include "terminalview.h"
#include "ui_terminal.h"

#include <QContextMenuEvent>
#include <QFontMetricsF>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScrollBar>
#include <QTextBlock>
#include <QWheelEvent>

namespace {
// Some keyboard layouts produce AltGr as Ctrl+Alt. Prefer the character
// supplied by the layout (e.g. German AltGr+Q for @) over a control code.
bool isLayoutText(const QKeyEvent *event) {
  const auto mods = event->modifiers();
  const QString text = event->text();
  if (text.isEmpty() || !text.front().isPrint())
    return false;
  if (mods & Qt::GroupSwitchModifier)
    return true;
  if (!(mods & Qt::ControlModifier) || !(mods & Qt::AltModifier))
    return false;
  const int key = event->key();
  const bool letterOrDigit = (key >= Qt::Key_A && key <= Qt::Key_Z) ||
                             (key >= Qt::Key_0 && key <= Qt::Key_9);
  return !letterOrDigit || text.front().toUpper().unicode() != key;
}
} // namespace

// Use the same bindings for ShortcutOverride and KeyPress. Otherwise an
// application shortcut can consume the key before the terminal sees it.
bool Terminal::handleLocalShortcut(QKeyEvent *event, bool ptyInput) {
  auto mods = event->modifiers();
  mods.setFlag(Qt::KeypadModifier, false);
  const auto ctrlShift = Qt::ControlModifier | Qt::ShiftModifier;
  const int key = event->key();
  const auto dispatch = [this, event](auto action) {
    if (event->type() == QEvent::KeyPress)
      (this->*action)();
    return true;
  };

  if (!ptyInput && !m_oneShot && isLayoutText(event)) {
    if (event->type() == QEvent::KeyPress)
      insertInputText(event->text());
    return true;
  }

  if ((mods == ctrlShift && key == Qt::Key_C) ||
      (mods == Qt::ControlModifier && key == Qt::Key_Insert))
    return dispatch(&Terminal::copySelectionToClipboard);

  // Ctrl+V starts Visual Block mode. Keep explicit paste bindings in TUIs.
  const bool fullScreen = ptyInput && (m_alternateScreenActive || m_oneShot);
  if ((mods == ctrlShift && key == Qt::Key_V) ||
      (mods == Qt::ShiftModifier && key == Qt::Key_Insert) ||
      (!fullScreen && event->matches(QKeySequence::Paste)))
    return dispatch(&Terminal::pasteClipboardText);

  if ((mods == Qt::ControlModifier || mods == ctrlShift) &&
      (key == Qt::Key_Plus || key == Qt::Key_Equal))
    return dispatch(&Terminal::zoomIn);
  if (mods == Qt::ControlModifier && key == Qt::Key_Minus)
    return dispatch(&Terminal::zoomOut);
  if (mods == Qt::ControlModifier && key == Qt::Key_0)
    return dispatch(&Terminal::zoomReset);
  return false;
}

bool Terminal::shouldTerminalConsumeShortcut(QKeyEvent *keyEvent) const {
  const Qt::KeyboardModifiers mods =
      keyEvent->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier |
                               Qt::AltModifier | Qt::MetaModifier);
  const int key = keyEvent->key();
  if (isLayoutText(keyEvent))
    return true;
  if (mods == (Qt::ControlModifier | Qt::ShiftModifier) && key == Qt::Key_F)
    return false;

  // Give an editor its mappings even if the IDE has application shortcuts
  // on the same keys. Keep system shortcuts such as Alt+F4 available.
  if ((m_alternateScreenActive || m_oneShot) && !(mods & Qt::MetaModifier) &&
      !(mods & Qt::AltModifier && key == Qt::Key_F4) &&
      ((key >= Qt::Key_F1 && key <= Qt::Key_F12) ||
       (mods & Qt::ControlModifier && key >= Qt::Key_A && key <= Qt::Key_Z)))
    return true;

  if (mods & Qt::ControlModifier && !(mods & Qt::MetaModifier)) {
    if (mods == Qt::ControlModifier && key >= Qt::Key_A && key <= Qt::Key_Z)
      return true;
    if (key >= Qt::Key_2 && key <= Qt::Key_8)
      return true;
    switch (key) {
    case Qt::Key_At:
    case Qt::Key_AsciiCircum:
    case Qt::Key_BracketLeft:
    case Qt::Key_BracketRight:
    case Qt::Key_Backslash:
    case Qt::Key_Underscore:
    case Qt::Key_Slash:
    case Qt::Key_Question:
    case Qt::Key_Space:
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down:
    case Qt::Key_Home:
    case Qt::Key_End:
    case Qt::Key_PageUp:
    case Qt::Key_PageDown:
    case Qt::Key_Insert:
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
      return true;
    default:
      return false;
    }
  }

  if (mods == Qt::AltModifier ||
      mods == (Qt::AltModifier | Qt::ShiftModifier)) {
    return !keyEvent->text().isEmpty() || key == Qt::Key_Left ||
           key == Qt::Key_Right || key == Qt::Key_Backspace;
  }

  if (mods == Qt::NoModifier || mods == Qt::ShiftModifier) {
    return key < Qt::Key_F1 || key > Qt::Key_F35;
  }

  return false;
}

QByteArray Terminal::ptyKeySequence(QKeyEvent *keyEvent) const {
  if (isLayoutText(keyEvent))
    return keyEvent->text().toUtf8();

  const Qt::KeyboardModifiers mods = keyEvent->modifiers();
  const bool ctrl = mods & Qt::ControlModifier;
  const bool shift = mods & Qt::ShiftModifier;
  const bool alt = mods & Qt::AltModifier;
  const int key = keyEvent->key();
  const int modifierCode = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);

  auto cursorKey = [&](char final) {
    if (modifierCode > 1) {
      return QStringLiteral("\x1b[1;%1%2")
          .arg(modifierCode)
          .arg(QLatin1Char(final))
          .toLatin1();
    }
    return QByteArray(m_applicationCursorKeys ? "\x1bO" : "\x1b[") + final;
  };
  auto tildeKey = [&](int number) {
    if (modifierCode > 1) {
      return QStringLiteral("\x1b[%1;%2~")
          .arg(number)
          .arg(modifierCode)
          .toLatin1();
    }
    return QStringLiteral("\x1b[%1~").arg(number).toLatin1();
  };
  auto functionKey = [&](char final) {
    if (modifierCode > 1) {
      return QStringLiteral("\x1b[1;%1%2")
          .arg(modifierCode)
          .arg(QLatin1Char(final))
          .toLatin1();
    }
    return QByteArray("\x1bO") + final;
  };

  const QByteArray prefix = alt ? QByteArray("\x1b") : QByteArray();
  switch (key) {
  case Qt::Key_Up:
    return cursorKey('A');
  case Qt::Key_Down:
    return cursorKey('B');
  case Qt::Key_Right:
    return cursorKey('C');
  case Qt::Key_Left:
    return cursorKey('D');
  case Qt::Key_Home:
    return cursorKey('H');
  case Qt::Key_End:
    return cursorKey('F');
  case Qt::Key_Insert:
    return tildeKey(2);
  case Qt::Key_Delete:
    return tildeKey(3);
  case Qt::Key_PageUp:
    return tildeKey(5);
  case Qt::Key_PageDown:
    return tildeKey(6);
  case Qt::Key_F1:
    return functionKey('P');
  case Qt::Key_F2:
    return functionKey('Q');
  case Qt::Key_F3:
    return functionKey('R');
  case Qt::Key_F4:
    return functionKey('S');
  case Qt::Key_F5:
    return tildeKey(15);
  case Qt::Key_F6:
    return tildeKey(17);
  case Qt::Key_F7:
    return tildeKey(18);
  case Qt::Key_F8:
    return tildeKey(19);
  case Qt::Key_F9:
    return tildeKey(20);
  case Qt::Key_F10:
    return tildeKey(21);
  case Qt::Key_F11:
    return tildeKey(23);
  case Qt::Key_F12:
    return tildeKey(24);
  case Qt::Key_Return:
  case Qt::Key_Enter:
    return prefix + '\r';
  case Qt::Key_Backspace:
    return prefix + (ctrl ? '\x08' : '\x7f');
  case Qt::Key_Tab:
    return shift ? QByteArray("\x1b[Z") : prefix + '\t';
  case Qt::Key_Backtab:
    return QByteArray("\x1b[Z");
  case Qt::Key_Escape:
    return prefix + '\x1b';
  default:
    break;
  }

  if (ctrl) {
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
      return prefix + QByteArray(1, char(key - Qt::Key_A + 1));
    }
    switch (key) {
    case Qt::Key_Space:
    case Qt::Key_At:
    case Qt::Key_2:
      return prefix + QByteArray(1, '\0');
    case Qt::Key_BracketLeft:
    case Qt::Key_3:
      return prefix + QByteArray("\x1b");
    case Qt::Key_Backslash:
    case Qt::Key_4:
      return prefix + QByteArray("\x1c");
    case Qt::Key_BracketRight:
    case Qt::Key_5:
      return prefix + QByteArray("\x1d");
    case Qt::Key_AsciiCircum:
    case Qt::Key_6:
      return prefix + QByteArray("\x1e");
    case Qt::Key_Underscore:
    case Qt::Key_Slash:
    case Qt::Key_7:
      return prefix + QByteArray("\x1f");
    case Qt::Key_Question:
    case Qt::Key_8:
      return prefix + QByteArray("\x7f");
    default:
      break;
    }
  }

  const QString text = keyEvent->text();
  if (text.isEmpty()) {
    return QByteArray();
  }
  if (alt && !text.startsWith(QChar('\x1b'))) {
    return prefix + text.toUtf8();
  }
  return text.toUtf8();
}

bool Terminal::handlePtyKeyPress(QKeyEvent *keyEvent) {
  const Qt::KeyboardModifiers mods = keyEvent->modifiers();
  const bool ctrl = mods & Qt::ControlModifier;
  const bool shift = mods & Qt::ShiftModifier;
  const int key = keyEvent->key();

  const bool fullScreen = m_alternateScreenActive || m_oneShot;
  if (!fullScreen && shift && !ctrl && !(mods & Qt::AltModifier)) {
    QScrollBar *bar = ui->textEdit->verticalScrollBar();
    switch (key) {
    case Qt::Key_PageUp:
      bar->setValue(bar->value() - bar->pageStep());
      return true;
    case Qt::Key_PageDown:
      bar->setValue(bar->value() + bar->pageStep());
      return true;
    case Qt::Key_Home:
      bar->setValue(bar->minimum());
      return true;
    case Qt::Key_End:
      bar->setValue(bar->maximum());
      return true;
    default:
      break;
    }
  }

  const QByteArray sequence = ptyKeySequence(keyEvent);
  if (sequence.isEmpty()) {
    return true;
  }

  placeCaretAtAnsiCursor();
  scrollToBottom();
  writeToShell(sequence);
  return true;
}

void Terminal::setMouseMode(int mode) {
  m_mouseMode = mode;
  m_reportedButtons = {};
  m_localMiddlePress = false;
  m_lastMouseCell = {};
  m_wheelRemainder = {};
  ui->textEdit->viewport()->setMouseTracking(mode == 1003);
}

void Terminal::resetInputReporting() {
  setMouseMode(0);
  ui->textEdit->setPreeditText({});
  m_sgrMouse = false;
  m_reportFocus = false;
  m_cursorStyle = 0;
}

QPoint Terminal::mouseCell(const QPointF &position) const {
  // Text positions stop at the end of each line. Keep blank columns and
  // rows addressable, but use actual block heights for rendered lines.
  const QFontMetricsF metrics(ui->textEdit->font());
  const qreal margin = ui->textEdit->document()->documentMargin();
  const int column = int((position.x() - margin) /
                         qMax<qreal>(1, metrics.horizontalAdvance('M')));
  const QTextCursor hit = ui->textEdit->cursorForPosition(position.toPoint());
  const QRect rect = ui->textEdit->cursorRect(hit);
  int row = hit.blockNumber() - m_screenTop;
  if (position.y() > rect.bottom() && !hit.block().next().isValid())
    row += int((position.y() - rect.top()) /
               qMax<qreal>(1, metrics.lineSpacing()));
  return QPoint(qBound(1, column + 1, screenColumns()),
                qBound(1, row + 1, screenRows()));
}

QPoint Terminal::wheelSteps(const QWheelEvent *event, int stepSize) {
  if (event->phase() == Qt::ScrollBegin)
    m_wheelRemainder = {};
  QPointF delta = event->angleDelta();
  if (delta.isNull()) {
    // Match one line per 40 angle units for pixel-only trackpads.
    delta = QPointF(event->pixelDelta()) *
            (40.0 / qMax(1, ui->textEdit->fontMetrics().lineSpacing()));
  }
  // Keep one axis per gesture update and accumulate fine wheel movements.
  const bool horizontal = qAbs(delta.x()) > qAbs(delta.y());
  int &remainder = horizontal ? m_wheelRemainder.rx() : m_wheelRemainder.ry();
  const qreal distance = horizontal ? delta.x() : delta.y();
  if ((distance > 0 && remainder < 0) || (distance < 0 && remainder > 0))
    remainder = 0;
  // Bound the number of repeated sequences one event can enqueue.
  remainder += qRound(qBound(-12000.0, distance, 12000.0));
  const int steps = remainder / stepSize;
  remainder %= stepSize;
  return horizontal ? QPoint(steps, 0) : QPoint(0, steps);
}

bool Terminal::handlePtyMouse(QEvent *event) {
  const auto type = event->type();
  if (type == QEvent::ContextMenu) {
    auto *menu = static_cast<QContextMenuEvent *>(event);
    return menu->reason() == QContextMenuEvent::Mouse &&
           !(menu->modifiers() & Qt::ShiftModifier);
  }
  const bool wheel = type == QEvent::Wheel;
  const bool motion = type == QEvent::MouseMove;
  const bool release = type == QEvent::MouseButtonRelease;
  if (!wheel && !motion && !release && type != QEvent::MouseButtonPress &&
      type != QEvent::MouseButtonDblClick)
    return false;

  auto *input = static_cast<QSinglePointEvent *>(event);
  const auto mods = input->modifiers();
  const auto button = input->button();
  // Shift starts a local selection. Finish each drag where it started,
  // even when the modifier changes before the button is released.
  if (release) {
    if (!(m_reportedButtons & button))
      return false;
    m_reportedButtons &= ~button;
  } else if (motion && input->buttons()) {
    if (!(input->buttons() & m_reportedButtons))
      return false;
  } else if (mods & Qt::ShiftModifier) {
    return false;
  }

  const QPoint cell = mouseCell(input->position());
  int code;
  int repeats = 1;
  if (wheel) {
    const QPoint steps = wheelSteps(static_cast<QWheelEvent *>(event), 120);
    if (steps.isNull())
      return true;
    repeats = steps.manhattanLength();
    if (steps.x())
      code = steps.x() > 0 ? 66 : 67;
    else
      code = steps.y() > 0 ? 64 : 65;
  } else {
    const auto buttons = motion ? input->buttons() : Qt::MouseButtons(button);
    if (motion && (m_mouseMode == 1000 || (!buttons && m_mouseMode != 1003) ||
                   m_lastMouseCell == cell))
      return true;
    m_lastMouseCell = cell;
    if (buttons & Qt::LeftButton)
      code = 0;
    else if (buttons & Qt::MiddleButton)
      code = 1;
    else if (buttons & Qt::RightButton)
      code = 2;
    else if (motion)
      code = 3;
    else
      return false;
    if (motion) {
      code |= 32;
    } else if (!release) {
      m_reportedButtons |= button;
      ui->textEdit->setFocus(Qt::MouseFocusReason);
    } else if (!m_sgrMouse) {
      code = 3;
    }
  }
  if (mods & Qt::AltModifier)
    code |= 8;
  if (mods & Qt::ControlModifier)
    code |= 16;
  QByteArray report;
  if (m_sgrMouse) {
    report = "\x1b[<" + QByteArray::number(code) + ';' +
             QByteArray::number(cell.x()) + ';' + QByteArray::number(cell.y()) +
             (release ? 'm' : 'M');
  } else if (cell.x() <= 223 && cell.y() <= 223) {
    // The original xterm encoding has a single byte for each coordinate.
    report = QByteArray("\x1b[M") + char(32 + code) + char(32 + cell.x()) +
             char(32 + cell.y());
  }
  writeToShell(report.repeated(repeats));
  return true;
}
