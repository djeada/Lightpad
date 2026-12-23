#ifndef AIMARKDOWN_H
#define AIMARKDOWN_H

#include <QColor>
#include <QString>
#include <functional>

// Turns a model's answer into rich text. Everything is escaped, so the
// answer cannot add images, styles or links of its own beyond http(s) ones.
namespace AiMarkdown {

struct Style {
  QColor codeBackground;
  QColor link;
  QColor muted;
  QString codeFont = QStringLiteral("monospace");
  int size = 13; // Of ordinary text, in pixels.
  // Optional: turns code of a language into coloured HTML. It has to escape
  // the code. An empty result means plain text.
  std::function<QString(const QString &code, const QString &language)>
      highlight;
};

// `entry` goes into the links under each code block, as
// "lightpad:copy?entry=3&block=0". Mentions of path:line become
// "lightpad:open?path=…&line=…".
QString toHtml(const QString &markdown, const Style &style, int entry,
               bool blockActions);

// A box with preformatted text, such as the output of a command.
QString box(const QString &text, const Style &style);

// A unified diff with coloured lines, cut to a readable length.
QString diffToHtml(const QString &diff, const Style &style, const QColor &added,
                   const QColor &removed);

} // namespace AiMarkdown

#endif
