#include "aimarkdown.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QStringList>
#include <QUrl>

namespace {

QString tr(const char *text) {
  return QCoreApplication::translate("AiMarkdown", text);
}

QString anchor(const QString &target, const QString &label,
               const QColor &color) {
  return QStringLiteral("<a href=\"%1\" style=\"color:%2\">%3</a>")
      .arg(target.toHtmlEscaped(), color.name(), label);
}

QString openLink(const QString &path, const QString &line) {
  return QStringLiteral("lightpad:open?path=%1&line=%2")
      .arg(QString::fromLatin1(QUrl::toPercentEncoding(path)), line);
}

// Emphasis, links and path references in text without code.
QString inlineText(const QString &text, const AiMarkdown::Style &style) {
  static const QRegularExpression token(QStringLiteral(
      "\\[([^\\]\\n]+)\\]\\((https?://[^\\s)]+)\\)|"
      "(https?://[^\\s<>\"')]+)|"
      "((?:[\\w.+-]+/)*[\\w+-][\\w.+-]*\\.[A-Za-z]\\w*):(\\d+)(?:-\\d+)?|"
      "\\*\\*([^*\\n]+)\\*\\*|"
      "(?<![\\w*])\\*([^*\\s][^*\\n]*)\\*(?![\\w*])"));
  QString html;
  qsizetype at = 0;
  auto matches = token.globalMatch(text);
  while (matches.hasNext()) {
    const auto match = matches.next();
    html += text.mid(at, match.capturedStart() - at).toHtmlEscaped();
    at = match.capturedEnd();
    if (!match.captured(1).isEmpty())
      // The real address is shown, whatever the label claims.
      html += anchor(match.captured(2), match.captured(1).toHtmlEscaped(),
                     style.link) +
              QStringLiteral(" (%1)").arg(
                  QUrl(match.captured(2)).host().toHtmlEscaped());
    else if (!match.captured(3).isEmpty())
      html += anchor(match.captured(3), match.captured(3).toHtmlEscaped(),
                     style.link);
    else if (!match.captured(4).isEmpty())
      html += anchor(openLink(match.captured(4), match.captured(5)),
                     match.captured(0).toHtmlEscaped(), style.link);
    else if (!match.captured(6).isEmpty())
      html +=
          QStringLiteral("<b>%1</b>").arg(match.captured(6).toHtmlEscaped());
    else
      html +=
          QStringLiteral("<i>%1</i>").arg(match.captured(7).toHtmlEscaped());
  }
  return html + text.mid(at).toHtmlEscaped();
}

QString inlineHtml(const QString &line, const AiMarkdown::Style &style) {
  static const QRegularExpression reference(
      QStringLiteral("^((?:[\\w.+-]+/)*[\\w+-][\\w.+-]*\\.[A-Za-z]\\w*)"
                     ":(\\d+)(?:-\\d+)?$"));
  const QStringList parts = line.split('`');
  QString html;
  for (qsizetype i = 0; i < parts.size(); ++i) {
    if (i % 2 == 0 || i == parts.size() - 1) {
      // An unmatched backtick stays as it is.
      html += (i % 2 ? QStringLiteral("`") : QString()) +
              inlineText(parts[i], style);
      continue;
    }
    QString code = parts[i].toHtmlEscaped();
    const auto match = reference.match(parts[i]);
    if (match.hasMatch())
      code = anchor(openLink(match.captured(1), match.captured(2)), code,
                    style.link);
    html += QStringLiteral("<span style=\"font-family:'%1'; "
                           "background-color:%2\">%3</span>")
                .arg(style.codeFont.toHtmlEscaped(),
                     style.codeBackground.name(), code);
  }
  return html;
}

QString codeHtml(const QString &code, const QString &language,
                 const AiMarkdown::Style &style, int entry, int block,
                 bool actions) {
  QString html =
      QStringLiteral("<table width=\"100%\" cellpadding=\"6\" "
                     "cellspacing=\"0\" bgcolor=\"%1\"><tr><td>"
                     "<pre style=\"font-family:'%2'; margin:0; "
                     "white-space:pre-wrap\">%3</pre></td></tr></table>")
          .arg(style.codeBackground.name(), style.codeFont.toHtmlEscaped(),
               code.toHtmlEscaped());
  if (!actions)
    return html;
  const auto link = [&](const char *action, const QString &label) {
    return anchor(QStringLiteral("lightpad:%1?entry=%2&block=%3")
                      .arg(QLatin1String(action))
                      .arg(entry)
                      .arg(block),
                  label, style.link);
  };
  QStringList links{link("copy", tr("Copy")),
                    link("insert", tr("Insert at cursor")),
                    link("apply", tr("Review as edit…"))};
  if (language.contains(QLatin1String("sql"), Qt::CaseInsensitive))
    links << link("sql", tr("Open as query"));
  return html + QStringLiteral("<p style=\"margin-top:2px\"><small>%1</small>"
                               "</p>")
                    .arg(links.join(QStringLiteral(" &nbsp; ")));
}

} // namespace

