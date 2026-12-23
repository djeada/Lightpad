#include "markdowntools.h"
#include "../theme/colorcontrast.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPalette>
#include <QScopeGuard>
#include <QSet>
#include <QStringList>
#include <QTextStream>

#include <functional>

static const QRegularExpression s_headingRe(R"(^(#{1,6})\s+(.+)$)");
static const QRegularExpression s_fencedBlockRe(R"(^(`{3,}|~{3,}))");
static const QRegularExpression
    s_checkboxRe(R"(^(\s*[-*+]\s+)\[([ xX])\](.*)$)");
static const QRegularExpression s_orderedListRe(R"(^(\s*)\d+\.\s+(.*)$)");
static const QRegularExpression s_linkRe(R"(\[([^\]]*)\]\(([^)]*)\))");
static const QRegularExpression s_imageRe(R"(!\[([^\]]*)\]\(([^)]*)\))");
static const QRegularExpression s_imageNoAltRe(R"(!\[\]\(([^)]*)\))");
static const QRegularExpression s_trailingSpaceRe(R"([ \t]+$)");
static const QRegularExpression s_tocMarkerRe(R"(^\s*<!--\s*TOC\s*-->\s*$)");
static const QRegularExpression
    s_tocEndMarkerRe(R"(^\s*<!--\s*/TOC\s*-->\s*$)");
static const QRegularExpression s_tablePipeRe(R"(^\|.*\|$)");
static const QRegularExpression s_tableSepRe(R"(^\|[\s:]*-[-\s:|]*\|$)");

QList<MarkdownHeading> MarkdownTools::extractHeadings(const QString &text) {
  QList<MarkdownHeading> headings;
  const QStringList lines = text.split('\n');
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    QRegularExpressionMatch fenceMatch = s_fencedBlockRe.match(line);
    if (fenceMatch.hasMatch()) {
      inFencedBlock = !inFencedBlock;
      continue;
    }

    if (inFencedBlock)
      continue;

    QRegularExpressionMatch match = s_headingRe.match(line);
    if (match.hasMatch()) {
      MarkdownHeading heading;
      heading.level = match.captured(1).length();
      heading.text = match.captured(2).trimmed();
      heading.lineNumber = i;
      heading.anchor = generateAnchor(heading.text);
      headings.append(heading);
    }
  }

  return headings;
}

QString MarkdownTools::generateAnchor(const QString &headingText) {
  QString anchor = headingText.toLower();
  anchor.replace(QRegularExpression(R"([^\w\s-])"), "");
  anchor.replace(QRegularExpression(R"(\s+)"), "-");
  anchor.replace(QRegularExpression(R"(-+)"), "-");
  anchor = anchor.trimmed();
  if (anchor.startsWith('-'))
    anchor = anchor.mid(1);
  if (anchor.endsWith('-'))
    anchor.chop(1);
  return anchor;
}

QString MarkdownTools::generateToc(const QString &text, int maxDepth) {
  QList<MarkdownHeading> headings = extractHeadings(text);
  QString toc;
  QTextStream stream(&toc);

  for (const MarkdownHeading &h : headings) {
    if (h.level > maxDepth)
      continue;
    QString indent;
    for (int i = 1; i < h.level; ++i)
      indent += "  ";
    stream << indent << "- [" << h.text << "](#" << h.anchor << ")\n";
  }

  return toc;
}

QString MarkdownTools::insertOrUpdateToc(const QString &text, int maxDepth) {
  QStringList lines = text.split('\n');
  int tocStart = -1;
  int tocEnd = -1;

  for (int i = 0; i < lines.size(); ++i) {
    if (s_tocMarkerRe.match(lines[i]).hasMatch()) {
      tocStart = i;
    } else if (s_tocEndMarkerRe.match(lines[i]).hasMatch()) {
      tocEnd = i;
    }
  }

  QString toc = generateToc(text, maxDepth);

  if (tocStart >= 0 && tocEnd > tocStart) {
    QStringList result;
    for (int i = 0; i <= tocStart; ++i)
      result.append(lines[i]);
    result.append("");
    result.append(toc.trimmed());
    result.append("");
    for (int i = tocEnd; i < lines.size(); ++i)
      result.append(lines[i]);
    return result.join('\n');
  }

  return "<!-- TOC -->\n\n" + toc.trimmed() + "\n\n<!-- /TOC -->\n\n" + text;
}

QString MarkdownTools::toggleCheckbox(const QString &lineText) {
  QRegularExpressionMatch match = s_checkboxRe.match(lineText);
  if (!match.hasMatch())
    return lineText;

  QString prefix = match.captured(1);
  QString state = match.captured(2);
  QString rest = match.captured(3);

  if (state == " ") {
    return prefix + "[x]" + rest;
  } else {
    return prefix + "[ ]" + rest;
  }
}

int MarkdownTools::countTasks(const QString &text, int *completed) {
  const QStringList lines = text.split('\n');
  int total = 0;
  int done = 0;

  for (const QString &line : lines) {
    QRegularExpressionMatch match = s_checkboxRe.match(line);
    if (match.hasMatch()) {
      ++total;
      QString state = match.captured(2);
      if (state == "x" || state == "X")
        ++done;
    }
  }

  if (completed)
    *completed = done;
  return total;
}

QString MarkdownTools::formatTable(const QString &tableText) {
  QStringList lines = tableText.split('\n');
  QList<QStringList> rows;
  int maxCols = 0;

  for (const QString &line : lines) {
    if (!s_tablePipeRe.match(line).hasMatch())
      continue;
    if (s_tableSepRe.match(line).hasMatch()) {
      rows.append(QStringList{"__SEP__"});
      continue;
    }

    QString trimmed = line.mid(1);
    if (trimmed.endsWith('|'))
      trimmed.chop(1);

    QStringList cells;
    const QStringList parts = trimmed.split('|');
    for (const QString &cell : parts)
      cells.append(cell.trimmed());

    maxCols = qMax(maxCols, cells.size());
    rows.append(cells);
  }

  if (rows.isEmpty() || maxCols == 0)
    return tableText;

  QList<int> widths(maxCols, 3);
  for (const QStringList &row : rows) {
    if (row.size() == 1 && row[0] == "__SEP__")
      continue;
    for (int c = 0; c < row.size() && c < maxCols; ++c) {
      widths[c] = qMax(widths[c], row[c].length());
    }
  }

  QString result;
  QTextStream stream(&result);

  for (const QStringList &row : rows) {
    if (row.size() == 1 && row[0] == "__SEP__") {
      stream << "|";
      for (int c = 0; c < maxCols; ++c) {
        stream << " " << QString(widths[c], '-') << " |";
      }
      stream << "\n";
      continue;
    }

    stream << "|";
    for (int c = 0; c < maxCols; ++c) {
      QString cell = (c < row.size()) ? row[c] : "";
      stream << " " << cell.leftJustified(widths[c]) << " |";
    }
    stream << "\n";
  }

  return result.trimmed();
}

