#ifndef AIMARKDOWN_H
#define AIMARKDOWN_H

#include <QColor>
#include <QString>

// Turns a model's answer into rich text. Everything is escaped, so the
// answer cannot add images, styles or links of its own beyond http(s) ones.
namespace AiMarkdown {

struct Style {
  QColor codeBackground;
  QColor link;
  QColor muted;
  QString codeFont = QStringLiteral("monospace");
};

// `entry` goes into the links under each code block, as
// "lightpad:copy?entry=3&block=0". Mentions of path:line become
// "lightpad:open?path=…&line=…".
QString toHtml(const QString &markdown, const Style &style, int entry,
               bool blockActions);

// A unified diff with coloured lines, cut to a readable length.
QString diffToHtml(const QString &diff, const Style &style, const QColor &added,
                   const QColor &removed);

} // namespace AiMarkdown

#endif
