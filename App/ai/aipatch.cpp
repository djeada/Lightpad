#include "aipatch.h"

#include "airedactor.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <algorithm>
#include <vector>

namespace {

QString tr(const char *text) {
  return QCoreApplication::translate("AiPatch", text);
}

std::nullopt_t refuse(QString *error, const QString &message) {
  if (error)
    *error = message;
  return std::nullopt;
}

QString excerpt(const QString &text) {
  QString line = text.trimmed().section('\n', 0, 0);
  return line.size() > 80 ? line.left(80) + QChar(0x2026) : line;
}

struct Lines {
  QStringList lines;
  bool finalNewline = true;
};

Lines splitLines(const QString &text) {
  Lines result;
  if (text.isEmpty())
    return result;
  result.lines = text.split('\n');
  result.finalNewline = result.lines.last().isEmpty();
  if (result.finalNewline)
    result.lines.removeLast();
  return result;
}

QString joinLines(const Lines &lines) {
  if (lines.lines.isEmpty())
    return {};
  return lines.lines.join('\n') +
         (lines.finalNewline ? QStringLiteral("\n") : QString());
}

struct Step {
  enum Kind { Keep, Remove, Add } kind;
  int oldIndex;
  int newIndex;
};

// Myers' algorithm on the part between the common start and end. Texts with
// very little in common are reported as one replacement, which bounds the
// time and memory.
std::vector<Step> diffLines(const QStringList &a, const QStringList &b) {
  std::vector<Step> steps;
  int start = 0;
  int endA = a.size();
  int endB = b.size();
  while (start < endA && start < endB && a[start] == b[start]) {
    steps.push_back({Step::Keep, start, start});
    ++start;
  }
  while (endA > start && endB > start && a[endA - 1] == b[endB - 1]) {
    --endA;
    --endB;
  }
  const int n = endA - start;
  const int m = endB - start;
  constexpr int kMaxEdits = 2000;
  const int limit = qMin(n + m, kMaxEdits);
  std::vector<std::vector<int>> trace;
  std::vector<int> v(2 * limit + 2, 0);
  bool found = n + m == 0;
  for (int d = 0; d <= limit && !found; ++d) {
    // Only the diagonals reachable so far; the whole array would be costly.
    trace.emplace_back(v.begin() + (limit - d), v.begin() + (limit + d + 2));
    for (int k = -d; k <= d; k += 2) {
      int x = (k == -d || (k != d && v[limit + k - 1] < v[limit + k + 1]))
                  ? v[limit + k + 1]
                  : v[limit + k - 1] + 1;
      int y = x - k;
      while (x < n && y < m && a[start + x] == b[start + y]) {
        ++x;
        ++y;
      }
      v[limit + k] = x;
      if (x >= n && y >= m) {
        found = true;
        break;
      }
    }
  }
  if (n + m > 0) {
    std::vector<Step> middle;
    if (!found) {
      for (int i = 0; i < n; ++i)
        middle.push_back({Step::Remove, start + i, start});
      for (int i = 0; i < m; ++i)
        middle.push_back({Step::Add, endA, start + i});
    } else {
      int x = n;
      int y = m;
      for (int d = int(trace.size()) - 1; d >= 0 && (x > 0 || y > 0); --d) {
        const std::vector<int> &row = trace[d]; // row[k + d]
        const int k = x - y;
        const int previousK =
            (k == -d || (k != d && row[k - 1 + d] < row[k + 1 + d])) ? k + 1
                                                                     : k - 1;
        const int previousX = d == 0 ? 0 : row[previousK + d];
        const int previousY = d == 0 ? 0 : previousX - previousK;
        while (x > previousX && y > previousY) {
          --x;
          --y;
          middle.push_back({Step::Keep, start + x, start + y});
        }
        if (d == 0)
          break;
        if (x == previousX) {
          --y;
          middle.push_back({Step::Add, start + x, start + y});
        } else {
          --x;
          middle.push_back({Step::Remove, start + x, start + y});
        }
      }
      std::reverse(middle.begin(), middle.end());
    }
    steps.insert(steps.end(), middle.begin(), middle.end());
  }
  for (int i = 0; endA + i < a.size(); ++i)
    steps.push_back({Step::Keep, endA + i, endB + i});
  return steps;
}

struct DiffHunk {
  int oldStart = 0;
  int oldCount = 0;
  int newStart = 0;
  int newCount = 0;
  std::vector<Step> steps;
};

// A missing final newline makes the last line different, so it is marked
// while comparing.
const QChar kNoNewline(0xE000);

QStringList marked(const Lines &lines) {
  QStringList result = lines.lines;
  if (!lines.finalNewline && !result.isEmpty())
    result.last() += kNoNewline;
  return result;
}

std::vector<DiffHunk> group(const QStringList &a, const QStringList &b,
                            int context) {
  const std::vector<Step> steps = diffLines(a, b);
  std::vector<DiffHunk> hunks;
  const int count = int(steps.size());
  for (int i = 0; i < count;) {
    if (steps[i].kind == Step::Keep) {
      ++i;
      continue;
    }
    const int first = qMax(0, i - context);
    int last = i;
    for (int j = i, quiet = 0; j < count && quiet <= 2 * context; ++j) {
      if (steps[j].kind == Step::Keep) {
        ++quiet;
      } else {
        quiet = 0;
        last = j;
      }
    }
    const int end = qMin(count, last + context + 1);
    DiffHunk hunk;
    hunk.steps.assign(steps.begin() + first, steps.begin() + end);
    hunk.oldStart = steps[first].oldIndex;
    hunk.newStart = steps[first].newIndex;
    for (const Step &step : hunk.steps) {
      hunk.oldCount += step.kind != Step::Add;
      hunk.newCount += step.kind != Step::Remove;
    }
    hunks.push_back(std::move(hunk));
    i = end;
  }
  return hunks;
}

} // namespace