QString MarkdownTools::normalizeListNumbering(const QString &text) {
  QStringList lines = text.split('\n');
  QStringList result;
  QMap<int, int> counters;

  for (const QString &line : lines) {
    QRegularExpressionMatch match = s_orderedListRe.match(line);
    if (match.hasMatch()) {
      int indent = match.captured(1).length();
      QString content = match.captured(2);

      if (!counters.contains(indent))
        counters[indent] = 0;
      counters[indent]++;

      QMap<int, int>::iterator it = counters.begin();
      while (it != counters.end()) {
        if (it.key() > indent) {
          it = counters.erase(it);
        } else {
          ++it;
        }
      }

      result.append(match.captured(1) + QString::number(counters[indent]) +
                    ". " + content);
    } else {
      result.append(line);
    }
  }

  return result.join('\n');
}

QList<LspDiagnostic> MarkdownTools::lint(const QString &text,
                                         const QString &filePath) {
  QList<LspDiagnostic> diagnostics;

  diagnostics.append(checkDuplicateHeadings(text));
  diagnostics.append(checkMissingAltText(text));
  diagnostics.append(checkTrailingSpaces(text));
  diagnostics.append(checkInconsistentHeadingLevels(text));
  diagnostics.append(checkBrokenLocalLinks(text, filePath));
  diagnostics.append(checkBrokenImagePaths(text, filePath));
  diagnostics.append(checkMalformedLists(text));
  diagnostics.append(checkOverlongLines(text));

  return diagnostics;
}

QList<LspDiagnostic>
MarkdownTools::checkDuplicateHeadings(const QString &text) {
  QList<LspDiagnostic> diagnostics;
  QList<MarkdownHeading> headings = extractHeadings(text);
  QMap<QString, int> seen;

  for (const MarkdownHeading &h : headings) {
    QString key = h.text.toLower();
    if (seen.contains(key)) {
      LspDiagnostic diag;
      diag.range.start = {h.lineNumber, 0};
      diag.range.end = {h.lineNumber, 0};
      diag.severity = LspDiagnosticSeverity::Warning;
      diag.source = "markdown-lint";
      diag.code = "MD024";
      diag.message = QString("Duplicate heading '%1' (first seen on line %2)")
                         .arg(h.text)
                         .arg(seen[key] + 1);
      diagnostics.append(diag);
    } else {
      seen[key] = h.lineNumber;
    }
  }

  return diagnostics;
}

QList<LspDiagnostic>
MarkdownTools::checkBrokenLocalLinks(const QString &text,
                                     const QString &filePath) {
  QList<LspDiagnostic> diagnostics;
  if (filePath.isEmpty())
    return diagnostics;

  QFileInfo fileInfo(filePath);
  QDir baseDir = fileInfo.absoluteDir();
  const QStringList lines = text.split('\n');
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      continue;
    }
    if (inFencedBlock)
      continue;

    QRegularExpressionMatchIterator it = s_linkRe.globalMatch(line);
    while (it.hasNext()) {
      QRegularExpressionMatch match = it.next();
      QString target = match.captured(2);

      if (target.isEmpty() || target.startsWith("http://") ||
          target.startsWith("https://") || target.startsWith("mailto:") ||
          target.startsWith("#"))
        continue;

      QString localTarget = target.split('#').first();
      if (localTarget.isEmpty())
        continue;

      QString resolved = baseDir.absoluteFilePath(localTarget);
      if (!QFileInfo::exists(resolved)) {
        LspDiagnostic diag;
        diag.range.start = {i, static_cast<int>(match.capturedStart(2))};
        diag.range.end = {i, static_cast<int>(match.capturedEnd(2))};
        diag.severity = LspDiagnosticSeverity::Warning;
        diag.source = "markdown-lint";
        diag.code = "MD042";
        diag.message =
            QString("Broken local link: '%1' not found").arg(localTarget);
        diagnostics.append(diag);
      }
    }
  }

  return diagnostics;
}

QList<LspDiagnostic> MarkdownTools::checkMissingAltText(const QString &text) {
  QList<LspDiagnostic> diagnostics;
  const QStringList lines = text.split('\n');
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      continue;
    }
    if (inFencedBlock)
      continue;

    QRegularExpressionMatchIterator it = s_imageNoAltRe.globalMatch(line);
    while (it.hasNext()) {
      QRegularExpressionMatch match = it.next();
      LspDiagnostic diag;
      diag.range.start = {i, static_cast<int>(match.capturedStart())};
      diag.range.end = {i, static_cast<int>(match.capturedEnd())};
      diag.severity = LspDiagnosticSeverity::Information;
      diag.source = "markdown-lint";
      diag.code = "MD045";
      diag.message = "Image has no alt text";
      diagnostics.append(diag);
    }
  }

  return diagnostics;
}

QList<LspDiagnostic> MarkdownTools::checkTrailingSpaces(const QString &text) {
  QList<LspDiagnostic> diagnostics;
  const QStringList lines = text.split('\n');

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];
    QRegularExpressionMatch match = s_trailingSpaceRe.match(line);
    if (match.hasMatch()) {
      int trailingLen = match.capturedLength();
      if (trailingLen == 2 && line.endsWith("  "))
        continue;

      LspDiagnostic diag;
      diag.range.start = {i, static_cast<int>(match.capturedStart())};
      diag.range.end = {i, static_cast<int>(match.capturedEnd())};
      diag.severity = LspDiagnosticSeverity::Hint;
      diag.source = "markdown-lint";
      diag.code = "MD009";
      diag.message = "Trailing spaces";
      diagnostics.append(diag);
    }
  }

  return diagnostics;
}

QList<LspDiagnostic>
MarkdownTools::checkInconsistentHeadingLevels(const QString &text) {
  QList<LspDiagnostic> diagnostics;
  QList<MarkdownHeading> headings = extractHeadings(text);

  if (headings.isEmpty())
    return diagnostics;

  if (headings.first().level != 1) {
    LspDiagnostic diag;
    diag.range.start = {headings.first().lineNumber, 0};
    diag.range.end = {headings.first().lineNumber, 0};
    diag.severity = LspDiagnosticSeverity::Information;
    diag.source = "markdown-lint";
    diag.code = "MD002";
    diag.message = "First heading should be a top-level heading (h1)";
    diagnostics.append(diag);
  }

  for (int i = 1; i < headings.size(); ++i) {
    if (headings[i].level > headings[i - 1].level + 1) {
      LspDiagnostic diag;
      diag.range.start = {headings[i].lineNumber, 0};
      diag.range.end = {headings[i].lineNumber, 0};
      diag.severity = LspDiagnosticSeverity::Warning;
      diag.source = "markdown-lint";
      diag.code = "MD001";
      diag.message = QString("Heading level skipped: h%1 after h%2")
                         .arg(headings[i].level)
                         .arg(headings[i - 1].level);
      diagnostics.append(diag);
    }
  }

  return diagnostics;
}

