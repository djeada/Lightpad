#include "editorintelligence.h"
#include "../core/textarea.h"
#include "../theme/themeengine.h"

#include <QEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QScreen>
#include <QScrollBar>
#include <QTextBlock>

namespace {
constexpr int kRetryDelayMs = 500;
constexpr int kTextDelayMs = 300;
constexpr int kCursorDelayMs = 200;
constexpr int kScrollDelayMs = 150;
constexpr int kHintMarginLines = 60;
constexpr int kMaxHintLength = 60;

bool overlaps(const LspRange &range, int firstLine, int lastLine) {
  return range.start.line <= lastLine && range.end.line >= firstLine;
}
} // namespace

EditorIntelligence::EditorIntelligence(Host host, QObject *parent)
    : QObject(parent), m_host(std::move(host)) {
  for (QTimer *timer : {&m_textTimer, &m_cursorTimer, &m_scrollTimer})
    timer->setSingleShot(true);
  m_textTimer.setInterval(kTextDelayMs);
  m_cursorTimer.setInterval(kCursorDelayMs);
  m_scrollTimer.setInterval(kScrollDelayMs);
  connect(&m_textTimer, &QTimer::timeout, this, &EditorIntelligence::refresh);
  connect(&m_cursorTimer, &QTimer::timeout, this,
          &EditorIntelligence::requestOccurrences);
  connect(&m_scrollTimer, &QTimer::timeout, this,
          &EditorIntelligence::requestInlayHints);
}

void EditorIntelligence::setEditor(TextArea *editor) {
  const QString filePath = editor ? editor->resolveFilePath() : QString();
  if (editor == m_editor && filePath == m_filePath)
    return;
  hideSignature();
  if (m_editor && m_editor != editor) {
    m_editor->removeEventFilter(this);
    m_editor->document()->disconnect(this);
    m_editor->disconnect(this);
    m_editor->verticalScrollBar()->disconnect(this);
    m_editor->setOccurrences({});
  }
  const bool changed = m_editor != editor;
  m_editor = editor;
  m_filePath = filePath;
  if (!editor)
    return;
  if (changed) {
    editor->installEventFilter(this);
    connect(editor->document(), &QTextDocument::contentsChange, this,
            [this](int, int removed, int added) {
              if (removed || added)
                textChanged();
            });
    connect(editor, &TextArea::highlighterReplaced, &m_textTimer,
            qOverload<>(&QTimer::start));
    connect(editor, &QPlainTextEdit::cursorPositionChanged, this,
            &EditorIntelligence::cursorMoved);
    connect(editor->verticalScrollBar(), &QScrollBar::valueChanged, this,
            [this]() {
              hideSignature();
              if (m_inlayHints)
                m_scrollTimer.start();
            });
  }
  m_textTimer.start(0);
}

LspClient *EditorIntelligence::readyClient() {
  if (!m_editor || m_filePath.isEmpty())
    return nullptr;
  LspClient *client = m_host.client(m_filePath);
  if (!client || !client->isReady())
    return nullptr;
  connect(client, &LspClient::refreshRequested, &m_textTimer,
          qOverload<>(&QTimer::start), Qt::UniqueConnection);
  return client;
}

// Asks about the current editor. An answer that comes after another edit, or
// for an editor that is no longer current, is dropped.
void EditorIntelligence::ask(const QString &method, const QJsonObject &params,
                             std::function<void(const QJsonValue &)> done,
                             int tries) {
  LspClient *client = readyClient();
  if (!client)
    return;
  m_host.flush(m_filePath);
  if (const int running = m_running.take(method))
    client->cancelRequest(running);
  const QPointer<TextArea> editor = m_editor;
  const int version = editor->textVersion();
  m_running[method] = client->request(
      method, params, this,
      [this, method, params, editor, version, tries,
       done = std::move(done)](const QJsonValue &result, const QString &error) {
        m_running.remove(method);
        const auto current = [this, editor, version]() {
          return editor && editor == m_editor &&
                 editor->textVersion() == version;
        };
        if (!current())
          return;
        if (error.isEmpty())
          return done(result);
        // rust-analyzer does this while it loads a project.
        if (error != LspClient::outdatedError() || tries <= 0)
          return;
        QTimer::singleShot(kRetryDelayMs, this, [=]() {
          if (current() && !m_running.contains(method))
            ask(method, params, done, tries - 1);
        });
      });
}