QByteArray AiPatch::revision(const QString &text) {
  return QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha256)
      .toHex();
}

std::optional<QString> AiPatch::applyEdits(const QString &text,
                                           QList<TextEdit> edits,
                                           QString *error) {
  std::sort(
      edits.begin(), edits.end(), [](const TextEdit &a, const TextEdit &b) {
        return a.start < b.start || (a.start == b.start && a.length < b.length);
      });
  QString result;
  qsizetype at = 0;
  bool first = true;
  qsizetype previousStart = -1;
  for (const TextEdit &edit : std::as_const(edits)) {
    if (edit.start < 0 || edit.length < 0 ||
        edit.start > text.size() - edit.length)
      return refuse(error, tr("An edit lies outside the file."));
    if (!first && (edit.start < at || edit.start == previousStart))
      return refuse(error, tr("Two edits change the same text."));
    result += QStringView(text).mid(at, edit.start - at);
    result += edit.text;
    at = edit.start + edit.length;
    previousStart = edit.start;
    first = false;
  }
  return result + text.mid(at);
}

std::optional<QString>
AiPatch::applyReplacements(const QString &text, const QList<Replacement> &edits,
                           QString *error) {
  if (edits.isEmpty())
    return refuse(error, tr("There are no edits."));
  QList<TextEdit> offsets;
  for (Replacement edit : edits) {
    edit.oldText.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    edit.newText.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    if (edit.oldText.isEmpty())
      return refuse(error, tr("The text to replace is empty."));
    const qsizetype at = text.indexOf(edit.oldText);
    if (at < 0)
      return refuse(error, tr("This text is not in the file: \"%1\". Read the "
                              "file again and copy it exactly.")
                               .arg(excerpt(edit.oldText)));
    if (text.indexOf(edit.oldText, at + 1) >= 0)
      return refuse(error, tr("This text occurs more than once: \"%1\". "
                              "Include more of the lines around it.")
                               .arg(excerpt(edit.oldText)));
    offsets.append({at, edit.oldText.size(), edit.newText});
  }
  return applyEdits(text, offsets, error);
}