QList<LspDiagnostic>
MarkdownTools::checkBrokenImagePaths(const QString &text,
                                     const QString &filePath) {
  QList<LspDiagnostic> diagnostics;
  if (filePath.isEmpty())
    return diagnostics;

  QFileInfo fileInfo(filePath);
  QDir baseDir = fileInfo.absoluteDir();
  const QStringList lines = text.split('\n');
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      continue;
    }
    if (inFencedBlock)
      continue;

    QRegularExpressionMatchIterator it = s_imageRe.globalMatch(line);
    while (it.hasNext()) {
      QRegularExpressionMatch match = it.next();
      QString target = match.captured(2);

      if (target.isEmpty() || target.startsWith("http://") ||
          target.startsWith("https://") || target.startsWith("data:"))
        continue;

      QString resolved = baseDir.absoluteFilePath(target);
      if (!QFileInfo::exists(resolved)) {
        LspDiagnostic diag;
        diag.range.start = {i, static_cast<int>(match.capturedStart(2))};
        diag.range.end = {i, static_cast<int>(match.capturedEnd(2))};
        diag.severity = LspDiagnosticSeverity::Warning;
        diag.source = "markdown-lint";
        diag.code = "MD041";
        diag.message = QString("Broken image path: '%1' not found").arg(target);
        diagnostics.append(diag);
      }
    }
  }

  return diagnostics;
}

QList<LspDiagnostic> MarkdownTools::checkMalformedLists(const QString &text) {
  QList<LspDiagnostic> diagnostics;
  const QStringList lines = text.split('\n');
  bool inFencedBlock = false;
  static const QRegularExpression listItemRe(R"(^(\s*)([-*+]|\d+\.)\s)");
  bool prevWasList = false;
  bool prevWasBlank = true;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      prevWasList = false;
      prevWasBlank = false;
      continue;
    }
    if (inFencedBlock) {
      prevWasList = false;
      prevWasBlank = false;
      continue;
    }

    bool isList = listItemRe.match(line).hasMatch();
    bool isBlank = line.trimmed().isEmpty();

    if (isList && !prevWasList && !prevWasBlank && i > 0) {
      LspDiagnostic diag;
      diag.range.start = {i, 0};
      diag.range.end = {i, static_cast<int>(line.length())};
      diag.severity = LspDiagnosticSeverity::Information;
      diag.source = "markdown-lint";
      diag.code = "MD032";
      diag.message = "Lists should be surrounded by blank lines";
      diagnostics.append(diag);
    }

    prevWasList = isList;
    prevWasBlank = isBlank;
  }

  return diagnostics;
}

QList<LspDiagnostic> MarkdownTools::checkOverlongLines(const QString &text,
                                                       int maxLength) {
  QList<LspDiagnostic> diagnostics;
  const QStringList lines = text.split('\n');
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      continue;
    }
    if (inFencedBlock)
      continue;

    if (s_headingRe.match(line).hasMatch())
      continue;

    if (s_tablePipeRe.match(line).hasMatch())
      continue;

    if (line.contains("](") || line.contains("!["))
      continue;

    if (line.length() > maxLength) {
      LspDiagnostic diag;
      diag.range.start = {i, maxLength};
      diag.range.end = {i, static_cast<int>(line.length())};
      diag.severity = LspDiagnosticSeverity::Hint;
      diag.source = "markdown-lint";
      diag.code = "MD013";
      diag.message = QString("Line length %1 exceeds %2 characters")
                         .arg(line.length())
                         .arg(maxLength);
      diagnostics.append(diag);
    }
  }

  return diagnostics;
}

QString MarkdownTools::wrapParagraph(const QString &text, int width) {
  if (width <= 0)
    return text;

  QStringList lines = text.split('\n');
  QStringList result;
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      result.append(line);
      continue;
    }

    if (inFencedBlock || line.trimmed().isEmpty() ||
        s_headingRe.match(line).hasMatch() || line.trimmed().startsWith('>') ||
        s_tablePipeRe.match(line).hasMatch() ||
        s_checkboxRe.match(line).hasMatch() ||
        line.trimmed().startsWith("- ") || line.trimmed().startsWith("* ") ||
        line.trimmed().startsWith("+ ") ||
        s_orderedListRe.match(line).hasMatch() ||
        s_tocMarkerRe.match(line).hasMatch() ||
        s_tocEndMarkerRe.match(line).hasMatch()) {
      result.append(line);
      continue;
    }

    if (line.length() <= width) {
      result.append(line);
      continue;
    }

    QStringList words = line.split(' ', Qt::SkipEmptyParts);
    QString currentLine;
    for (const QString &word : words) {
      if (currentLine.isEmpty()) {
        currentLine = word;
      } else if (currentLine.length() + 1 + word.length() <= width) {
        currentLine += " " + word;
      } else {
        result.append(currentLine);
        currentLine = word;
      }
    }
    if (!currentLine.isEmpty())
      result.append(currentLine);
  }

  return result.join('\n');
}

QString MarkdownTools::normalizeHeadingSpacing(const QString &text) {
  QStringList lines = text.split('\n');
  QStringList result;
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      result.append(line);
      continue;
    }

    if (inFencedBlock) {
      result.append(line);
      continue;
    }

    bool isHeading = s_headingRe.match(line).hasMatch();

    if (isHeading && i > 0) {
      while (!result.isEmpty() && result.last().trimmed().isEmpty())
        result.removeLast();
      result.append("");
    }

    result.append(line);

    if (isHeading && i + 1 < lines.size()) {
      int next = i + 1;
      while (next < lines.size() && lines[next].trimmed().isEmpty())
        ++next;
      if (next < lines.size() && next > i + 1) {
        result.append("");
        i = next - 1;
      } else if (next == i + 1) {
        result.append("");
      }
    }
  }

  return result.join('\n');
}

QString MarkdownTools::normalizeBulletIndentation(const QString &text) {
  static const QRegularExpression bulletRe(R"(^(\s*)([-*+])\s+(.*)$)");
  QStringList lines = text.split('\n');
  QStringList result;
  bool inFencedBlock = false;

  for (const QString &line : lines) {
    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      result.append(line);
      continue;
    }

    if (inFencedBlock) {
      result.append(line);
      continue;
    }

    QRegularExpressionMatch match = bulletRe.match(line);
    if (match.hasMatch()) {
      QString indent = match.captured(1);
      QString content = match.captured(3);
      int indentLevel = indent.length() / 2;
      QString normalizedIndent;
      for (int j = 0; j < indentLevel; ++j)
        normalizedIndent += "  ";
      result.append(normalizedIndent + "- " + content);
    } else {
      result.append(line);
    }
  }

  return result.join('\n');
}

