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
  return QStringLiteral("<a href=\"%1\" style=\"color:%2; "
                        "text-decoration:none\">%3</a>")
      .arg(target.toHtmlEscaped(), color.name(), label);
}

QString openLink(const QString &path, const QString &line) {
  return QStringLiteral("lightpad:open?path=%1&line=%2")
      .arg(QString::fromLatin1(QUrl::toPercentEncoding(path)), line);
}

// Stands for a piece of code while the text around it is read. It is not a
// character, so it cannot be part of an answer.
constexpr QChar kCodeMark(0xFDD0);

// Emphasis, links and path references. The code in it was taken out.
QString inlineText(const QString &text, const AiMarkdown::Style &style) {
  static const QRegularExpression token(QStringLiteral(
      "\\[([^\\]\\n]+)\\]\\((https?://[^\\s)\\x{FDD0}]+)\\)|"
      "(https?://[^\\s<>\"')\\x{FDD0}]+)|"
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
      html += QStringLiteral("<b>") + inlineText(match.captured(6), style) +
              QStringLiteral("</b>");
    else
      html += QStringLiteral("<i>") + inlineText(match.captured(7), style) +
              QStringLiteral("</i>");
  }
  return html + text.mid(at).toHtmlEscaped();
}

QString inlineHtml(const QString &line, const AiMarkdown::Style &style) {
  static const QRegularExpression reference(
      QStringLiteral("^((?:[\\w.+-]+/)*[\\w+-][\\w.+-]*\\.[A-Za-z]\\w*)"
                     ":(\\d+)(?:-\\d+)?$"));
  const QStringList parts = QString(line).remove(kCodeMark).split('`');
  QString text;
  QStringList codes;
  for (qsizetype i = 0; i < parts.size(); ++i) {
    if (i % 2 == 0 || i == parts.size() - 1) {
      // An unmatched backtick stays as it is.
      text += (i % 2 ? QStringLiteral("`") : QString()) + parts[i];
      continue;
    }
    QString code = parts[i].toHtmlEscaped();
    const auto match = reference.match(parts[i]);
    if (match.hasMatch())
      code = anchor(openLink(match.captured(1), match.captured(2)), code,
                    style.link);
    codes << QStringLiteral("<span style=\"font-family:'%1'; font-size:%2px; "
                            "background-color:%3\">%4</span>")
                 .arg(style.codeFont.toHtmlEscaped())
                 .arg(style.size - 1)
                 .arg(style.codeBackground.name(), code);
    text += kCodeMark;
  }
  const QStringList around = inlineText(text, style).split(kCodeMark);
  QString html = around.first();
  for (qsizetype i = 1; i < around.size(); ++i)
    html += codes.value(i - 1) + around[i];
  return html;
}

QString pre(const QString &html, const AiMarkdown::Style &style) {
  return QStringLiteral("<pre style=\"font-family:'%1'; font-size:%2px; "
                        "margin:0; white-space:pre-wrap\">%3</pre>")
      .arg(style.codeFont.toHtmlEscaped())
      .arg(style.size - 1)
      .arg(html);
}

QString card(const QString &rows, const AiMarkdown::Style &style) {
  return QStringLiteral("<table width=\"100%\" cellpadding=\"8\" "
                        "cellspacing=\"0\" bgcolor=\"%1\" "
                        "style=\"margin-top:4px; margin-bottom:10px\">%2"
                        "</table>")
      .arg(style.codeBackground.name(), rows);
}

QString codeHtml(const QString &code, const QString &language,
                 const AiMarkdown::Style &style, int entry, int block,
                 bool actions) {
  QString html = style.highlight ? style.highlight(code, language) : QString();
  if (html.isEmpty())
    html = code.toHtmlEscaped();
  const auto link = [&](const char *action, const QString &label) {
    return QStringLiteral("<a href=\"%1\" style=\"color:%2; "
                          "text-decoration:none\">%3</a>")
        .arg(QStringLiteral("lightpad:%1?entry=%2&block=%3")
                 .arg(QLatin1String(action))
                 .arg(entry)
                 .arg(block)
                 .toHtmlEscaped(),
             style.link.name(), label);
  };
  QStringList links;
  if (actions) {
    links << link("copy", tr("Copy")) << link("insert", tr("Insert"))
          << link("apply",
                  tr("Review as edit…").replace(' ', QLatin1String("&nbsp;")));
    if (language.contains(QLatin1String("sql"), Qt::CaseInsensitive))
      links << link("sql",
                    tr("Open as query").replace(' ', QLatin1String("&nbsp;")));
  }
  QString rows;
  if (actions || !language.isEmpty())
    rows = QStringLiteral(
               "<tr><td style=\"padding-bottom:0\"><span style=\"color:%1; "
               "font-size:%2px\">%3</span></td><td align=\"right\" "
               "style=\"padding-bottom:0\"><span style=\"font-size:%2px\">%4"
               "</span></td></tr>")
               .arg(style.muted.name())
               .arg(style.size - 2)
               .arg(language.toHtmlEscaped(),
                    links.join(QStringLiteral(" &nbsp;&nbsp; ")));
  return card(rows + QStringLiteral("<tr><td colspan=\"2\">%1</td></tr>")
                         .arg(pre(html, style)),
              style);
}

QStringList tableCells(const QString &line) {
  QString row = line.trimmed();
  if (row.startsWith('|'))
    row.remove(0, 1);
  if (row.endsWith('|'))
    row.chop(1);
  // A bar inside code, or written as "\|", does not end a cell.
  QStringList cells{QString()};
  bool code = false;
  for (qsizetype i = 0; i < row.size(); ++i) {
    if (row[i] == '\\' && i + 1 < row.size() && row[i + 1] == '|') {
      cells.last() += row[++i];
      continue;
    }
    if (row[i] == '`')
      code = !code;
    if (row[i] == '|' && !code)
      cells << QString();
    else
      cells.last() += row[i];
  }
  for (QString &cell : cells)
    cell = cell.trimmed();
  return cells;
}

} // namespace