void EditorIntelligence::textChanged() {
  m_editor->setOccurrences({});
  m_textTimer.start(kTextDelayMs);
  // The cursor is moved after the change is reported.
  QTimer::singleShot(0, this, [this]() {
    LspClient *client = readyClient();
    if (!client || !client->supportsCapability("signatureHelp"))
      return;
    const QTextCursor cursor = m_editor->textCursor();
    const int column = cursor.positionInBlock();
    const QString line = cursor.block().text();
    const bool typing = m_editor->hasFocus() && column > 0;
    if ((m_signature && m_signature->isVisible()) ||
        (typing && client->serverCapabilities().signatureTriggers.contains(
                       line[column - 1])))
      requestSignature(false);
  });
}

void EditorIntelligence::cursorMoved() {
  if (m_signature && m_signature->isVisible()) {
    if (cursorPosition().line != m_signatureLine)
      hideSignature();
  }
  m_cursorTimer.start();
}

void EditorIntelligence::refresh() {
  requestSemanticTokens();
  requestInlayHints();
  requestOccurrences();
}

LspPosition EditorIntelligence::cursorPosition() const {
  const QTextCursor cursor = m_editor->textCursor();
  return {cursor.blockNumber(), cursor.positionInBlock()};
}

// --- Colours --------------------------------------------------------------

QVector<SemanticToken>
EditorIntelligence::decodeSemanticTokens(const QJsonArray &data,
                                         const LspSemanticLegend &legend) {
  static const QHash<QString, SyntaxTokenKind> names{
      {"namespace", SyntaxTokenKind::Namespace},
      {"type", SyntaxTokenKind::Type},
      {"class", SyntaxTokenKind::Type},
      {"struct", SyntaxTokenKind::Type},
      {"enum", SyntaxTokenKind::Type},
      {"union", SyntaxTokenKind::Type},
      {"interface", SyntaxTokenKind::Type},
      {"concept", SyntaxTokenKind::Type},
      {"typeAlias", SyntaxTokenKind::Type},
      {"typeParameter", SyntaxTokenKind::Type},
      {"selfTypeKeyword", SyntaxTokenKind::BuiltinType},
      {"builtinType", SyntaxTokenKind::BuiltinType},
      {"enumMember", SyntaxTokenKind::Constant},
      {"const", SyntaxTokenKind::Constant},
      {"static", SyntaxTokenKind::Constant},
      {"constParameter", SyntaxTokenKind::Constant},
      {"function", SyntaxTokenKind::Function},
      {"method", SyntaxTokenKind::Function},
      {"macro", SyntaxTokenKind::Macro},
      {"property", SyntaxTokenKind::Member},
      {"parameter", SyntaxTokenKind::Parameter},
      {"variable", SyntaxTokenKind::Identifier},
      {"comment", SyntaxTokenKind::Comment}, // Code that is left out.
      {"lifetime", SyntaxTokenKind::Lifetime},
  };
  // Looked up once, by index.
  QVector<int> kinds;
  for (const QString &type : legend.types)
    kinds.append(names.contains(type) ? int(names.value(type)) : -1);
  const auto bit = [&legend](const char *name) {
    const int index = int(legend.modifiers.indexOf(QLatin1String(name)));
    return index < 0 || index > 30 ? 0 : 1 << index;
  };
  const int definition = bit("definition");
  const int readOnly = bit("readonly");
  const int wide = bit("globalScope") | bit("fileScope") | bit("static");
  const int deprecated = bit("deprecated");

  QVector<SemanticToken> tokens;
  tokens.reserve(data.size() / 5);
  int line = 0;
  int start = 0;
  for (qsizetype i = 0; i + 4 < data.size(); i += 5) {
    const int down = data.at(i).toInt();
    line += down;
    start = (down ? 0 : start) + data.at(i + 1).toInt();
    const int kind = kinds.value(data.at(i + 3).toInt(), -1);
    if (kind < 0)
      continue;
    const int modifiers = data.at(i + 4).toInt();
    SemanticToken token;
    token.line = line;
    token.start = start;
    token.length = data.at(i + 2).toInt();
    token.kind = SyntaxTokenKind(kind);
    token.readOnly = modifiers & readOnly;
    token.deprecated = modifiers & deprecated;
    if (token.kind == SyntaxTokenKind::Function && (modifiers & definition))
      token.kind = SyntaxTokenKind::FunctionDefinition;
    // A constant, not just a variable that does not change.
    if (token.kind == SyntaxTokenKind::Identifier && token.readOnly &&
        (modifiers & wide))
      token.kind = SyntaxTokenKind::Constant;
    tokens.append(token);
  }
  return tokens;
}