QList<AiPatch::FilePatch> AiPatch::parseUnified(const QString &patch,
                                                QString *error) {
  static const QRegularExpression header(
      QStringLiteral("^@@+ -(\\d+)(?:,\\d+)? \\+(\\d+)(?:,\\d+)? @@"));
  const auto fail = [error](const QString &message) {
    refuse(error, message);
    return QList<FilePatch>();
  };
  const auto pathOf = [](QString line) {
    line = line.mid(4).section('\t', 0, 0).trimmed();
    if (line.size() > 1 && line.startsWith('"') && line.endsWith('"'))
      line = line.mid(1, line.size() - 2);
    if (line.startsWith(QLatin1String("a/")) ||
        line.startsWith(QLatin1String("b/")))
      line.remove(0, 2);
    return line;
  };

  QString text = patch;
  text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
  QStringList lines = text.split('\n');
  if (!lines.isEmpty() && lines.last().isEmpty())
    lines.removeLast();

  QList<FilePatch> files;
  bool inHunk = false;
  char lastKind = 0;
  for (qsizetype i = 0; i < lines.size(); ++i) {
    const QString &line = lines[i];
    if (line.startsWith(QLatin1String("--- ")) && i + 1 < lines.size() &&
        lines[i + 1].startsWith(QLatin1String("+++ "))) {
      FilePatch file;
      const QString before = pathOf(line);
      const QString after = pathOf(lines[i + 1]);
      file.creates = before == QLatin1String("/dev/null");
      file.deletes = after == QLatin1String("/dev/null");
      file.path = file.deletes ? before : after;
      if (file.path.isEmpty() || (file.creates && file.deletes))
        return fail(tr("The patch does not name a file."));
      if (!file.creates && !file.deletes && before != after)
        return fail(tr("Renaming files with a patch is not supported."));
      files.append(file);
      inHunk = false;
      ++i;
      continue;
    }
    const auto match = header.match(line);
    if (match.hasMatch()) {
      if (files.isEmpty())
        return fail(tr("The patch has no \"---\" and \"+++\" lines."));
      Hunk hunk;
      hunk.oldStart = match.captured(1).toInt();
      files.last().hunks.append(hunk);
      inHunk = true;
      lastKind = 0;
      continue;
    }
    if (!inHunk)
      continue; // "diff --git", "index" and prose between files.
    Hunk &hunk = files.last().hunks.last();
    const char kind = line.isEmpty() ? ' ' : line.at(0).toLatin1();
    const QString content = line.mid(1);
    if (kind == '\\') {
      if (lastKind != '+')
        hunk.oldLacksFinalNewline = true;
      if (lastKind != '-')
        hunk.newLacksFinalNewline = true;
      continue;
    }
    if (kind == ' ') {
      hunk.oldLines << content;
      hunk.newLines << content;
    } else if (kind == '-') {
      hunk.oldLines << content;
    } else if (kind == '+') {
      hunk.newLines << content;
    } else if (line.startsWith(QLatin1String("diff --git "))) {
      inHunk = false;
      continue;
    } else {
      return fail(tr("The patch is malformed at line %1: every line of a "
                     "change starts with a space, '+' or '-'.")
                      .arg(i + 1));
    }
    lastKind = kind;
  }
  if (files.isEmpty())
    return fail(tr("There is no patch in the text."));
  for (const FilePatch &file : std::as_const(files)) {
    if (file.hunks.isEmpty())
      return fail(tr("The patch for %1 has no changes.").arg(file.path));
  }
  return files;
}

