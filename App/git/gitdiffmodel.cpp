#include "gitdiffmodel.h"
#include <QRegularExpression>

namespace {

const QRegularExpression &hunkHeaderPattern() {
  static const QRegularExpression pattern(
      QStringLiteral("^@@ -(\\d+)(?:,(\\d+))? \\+(\\d+)(?:,(\\d+))? @@(.*)$"));
  return pattern;
}

QString renderHunkHeader(int oldStart, int oldCount, int newStart, int newCount,
                         const QString &section) {
  const auto range = [](int start, int count) {
    if (count == 1) {
      return QString::number(start);
    }
    return QStringLiteral("%1,%2").arg(start).arg(count);
  };
  QString header =
      QStringLiteral("@@ -%1 +%2 @@")
          .arg(range(oldStart, oldCount), range(newStart, newCount));
  if (!section.isEmpty()) {
    header += section;
  }
  return header;
}

QString lineMarker(GitDiffLineType type) {
  switch (type) {
  case GitDiffLineType::Added:
    return QStringLiteral("+");
  case GitDiffLineType::Removed:
    return QStringLiteral("-");
  case GitDiffLineType::NoNewline:
    return QStringLiteral("\\ ");
  case GitDiffLineType::Context:
    break;
  }
  return QStringLiteral(" ");
}

QString renderPatch(const GitDiffFile &file, const QStringList &hunkBlocks) {
  if (hunkBlocks.isEmpty()) {
    return QString();
  }
  QStringList out = file.headerLines;
  out += hunkBlocks;
  return out.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

// Git looks for a hunk where the new side starts, or the old side when it
// applies the patch in reverse. Both have to allow for the hunks left out.
QString renderSelectedHunkHeader(const GitHunk &hunk, int oldCount,
                                 int newCount, int delta, bool reverse) {
  const int oldStart = reverse ? hunk.newStart - delta : hunk.oldStart;
  const int newStart = reverse ? hunk.newStart : hunk.oldStart + delta;
  return renderHunkHeader(oldStart, oldCount, newStart, newCount, hunk.section);
}

struct PatchLine {
  QChar marker;
  QString text;
  bool noNewline = false;
};

// Leaving lines out can move the end of the file, so say again which lines have
// no line break after them.
QStringList renderPatchLines(const QList<PatchLine> &lines) {
  int lastOld = -1;
  int lastNew = -1;
  for (int i = 0; i < lines.size(); ++i) {
    if (lines.at(i).marker != QLatin1Char('+'))
      lastOld = i;
    if (lines.at(i).marker != QLatin1Char('-'))
      lastNew = i;
  }

  const QString noNewline = QStringLiteral("\\ No newline at end of file");
  QStringList out;
  for (int i = 0; i < lines.size(); ++i) {
    const PatchLine &line = lines.at(i);
    const bool oldEnd = line.noNewline && i == lastOld;
    const bool newEnd = line.noNewline && i == lastNew;
    if (line.marker == QLatin1Char(' ') && oldEnd != newEnd) {
      // The same text, but only one side has a line break after it.
      out << QLatin1Char('-') + line.text;
      if (oldEnd)
        out << noNewline;
      out << QLatin1Char('+') + line.text;
      if (newEnd)
        out << noNewline;
      continue;
    }
    out << line.marker + line.text;
    if (oldEnd || newEnd)
      out << noNewline;
  }
  return out;
}

// A new or deleted file of which some lines stay is an ordinary change.
QStringList headerForKeptFile(const GitDiffFile &file) {
  QString oldName;
  QString newName;
  for (const QString &line : file.headerLines) {
    if (line.startsWith(QLatin1String("--- ")))
      oldName = line.mid(4);
    else if (line.startsWith(QLatin1String("+++ ")))
      newName = line.mid(4);
  }
  const auto otherSide = [](QString name, QChar from, QChar to) {
    const int at = name.startsWith(QLatin1Char('"')) ? 1 : 0;
    if (name.mid(at, 2) == QString(from) + QLatin1Char('/'))
      name[at] = to;
    return name;
  };
  if (file.isNew)
    oldName = otherSide(newName, 'b', 'a');
  else
    newName = otherSide(oldName, 'a', 'b');

  QStringList header;
  for (const QString &line : file.headerLines) {
    if (line.startsWith(QLatin1String("new file mode")) ||
        line.startsWith(QLatin1String("deleted file mode")) ||
        line.startsWith(QLatin1String("index ")))
      continue;
    if (line.startsWith(QLatin1String("--- ")))
      header << QStringLiteral("--- ") + oldName;
    else if (line.startsWith(QLatin1String("+++ ")))
      header << QStringLiteral("+++ ") + newName;
    else
      header << line;
  }
  return header;
}

} // namespace

int GitHunk::changedLineCount() const {
  int count = 0;
  for (const GitDiffLine &line : lines) {
    if (line.isChange()) {
      ++count;
    }
  }
  return count;
}

int GitHunk::additions() const {
  int count = 0;
  for (const GitDiffLine &line : lines) {
    if (line.type == GitDiffLineType::Added) {
      ++count;
    }
  }
  return count;
}

int GitHunk::deletions() const {
  int count = 0;
  for (const GitDiffLine &line : lines) {
    if (line.type == GitDiffLineType::Removed) {
      ++count;
    }
  }
  return count;
}

int GitDiffFile::additions() const {
  int count = 0;
  for (const GitHunk &hunk : hunks) {
    count += hunk.additions();
  }
  return count;
}

int GitDiffFile::deletions() const {
  int count = 0;
  for (const GitHunk &hunk : hunks) {
    count += hunk.deletions();
  }
  return count;
}

QList<GitDiffFile> parseUnifiedDiffFiles(const QString &diffText) {
  QList<GitDiffFile> files;
  if (diffText.isEmpty()) {
    return files;
  }

  const QStringList lines = diffText.split(QLatin1Char('\n'));
  GitDiffFile current;
  GitHunk hunk;
  bool inHunk = false;
  int oldLine = 0;
  int newLine = 0;

  const auto flushHunk = [&]() {
    if (inHunk) {
      current.hunks.append(hunk);
      inHunk = false;
    }
    hunk = GitHunk();
  };
  const auto flushFile = [&]() {
    flushHunk();
    if (current.valid) {
      files.append(current);
    }
    current = GitDiffFile();
  };

  for (const QString &line : lines) {
    if (line.startsWith(QLatin1String("diff --git "))) {
      flushFile();
      current.valid = true;
      current.headerLines << line;

      const QString paths = line.mid(11);
      const int split = paths.lastIndexOf(QStringLiteral(" b/"));
      if (split > 0) {
        current.oldPath = paths.left(split);
        if (current.oldPath.startsWith(QLatin1String("a/"))) {
          current.oldPath = current.oldPath.mid(2);
        }
        current.path = paths.mid(split + 3);
      }
      continue;
    }

    if (!current.valid) {
      continue;
    }

    if (line.startsWith(QLatin1Char('@'))) {
      const QRegularExpressionMatch match = hunkHeaderPattern().match(line);
      if (match.hasMatch()) {
        flushHunk();
        inHunk = true;
        hunk.header = line;
        hunk.oldStart = match.captured(1).toInt();
        hunk.oldCount =
            match.captured(2).isEmpty() ? 1 : match.captured(2).toInt();
        hunk.newStart = match.captured(3).toInt();
        hunk.newCount =
            match.captured(4).isEmpty() ? 1 : match.captured(4).toInt();
        hunk.section = match.captured(5);
        oldLine = hunk.oldStart;
        newLine = hunk.newStart;
        continue;
      }
    }

    if (!inHunk) {
      if (line.startsWith(QLatin1String("Binary files")) ||
          line.startsWith(QLatin1String("GIT binary patch"))) {
        current.isBinary = true;
      } else if (line.startsWith(QLatin1String("new file mode"))) {
        current.isNew = true;
      } else if (line.startsWith(QLatin1String("deleted file mode"))) {
        current.isDeleted = true;
      } else if (line.startsWith(QLatin1String("rename from")) ||
                 line.startsWith(QLatin1String("rename to")) ||
                 line.startsWith(QLatin1String("copy from")) ||
                 line.startsWith(QLatin1String("copy to"))) {
        current.isRenamed = true;
      }
      if (!line.isEmpty()) {
        current.headerLines << line;
      }
      continue;
    }

    GitDiffLine parsed;
    if (line.startsWith(QLatin1Char('+'))) {
      parsed.type = GitDiffLineType::Added;
      parsed.text = line.mid(1);
      parsed.newLine = newLine++;
    } else if (line.startsWith(QLatin1Char('-'))) {
      parsed.type = GitDiffLineType::Removed;
      parsed.text = line.mid(1);
      parsed.oldLine = oldLine++;
    } else if (line.startsWith(QLatin1Char('\\'))) {
      parsed.type = GitDiffLineType::NoNewline;
      parsed.text = line.mid(1).trimmed();
    } else if (line.startsWith(QLatin1Char(' '))) {
      parsed.type = GitDiffLineType::Context;
      parsed.text = line.mid(1);
      parsed.oldLine = oldLine++;
      parsed.newLine = newLine++;
    } else {

      flushHunk();
      continue;
    }
    hunk.lines.append(parsed);
  }

  flushFile();
  return files;
}

GitDiffFile parseUnifiedDiff(const QString &diffText) {
  const QList<GitDiffFile> files = parseUnifiedDiffFiles(diffText);
  return files.isEmpty() ? GitDiffFile() : files.first();
}

QString buildHunkPatch(const GitDiffFile &file, const QList<int> &hunkIndices,
                       bool reverse) {
  QStringList blocks;

  int delta = 0;

  for (int index = 0; index < file.hunks.size(); ++index) {
    const GitHunk &hunk = file.hunks.at(index);
    if (!hunkIndices.contains(index)) {
      continue;
    }

    QStringList block;
    block << renderSelectedHunkHeader(hunk, hunk.oldCount, hunk.newCount, delta,
                                      reverse);
    for (const GitDiffLine &line : hunk.lines) {
      block << lineMarker(line.type) + line.text;
    }
    blocks << block.join(QLatin1Char('\n'));
    delta += hunk.newCount - hunk.oldCount;
  }

  return renderPatch(file, blocks);
}

QString buildLinePatchMulti(const GitDiffFile &file,
                            const QList<QPair<int, QSet<int>>> &selection,
                            bool reverse) {
  QStringList blocks;
  int delta = 0;
  bool keepsFile = false;

  for (int index = 0; index < file.hunks.size(); ++index) {
    const GitHunk &hunk = file.hunks.at(index);

    const QSet<int> *selected = nullptr;
    for (const auto &entry : selection) {
      if (entry.first == index) {
        selected = &entry.second;
        break;
      }
    }

    if (!selected || selected->isEmpty()) {
      continue;
    }

    QList<PatchLine> body;
    int oldCount = 0;
    int newCount = 0;
    bool keptAnyChange = false;
    bool keptPrevious = false;

    for (int lineIndex = 0; lineIndex < hunk.lines.size(); ++lineIndex) {
      const GitDiffLine &line = hunk.lines.at(lineIndex);

      if (line.type == GitDiffLineType::NoNewline) {
        if (keptPrevious)
          body.last().noNewline = true;
        continue;
      }

      // An unselected line that the file already has stays as it is.
      const bool isSelected = line.isChange() && selected->contains(lineIndex);
      const bool isContext =
          line.type == GitDiffLineType::Context ||
          (!isSelected && line.type == (reverse ? GitDiffLineType::Added
                                                : GitDiffLineType::Removed));
      keptPrevious = isSelected || isContext;
      if (!keptPrevious)
        continue;
      keptAnyChange |= isSelected;
      const bool added = line.type == GitDiffLineType::Added;
      body.append({isContext ? QLatin1Char(' ')
                   : added   ? QLatin1Char('+')
                             : QLatin1Char('-'),
                   line.text});
      if (isContext || !added)
        ++oldCount;
      if (isContext || added)
        ++newCount;
    }

    if (!keptAnyChange) {
      continue;
    }
    keepsFile |= file.isNew ? oldCount > 0 : newCount > 0;

    QStringList block;
    block << renderSelectedHunkHeader(hunk, oldCount, newCount, delta, reverse);
    block += renderPatchLines(body);
    blocks << block.join(QLatin1Char('\n'));

    delta += newCount - oldCount;
  }

  if (keepsFile && (file.isNew || file.isDeleted)) {
    GitDiffFile kept = file;
    kept.headerLines = headerForKeptFile(file);
    return renderPatch(kept, blocks);
  }
  return renderPatch(file, blocks);
}

QString buildLinePatch(const GitDiffFile &file, int hunkIndex,
                       const QSet<int> &selectedLineIndices, bool reverse) {
  if (hunkIndex < 0 || hunkIndex >= file.hunks.size()) {
    return QString();
  }
  QList<QPair<int, QSet<int>>> selection;
  selection.append({hunkIndex, selectedLineIndices});
  return buildLinePatchMulti(file, selection, reverse);
}
