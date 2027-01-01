#ifndef TERMINALCELLS_H
#define TERMINALCELLS_H

#include <QStringView>
#include <QTextBlock>
#include <QTextBoundaryFinder>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QVector>
#include <algorithm>

// ANSI addresses cells, QTextCursor addresses UTF-16 offsets. Keep the actual
// text in the document (including combining marks) so that selections and
// clipboard contents do not need any special handling.
class TerminalCells {
public:
  explicit TerminalCells(QStringView text) : m_width(text.size()) {
    if (std::all_of(text.begin(), text.end(),
                    [](QChar c) { return c.unicode() < 0x80; }))
      return;

    m_offsets.reserve(text.size() + 1);
    m_offsets.append(0);
    QTextBoundaryFinder finder(QTextBoundaryFinder::Grapheme, text);
    int start = 0;
    for (int end = finder.toNextBoundary(); end > start;
         end = finder.toNextBoundary()) {
      const int width = graphemeWidth(text.sliced(start, end - start));
      if (width == 0) {
        m_offsets.last() = end;
      } else {
        if (width == 2)
          m_offsets.append(start);
        m_offsets.append(end);
      }
      start = end;
    }
    m_width = m_offsets.size() - 1;
  }

  int width() const { return m_width; }

  int offset(int column) const {
    column = qBound(0, column, m_width);
    return m_offsets.isEmpty() ? column : m_offsets.at(column);
  }

  bool insideWideCell(int column) const {
    return column > 0 && column < m_width &&
           offset(column) == offset(column - 1);
  }

  // Edits can begin or end inside a double-width glyph. Clear its other
  // half to a space so that the following cells keep their screen positions.
  static void replace(const QTextBlock &block, int first, int end,
                      QString text, const QTextCharFormat &format) {
    const TerminalCells cells(block.text());
    QTextCursor cursor(block);
    cursor.setPosition(block.position() + cells.offset(first));
    if (first > cells.width()) {
      if (text.isEmpty())
        return;
      cursor.insertText(QString(first - cells.width(), ' '), QTextCharFormat());
    } else {
      if (cells.insideWideCell(first))
        text.prepend(' ');
      if (cells.insideWideCell(end)) {
        ++end;
        text.append(' ');
      }
      cursor.setPosition(block.position() + cells.offset(end),
                         QTextCursor::KeepAnchor);
    }
    if (text.isEmpty())
      cursor.removeSelectedText();
    else
      cursor.insertText(text, format);
  }

private:
  static int graphemeWidth(QStringView cluster) {
    const char32_t c = cluster.size() > 1 && cluster.front().isHighSurrogate()
                           ? QChar::surrogateToUcs4(cluster[0], cluster[1])
                           : cluster.front().unicode();
    if (QChar::isMark(c) || QChar::category(c) == QChar::Other_Format)
      return 0;
    // Keep ambiguous-width symbols (including box drawing) at one cell.
    const bool wide =
        (c >= 0x1100 && c <= 0x115F) || (c >= 0x2E80 && c <= 0x303E) ||
        (c >= 0x3041 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0xA4CF) ||
        (c >= 0xAC00 && c <= 0xD7A3) || (c >= 0xF900 && c <= 0xFAFF) ||
        (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF01 && c <= 0xFF60) ||
        (c >= 0xFFE0 && c <= 0xFFE6) || (c >= 0x1F1E6 && c <= 0x1F1FF) ||
        (c >= 0x1F300 && c <= 0x1FAFF) || (c >= 0x20000 && c <= 0x3FFFD) ||
        cluster.contains(QChar(0xFE0F));
    return wide ? 2 : 1;
  }

  int m_width;
  QVector<int> m_offsets;
};

#endif
