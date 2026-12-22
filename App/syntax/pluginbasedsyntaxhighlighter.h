#ifndef PLUGINBASEDSYNTAXHIGHLIGHTER_H
#define PLUGINBASEDSYNTAXHIGHLIGHTER_H

#include "../plugins/isyntaxplugin.h"
#include "../settings/theme.h"
#include "linetokenizer.h"
#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QTimer>
#include <QVector>
#include <memory>

// What a language server says about a name. Columns are UTF-16 units.
struct SemanticToken {
  int line = 0;
  int start = 0;
  int length = 0;
  SyntaxTokenKind kind = SyntaxTokenKind::Identifier;
  bool readOnly = false;
  bool deprecated = false;
};

class PluginBasedSyntaxHighlighter : public QSyntaxHighlighter {
  Q_OBJECT

  class BlockData;

public:
  PluginBasedSyntaxHighlighter(ISyntaxPlugin *plugin, const Theme &theme,
                               const QString &searchKeyword = "",
                               QTextDocument *parent = nullptr);
  ~PluginBasedSyntaxHighlighter() override;

  void setSearchKeyword(const QString &keyword);

  void setSearchPattern(const QRegularExpression &pattern);

  QString searchKeyword() const { return m_searchKeyword; }

  void setVisibleBlockRange(int first, int last);

  // Refines the colours of names. The tokens move with later edits, so they
  // stay correct until the server sends new ones.
  void setSemanticTokens(const QVector<SemanticToken> &tokens);

  static QTextCharFormat formatForToken(SyntaxTokenKind kind,
                                        const Theme &theme);

protected:
  void highlightBlock(const QString &text) override;

private:
  static BlockData *dataOf(QTextBlock block);
  bool isBlockVisible(int blockNumber) const;
  // Highlights the visible blocks whose colours are out of date.
  void refreshVisibleBlocks();
  void invalidateFormats();
  void highlightTokens(const QString &text, bool format);
  void highlightRules(const QString &text, bool format);
  void applySemanticTokens(const QString &text);
  void applySearch(const QString &text);
  void indexTypeNames();
  // At the first line of text that no pass has seen yet.
  bool isNewText() const;
  bool isTypeName(const QString &name) const;

  void loadRulesFromPlugin(ISyntaxPlugin *plugin, const Theme &theme);

  QTextCharFormat applyThemeToFormat(const SyntaxRule &rule,
                                     const Theme &theme);

  void refreshTypeNames();

  // Set for plugins that split lines themselves.
  const ILineTokenizer *m_tokenizer = nullptr;
  QVector<QTextCharFormat> m_tokenFormats;
  // Blocks register the types that they define, and leave with them.
  struct TypeIndex {
    QHash<QString, int> counts;
    int revision = 0; // Changes when a name comes or goes.
  };
  std::shared_ptr<TypeIndex> m_typeIndex = std::make_shared<TypeIndex>();
  int m_typeIndexSeen = 0;
  // Blocks highlighted under an older generation are out of date.
  int m_generation = 0;
  QTimer m_refreshTimer;
  QTimer m_typeTimer;

  QVector<SyntaxRule> m_typeDefinitions;
  QSet<QString> m_typeNames;
  bool m_singleQuotedStrings = false;
  int m_typeRevision = -1;

  Theme m_theme;
  QString m_searchKeyword;
  QRegularExpression m_searchPattern;

  QVector<SyntaxRule> m_rules;
  QVector<quint8> m_ruleKinds;
  QVector<int> m_skipRules;

  QVector<MultiLineBlock> m_multiLineBlocks;

  QTextCharFormat m_searchFormat;

  int m_firstVisibleBlock = -1;
  int m_lastVisibleBlock = -1;

  static constexpr int VIEWPORT_BUFFER = 50;
};

#endif
