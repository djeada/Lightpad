#include "aitranscript.h"

#include "../../syntax/pluginbasedsyntaxhighlighter.h"
#include "../../syntax/syntaxpluginregistry.h"

#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QScrollBar>
#include <QTextBlock>
#include <QTextLayout>
#include <QTextTable>

namespace {
constexpr int kCardColor = QTextFormat::UserProperty + 1;
constexpr int kMaxHighlighted = 20000;

QString spanStyle(const QTextCharFormat &format) {
  QString style;
  if (format.foreground().style() != Qt::NoBrush)
    style +=
        QStringLiteral("color:%1;").arg(format.foreground().color().name());
  if (format.fontWeight() >= QFont::DemiBold)
    style += QStringLiteral("font-weight:600;");
  if (format.fontItalic())
    style += QStringLiteral("font-style:italic;");
  return style;
}
} // namespace

AiTranscript::AiTranscript(QWidget *parent) : QTextBrowser(parent) {
  setOpenLinks(false);
  setFrameShape(QFrame::NoFrame);
  document()->setDocumentMargin(10);
}

bool AiTranscript::atEnd() const {
  const QScrollBar *bar = verticalScrollBar();
  return bar->value() >= bar->maximum() - 30;
}

void AiTranscript::reset(const QString &html) {
  clear();
  m_lastStart = 0;
  if (html.isEmpty())
    return;
  QTextCursor cursor(document());
  insert(cursor, html);
  tidy();
}

void AiTranscript::addEntry(const QString &html) {
  const bool follow = atEnd();
  QTextCursor cursor(document());
  cursor.beginEditBlock();
  cursor.movePosition(QTextCursor::End);
  if (cursor.position() > 0)
    cursor.insertBlock(QTextBlockFormat(), QTextCharFormat());
  m_lastStart = cursor.position();
  insert(cursor, html);
  cursor.endEditBlock();
  tidy();
  if (follow)
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void AiTranscript::replaceLast(const QString &html) {
  const bool follow = atEnd();
  const int before = verticalScrollBar()->value();
  QTextCursor cursor(document());
  cursor.beginEditBlock();
  cursor.setPosition(qMin(m_lastStart, document()->characterCount() - 1));
  cursor.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
  cursor.removeSelectedText();
  cursor.setBlockFormat(QTextBlockFormat());
  insert(cursor, html);
  cursor.endEditBlock();
  tidy();
  verticalScrollBar()->setValue(follow ? verticalScrollBar()->maximum()
                                       : before);
}

void AiTranscript::insert(QTextCursor &cursor, const QString &html) {
  // The first block takes the format of the one it is put into, which would
  // cost the first paragraph its spacing. An empty one would be left out.
  const int start = cursor.position();
  cursor.insertHtml(QLatin1String("<p>-</p>") + html);
  QTextCursor first(cursor);
  first.setPosition(start);
  first.deleteChar();
}

// The document only knows its new tables once the change is complete.
void AiTranscript::tidy() {
  QTextCursor cursor(document());
  cursor.beginEditBlock();
  const auto frames = document()->rootFrame()->childFrames();
  for (qsizetype i = frames.size(); i-- > 0;) {
    auto *table = qobject_cast<QTextTable *>(frames[i]);
    if (!table)
      continue;
    if (table->lastPosition() < m_lastStart)
      break;
    QTextTableFormat format = table->format();
    if (format.background().style() == Qt::NoBrush)
      continue;
    // Painted with round corners instead.
    format.setProperty(kCardColor, format.background().color());
    format.clearBackground();
    table->setFormat(format);
  }
  // A table needs a block before and after it. Those are not empty lines.
  for (QTextBlock block = document()->findBlock(m_lastStart); block.isValid();
       block = block.next()) {
    if (block.length() > 1 || QTextCursor(block).currentTable())
      continue;
    QTextBlockFormat format;
    format.setLineHeight(1, QTextBlockFormat::FixedHeight);
    QTextCursor(block).setBlockFormat(format);
  }
  cursor.endEditBlock();
}

void AiTranscript::resizeEvent(QResizeEvent *event) {
  // Keeps the end in view when something below takes up space.
  const bool follow = atEnd();
  QTextBrowser::resizeEvent(event);
  if (follow)
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void AiTranscript::paintEvent(QPaintEvent *event) {
  {
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing);
    const QPointF offset(horizontalScrollBar()->value(),
                         verticalScrollBar()->value());
    painter.translate(-offset);
    const QRectF visible = QRectF(event->rect()).translated(offset);
    for (QTextFrame *frame : document()->rootFrame()->childFrames()) {
      const QTextFrameFormat format = frame->frameFormat();
      if (!format.hasProperty(kCardColor))
        continue;
      // The position of a table is that of the text in its first cell, but its
      // size includes the margins.
      const QRectF frameRect =
          document()->documentLayout()->frameBoundingRect(frame);
      const qreal padding = format.toTableFormat().cellPadding();
      const QRectF card =
          QRectF(frameRect.topLeft() - QPointF(padding, padding),
                 frameRect.size() -
                     QSizeF(format.leftMargin() + format.rightMargin(),
                            format.topMargin() + format.bottomMargin()))
              .adjusted(0.5, 0.5, -0.5, -0.5);
      if (!card.intersects(visible))
        continue;
      painter.setPen(m_border.isValid() ? QPen(m_border) : QPen(Qt::NoPen));
      painter.setBrush(format.colorProperty(kCardColor));
      painter.drawRoundedRect(card, 7, 7);
    }
  }
  QTextBrowser::paintEvent(event);
}

QString AiTranscript::highlight(const QString &code, const QString &language,
                                const Theme &theme) {
  if (language.isEmpty() || code.size() > kMaxHighlighted)
    return {};
  const auto &registry = SyntaxPluginRegistry::instance();
  const QString name = language.toLower();
  ISyntaxPlugin *plugin = registry.getPluginByLanguageId(name);
  if (!plugin)
    plugin = registry.getPluginByExtension(name);
  if (!plugin)
    return {};
  QTextDocument document;
  document.setPlainText(code);
  PluginBasedSyntaxHighlighter highlighter(plugin, theme, QString(), &document);
  highlighter.setVisibleBlockRange(0, document.blockCount());
  highlighter.rehighlight();
  QStringList lines;
  for (QTextBlock block = document.begin(); block.isValid();
       block = block.next()) {
    const QString text = block.text();
    QString line;
    qsizetype at = 0;
    for (const auto &range : block.layout()->formats()) {
      const qsizetype start = qMax<qsizetype>(at, range.start);
      const qsizetype end =
          qMin<qsizetype>(text.size(), range.start + range.length);
      const QString style = spanStyle(range.format);
      if (end <= start || style.isEmpty())
        continue;
      line += text.mid(at, start - at).toHtmlEscaped() +
              QStringLiteral("<span style=\"%1\">%2</span>")
                  .arg(style, text.mid(start, end - start).toHtmlEscaped());
      at = end;
    }
    lines << line + text.mid(at).toHtmlEscaped();
  }
  return lines.join('\n');
}
