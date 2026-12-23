#include "pluginbasedsyntaxhighlighter.h"
#include "../core/logging/logger.h"
#include <QBitArray>
#include <QScopeGuard>
#include <QTextCursor>
#include <QTimer>
#include <cmath>
#include <functional>

namespace {
constexpr int kTypeIndexDelayMs = 250;

QColor blend(const QColor &a, const QColor &b, qreal amount) {
  return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * amount,
                          a.greenF() + (b.greenF() - a.greenF()) * amount,
                          a.blueF() + (b.blueF() - a.blueF()) * amount);
}

qreal luminance(const QColor &color) {
  const auto linear = [](qreal value) {
    return value <= 0.04045 ? value / 12.92
                            : std::pow((value + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) +
         0.0722 * linear(color.blueF());
}

qreal contrast(const QColor &a, const QColor &b) {
  const qreal first = luminance(a);
  const qreal second = luminance(b);
  return (qMax(first, second) + 0.05) / (qMin(first, second) + 0.05);
}

// Some themes have comments and symbols that nearly vanish. Moves such a
// colour towards the text, just as far as it takes to read it.
void ensureReadable(QTextCharFormat &format, const Theme &theme) {
  constexpr qreal kMinimum = 3.0;
  if (format.foreground().style() == Qt::NoBrush)
    return;
  const QColor color = format.foreground().color();
  const QColor &text = theme.foregroundColor;
  const QColor &background = theme.backgroundColor;
  if (contrast(color, background) >= kMinimum ||
      contrast(text, background) < kMinimum)
    return;
  for (int step = 1; step <= 20; ++step) {
    const QColor lifted = blend(color, text, step / 20.0);
    if (contrast(lifted, background) >= kMinimum) {
      format.setForeground(lifted);
      return;
    }
  }
}
} // namespace

class PluginBasedSyntaxHighlighter::BlockData : public QTextBlockUserData {
public:
  ~BlockData() override { setTypes({}, types); }

  void setTypes(const QStringList &names,
                const std::shared_ptr<TypeIndex> &index) {
    if (index == types && names == typeNames)
      return;
    if (types) {
      for (const QString &name : std::as_const(typeNames)) {
        if (--types->counts[name] <= 0) {
          types->counts.remove(name);
          ++types->revision;
        }
      }
    }
    types = index;
    typeNames = names;
    if (types) {
      for (const QString &name : names) {
        if (++types->counts[name] == 1)
          ++types->revision;
      }
    }
  }

  // Fits the server's tokens to a line that was edited since they came.
  void followEdit(const QString &text) {
    if (semantic.isEmpty() || text == semanticText)
      return;
    const int oldSize = int(semanticText.size());
    const int newSize = int(text.size());
    const int shorter = qMin(oldSize, newSize);
    int prefix = 0;
    while (prefix < shorter && text[prefix] == semanticText[prefix])
      ++prefix;
    int suffix = 0;
    while (suffix < shorter - prefix &&
           text[newSize - 1 - suffix] == semanticText[oldSize - 1 - suffix])
      ++suffix;
    QVector<SemanticToken> kept;
    for (SemanticToken token : std::as_const(semantic)) {
      if (token.start + token.length > prefix) {
        if (token.start < oldSize - suffix)
          continue;
        token.start += newSize - oldSize;
      }
      kept.append(token);
    }
    semantic = kept;
    semanticText = text;
  }

  // The last result for this text, so that lines are not split twice.
  size_t hash = 0;
  int stateBefore = -1;
  int stateAfter = -1;
  int generation = -1;
  QStringList typeNames;
  std::shared_ptr<TypeIndex> types;
  QVector<SemanticToken> semantic;
  QString semanticText;
};

PluginBasedSyntaxHighlighter::BlockData *
PluginBasedSyntaxHighlighter::dataOf(QTextBlock block) {
  auto *data = static_cast<BlockData *>(block.userData());
  if (!data) {
    data = new BlockData;
    block.setUserData(data);
  }
  return data;
}

PluginBasedSyntaxHighlighter::PluginBasedSyntaxHighlighter(
    ISyntaxPlugin *plugin, const Theme &theme, const QString &searchKeyword,
    QTextDocument *parent)
    : QSyntaxHighlighter(parent), m_theme(theme),
      m_searchKeyword(searchKeyword), m_firstVisibleBlock(-1),
      m_lastVisibleBlock(-1) {
  if (!plugin) {
    Logger::instance().warning(
        "PluginBasedSyntaxHighlighter created with null plugin");
    return;
  }

  // An earlier highlighter's results do not apply to this language or theme.
  for (QTextBlock block = document() ? document()->begin() : QTextBlock();
       block.isValid(); block = block.next()) {
    if (block.userData())
      block.setUserData(nullptr);
    block.setUserState(-1);
  }

  m_refreshTimer.setSingleShot(true);
  m_refreshTimer.setInterval(0);
  connect(&m_refreshTimer, &QTimer::timeout, this,
          &PluginBasedSyntaxHighlighter::refreshVisibleBlocks);
  m_typeTimer.setSingleShot(true);
  m_typeTimer.setInterval(kTypeIndexDelayMs);
  connect(&m_typeTimer, &QTimer::timeout, this,
          &PluginBasedSyntaxHighlighter::refreshTypeNames);

  loadRulesFromPlugin(plugin, theme);
  if (document() && !m_typeDefinitions.isEmpty()) {
    connect(document(), &QTextDocument::contentsChanged, this, [this]() {
      if (m_typeRevision != document()->revision())
        m_typeTimer.start();
    });
  }

  m_searchFormat.setBackground(theme.searchFormat);
}

PluginBasedSyntaxHighlighter::~PluginBasedSyntaxHighlighter() {
  // The base class clears the formats, which the document reports as a change
  // when the timers no longer exist.
  if (document())
    disconnect(document(), nullptr, this, nullptr);
}

void PluginBasedSyntaxHighlighter::setSearchPattern(
    const QRegularExpression &pattern) {
  if (m_searchPattern == pattern)
    return;
  m_searchPattern = pattern;
  if (!m_searchKeyword.isEmpty())
    invalidateFormats();
}

void PluginBasedSyntaxHighlighter::setSearchKeyword(const QString &keyword) {
  if (m_searchKeyword == keyword && m_searchPattern.pattern().isEmpty())
    return;
  m_searchKeyword = keyword;
  m_searchPattern = QRegularExpression();
  invalidateFormats();
}

void PluginBasedSyntaxHighlighter::setVisibleBlockRange(int first, int last) {
  m_firstVisibleBlock = qMax(0, first);
  m_lastVisibleBlock = qMax(m_firstVisibleBlock, last);
  refreshVisibleBlocks();
}

void PluginBasedSyntaxHighlighter::invalidateFormats() {
  ++m_generation;
  refreshVisibleBlocks();
}

void PluginBasedSyntaxHighlighter::refreshVisibleBlocks() {
  if (!document() || (!m_tokenizer && m_rules.isEmpty()))
    return;
  const bool all = m_firstVisibleBlock < 0;
  const int last = all ? document()->blockCount() - 1
                       : qMin(m_lastVisibleBlock + VIEWPORT_BUFFER,
                              document()->blockCount() - 1);
  const int first =
      all ? 0 : qBound(0, m_firstVisibleBlock - VIEWPORT_BUFFER, last);

  // What is open at the first line depends on the lines before it.
  QTextBlock block = document()->findBlockByNumber(first);
  const auto settled = [](const QTextBlock &earlier) {
    const auto *data = static_cast<BlockData *>(earlier.userData());
    return earlier.userState() >= 0 && data &&
           data->hash == qHash(earlier.text());
  };
  while (block.previous().isValid() && !settled(block.previous()))
    block = block.previous();

  // Only the layout has to know: the text is the same, and listeners would
  // treat every line's signal as an edit.
  const QSignalBlocker blocker(document());
  QTextCursor batch(document());
  batch.beginEditBlock();
  for (int number = block.blockNumber(); block.isValid() && number <= last;
       ++number, block = block.next()) {
    const auto *data = static_cast<BlockData *>(block.userData());
    if (!settled(block) || data->generation != m_generation)
      rehighlightBlock(block);
  }
  batch.endEditBlock();
}

void PluginBasedSyntaxHighlighter::setSemanticTokens(
    const QVector<SemanticToken> &tokens) {
  if (!document())
    return;
  QHash<int, QVector<SemanticToken>> lines;
  for (const SemanticToken &token : tokens)
    lines[token.line].append(token);
  for (QTextBlock block = document()->begin(); block.isValid();
       block = block.next()) {
    const QVector<SemanticToken> line = lines.value(block.blockNumber());
    auto *data = static_cast<BlockData *>(block.userData());
    if (line.isEmpty() && (!data || data->semantic.isEmpty()))
      continue;
    data = dataOf(block);
    const auto same = [](const SemanticToken &a, const SemanticToken &b) {
      return a.start == b.start && a.length == b.length && a.kind == b.kind &&
             a.readOnly == b.readOnly && a.deprecated == b.deprecated;
    };
    if (data->semanticText == block.text() &&
        std::equal(line.begin(), line.end(), data->semantic.begin(),
                   data->semantic.end(), same))
      continue;
    data->semantic = line;
    data->semanticText = block.text();
    data->generation = -1;
  }
  refreshVisibleBlocks();
}

QTextCharFormat
PluginBasedSyntaxHighlighter::formatForToken(SyntaxTokenKind kind,
                                             const Theme &theme) {
  QTextCharFormat format;
  const auto set = [&format](const QColor &color, bool bold = false,
                             bool italic = false) {
    format.setForeground(color);
    format.setFontWeight(bold ? QFont::Bold : QFont::Normal);
    format.setFontItalic(italic);
  };
  const QColor &text = theme.foregroundColor;
  const QColor &comment = theme.singleLineCommentFormat;
  switch (kind) {
  case SyntaxTokenKind::Identifier:
    break;
  case SyntaxTokenKind::Keyword:
    set(theme.keywordFormat_0, true);
    break;
  case SyntaxTokenKind::ControlKeyword:
    set(theme.keywordFormat_1, true);
    break;
  case SyntaxTokenKind::Modifier:
    set(theme.keywordFormat_2, false, true);
    break;
  case SyntaxTokenKind::BuiltinType:
    set(theme.keywordFormat_0);
    break;
  case SyntaxTokenKind::Type:
    set(theme.typeFormat);
    break;
  case SyntaxTokenKind::TypeDefinition:
    set(theme.classFormat, true);
    break;
  case SyntaxTokenKind::Function:
    set(theme.functionFormat);
    break;
  case SyntaxTokenKind::FunctionDefinition:
    set(theme.functionFormat, true);
    break;
  case SyntaxTokenKind::Macro:
    set(theme.regexFormat);
    break;
  case SyntaxTokenKind::Member:
    set(theme.keywordFormat_2);
    break;
  case SyntaxTokenKind::Namespace:
    set(blend(theme.classFormat, text, 0.4));
    break;
  case SyntaxTokenKind::Constant:
    set(theme.constantFormat);
    break;
  case SyntaxTokenKind::Number:
    set(theme.numberFormat);
    break;
  case SyntaxTokenKind::String:
    set(theme.quotationFormat);
    break;
  case SyntaxTokenKind::Escape:
    set(theme.escapeFormat, true);
    break;
  case SyntaxTokenKind::Comment:
    set(comment, false, true);
    break;
  case SyntaxTokenKind::DocComment:
    set(blend(comment, theme.quotationFormat, 0.4), false, true);
    break;
  case SyntaxTokenKind::DocTag:
    set(blend(comment, theme.keywordFormat_2, 0.75), true, true);
    break;
  case SyntaxTokenKind::Preprocessor:
    set(theme.keywordFormat_1);
    break;
  case SyntaxTokenKind::Attribute:
    set(blend(theme.regexFormat, comment, 0.35));
    break;
  case SyntaxTokenKind::Lifetime:
    set(theme.escapeFormat, false, true);
    break;
  case SyntaxTokenKind::Parameter:
    set(blend(text, theme.escapeFormat, 0.35), false, true);
    break;
  case SyntaxTokenKind::Operator:
  case SyntaxTokenKind::MathDelimiter:
    set(theme.operatorFormat, kind == SyntaxTokenKind::MathDelimiter);
    break;
  case SyntaxTokenKind::Heading:
    set(theme.classFormat, true);
    break;
  case SyntaxTokenKind::Strong:
    set(text, true);
    break;
  case SyntaxTokenKind::Emphasis:
    set(text, false, true);
    break;
  case SyntaxTokenKind::Link:
    set(theme.constantFormat);
    break;
  case SyntaxTokenKind::Math:
    set(blend(theme.quotationFormat, text, 0.25), false, true);
    break;
  case SyntaxTokenKind::MathCommand:
    set(theme.regexFormat);
    break;
  }
  ensureReadable(format, theme);
  return format;
}

namespace {
enum RuleKind : quint8 {
  RuleString = 1,
  RuleInterpolated = 2,
  RuleEscape = 4,
  RuleComment = 8,
  RuleRaw = 16,
};

quint8 classifyRuleName(const QString &name) {
  quint8 kind = 0;
  if (name.contains(QLatin1String("string"), Qt::CaseInsensitive) ||
      name.contains(QLatin1String("quotation"), Qt::CaseInsensitive)) {
    kind |= RuleString;
  }
  if (name.contains(QLatin1String("interpolated"), Qt::CaseInsensitive)) {
    kind |= RuleInterpolated;
  }
  if (name.contains(QLatin1String("escape"), Qt::CaseInsensitive)) {
    kind |= RuleEscape;
  }
  if (name.contains(QLatin1String("comment"), Qt::CaseInsensitive)) {
    kind |= RuleComment;
  }
  if (name.contains(QLatin1String("raw"), Qt::CaseInsensitive))
    kind |= RuleRaw;
  return kind;
}

// Plugins often have a rule per keyword. One expression for a run of them
// matches the same words in a fraction of the time.
QVector<SyntaxRule> mergeWordRules(const QVector<SyntaxRule> &rules) {
  static const QRegularExpression word(R"(^\\b(\w+)\\b$)");
  QVector<SyntaxRule> merged;
  QStringList words;
  const auto flush = [&]() {
    if (words.size() > 1) {
      merged.last().pattern.setPattern("\\b(?:" + words.join('|') + ")\\b");
      merged.last().pattern.optimize();
    }
    words.clear();
  };
  for (const SyntaxRule &rule : rules) {
    const auto match = word.match(rule.pattern.pattern());
    const bool single = match.hasMatch() && rule.captureGroup == 0;
    if (single && !words.isEmpty() && merged.last().name == rule.name &&
        merged.last().format == rule.format &&
        merged.last().pattern.patternOptions() ==
            rule.pattern.patternOptions()) {
      words.append(match.captured(1));
      continue;
    }
    flush();
    merged.append(rule);
    if (single)
      words.append(match.captured(1));
  }
  flush();
  return merged;
}
} // namespace

void PluginBasedSyntaxHighlighter::loadRulesFromPlugin(ISyntaxPlugin *plugin,
                                                       const Theme &theme) {
  if (!plugin) {
    return;
  }

  m_tokenizer = dynamic_cast<const ILineTokenizer *>(plugin);
  if (m_tokenizer) {
    for (int kind = 0; kind <= int(SyntaxTokenKind::MathCommand); ++kind)
      m_tokenFormats.append(formatForToken(SyntaxTokenKind(kind), theme));
    return;
  }

  m_rules = mergeWordRules(plugin->syntaxRules());
  m_singleQuotedStrings = plugin->languageId() == "ts";

  m_ruleKinds.clear();
  m_ruleKinds.reserve(m_rules.size());
  for (SyntaxRule &rule : m_rules) {
    rule.format = applyThemeToFormat(rule, theme);
    m_ruleKinds.append(classifyRuleName(rule.name));
    if (m_ruleKinds.last() & (RuleString | RuleComment))
      m_skipRules.append(int(m_ruleKinds.size()) - 1);
    if (rule.name == "type_definition")
      m_typeDefinitions.append(rule);
  }

  m_multiLineBlocks = plugin->multiLineBlocks();

  for (MultiLineBlock &block : m_multiLineBlocks) {
    SyntaxRule syntheticRule;
    syntheticRule.name = block.name;
    block.format = applyThemeToFormat(syntheticRule, theme);
  }

  Logger::instance().info(
      QString("Loaded %1 rules and %2 multi-line blocks from plugin '%3'")
          .arg(m_rules.size())
          .arg(m_multiLineBlocks.size())
          .arg(plugin->languageName()));
}

QTextCharFormat
PluginBasedSyntaxHighlighter::applyThemeToFormat(const SyntaxRule &rule,
                                                 const Theme &theme) {
  QTextCharFormat format = rule.format;
  QString ruleName = rule.name.toLower();

  if (ruleName.contains("function") && ruleName.contains("definition")) {
    format.setForeground(theme.functionFormat);
    format.setFontItalic(false);
    format.setFontWeight(QFont::Bold);
  } else if ((ruleName.contains("class") || ruleName.contains("type")) &&
             ruleName.contains("definition")) {
    format.setForeground(theme.classFormat);
    format.setFontWeight(QFont::Bold);
    format.setFontItalic(false);
  } else if (ruleName.contains("decorator")) {
    format.setForeground(theme.keywordFormat_1);
    format.setFontItalic(false);
    format.setFontWeight(QFont::Normal);
  } else if (ruleName.contains("builtin")) {
    if (ruleName.contains("type") || ruleName.contains("class")) {
      format.setForeground(theme.typeFormat);
    } else if (ruleName.contains("function")) {
      format.setForeground(theme.keywordFormat_1);
    } else {
      format.setForeground(theme.constantFormat);
    }
    format.setFontItalic(false);
    format.setFontWeight(QFont::Normal);
  } else if (ruleName.contains("magic")) {
    format.setForeground(theme.constantFormat);
    format.setFontItalic(false);
    format.setFontWeight(QFont::Normal);
  } else if (ruleName.contains("attribute") || ruleName.contains("member") ||
             ruleName.contains("property") || ruleName.contains("field")) {
    format.setForeground(theme.keywordFormat_2);
    format.setFontItalic(false);
    format.setFontWeight(QFont::Normal);
  } else if (ruleName.contains("keyword") ||
             ruleName.contains("preprocessor") ||
             ruleName.contains("directive")) {
    if (ruleName.contains("0") || ruleName.contains("primary")) {
      format.setForeground(theme.keywordFormat_0);
      format.setFontWeight(QFont::Bold);
    } else if (ruleName.contains("1") || ruleName.contains("secondary")) {
      format.setForeground(theme.keywordFormat_1);
      format.setFontWeight(QFont::Bold);
    } else if (ruleName.contains("2") || ruleName.contains("tertiary")) {
      format.setForeground(theme.keywordFormat_2);
    } else {
      format.setForeground(theme.keywordFormat_0);
      format.setFontWeight(QFont::Bold);
    }
  } else if (ruleName.contains("escape")) {
    format.setForeground(theme.escapeFormat);
  } else if (ruleName.contains("regex")) {
    format.setForeground(theme.regexFormat);
  } else if (ruleName.contains("number")) {
    format.setForeground(theme.numberFormat);
  } else if (ruleName.contains("string") || ruleName.contains("quotation")) {
    format.setForeground(theme.quotationFormat);
  } else if (ruleName.contains("comment")) {
    format.setForeground(theme.singleLineCommentFormat);
  } else if (ruleName.contains("operator")) {
    format.setForeground(theme.operatorFormat);
  } else if (ruleName.contains("constant")) {
    format.setForeground(theme.constantFormat);
  } else if (ruleName.contains("function")) {
    format.setForeground(theme.functionFormat);
    format.setFontItalic(false);
    format.setFontWeight(QFont::Normal);
  } else if (ruleName.contains("type")) {
    format.setForeground(theme.typeFormat);
    format.setFontItalic(false);
    format.setFontWeight(QFont::Normal);
  } else if (ruleName.contains("class") || ruleName.contains("scope") ||
             ruleName.contains("scoped")) {
    format.setForeground(theme.classFormat);
    format.setFontItalic(false);
    format.setFontWeight(QFont::Normal);
  }

  ensureReadable(format, theme);
  return format;
}

void PluginBasedSyntaxHighlighter::refreshTypeNames() {
  if (m_typeDefinitions.isEmpty() || !document() ||
      m_typeRevision == document()->revision())
    return;
  m_typeRevision = document()->revision();

  // Index names once per edit, including declarations outside the viewport.
  // Preserve offsets while masking literals and comments before matching names.
  QString code = document()->toPlainText();
  static const QRegularExpression literals(
      R"lp(R"(?<delimiter>[^ ()\\\t\r\n]{0,16})\([\s\S]*?\)\k<delimiter>"|r(?<hashes>#*)"[\s\S]*?"\k<hashes>|//[^\n]*|/\*[\s\S]*?(?:\*/|\z)|"(?:\\[\s\S]|[^"\\])*"|'(?:\\.|[^'\\\n])'|`[^`]*`)lp");
  static const QRegularExpression scriptLiterals(
      R"lp(//[^\n]*|/\*[\s\S]*?(?:\*/|\z)|"(?:\\[\s\S]|[^"\\])*"|'(?:\\[\s\S]|[^'\\])*'|`[^`]*`)lp");
  auto literal =
      (m_singleQuotedStrings ? scriptLiterals : literals).globalMatch(code);
  while (literal.hasNext()) {
    const auto match = literal.next();
    for (int i = match.capturedStart(); i < match.capturedEnd(); ++i)
      if (code[i] != '\n')
        code[i] = ' ';
  }
  QSet<QString> names;
  for (const auto &rule : m_typeDefinitions) {
    auto matches = rule.pattern.globalMatch(code);
    while (matches.hasNext())
      names.insert(matches.next().captured(rule.captureGroup));
  }
  if (names == m_typeNames)
    return;
  m_typeNames = names;
  // An edited declaration can affect references earlier in the document.
  ++m_generation;
  m_refreshTimer.start();
}

bool PluginBasedSyntaxHighlighter::isNewText() const {
  const QTextBlock block = currentBlock();
  if (block.previous().isValid())
    return false;
  const QTextBlock next = block.next();
  return next.isValid() ? !next.userData() : true;
}

bool PluginBasedSyntaxHighlighter::isTypeName(const QString &name) const {
  return m_typeIndex->counts.contains(name);
}

// The first pass, so that a type is known on the lines before its definition.
void PluginBasedSyntaxHighlighter::indexTypeNames() {
  int state = 0;
  SyntaxTokens tokens;
  for (QTextBlock block = document()->begin(); block.isValid();
       block = block.next()) {
    const QString text = block.text();
    tokens.clear();
    BlockData *data = dataOf(block);
    data->hash = qHash(text);
    data->stateBefore = state;
    state = m_tokenizer->tokenize(text, state, tokens);
    data->stateAfter = state;
    QStringList names;
    for (const SyntaxToken &token : std::as_const(tokens)) {
      if (token.kind == SyntaxTokenKind::TypeDefinition)
        names.append(text.mid(token.start, token.length));
    }
    data->setTypes(names, m_typeIndex);
  }
  m_typeIndexSeen = m_typeIndex->revision;
}

void PluginBasedSyntaxHighlighter::highlightBlock(const QString &text) {
  const bool format = isBlockVisible(currentBlock().blockNumber());
  BlockData *data = dataOf(currentBlock());
  if (!data->semantic.isEmpty() && data->semanticText != text) {
    // A split line keeps its data on the first part. Offer the tokens to the
    // last new line too, which holds the rest of the text.
    QTextBlock rest = currentBlock().next();
    if (rest.isValid() && !rest.userData()) {
      while (rest.next().isValid() && !rest.next().userData())
        rest = rest.next();
      BlockData *other = dataOf(rest);
      other->semantic = data->semantic;
      other->semanticText = data->semanticText;
    }
    data->followEdit(text);
  }
  const int generation = m_generation; // It may rise while highlighting.
  if (m_tokenizer)
    highlightTokens(text, format);
  else
    highlightRules(text, format);
  data->hash = qHash(text);
  data->generation = format ? generation : -1;
  if (!format || text.isEmpty())
    return;
  applySemanticTokens(text);
  applySearch(text);
}

void PluginBasedSyntaxHighlighter::highlightTokens(const QString &text,
                                                   bool format) {
  if (isNewText())
    indexTypeNames();

  BlockData *data = dataOf(currentBlock());
  const int before = qMax(0, previousBlockState());
  const size_t hash = qHash(text);
  // Also notices types that went away with deleted lines.
  const auto checkTypes = qScopeGuard([this]() {
    if (m_typeIndexSeen == m_typeIndex->revision)
      return;
    m_typeIndexSeen = m_typeIndex->revision;
    ++m_generation;
    m_refreshTimer.start();
  });
  const bool known = data->hash == hash && data->stateBefore == before &&
                     data->stateAfter >= 0;
  if (known && !format) {
    setCurrentBlockState(data->stateAfter);
    return;
  }

  SyntaxTokens tokens;
  const int state = m_tokenizer->tokenize(text, before, tokens);
  setCurrentBlockState(state);
  if (!known) {
    data->hash = hash;
    data->stateBefore = before;
    data->stateAfter = state;
    QStringList names;
    for (const SyntaxToken &token : std::as_const(tokens)) {
      if (token.kind == SyntaxTokenKind::TypeDefinition)
        names.append(text.mid(token.start, token.length));
    }
    data->setTypes(names, m_typeIndex);
  }
  if (!format)
    return;

  for (const SyntaxToken &token : std::as_const(tokens)) {
    SyntaxTokenKind kind = token.kind;
    if ((kind == SyntaxTokenKind::Identifier ||
         kind == SyntaxTokenKind::Function ||
         kind == SyntaxTokenKind::FunctionDefinition ||
         kind == SyntaxTokenKind::Namespace) &&
        isTypeName(text.mid(token.start, token.length))) {
      const int start = token.start;
      const bool member =
          start > 0 &&
          (text[start - 1] == '.' ||
           (start > 1 && text[start - 1] == '>' && text[start - 2] == '-'));
      if (!member)
        kind = SyntaxTokenKind::Type;
    }
    if (kind != SyntaxTokenKind::Identifier)
      setFormat(token.start, token.length, m_tokenFormats[int(kind)]);
  }
}

void PluginBasedSyntaxHighlighter::applySemanticTokens(const QString &text) {
  const auto *data = static_cast<BlockData *>(currentBlockUserData());
  if (!data)
    return;
  for (const SemanticToken &token : data->semantic) {
    if (token.start < 0 || token.start + token.length > text.size())
      continue;
    // Comments have their own shades. The server only adds code to them that
    // the compiler does not see.
    if (token.kind == SyntaxTokenKind::Comment &&
        QSyntaxHighlighter::format(token.start).fontItalic())
      continue;
    // Definitions stay bold.
    const bool bold =
        QSyntaxHighlighter::format(token.start).fontWeight() == QFont::Bold &&
        (token.kind == SyntaxTokenKind::Type ||
         token.kind == SyntaxTokenKind::Function);
    QTextCharFormat format = formatForToken(token.kind, m_theme);
    if (bold)
      format.setFontWeight(QFont::Bold);
    if (token.kind == SyntaxTokenKind::Identifier)
      format.setForeground(m_theme.foregroundColor);
    if (token.deprecated)
      format.setFontStrikeOut(true);
    setFormat(token.start, token.length, format);
  }
}

void PluginBasedSyntaxHighlighter::highlightRules(const QString &text,
                                                  bool shouldFormat) {
  // Later edits are indexed after a pause in typing.
  if (isNewText())
    refreshTypeNames();

  if (text.isEmpty()) {
    setCurrentBlockState(qMax(0, previousBlockState()));
    return;
  }

  QBitArray protectedCharacters(text.size());
  QBitArray stringCharacters(text.size());

  auto applyFormatRange = [&](int start, int length,
                              const QTextCharFormat &format, bool protect,
                              QBitArray *trackedCharacters = nullptr,
                              bool allowProtected = false,
                              const QBitArray *requiredMask = nullptr) {
    if (start < 0 || length <= 0) {
      return;
    }

    int clampedStart = qMax(0, start);
    int clampedEnd = qMin(clampedStart + length, text.size());
    int segmentStart = -1;

    for (int position = clampedStart; position < clampedEnd; ++position) {
      const bool isProtected = protectedCharacters.testBit(position);
      const bool inRequiredMask =
          !requiredMask || requiredMask->testBit(position);
      const bool canApply = inRequiredMask && (!isProtected || allowProtected);

      if (canApply) {
        if (segmentStart < 0) {
          segmentStart = position;
        }
        if (protect) {
          protectedCharacters.setBit(position);
        }
        if (trackedCharacters) {
          trackedCharacters->setBit(position);
        }
      } else if (segmentStart >= 0) {
        setFormat(segmentStart, position - segmentStart, format);
        segmentStart = -1;
      }
    }

    if (segmentStart >= 0) {
      setFormat(segmentStart, clampedEnd - segmentStart, format);
    }
  };

  auto applyInterpolatedStringRange = [&](int start, int length,
                                          const QTextCharFormat &format,
                                          QBitArray *trackedCharacters) {
    if (start < 0 || length <= 0) {
      return;
    }

    int end = qMin(start + length, text.size());
    int literalStart = start;
    int expressionDepth = 0;

    for (int position = start; position < end; ++position) {
      QChar character = text.at(position);

      if (character == '{') {
        if (position + 1 < end && text.at(position + 1) == '{' &&
            expressionDepth == 0) {
          ++position;
          continue;
        }

        if (expressionDepth == 0) {
          applyFormatRange(literalStart, position - literalStart + 1, format,
                           true, trackedCharacters);
          literalStart = position + 1;
        }
        ++expressionDepth;
        continue;
      }

      if (character == '}' && expressionDepth > 0) {
        --expressionDepth;
        if (expressionDepth == 0) {
          applyFormatRange(position, 1, format, true, trackedCharacters);
          literalStart = position + 1;
        }
      }
    }

    if (literalStart < end) {
      applyFormatRange(literalStart, end - literalStart, format, true,
                       trackedCharacters);
    }
  };

  auto applyRules = [&](const std::function<bool(quint8)> &predicate,
                        bool protect, QBitArray *trackedCharacters = nullptr,
                        bool allowProtected = false,
                        const QBitArray *requiredMask = nullptr) {
    for (int ruleIndex = 0; ruleIndex < m_rules.size(); ++ruleIndex) {
      const SyntaxRule &rule = m_rules.at(ruleIndex);
      const quint8 kind = m_ruleKinds.at(ruleIndex);
      if (!predicate(kind)) {
        continue;
      }

      QRegularExpressionMatchIterator matchIterator =
          rule.pattern.globalMatch(text);

      while (matchIterator.hasNext()) {
        QRegularExpressionMatch match = matchIterator.next();
        int start = match.capturedStart(rule.captureGroup);
        int length = match.capturedLength(rule.captureGroup);
        if (start < 0 || length <= 0) {
          continue;
        }
        if (protect && (kind & RuleInterpolated)) {
          applyInterpolatedStringRange(start, length, rule.format,
                                       trackedCharacters);
        } else {
          applyFormatRange(start, length, rule.format, protect,
                           (kind & RuleRaw) ? nullptr : trackedCharacters,
                           allowProtected, requiredMask);
        }
      }
    }
  };

  setCurrentBlockState(0);

  if (!m_multiLineBlocks.isEmpty()) {
    struct PendingMatch {
      int start = -2;
      int length = 0;
    };

    auto nextMatch = [&](const QRegularExpression &pattern, int captureGroup,
                         int from, PendingMatch &cached, bool requireLength) {
      if (cached.start == -1 || cached.start >= from) {
        return;
      }
      int offset = from;
      while (offset <= text.size()) {
        QRegularExpressionMatch match = pattern.match(text, offset);
        if (!match.hasMatch()) {
          break;
        }
        const int matchStart = match.capturedStart(captureGroup);
        const int matchLength = match.capturedLength(captureGroup);
        if (matchStart >= from && (!requireLength || matchLength > 0)) {
          cached.start = matchStart;
          cached.length = matchLength;
          return;
        }
        offset = qMax(match.capturedStart() + 1, match.capturedEnd());
      }
      cached.start = -1;
    };

    QVector<PendingMatch> skipMatches(m_skipRules.size());
    QVector<PendingMatch> blockStarts(m_multiLineBlocks.size());

    int activeBlock = previousBlockState() - 1;
    if (activeBlock >= m_multiLineBlocks.size()) {
      activeBlock = -1;
    }

    int position = 0;
    while (position <= text.size()) {
      int regionStart = 0;
      int searchFrom = 0;

      if (activeBlock < 0) {
        int blockStart = -1;
        int blockLength = 0;
        for (int i = 0; i < m_multiLineBlocks.size(); ++i) {
          if (m_multiLineBlocks[i].firstLineOnly &&
              currentBlock().blockNumber() > 0)
            continue;
          nextMatch(m_multiLineBlocks[i].startPattern, 0, position,
                    blockStarts[i], false);
          if (blockStarts[i].start >= 0 &&
              (blockStart < 0 || blockStarts[i].start < blockStart)) {
            blockStart = blockStarts[i].start;
            blockLength = blockStarts[i].length;
            activeBlock = i;
          }
        }
        if (blockStart < 0) {
          break;
        }

        int skipStart = -1;
        int skipEnd = -1;
        for (int i = 0; i < m_skipRules.size(); ++i) {
          const SyntaxRule &rule = m_rules.at(m_skipRules[i]);
          nextMatch(rule.pattern, rule.captureGroup, position, skipMatches[i],
                    true);
          const PendingMatch &match = skipMatches[i];
          if (match.start >= 0 && match.start < blockStart &&
              (skipStart < 0 || match.start < skipStart ||
               (match.start == skipStart &&
                match.start + match.length > skipEnd))) {
            skipStart = match.start;
            skipEnd = match.start + match.length;
          }
        }
        if (skipStart >= 0) {
          activeBlock = -1;
          position = skipEnd;
          continue;
        }

        regionStart = blockStart;
        searchFrom = blockStart + blockLength;
      }

      const MultiLineBlock &block = m_multiLineBlocks[activeBlock];
      QRegularExpressionMatch endMatch =
          block.endPattern.match(text, searchFrom);
      const int regionEnd =
          endMatch.hasMatch() ? endMatch.capturedEnd() : text.size();

      if (shouldFormat) {
        applyFormatRange(
            regionStart, regionEnd - regionStart, block.format, true,
            (classifyRuleName(block.name) & RuleString) ? &stringCharacters
                                                        : nullptr);
      }

      if (!endMatch.hasMatch()) {
        setCurrentBlockState(activeBlock + 1);
        break;
      }

      activeBlock = -1;
      position = qMax(regionEnd, regionStart + 1);
    }
  }

  if (!shouldFormat) {
    return;
  }

  applyRules([](quint8 kind) { return kind & RuleString; }, true,
             &stringCharacters);
  applyRules([](quint8 kind) { return kind & RuleEscape; }, false, nullptr,
             true, &stringCharacters);
  applyRules([](quint8 kind) { return kind & RuleComment; }, true);
  applyRules(
      [](quint8 kind) {
        return !(kind & (RuleString | RuleComment | RuleEscape));
      },
      false);

  if (!m_typeNames.isEmpty()) {
    static const QRegularExpression identifier(
        R"((?<![\w$])[A-Za-z_$][\w$]*(?![\w$]))");
    auto matches = identifier.globalMatch(text);
    while (matches.hasNext()) {
      const auto match = matches.next();
      const int start = match.capturedStart();
      if (!m_typeNames.contains(match.captured()) ||
          protectedCharacters.testBit(start))
        continue;
      // A field with the same spelling is not a reference to the type.
      const QString prefix = text.left(start).trimmed();
      if (prefix.endsWith('.') || prefix.endsWith("->"))
        continue;
      QTextCharFormat typeFormat;
      typeFormat.setForeground(m_theme.typeFormat);
      typeFormat.setFontWeight(QFont::Normal);
      applyFormatRange(start, match.capturedLength(), typeFormat, false);
    }
    // Declarations retain their stronger weight, including tuple structs.
    for (const auto &rule : m_typeDefinitions) {
      auto matches = rule.pattern.globalMatch(text);
      while (matches.hasNext()) {
        const auto match = matches.next();
        applyFormatRange(match.capturedStart(rule.captureGroup),
                         match.capturedLength(rule.captureGroup), rule.format,
                         false);
      }
    }
  }
}

void PluginBasedSyntaxHighlighter::applySearch(const QString &text) {
  if (!m_searchKeyword.isEmpty()) {
    const QRegularExpression searchPattern =
        m_searchPattern.isValid() && !m_searchPattern.pattern().isEmpty()
            ? m_searchPattern
            : QRegularExpression(QRegularExpression::escape(m_searchKeyword),
                                 QRegularExpression::CaseInsensitiveOption);
    if (!searchPattern.isValid()) {
      return;
    }
    QRegularExpressionMatchIterator matchIterator =
        searchPattern.globalMatch(text);

    while (matchIterator.hasNext()) {
      QRegularExpressionMatch match = matchIterator.next();
      setFormat(match.capturedStart(), match.capturedLength(), m_searchFormat);
    }
  }
}

bool PluginBasedSyntaxHighlighter::isBlockVisible(int blockNumber) const {
  if (m_firstVisibleBlock < 0 || m_lastVisibleBlock < 0) {
    return true;
  }

  int minBlock = m_firstVisibleBlock - VIEWPORT_BUFFER;
  int maxBlock = m_lastVisibleBlock + VIEWPORT_BUFFER;

  return (blockNumber >= minBlock && blockNumber <= maxBlock);
}