QString AiMarkdown::toHtml(const QString &markdown, const Style &style,
                           int entry, bool blockActions) {
  static const QRegularExpression fence(
      QStringLiteral("^( {0,3})(`{3,}|~{3,})\\s*([^\\s`]*)[^`]*$"));
  static const QRegularExpression heading(QStringLiteral("^(#{1,6})\\s+(.*)$"));
  static const QRegularExpression bullet(
      QStringLiteral("^(\\s*)([-*+]|\\d+[.)])\\s+(.*)$"));
  QString html;
  QStringList paragraph;
  const auto flush = [&]() {
    if (paragraph.isEmpty())
      return;
    html +=
        QStringLiteral("<p>%1</p>").arg(paragraph.join(QStringLiteral("<br>")));
    paragraph.clear();
  };
  int block = 0;
  const QStringList lines = markdown.split('\n');
  for (qsizetype i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];
    if (const auto open = fence.match(line); open.hasMatch()) {
      flush();
      const QString marker = open.captured(2);
      QStringList code;
      bool closed = false;
      for (++i; i < lines.size(); ++i) {
        const QString trimmed = lines[i].trimmed();
        if (trimmed.size() >= marker.size() &&
            trimmed.count(marker.at(0)) == trimmed.size()) {
          closed = true;
          break;
        }
        code << lines[i];
      }
      html += codeHtml(code.join('\n'), open.captured(3), style, entry, block,
                       blockActions && closed);
      ++block;
      continue;
    }
    if (const auto match = heading.match(line); match.hasMatch()) {
      flush();
      html += QStringLiteral("<p><b>%1</b></p>")
                  .arg(inlineHtml(match.captured(2), style));
      continue;
    }
    if (const auto match = bullet.match(line); match.hasMatch()) {
      flush();
      const int indent = 14 + 7 * int(match.captured(1).size());
      const QString mark = match.captured(2).at(0).isDigit()
                               ? match.captured(2)
                               : QString(QChar(0x2022));
      html += QStringLiteral("<p style=\"margin:0 0 0 %1px\">%2 %3</p>")
                  .arg(indent)
                  .arg(mark, inlineHtml(match.captured(3), style));
      continue;
    }
    if (line.trimmed().isEmpty())
      flush();
    else
      paragraph << inlineHtml(line, style);
  }
  flush();
  return html;
}

QString AiMarkdown::diffToHtml(const QString &diff, const Style &style,
                               const QColor &added, const QColor &removed) {
  constexpr int kMaxLines = 60;
  QStringList lines = diff.split('\n');
  while (!lines.isEmpty() && lines.last().isEmpty())
    lines.removeLast();
  const qsizetype left = lines.size() - kMaxLines;
  QStringList html;
  for (const QString &line : lines.mid(0, kMaxLines)) {
    const QString text = line.left(400).toHtmlEscaped();
    const QColor color = line.startsWith('+')   ? added
                         : line.startsWith('-') ? removed
                         : line.startsWith('@') ? style.muted
                                                : QColor();
    html << (color.isValid() ? QStringLiteral("<span style=\"color:%1\">%2"
                                              "</span>")
                                   .arg(color.name(), text)
                             : text);
  }
  if (left > 0)
    html << QStringLiteral("<span style=\"color:%1\">%2</span>")
                .arg(style.muted.name(), QCoreApplication::translate(
                                             "AiMarkdown", "… %n more line(s)",
                                             nullptr, int(left)));
  return QStringLiteral("<table width=\"100%\" cellpadding=\"6\" "
                        "cellspacing=\"0\" bgcolor=\"%1\"><tr><td>"
                        "<pre style=\"font-family:'%2'; margin:0; "
                        "white-space:pre-wrap\">%3</pre></td></tr></table>")
      .arg(style.codeBackground.name(), style.codeFont.toHtmlEscaped(),
           html.join('\n'));
}