QString MarkdownTools::formatCodeFences(const QString &text) {
  static const QRegularExpression fenceOpenRe(R"(^(`{3,}|~{3,})(.*)$)");
  QStringList lines = text.split('\n');
  QStringList result;
  bool inFencedBlock = false;
  QString currentFenceType;

  for (const QString &line : lines) {
    QRegularExpressionMatch match = fenceOpenRe.match(line);
    if (match.hasMatch()) {
      QString fence = match.captured(1);
      QString lang = match.captured(2).trimmed();

      if (!inFencedBlock) {
        inFencedBlock = true;
        currentFenceType = QString(3, fence[0]);
        result.append(currentFenceType + (lang.isEmpty() ? "" : lang));
      } else {
        result.append(currentFenceType);
        inFencedBlock = false;
        currentFenceType.clear();
      }
    } else {
      result.append(line);
    }
  }

  return result.join('\n');
}

QList<MarkdownLink> MarkdownTools::extractLinks(const QString &text) {
  QList<MarkdownLink> links;
  const QStringList lines = text.split('\n');
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      continue;
    }
    if (inFencedBlock)
      continue;

    QRegularExpressionMatchIterator it = s_linkRe.globalMatch(line);
    while (it.hasNext()) {
      QRegularExpressionMatch match = it.next();
      int pos = match.capturedStart();
      if (pos > 0 && line[pos - 1] == '!')
        continue;

      MarkdownLink link;
      link.text = match.captured(1);
      link.target = match.captured(2);
      link.lineNumber = i;
      link.column = static_cast<int>(match.capturedStart());
      link.isImage = false;
      links.append(link);
    }
  }

  return links;
}

QList<MarkdownLink> MarkdownTools::extractImages(const QString &text) {
  QList<MarkdownLink> images;
  const QStringList lines = text.split('\n');
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      continue;
    }
    if (inFencedBlock)
      continue;

    QRegularExpressionMatchIterator it = s_imageRe.globalMatch(line);
    while (it.hasNext()) {
      QRegularExpressionMatch match = it.next();
      MarkdownLink img;
      img.text = match.captured(1);
      img.target = match.captured(2);
      img.lineNumber = i;
      img.column = static_cast<int>(match.capturedStart());
      img.isImage = true;
      images.append(img);
    }
  }

  return images;
}

QList<MarkdownFootnote> MarkdownTools::extractFootnotes(const QString &text) {
  static const QRegularExpression defRe(R"(^\[\^([^\]]+)\]:\s*(.*)$)");
  static const QRegularExpression refRe(R"(\[\^([^\]]+)\])");
  QMap<QString, MarkdownFootnote> footnoteMap;
  const QStringList lines = text.split('\n');
  bool inFencedBlock = false;

  for (int i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];

    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      continue;
    }
    if (inFencedBlock)
      continue;

    QRegularExpressionMatch defMatch = defRe.match(line);
    if (defMatch.hasMatch()) {
      QString label = defMatch.captured(1);
      if (!footnoteMap.contains(label)) {
        MarkdownFootnote fn;
        fn.label = label;
        fn.text = defMatch.captured(2);
        fn.definitionLine = i;
        footnoteMap[label] = fn;
      } else {
        footnoteMap[label].definitionLine = i;
        footnoteMap[label].text = defMatch.captured(2);
      }
      continue;
    }

    QRegularExpressionMatchIterator it = refRe.globalMatch(line);
    while (it.hasNext()) {
      QRegularExpressionMatch match = it.next();
      QString label = match.captured(1);
      if (line.trimmed().startsWith("[^" + label + "]:"))
        continue;
      if (!footnoteMap.contains(label)) {
        MarkdownFootnote fn;
        fn.label = label;
        fn.definitionLine = -1;
        footnoteMap[label] = fn;
      }
      footnoteMap[label].referenceLines.append(i);
    }
  }

  return footnoteMap.values();
}

MarkdownFrontmatter MarkdownTools::parseFrontmatter(const QString &text) {
  MarkdownFrontmatter fm;
  fm.startLine = -1;
  fm.endLine = -1;

  const QStringList lines = text.split('\n');
  if (lines.isEmpty() || lines[0].trimmed() != "---")
    return fm;

  fm.startLine = 0;
  QStringList content;

  for (int i = 1; i < lines.size(); ++i) {
    if (lines[i].trimmed() == "---" || lines[i].trimmed() == "...") {
      fm.endLine = i;
      break;
    }
    content.append(lines[i]);
  }

  if (fm.endLine < 0)
    return MarkdownFrontmatter{QMap<QString, QString>(), -1, -1, ""};

  fm.rawContent = content.join('\n');

  static const QRegularExpression kvRe(R"(^([^:]+):\s*(.*)$)");
  for (const QString &line : content) {
    QRegularExpressionMatch match = kvRe.match(line);
    if (match.hasMatch()) {
      fm.fields[match.captured(1).trimmed()] = match.captured(2).trimmed();
    }
  }

  return fm;
}

QList<MarkdownOutlineEntry>
MarkdownTools::generateDocumentOutline(const QString &text) {
  QList<MarkdownHeading> headings = extractHeadings(text);
  QList<MarkdownOutlineEntry> root;
  QList<MarkdownOutlineEntry *> stack;

  for (const MarkdownHeading &h : headings) {
    MarkdownOutlineEntry entry;
    entry.level = h.level;
    entry.text = h.text;
    entry.anchor = h.anchor;
    entry.lineNumber = h.lineNumber;

    while (!stack.isEmpty() && stack.last()->level >= h.level)
      stack.removeLast();

    if (stack.isEmpty()) {
      root.append(entry);
      stack.append(&root.last());
    } else {
      stack.last()->children.append(entry);
      stack.append(&stack.last()->children.last());
    }
  }

  return root;
}