QString AiMarkdown::toHtml(const QString &markdown, const Style &style,
                           int entry, bool blockActions) {
  static const QRegularExpression fence(
      QStringLiteral("^( {0,3})(`{3,}|~{3,})\\s*([^\\s`]*)[^`]*$"));
  static const QRegularExpression heading(QStringLiteral("^(#{1,6})\\s+(.*)$"));
  static const QRegularExpression bullet(
      QStringLiteral("^(\\s*)([-*+]|\\d+[.)])\\s+(.*)$"));
  static const QRegularExpression tableLine(
      QStringLiteral("^\\s*\\|?\\s*:?-+:?\\s*(\\|\\s*:?-+:?\\s*)*\\|?\\s*$"));
  static const QRegularExpression rule(
      QStringLiteral("^\\s*(?:-{3,}|\\*{3,}|_{3,})\\s*$"));
  QString html;
  QStringList paragraph;
  const auto flush = [&]() {
    if (paragraph.isEmpty())
      return;
    html += QStringLiteral("<p style=\"margin:0 0 9px 0; line-height:118%\">"
                           "%1</p>")
                .arg(paragraph.join(QStringLiteral("<br>")));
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
      const int level = int(match.captured(1).size());
      html += QStringLiteral("<p style=\"margin:10px 0 6px 0; "
                             "font-size:%1px\"><b>%2</b></p>")
                  .arg(style.size + qMax(1, 5 - level))
                  .arg(inlineHtml(match.captured(2), style));
      continue;
    }
    if (line.contains('|') && i + 1 < lines.size() &&
        lines[i + 1].contains('|') &&
        tableLine.match(lines[i + 1]).hasMatch() &&
        tableCells(line).size() == tableCells(lines[i + 1]).size()) {
      flush();
      const QStringList head = tableCells(line);
      const QStringList marks = tableCells(lines[i + 1]);
      const auto row = [&](const QStringList &cells, const char *tag) {
        QString text;
        for (qsizetype c = 0; c < head.size(); ++c)
          text += QStringLiteral("<%1 align=\"%2\" valign=\"middle\">%3</%1>")
                      .arg(QLatin1String(tag),
                           !marks[c].endsWith(':')    ? QStringLiteral("left")
                           : marks[c].startsWith(':') ? QStringLiteral("center")
                                                      : QStringLiteral("right"),
                           inlineHtml(cells.value(c), style));
        return QStringLiteral("<tr>%1</tr>").arg(text);
      };
      html += QStringLiteral(
                  "<table border=\"1\" cellspacing=\"0\" cellpadding=\"5\" "
                  "style=\"border-collapse:collapse; border-color:%1; "
                  "margin-top:2px; margin-bottom:10px\">")
                  .arg(style.muted.name()) +
              row(head, "th");
      for (i += 2; i < lines.size() && lines[i].contains('|'); ++i)
        html += row(tableCells(lines[i]), "td");
      --i;
      html += QStringLiteral("</table>");
      continue;
    }
    if (rule.match(line).hasMatch()) {
      flush();
      html += QStringLiteral("<hr>");
      continue;
    }
    if (const auto match = bullet.match(line); match.hasMatch()) {
      flush();
      const bool numbered = match.captured(2).at(0).isDigit();
      const int hanging = numbered ? style.size + 6 : style.size - 1;
      const int indent = 4 + hanging + 8 * int(match.captured(1).size());
      html += QStringLiteral("<p style=\"margin:0 0 4px %1px; "
                             "text-indent:-%2px; line-height:118%\">"
                             "%3&nbsp;&nbsp;%4</p>")
                  .arg(indent)
                  .arg(hanging)
                  .arg(numbered ? match.captured(2) : QString(QChar(0x2022)),
                       inlineHtml(match.captured(3), style));
      continue;
    }
    if (line.startsWith('>')) {
      flush();
      html += QStringLiteral("<p style=\"margin:0 0 6px 14px; color:%1\">"
                             "<i>%2</i></p>")
                  .arg(style.muted.name(),
                       inlineHtml(line.mid(1).trimmed(), style));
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

QString AiMarkdown::box(const QString &text, const Style &style) {
  return card(QStringLiteral("<tr><td>%1</td></tr>")
                  .arg(pre(text.toHtmlEscaped(), style)),
              style);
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
    const bool header = line.startsWith(QLatin1String("+++ ")) ||
                        line.startsWith(QLatin1String("--- ")) ||
                        line.startsWith('@');
    const QColor color = header                 ? style.muted
                         : line.startsWith('+') ? added
                         : line.startsWith('-') ? removed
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
  return card(
      QStringLiteral("<tr><td>%1</td></tr>").arg(pre(html.join('\n'), style)),
      style);
}