void EditorIntelligence::requestSemanticTokens() {
  LspClient *client = readyClient();
  if (!client || !client->supportsCapability("semanticTokens"))
    return;
  const LspSemanticLegend legend = client->serverCapabilities().semanticLegend;
  ask("textDocument/semanticTokens/full",
      {{"textDocument", QJsonObject{{"uri", m_editor->getDocumentUri()}}}},
      [this, legend](const QJsonValue &result) {
        if (result.isObject())
          m_editor->setSemanticTokens(decodeSemanticTokens(
              result.toObject()["data"].toArray(), legend));
      });
}

void EditorIntelligence::requestOccurrences() {
  LspClient *client = readyClient();
  if (!client || !client->supportsCapability("documentHighlight") ||
      m_editor->textCursor().hasSelection()) {
    if (m_editor)
      m_editor->setOccurrences({});
    return;
  }
  const int position = m_editor->textCursor().position();
  ask("textDocument/documentHighlight",
      LspClient::positionParams(m_editor->getDocumentUri(), cursorPosition()),
      [this, position](const QJsonValue &result) {
        if (m_editor->textCursor().position() != position)
          return; // The cursor's timer asks again.
        QList<LspRange> ranges;
        for (const QJsonValue &item : result.toArray())
          ranges.append(
              LspRange::fromJson(item.toObject()["range"].toObject()));
        // A name that is used once needs no marks.
        m_editor->setOccurrences(ranges.size() > 1 ? ranges
                                                   : QList<LspRange>());
      });
}

// --- Inferred types -------------------------------------------------------

QMap<int, QString>
EditorIntelligence::hintsByLine(const QList<LspInlayHint> &hints,
                                const std::function<QString(int)> &lineText) {
  QMap<int, QStringList> lines;
  for (const LspInlayHint &hint : hints) {
    // rust-analyzer's "{unknown}" says nothing.
    if (hint.kind != 1 || hint.label.contains(QLatin1String("{unknown}")))
      continue;
    const QString text = lineText(hint.position.line);
    int start = qMin(hint.position.character, int(text.size()));
    const int end = start;
    while (start > 0 && LineScanner::isWord(text[start - 1]))
      --start;
    QString label = hint.label.trimmed();
    // ": i32" belongs to a name, "-> i32" and chains stand on their own.
    if (label.startsWith(':'))
      label.prepend(text.mid(start, end - start));
    if (label.size() > kMaxHintLength)
      label = label.left(kMaxHintLength - 1) + QChar(0x2026);
    lines[hint.position.line].append(label);
  }
  QMap<int, QString> result;
  for (auto it = lines.cbegin(); it != lines.cend(); ++it)
    result[it.key()] = it.value().join(", ");
  return result;
}

void EditorIntelligence::requestInlayHints() {
  LspClient *client = readyClient();
  if (!m_inlayHints || !client || !client->supportsCapability("inlayHint"))
    return;
  const int last = m_editor->blockCount() - 1;
  const QRect view = m_editor->viewport()->rect();
  const int top = m_editor->cursorForPosition(view.topLeft()).blockNumber();
  const int bottom =
      m_editor->cursorForPosition(view.bottomLeft()).blockNumber();
  const LspRange range{{qMax(0, top - kHintMarginLines), 0},
                       {qMin(last, bottom + kHintMarginLines), 0}};
  ask("textDocument/inlayHint",
      {{"textDocument", QJsonObject{{"uri", m_editor->getDocumentUri()}}},
       {"range", range.toJson()}},
      [this](const QJsonValue &result) {
        const QTextDocument *document = m_editor->document();
        m_editor->setInlayHints(hintsByLine(
            LspClient::parseInlayHints(result), [document](int line) {
              return document->findBlockByNumber(line).text();
            }));
      });
}

void EditorIntelligence::setInlayHintsEnabled(bool enabled) {
  m_inlayHints = enabled;
  if (enabled)
    requestInlayHints();
  else if (m_editor)
    m_editor->setInlayHints({});
}

// --- Parameters of a call -------------------------------------------------