int MarkdownTools::wordCount(const QString &text) {
  QStringList lines = text.split('\n');
  int count = 0;
  bool inFencedBlock = false;

  for (const QString &line : lines) {
    if (s_fencedBlockRe.match(line).hasMatch()) {
      inFencedBlock = !inFencedBlock;
      continue;
    }
    if (inFencedBlock)
      continue;

    if (s_tocMarkerRe.match(line).hasMatch() ||
        s_tocEndMarkerRe.match(line).hasMatch())
      continue;

    if (line.trimmed().startsWith("---") && line.trimmed().length() == 3)
      continue;

    QString cleaned = line;
    cleaned.replace(QRegularExpression(R"(\[([^\]]*)\]\([^)]*\))"), "\\1");
    cleaned.replace(QRegularExpression(R"(!\[[^\]]*\]\([^)]*\))"), "");
    cleaned.replace(QRegularExpression(R"(`[^`]+`)"), "");
    cleaned.replace(QRegularExpression(R"(\*{1,3}|_{1,3}|~~|==)"), "");
    cleaned.replace(QRegularExpression(R"(^#{1,6}\s+)"), "");
    cleaned.replace(QRegularExpression(R"(^\s*[-*+]\s+)"), "");
    cleaned.replace(QRegularExpression(R"(^\s*\d+\.\s+)"), "");
    cleaned.replace(QRegularExpression(R"(^\s*>\s*)"), "");
    cleaned.replace(QRegularExpression(R"(^\s*\[([ xX])\]\s*)"), "");

    QStringList words =
        cleaned.split(QRegularExpression(R"(\s+)"), Qt::SkipEmptyParts);
    count += words.size();
  }

  return count;
}

int MarkdownTools::readingTimeMinutes(const QString &text, int wordsPerMinute) {
  if (wordsPerMinute <= 0)
    return 0;
  int words = wordCount(text);
  int minutes = (words + wordsPerMinute - 1) / wordsPerMinute;
  return qMax(1, minutes);
}

QString MarkdownTools::escapeHtml(const QString &text) {
  QString result = text;
  result.replace('&', "&amp;");
  result.replace('<', "&lt;");
  result.replace('>', "&gt;");
  result.replace('"', "&quot;");
  return result;
}

namespace {

QString escapeAttribute(const QString &text) {
  QString result = MarkdownTools::escapeHtml(text);
  result.replace('\'', "&#39;");
  return result;
}

QString sanitizeUrl(const QString &url, bool allowDataImages) {
  const QString trimmed = url.trimmed();
  QString compact;
  for (const QChar c : trimmed) {
    if (c.unicode() > 0x20)
      compact += c;
  }
  static const QRegularExpression schemeRe(R"(^([A-Za-z][A-Za-z0-9+.\-]*):)");
  const QRegularExpressionMatch match = schemeRe.match(compact);
  if (!match.hasMatch())
    return trimmed;
  const QString scheme = match.captured(1).toLower();
  if (scheme == "http" || scheme == "https" || scheme == "mailto")
    return trimmed;
  if (allowDataImages && compact.startsWith("data:image/", Qt::CaseInsensitive))
    return trimmed;
  return QStringLiteral("#");
}

QString formatEmphasis(const QString &text) {
  QString result = MarkdownTools::escapeHtml(text);
  result.replace(QRegularExpression(R"(\*\*\*(.+?)\*\*\*)"),
                 "<strong><em>\\1</em></strong>");
  result.replace(QRegularExpression(R"(\*\*(.+?)\*\*)"),
                 "<strong>\\1</strong>");
  result.replace(QRegularExpression(R"(\*(.+?)\*)"), "<em>\\1</em>");
  result.replace(QRegularExpression(R"(~~(.+?)~~)"), "<del>\\1</del>");
  return result;
}

struct LinkTarget {
  QString url;
  QString title;
  qsizetype end = -1; // after the closing parenthesis
};

// Reads (address "title"), where the address may hold spaces and pairs of
// parentheses. An embedded image can make it very long.
LinkTarget linkTargetAt(const QString &text, qsizetype open) {
  const auto skipSpace = [&text](qsizetype at) {
    while (at < text.size() && text[at].isSpace())
      ++at;
    return at;
  };
  const auto closesAt = [&](qsizetype at) {
    at = skipSpace(at);
    return at < text.size() && text[at] == ')' ? at + 1 : -1;
  };
  // A title is the last thing before the closing parenthesis.
  const auto readTitle = [&](qsizetype at, LinkTarget &target) {
    const qsizetype quote = text.indexOf('"', at + 1);
    target.end = quote < 0 ? -1 : closesAt(quote + 1);
    if (target.end >= 0)
      target.title = text.mid(at + 1, quote - at - 1);
    return target.end >= 0;
  };

  LinkTarget target;
  const qsizetype start = skipSpace(open + 1);
  if (start < text.size() && text[start] == '<') {
    const qsizetype close = text.indexOf('>', start);
    if (close >= 0) {
      target.url = text.mid(start + 1, close - start - 1);
      const qsizetype next = skipSpace(close + 1);
      if (next > close + 1 && next < text.size() && text[next] == '"' &&
          readTitle(next, target))
        return target;
      target.end = closesAt(close + 1);
      if (target.end >= 0)
        return target;
    }
  }
  int depth = 0;
  for (qsizetype i = start; i < text.size(); ++i) {
    const QChar c = text[i];
    if (c == '(') {
      ++depth;
    } else if (c == ')' && depth-- == 0) {
      target.end = i + 1;
    } else if (c == '"' && depth == 0 && i > open + 1 &&
               text[i - 1].isSpace()) {
      readTitle(i, target);
    }
    if (target.end >= 0) {
      target.url = text.mid(start, i - start).trimmed();
      return target;
    }
  }
  return {};
}

QString replaceLinks(
    const QString &text, const QString &opening,
    const std::function<QString(const QString &label, const LinkTarget &target,
                                const QString &source)> &build) {
  // Each target that never closes is read up to the end of the text.
  constexpr int kMaxUnclosed = 200;
  int unclosed = 0;
  QString output;
  qsizetype last = 0;
  qsizetype labelEnd = -1;
  qsizetype at = 0;
  while (unclosed < kMaxUnclosed && (at = text.indexOf(opening, at)) >= 0) {
    const qsizetype start = at;
    at += opening.size();
    if (labelEnd < at)
      labelEnd = text.indexOf(']', at);
    if (labelEnd < 0)
      break;
    if (labelEnd + 1 >= text.size() || text[labelEnd + 1] != '(' ||
        (labelEnd == at && opening.size() == 1))
      continue;
    const LinkTarget target = linkTargetAt(text, labelEnd + 1);
    if (target.end < 0) {
      ++unclosed;
      continue;
    }
    output += text.mid(last, start - last);
    output += build(text.mid(at, labelEnd - at), target,
                    text.mid(start, target.end - start));
    last = at = target.end;
  }
  return output + text.mid(last);
}

} // namespace

