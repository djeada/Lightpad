#include "aidiffview.h"

#include "../../theme/themeengine.h"

#include <QFontDatabase>
#include <QSyntaxHighlighter>

namespace {

class DiffHighlighter : public QSyntaxHighlighter {
public:
  using QSyntaxHighlighter::QSyntaxHighlighter;

protected:
  void highlightBlock(const QString &text) override {
    const ThemeColors &colors = ThemeEngine::instance().activeTheme().colors;
    QTextCharFormat format;
    const auto tint = [&format](QColor color) {
      format.setForeground(color);
      color.setAlpha(28);
      format.setBackground(color);
    };
    if (text.startsWith(QLatin1String("--- ")) ||
        text.startsWith(QLatin1String("+++ "))) {
      format.setFontWeight(QFont::Bold);
    } else if (text.startsWith('+')) {
      tint(colors.statusSuccess);
    } else if (text.startsWith('-')) {
      tint(colors.statusError);
    } else if (text.startsWith(QLatin1String("@@")) || text.startsWith('\\')) {
      format.setForeground(colors.textMuted);
    } else {
      return;
    }
    setFormat(0, text.size(), format);
  }
};

} // namespace

AiDiffView::AiDiffView(QWidget *parent) : QPlainTextEdit(parent) {
  setObjectName("aiDiffView");
  setReadOnly(true);
  setLineWrapMode(QPlainTextEdit::NoWrap);
  setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  setAccessibleName(tr("Proposed changes"));
  new DiffHighlighter(document());
}

void AiDiffView::setDiff(const QString &diff) { setPlainText(diff); }