QString EditorIntelligence::signatureHtml(const LspSignatureHelp &help,
                                          const QColor &accent,
                                          const QColor &muted) {
  if (help.signatures.isEmpty())
    return {};
  const int index =
      qBound(0, help.activeSignature, int(help.signatures.size()) - 1);
  const LspSignatureInfo &signature = help.signatures[index];
  QString label = signature.label.toHtmlEscaped();
  QString documentation;
  const int active = signature.activeParameter;
  if (active >= 0 && active < signature.parameters.size()) {
    // Find this parameter after the ones before it: names can repeat.
    qsizetype from = signature.label.indexOf('(') + 1;
    for (int i = 0; i < active; ++i) {
      const QString &earlier = signature.parameters[i].label;
      const qsizetype at = signature.label.indexOf(earlier, from);
      if (at >= 0)
        from = at + earlier.size();
    }
    const QString &name = signature.parameters[active].label;
    const qsizetype at = signature.label.indexOf(name, from);
    if (at >= 0 && !name.isEmpty())
      label = QStringLiteral("%1<b style='color:%2'>%3</b>%4")
                  .arg(signature.label.left(at).toHtmlEscaped(), accent.name(),
                       name.toHtmlEscaped(),
                       signature.label.mid(at + name.size()).toHtmlEscaped());
    documentation = signature.parameters[active].documentation;
  }
  if (documentation.isEmpty())
    documentation = signature.documentation;
  documentation =
      documentation.trimmed().section(QStringLiteral("\n\n"), 0, 0).left(400);

  QString html;
  if (help.signatures.size() > 1)
    html = QStringLiteral("<span style='color:%1'>%2/%3</span>&nbsp; ")
               .arg(muted.name())
               .arg(index + 1)
               .arg(help.signatures.size());
  html += QStringLiteral("<span>%1</span>").arg(label);
  if (!documentation.isEmpty())
    html += QStringLiteral("<br><span style='color:%1'>%2</span>")
                .arg(muted.name(), documentation.toHtmlEscaped());
  return html;
}

void EditorIntelligence::requestSignature(bool manual) {
  ask("textDocument/signatureHelp",
      LspClient::positionParams(m_editor->getDocumentUri(), cursorPosition()),
      [this, manual](const QJsonValue &result) {
        const LspSignatureHelp help =
            LspClient::parseSignatureHelp(result.toObject());
        const ThemeColors &colors =
            ThemeEngine::instance().activeTheme().colors;
        const QString html =
            signatureHtml(help, colors.accentPrimary, colors.textMuted);
        if (html.isEmpty()) {
          hideSignature();
          if (manual)
            m_host.showStatus(tr("The cursor is not inside a call"));
          return;
        }
        if (!m_signature) {
          m_signature = new QLabel(m_editor, Qt::ToolTip);
          m_signature->setObjectName("signatureHelp");
          m_signature->setAttribute(Qt::WA_ShowWithoutActivating);
          m_signature->setTextFormat(Qt::RichText);
          m_signature->setMargin(6);
        }
        const QColor background = colors.surfacePopover.isValid()
                                      ? colors.surfacePopover
                                      : colors.surfaceRaised;
        m_signature->setStyleSheet(
            QStringLiteral("QLabel { background: %1; color: %2; "
                           "border: 1px solid %3; }")
                .arg(background.name(), colors.textPrimary.name(),
                     colors.borderDefault.name()));
        m_signature->setFont(m_editor->font());
        m_signature->setWordWrap(false);
        m_signature->setText(html);
        const int limit = qMax(300, m_editor->width() - 40);
        if (m_signature->sizeHint().width() > limit) {
          m_signature->setWordWrap(true);
          m_signature->setFixedWidth(limit);
        } else {
          m_signature->setMinimumWidth(0);
          m_signature->setMaximumWidth(QWIDGETSIZE_MAX);
        }
        m_signature->adjustSize();
        // Above the line, where it does not cover completions.
        const QRect caret = m_editor->cursorRect();
        QPoint at = m_editor->viewport()->mapToGlobal(caret.topLeft());
        at.ry() -= m_signature->height() + 4;
        const QRect screen = m_editor->screen()->availableGeometry();
        if (at.y() < screen.top())
          at = m_editor->viewport()->mapToGlobal(caret.bottomLeft()) +
               QPoint(0, 4);
        at.setX(qMax(screen.left(),
                     qMin(at.x(), screen.right() - m_signature->width())));
        m_signature->move(at);
        m_signature->show();
        m_signatureLine = cursorPosition().line;
      });
}

void EditorIntelligence::showSignatureHelp() {
  LspClient *client = readyClient();
  if (client && client->supportsCapability("signatureHelp"))
    requestSignature(true);
  else
    m_host.showStatus(tr("Parameter hints need a running language server"));
}

void EditorIntelligence::hideSignature() {
  if (m_signature) {
    m_signature->hide();
    m_signature->deleteLater();
    m_signature = nullptr;
  }
}

bool EditorIntelligence::eventFilter(QObject *watched, QEvent *event) {
  if (m_signature && watched == m_editor &&
      (event->type() == QEvent::FocusOut ||
       (event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape)))
    hideSignature();
  return QObject::eventFilter(watched, event);
}

// --- Actions --------------------------------------------------------------