std::optional<QString> AiPatch::applyHunks(const QString &text,
                                           const QList<Hunk> &hunks,
                                           QString *error) {
  Lines current = splitLines(text);
  const QStringList original = current.lines;
  const bool originalFinal = current.finalNewline;
  QStringList result;
  int copied = 0; // Lines of the original already handled.
  int offset = 0; // How far the previous hunk was from its line number.
  for (const Hunk &hunk : hunks) {
    const int size = hunk.oldLines.size();
    const auto matchesAt = [&](int at) {
      if (at < copied || at + size > original.size())
        return false;
      for (int i = 0; i < size; ++i) {
        if (original[at + i] != hunk.oldLines[i])
          return false;
      }
      return !hunk.oldLacksFinalNewline ||
             (at + size == original.size() && !originalFinal);
    };
    int position = -1;
    if (size == 0) {
      // Insertion without context: after line oldStart.
      position = hunk.oldStart;
      if (position < copied || position > original.size())
        return refuse(error, tr("A change without context lines points "
                                "outside the file."));
    } else {
      const int expected = hunk.oldStart - 1 + offset;
      if (matchesAt(expected)) {
        position = expected;
      } else {
        for (int at = copied; at + size <= original.size(); ++at) {
          if (!matchesAt(at))
            continue;
          if (position >= 0)
            return refuse(error,
                          tr("The lines around \"%1\" occur more than once. "
                             "Include more context.")
                              .arg(excerpt(hunk.oldLines.join('\n'))));
          position = at;
        }
        if (position < 0)
          return refuse(error, tr("The patch does not match the file near "
                                  "\"%1\". Read the file again.")
                                   .arg(excerpt(hunk.oldLines.join('\n'))));
      }
      offset = position - (hunk.oldStart - 1);
    }
    result += original.mid(copied, position - copied);
    result += hunk.newLines;
    copied = position + size;
    if (copied == original.size()) {
      if (hunk.newLacksFinalNewline)
        current.finalNewline = false;
      else if (hunk.oldLacksFinalNewline || original.isEmpty())
        current.finalNewline = true;
    }
  }
  result += original.mid(copied);
  current.lines = result;
  return joinLines(current);
}

QList<AiPatch::Hunk> AiPatch::diffHunks(const QString &before,
                                        const QString &after, int context) {
  const QStringList a = marked(splitLines(before));
  const QStringList b = marked(splitLines(after));
  QList<Hunk> hunks;
  for (const DiffHunk &source : group(a, b, context)) {
    Hunk hunk;
    hunk.oldStart = source.oldCount > 0 ? source.oldStart + 1 : source.oldStart;
    for (const Step &step : source.steps) {
      if (step.kind != Step::Add)
        hunk.oldLines << a[step.oldIndex];
      if (step.kind != Step::Remove)
        hunk.newLines << b[step.newIndex];
    }
    if (!hunk.oldLines.isEmpty() && hunk.oldLines.last().endsWith(kNoNewline)) {
      hunk.oldLines.last().chop(1);
      hunk.oldLacksFinalNewline = true;
    }
    if (!hunk.newLines.isEmpty() && hunk.newLines.last().endsWith(kNoNewline)) {
      hunk.newLines.last().chop(1);
      hunk.newLacksFinalNewline = true;
    }
    hunks.append(hunk);
  }
  return hunks;
}

QString AiPatch::unifiedDiff(const QString &before, const QString &after,
                             const QString &path, int context, bool created,
                             bool deleted) {
  if (before == after && !created && !deleted)
    return {};
  const QStringList a = marked(splitLines(before));
  const QStringList b = marked(splitLines(after));
  QString diff;
  diff += QLatin1String("--- ") +
          (created ? QStringLiteral("/dev/null") : "a/" + path) + '\n';
  diff += QLatin1String("+++ ") +
          (deleted ? QStringLiteral("/dev/null") : "b/" + path) + '\n';
  for (const DiffHunk &hunk : group(a, b, context)) {
    diff += QStringLiteral("@@ -%1,%2 +%3,%4 @@\n")
                .arg(hunk.oldCount ? hunk.oldStart + 1 : hunk.oldStart)
                .arg(hunk.oldCount)
                .arg(hunk.newCount ? hunk.newStart + 1 : hunk.newStart)
                .arg(hunk.newCount);
    for (const Step &step : hunk.steps) {
      QString line =
          step.kind == Step::Add ? b[step.newIndex] : a[step.oldIndex];
      const bool unfinished = line.endsWith(kNoNewline);
      if (unfinished)
        line.chop(1);
      diff += (step.kind == Step::Keep     ? ' '
               : step.kind == Step::Remove ? '-'
                                           : '+') +
              line + '\n';
      if (unfinished)
        diff += QLatin1String("\\ No newline at end of file\n");
    }
  }
  return diff;
}