QString MarkdownTools::processInlineFormatting(const QString &text) {
  QStringList tokens;
  QStringList sources; // what each token stood for
  // The text of an attribute shows the source, as it cannot hold any HTML.
  const auto sourceOf = [&sources](QString value) {
    static const QRegularExpression tokenRe(QStringLiteral("\x01(\\d+)\x02"));
    for (auto m = tokenRe.match(value); m.hasMatch(); m = tokenRe.match(value))
      value.replace(m.capturedStart(), m.capturedLength(),
                    sources.value(m.captured(1).toInt()));
    return value;
  };
  auto placeholder = [&](const QString &html, const QString &source) {
    tokens.append(html);
    sources.append(sourceOf(source));
    return QString(QChar(0x1)) + QString::number(tokens.size() - 1) +
           QChar(0x2);
  };
  auto restore = [&tokens](QString value) {
    static const QRegularExpression tokenRe(QStringLiteral("\x01(\\d+)\x02"));
    for (int pass = 0; pass < 4 && value.contains(QChar(0x1)); ++pass) {
      QString restored;
      int last = 0;
      auto it = tokenRe.globalMatch(value);
      while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        restored += value.mid(last, m.capturedStart() - last);
        restored += tokens.value(m.captured(1).toInt());
        last = m.capturedEnd();
      }
      restored += value.mid(last);
      value = restored;
    }
    return value;
  };
  auto replaceMatches =
      [](const QString &input, const QRegularExpression &re,
         const std::function<QString(const QRegularExpressionMatch &)> &build) {
        QString output;
        int last = 0;
        auto it = re.globalMatch(input);
        while (it.hasNext()) {
          const QRegularExpressionMatch m = it.next();
          output += input.mid(last, m.capturedStart() - last);
          output += build(m);
          last = m.capturedEnd();
        }
        output += input.mid(last);
        return output;
      };

  QString working = text;
  working.remove(QChar(0x1));
  working.remove(QChar(0x2));

  static const QRegularExpression codeRe(R"(`([^`]+)`)");
  working = replaceMatches(working, codeRe, [&](const auto &m) {
    return placeholder("<code>" + escapeHtml(m.captured(1)) + "</code>",
                       m.captured());
  });

  const auto attributes = [&](const LinkTarget &target, bool image) {
    const QString title = sourceOf(target.title);
    return "=\"" + escapeAttribute(sanitizeUrl(sourceOf(target.url), image)) +
           "\"" +
           (title.isEmpty() ? QString()
                            : " title=\"" + escapeAttribute(title) + "\"");
  };
  working = replaceLinks(
      working, QStringLiteral("!["),
      [&](const QString &label, const LinkTarget &target,
          const QString &source) {
        return placeholder("<img src" + attributes(target, true) + " alt=\"" +
                               escapeAttribute(sourceOf(label)) +
                               "\" style=\"max-width:100%;\">",
                           source);
      });
  working = replaceLinks(working, QStringLiteral("["),
                         [&](const QString &label, const LinkTarget &target,
                             const QString &source) {
                           return placeholder(
                               "<a href" + attributes(target, false) + ">" +
                                   formatEmphasis(label) + "</a>",
                               source);
                         });

  return restore(formatEmphasis(working));
}

MarkdownPreviewColors
MarkdownPreviewColors::fromPalette(const QPalette &palette) {
  using ColorContrast::ensure;
  using ColorContrast::mix;
  MarkdownPreviewColors colors;
  const QColor bg = palette.color(QPalette::Base);
  const QColor fg = palette.color(QPalette::Text);
  colors.background = bg;
  colors.codeBackground = mix(bg, fg, 0.06);
  colors.tableHeaderBackground = colors.codeBackground;
  colors.tableStripe = mix(bg, fg, 0.03);
  colors.border = mix(bg, fg, 0.18);
  colors.heading = ensure(fg, colors.codeBackground);
  colors.text = ensure(mix(fg, bg, 0.12), colors.codeBackground);
  colors.muted = ensure(palette.color(QPalette::PlaceholderText),
                        colors.background, ColorContrast::SecondaryTextRatio);
  colors.link = ensure(palette.color(QPalette::Link), colors.tableStripe);
  return colors;
}

MarkdownPreviewColors MarkdownPreviewColors::defaults() {
  if (qobject_cast<QGuiApplication *>(QCoreApplication::instance())) {
    return fromPalette(QGuiApplication::palette());
  }
  MarkdownPreviewColors colors;
  colors.background = QColor(0x0d, 0x11, 0x17);
  colors.text = QColor(0xc9, 0xd1, 0xd9);
  colors.heading = QColor(0xe6, 0xed, 0xf3);
  colors.muted = QColor(0x8b, 0x94, 0x9e);
  colors.link = QColor(0x58, 0xa6, 0xff);
  colors.codeBackground = QColor(0x16, 0x1b, 0x22);
  colors.border = QColor(0x30, 0x36, 0x3d);
  colors.tableHeaderBackground = colors.codeBackground;
  colors.tableStripe = QColor(0x11, 0x16, 0x1d);
  return colors;
}

QString MarkdownTools::previewCss(const MarkdownPreviewColors &colors) {
  return QString("body { font-family: -apple-system, BlinkMacSystemFont, "
                 "'Segoe UI', Roboto, sans-serif;"
                 " line-height: 1.6; padding: 20px; max-width: 800px; "
                 "margin: 0 auto;"
                 " color: %1; background-color: %2; }"
                 "h1,h2,h3,h4,h5,h6 { color: %3; border-bottom: 1px solid "
                 "%4; padding-bottom: 0.3em; }"
                 "code { background: %5; padding: 2px 6px; border-radius: "
                 "3px; font-size: 0.9em; }"
                 "pre { background: %5; padding: 16px; border-radius: 6px; "
                 "overflow-x: auto; tab-size: 4; }"
                 "pre code { background: none; padding: 0; }"
                 "blockquote { border-left: 4px solid %4; margin: 0; "
                 "padding: 0 16px; color: %6; }"
                 "table { border-collapse: collapse; width: 100%; }"
                 "th, td { border: 1px solid %4; padding: 8px 12px; }"
                 "th { background: %7; color: %3; }"
                 "tr:nth-child(even) td { background: %8; }"
                 "img { max-width: 100%; }"
                 "a { color: %9; }"
                 "hr { border: none; border-top: 1px solid %4; }"
                 ".task-list-item { list-style: none; }"
                 ".task-list-item input { margin-right: 0.5em; }")
      .arg(colors.text.name(), colors.background.name(), colors.heading.name(),
           colors.border.name(), colors.codeBackground.name(),
           colors.muted.name(), colors.tableHeaderBackground.name(),
           colors.tableStripe.name(), colors.link.name());
}

QString MarkdownTools::toHtml(const QString &markdown,
                              const QString &basePath) {
  return toHtml(markdown, basePath, MarkdownPreviewColors::defaults());
}

namespace {

// Turns blocks into HTML. Quotes and list items hold blocks of their own.
class BlockRenderer {
public:
  QString render(const QString &markdown) {
    QStringList lines = markdown.split('\n');
    for (QString &line : lines) {
      if (line.endsWith('\r'))
        line.chop(1);
    }
    if (lines.first().trimmed() == "---") {
      // The header with a document's title and tags.
      for (qsizetype i = 1; i < lines.size(); ++i) {
        const QString line = lines[i].trimmed();
        if (line == "---" || line == "...") {
          lines = lines.mid(i + 1);
          break;
        }
      }
    }
    return blocks(lines, false);
  }

private:
  struct Marker {
    bool found = false;
    bool ordered = false;
    QChar character;
    int number = 1;
    int indent = 0;
    int contentIndent = 0;
    QString content;
  };