void EditorIntelligence::findReferences() {
  LspClient *client = readyClient();
  if (!client || !client->supportsCapability("references")) {
    m_host.showStatus(tr("Finding references needs a running language server"));
    return;
  }
  QTextCursor word = m_editor->textCursor();
  word.select(QTextCursor::WordUnderCursor);
  const QString name = word.selectedText();
  QJsonObject params =
      LspClient::positionParams(m_editor->getDocumentUri(), cursorPosition());
  params["context"] = QJsonObject{{"includeDeclaration", true}};
  m_host.showStatus(tr("Searching for references..."));
  ask("textDocument/references", params, [this, name](const QJsonValue &value) {
    const QList<LspLocation> locations = LspClient::parseLocations(value);
    if (locations.isEmpty()) {
      m_host.showStatus(tr("No references found"));
      return;
    }
    m_host.showStatus({});
    m_host.showLocations(
        tr("%n reference(s) to '%1'", nullptr, int(locations.size())).arg(name),
        locations);
  });
}

void EditorIntelligence::showCodeActions() {
  LspClient *client = readyClient();
  if (!client || !client->supportsCapability("codeAction")) {
    m_host.showStatus(tr("Quick fixes need a running language server"));
    return;
  }
  const QTextCursor cursor = m_editor->textCursor();
  const auto position = [this](int at) {
    const QTextBlock block = m_editor->document()->findBlock(at);
    return LspPosition{block.blockNumber(), at - block.position()};
  };
  const LspRange range{position(cursor.selectionStart()),
                       position(cursor.selectionEnd())};
  QJsonArray diagnostics;
  for (const LspDiagnostic &diagnostic : m_editor->diagnostics()) {
    if (overlaps(diagnostic.range, range.start.line, range.end.line) &&
        !diagnostic.raw.isEmpty())
      diagnostics.append(diagnostic.raw);
  }
  ask("textDocument/codeAction",
      {{"textDocument", QJsonObject{{"uri", m_editor->getDocumentUri()}}},
       {"range", range.toJson()},
       {"context", QJsonObject{{"diagnostics", diagnostics}}}},
      [this](const QJsonValue &result) {
        QList<LspCodeAction> actions = LspClient::parseCodeActions(result);
        if (actions.isEmpty()) {
          m_host.showStatus(tr("No fixes or refactorings here"));
          return;
        }
        const auto rank = [](const LspCodeAction &action) {
          return action.isPreferred                   ? 0
                 : action.kind.startsWith("quickfix") ? 1
                 : action.kind.startsWith("refactor") ? 2
                                                      : 3;
        };
        std::stable_sort(actions.begin(), actions.end(),
                         [&rank](const auto &a, const auto &b) {
                           return rank(a) < rank(b);
                         });
        auto *menu = new QMenu(m_editor);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        int group = rank(actions.first());
        for (const LspCodeAction &action : std::as_const(actions)) {
          if (qMax(1, rank(action)) != qMax(1, group))
            menu->addSeparator();
          group = rank(action);
          QString title = action.title;
          menu->addAction(title.replace('&', "&&"), this,
                          [this, action]() { runCodeAction(action); });
        }
        menu->setActiveAction(menu->actions().first());
        menu->popup(m_editor->viewport()->mapToGlobal(
            m_editor->cursorRect().bottomLeft()));
      });
}

void EditorIntelligence::runCodeAction(const LspCodeAction &action) {
  LspClient *client = readyClient();
  if (!client)
    return;
  if (action.edit.changes.isEmpty() && !action.raw.contains("edit") &&
      action.command.isEmpty() &&
      client->serverCapabilities().codeActionResolve) {
    ask("codeAction/resolve", action.raw, [this](const QJsonValue &result) {
      const LspWorkspaceEdit edit =
          LspClient::parseWorkspaceEdit(result.toObject()["edit"].toObject());
      if (!m_host.applyEdit(edit) && !edit.hasFileOperations)
        m_host.showStatus(tr("The language server sent no changes"));
    });
    return;
  }
  if (!action.edit.changes.isEmpty() || action.edit.hasFileOperations) {
    // The command builds on the edit.
    if (!m_host.applyEdit(action.edit))
      return;
  }
  if (!action.command.isEmpty()) {
    m_host.flush(m_filePath);
    // The server answers by asking for an edit.
    client->request("workspace/executeCommand",
                    {{"command", action.command["command"]},
                     {"arguments", action.command["arguments"].toArray()}},
                    this, [this](const QJsonValue &, const QString &error) {
                      if (!error.isEmpty())
                        m_host.showStatus(error);
                    });
  }
}