QString AiPatch::withoutReasoning(const QString &answer) {
  static const QRegularExpression reasoning(
      QStringLiteral("^\\s*<think(?:ing)?>[\\s\\S]*?(?:</think(?:ing)?>\\s*|"
                     "\\z)"));
  QString text = answer;
  text.remove(reasoning);
  return text;
}

QList<AiPatch::CodeBlock> AiPatch::codeBlocks(const QString &markdown) {
  static const QRegularExpression open(
      QStringLiteral("^( {0,3})(`{3,}|~{3,})\\s*([^\\s`]*)[^`]*$"));
  QList<CodeBlock> blocks;
  const QStringList lines = markdown.split('\n');
  for (qsizetype i = 0; i < lines.size(); ++i) {
    const auto match = open.match(lines[i]);
    if (!match.hasMatch())
      continue;
    const QString fence = match.captured(2);
    CodeBlock block;
    block.language = match.captured(3);
    QStringList code;
    for (++i; i < lines.size(); ++i) {
      const QString line = lines[i].trimmed();
      if (line.size() >= fence.size() && line.count(fence.at(0)) == line.size())
        break;
      code << lines[i];
    }
    block.code = code.join('\n');
    if (!code.isEmpty())
      block.code += '\n';
    blocks.append(block);
  }
  return blocks;
}

std::optional<QString> AiPatch::replacementFromAnswer(const QString &answer,
                                                      const QString &original,
                                                      QString *error) {
  QString text = withoutReasoning(answer);
  text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
  const QList<CodeBlock> blocks = codeBlocks(text);
  if (blocks.size() > 1)
    return refuse(error, tr("The model answered with %1 separate code "
                            "blocks, so it is not clear which one replaces "
                            "the selection. Try again.")
                             .arg(blocks.size()));
  if (blocks.size() == 1)
    text = blocks.first().code;
  if (text.trimmed().isEmpty() && !original.trimmed().isEmpty())
    return refuse(error, tr("The model did not return any code."));
  while (text.endsWith('\n'))
    text.chop(1);
  // Whatever followed the selection continues to follow it.
  qsizetype newlines = 0;
  while (newlines < original.size() &&
         original.at(original.size() - 1 - newlines) == '\n')
    ++newlines;
  text += QString(newlines, '\n');
  if (!isAcceptable(text, original, error))
    return std::nullopt;
  return text;
}

bool AiPatch::isAcceptable(const QString &newText, const QString &oldText,
                           QString *error) {
  if (newText.contains(QChar(0))) {
    refuse(error, tr("The new text contains binary data."));
    return false;
  }
  if (newText.contains(AiRedactor::Marker) &&
      !oldText.contains(AiRedactor::Marker)) {
    // The model saw a placeholder instead of a credential and copied it.
    refuse(error, tr("The edit would replace a hidden credential with the "
                     "placeholder \"%1\". Leave those lines out of the change.")
                      .arg(AiRedactor::Marker));
    return false;
  }
  constexpr qsizetype kMaxSize = 8 * 1024 * 1024;
  if (newText.size() > kMaxSize) {
    refuse(error, tr("The new text is unreasonably large."));
    return false;
  }
  return true;
}