  static bool isIndent(QChar c) { return c == ' ' || c == '\t'; }

  // The column after a space or a tab.
  static int after(QChar c, int column) {
    return c == '\t' ? column + 4 - column % 4 : column + 1;
  }

  static int indentOf(const QString &line) {
    int column = 0;
    for (qsizetype i = 0; i < line.size() && isIndent(line[i]); ++i)
      column = after(line[i], column);
    return column;
  }

  // Tabs further right stay tabs, as code may need them.
  static QString withoutIndent(const QString &line, int width) {
    int column = 0;
    qsizetype i = 0;
    for (; i < line.size() && column < width && isIndent(line[i]); ++i)
      column = after(line[i], column);
    return QString(qMax(0, column - width), ' ') + line.mid(i);
  }

  static bool isBlank(const QString &line) { return line.trimmed().isEmpty(); }

  static bool isRule(const QString &line) {
    static const QRegularExpression re(R"(^ {0,3}([-*_])\s*(?:\1\s*){2,}$)");
    return re.match(line).hasMatch();
  }

  static QRegularExpressionMatch heading(const QString &line) {
    static const QRegularExpression re(
        R"(^ {0,3}(#{1,6})(?:\s+(.*?))?(?:\s+#+)?\s*$)");
    return re.match(line);
  }

  static QRegularExpressionMatch fence(const QString &line) {
    static const QRegularExpression re(
        R"(^([ \t]*)(`{3,}(?=[^`]*$)|~{3,})(.*)$)");
    return re.match(line);
  }

  static Marker marker(const QString &line) {
    static const QRegularExpression re(
        R"(^([ \t]*)([-*+]|(\d{1,9})[.)])([ \t]+|$)(.*)$)");
    Marker result;
    const auto match = re.match(line);
    if (!match.hasMatch() || isRule(line))
      return result;
    result.found = true;
    result.ordered = match.hasCaptured(3);
    result.character = match.captured(2).back();
    result.number = match.captured(3).toInt();
    result.indent = indentOf(line);
    // Many spaces belong to code inside the item.
    const int textStart = result.indent + match.capturedLength(2);
    int column = textStart;
    for (const QChar c : match.captured(4))
      column = after(c, column);
    const int spaces = column - textStart;
    const int gap = spaces >= 1 && spaces <= 4 ? spaces : 1;
    result.contentIndent = textStart + gap;
    result.content = QString(qMax(0, spaces - gap), ' ') + match.captured(5);
    return result;
  }

  static bool interruptsParagraph(const QString &line) {
    const Marker item = marker(line);
    return (item.found && !isBlank(item.content) &&
            (!item.ordered || item.number == 1)) ||
           heading(line).hasMatch() || fence(line).hasMatch() || isRule(line) ||
           line.trimmed().startsWith('>');
  }

  static QStringList cells(const QString &line) {
    QString row = line.trimmed();
    if (row.startsWith('|'))
      row.remove(0, 1);
    if (row.endsWith('|') && !row.endsWith("\\|"))
      row.chop(1);
    QStringList result{QString()};
    for (qsizetype i = 0; i < row.size(); ++i) {
      if (row[i] == '\\' && i + 1 < row.size() && row[i + 1] == '|') {
        result.last() += '|';
        ++i;
      } else if (row[i] == '|') {
        result << QString();
      } else {
        result.last() += row[i];
      }
    }
    return result;
  }

  static bool isTable(const QStringList &lines, qsizetype at) {
    static const QRegularExpression separator(
        R"(^\s*\|?\s*:?-+:?\s*(?:\|\s*:?-+:?\s*)*\|?\s*$)");
    return at + 1 < lines.size() && lines[at].contains('|') &&
           separator.match(lines[at + 1]).hasMatch() &&
           cells(lines[at]).size() == cells(lines[at + 1]).size();
  }

  static QString inlineText(const QString &text) {
    return MarkdownTools::processInlineFormatting(text);
  }

  // A plain list shows its texts without the space around paragraphs.
  QString blocks(const QStringList &lines, bool tight) {
    // A long run of markers such as "* * * x" nests as deep as it is long.
    constexpr int kMaxDepth = 40;
    if (m_depth >= kMaxDepth)
      return MarkdownTools::escapeHtml(lines.join('\n').trimmed()) + '\n';
    ++m_depth;
    const auto leave = qScopeGuard([this]() { --m_depth; });
    QString html;
    QStringList paragraph;
    const auto paragraphHtml = [&]() {
      QStringList parts;
      QString part;
      for (qsizetype i = 0; i < paragraph.size(); ++i) {
        const QString &line = paragraph[i];
        const bool broken =
            i + 1 < paragraph.size() &&
            (line.endsWith("  ") || line.endsWith(QLatin1Char('\\')));
        QString text = line.trimmed();
        if (broken && text.endsWith('\\'))
          text.chop(1);
        part += (part.isEmpty() ? "" : " ") + text;
        if (broken) {
          parts << inlineText(part);
          part.clear();
        }
      }
      parts << inlineText(part);
      paragraph.clear();
      return parts.join("<br>\n");
    };
    const auto endParagraph = [&]() {
      if (paragraph.isEmpty())
        return;
      const QString text = paragraphHtml();
      html += tight ? text + "\n" : "<p>" + text + "</p>\n";
    };

    for (qsizetype i = 0; i < lines.size(); ++i) {
      const QString &line = lines[i];
      const QString trimmed = line.trimmed();
      if (trimmed.isEmpty()) {
        endParagraph();
        continue;
      }

      if (paragraph.isEmpty() && indentOf(line) >= 4) {
        QStringList code;
        for (;
             i < lines.size() && (isBlank(lines[i]) || indentOf(lines[i]) >= 4);
             ++i)
          code << withoutIndent(lines[i], 4);
        --i;
        while (isBlank(code.last()))
          code.removeLast();
        html += "<pre><code>" + MarkdownTools::escapeHtml(code.join('\n')) +
                "\n</code></pre>\n";
        continue;
      }

      if (const auto open = fence(line); open.hasMatch()) {
        endParagraph();
        const int indent = indentOf(line);
        const QString mark = open.captured(2);
        const QString language = open.captured(3).trimmed().section(' ', 0, 0);
        html += "<pre><code";
        if (!language.isEmpty())
          html += " class=\"language-" + escapeAttribute(language) + "\"";
        html += ">";
        for (++i; i < lines.size(); ++i) {
          const QString end = lines[i].trimmed();
          if (end.size() >= mark.size() && end.count(mark[0]) == end.size())
            break;
          html +=
              MarkdownTools::escapeHtml(withoutIndent(lines[i], indent)) + "\n";
        }
        html += "</code></pre>\n";
        continue;
      }

      if (const auto match = heading(line); match.hasMatch()) {
        endParagraph();
        addHeading(html, match.capturedLength(1), match.captured(2));
        continue;
      }
      static const QRegularExpression underline(R"(^ {0,3}(=+|-+)\s*$)");
      if (!paragraph.isEmpty() && underline.match(line).hasMatch()) {
        const QString text = paragraph.join(' ');
        paragraph.clear();
        addHeading(html, trimmed[0] == '=' ? 1 : 2, text);
        continue;
      }
      if (isRule(line)) {
        endParagraph();
        html += "<hr>\n";
        continue;
      }

      if (trimmed.startsWith("<!--")) {
        endParagraph();
        while (i < lines.size() && !lines[i].contains("-->"))
          ++i;
        continue;
      }

      if (trimmed.startsWith('>')) {
        endParagraph();
        QStringList quoted;
        for (; i < lines.size() && !isBlank(lines[i]); ++i) {
          const QString text = lines[i].trimmed();
          if (text.startsWith('>'))
            quoted << (text.startsWith(">\t")
                           ? "  " + text.mid(2)
                           : text.mid(text.startsWith("> ") ? 2 : 1));
          else if (interruptsParagraph(lines[i]))
            break;
          else
            quoted << text; // goes on with the last paragraph
        }
        --i;
        html += "<blockquote>\n" + blocks(quoted, false) + "</blockquote>\n";
        continue;
      }

      const Marker item = marker(line);
      if (item.found && (paragraph.isEmpty() || interruptsParagraph(line))) {
        endParagraph();
        i = addList(html, lines, i, item) - 1;
        continue;
      }

      if (isTable(lines, i)) {
        endParagraph();
        i = addTable(html, lines, i) - 1;
        continue;
      }

      paragraph << line;
    }
    endParagraph();
    return html;
  }

  void addHeading(QString &html, int level, const QString &title) {
    const QString text = title.trimmed();
    QString anchor = MarkdownTools::generateAnchor(text);
    const int before = m_anchors[anchor]++;
    if (before > 0)
      anchor += QString("-%1").arg(before);
    html += QString("<h%1 id=\"").arg(level) + escapeAttribute(anchor) + "\">" +
            inlineText(text) + QString("</h%1>\n").arg(level);
  }

  // Returns the line after the list.
  qsizetype addList(QString &html, const QStringList &lines, qsizetype at,
                    const Marker &first) {
    QList<QStringList> items;
    bool loose = false;
    while (at < lines.size()) {
      const Marker item = marker(lines[at]);
      if (!item.found || item.ordered != first.ordered ||
          item.character != first.character ||
          (!items.isEmpty() && item.indent >= first.indent + 4))
        break;
      QStringList content{item.content};
      bool blankBefore = false;
      for (++at; at < lines.size(); ++at) {
        const QString &line = lines[at];
        if (isBlank(line)) {
          content << QString();
          blankBefore = true;
          continue;
        }
        if (indentOf(line) >= item.contentIndent) {
          const QString text = withoutIndent(line, item.contentIndent);
          // A nested list after a blank line does not make this one loose.
          loose = loose || (blankBefore && !marker(text).found);
          content << text;
        } else if (blankBefore || marker(line).found ||
                   interruptsParagraph(line)) {
          break;
        } else {
          content << line.trimmed(); // goes on with the last paragraph
        }
        blankBefore = false;
      }
      items << content;
      if (blankBefore && at < lines.size()) {
        const Marker next = marker(lines[at]);
        loose = loose || (next.found && next.ordered == first.ordered &&
                          next.character == first.character);
      }
    }

    const QString tag = first.ordered ? "ol" : "ul";
    html += "<" + tag;
    if (first.ordered && first.number != 1)
      html += QString(" start=\"%1\"").arg(first.number);
    html += ">\n";
    static const QRegularExpression task(R"(^\[([ xX])\]\s+(.*)$)");
    for (QStringList content : items) {
      const auto box = task.match(content.first());
      if (box.hasMatch()) {
        content.first() = box.captured(2);
        html += "<li class=\"task-list-item\"><input type=\"checkbox\" "
                "disabled";
        html += (box.captured(1) == " " ? "> " : " checked> ");
      } else {
        html += "<li>";
      }
      QString inner = blocks(content, !loose);
      if (inner.endsWith('\n'))
        inner.chop(1);
      html += inner + "</li>\n";
    }
    html += "</" + tag + ">\n";
    return at;
  }

  qsizetype addTable(QString &html, const QStringList &lines, qsizetype at) {
    QStringList alignment;
    const QStringList separators = cells(lines[at + 1]);
    for (const QString &cell : separators) {
      const QString mark = cell.trimmed();
      const bool left = mark.startsWith(':');
      const bool right = mark.endsWith(':');
      const QString side = left && right ? "center"
                           : right       ? "right"
                           : left        ? "left"
                                         : "";
      alignment << (side.isEmpty() ? QString()
                                   : " style=\"text-align:" + side + "\"");
    }
    const auto row = [&](const QString &line, const QString &tag) {
      const QStringList texts = cells(line);
      html += "<tr>";
      for (qsizetype c = 0; c < alignment.size(); ++c)
        html += "<" + tag + alignment[c] + ">" +
                inlineText(texts.value(c).trimmed()) + "</" + tag + ">";
      html += "</tr>";
    };
    html += "<table>\n<thead>";
    row(lines[at], "th");
    html += "</thead><tbody>\n";
    for (at += 2; at < lines.size() && !isBlank(lines[at]) &&
                  !interruptsParagraph(lines[at]);
         ++at) {
      row(lines[at], "td");
      html += "\n";
    }
    html += "</tbody></table>\n";
    return at;
  }

  QHash<QString, int> m_anchors;
  int m_depth = 0;
};

} // namespace

QString MarkdownTools::toHtml(const QString &markdown, const QString &basePath,
                              const MarkdownPreviewColors &colors) {
  QString html = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><style>" +
                 previewCss(colors) + "</style></head><body>\n" +
                 BlockRenderer().render(markdown) + "</body></html>";

  if (!basePath.isEmpty()) {
    QString absBase = "file://" + QDir(basePath).absolutePath() + "/";
    html.replace(
        QRegularExpression(R"delim(src="(?!https?://|data:)([^"]+)")delim"),
        "src=\"" + absBase + "\\1\"");
    html.replace(QRegularExpression(
                     R"delim(href="(?!https?://|mailto:|#)([^"]+)")delim"),
                 "href=\"" + absBase + "\\1\"");
  }

  return html;
}
