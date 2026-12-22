#ifndef LINETOKENIZER_H
#define LINETOKENIZER_H

#include <QSet>
#include <QString>
#include <QStringView>
#include <QVector>

enum class SyntaxTokenKind : quint8 {
  Identifier, // Only a colour if the document or the server knows it.
  Keyword,
  ControlKeyword,
  Modifier, // Contextual words such as override, and self.
  BuiltinType,
  Type,
  TypeDefinition,
  Function,
  FunctionDefinition,
  Macro,
  Member,
  Namespace,
  Constant,
  Number,
  String,
  Escape, // Escapes and format placeholders inside a string.
  Comment,
  DocComment,
  DocTag,
  Preprocessor,
  Attribute,
  Lifetime,
  Parameter, // Only a language server can tell.
  Operator,
  // Markup
  Heading,
  Strong,
  Emphasis,
  Link,
  MathDelimiter,
  Math,
  MathCommand
};

struct SyntaxToken {
  int start;
  int length;
  SyntaxTokenKind kind;
};

using SyntaxTokens = QVector<SyntaxToken>;

// Splits a line in one pass. A syntax plugin that also implements this is used
// without its regular expressions, which is many times faster and can follow
// nesting. It is separate from ISyntaxPlugin so that existing plugins keep
// working.
class ILineTokenizer {
public:
  virtual ~ILineTokenizer() = default;
  // `state` is what the previous line returned, 0 at the start. Tokens are in
  // order and do not overlap.
  virtual int tokenize(const QString &line, int state,
                       SyntaxTokens &tokens) const = 0;
};

// Shared by the tokenizers.
class LineScanner {
public:
  LineScanner(const QString &line, SyntaxTokens &tokens)
      : text(line), size(int(line.size())), m_tokens(tokens) {}

  QChar at(int i) const { return i >= 0 && i < size ? text[i] : QChar(); }
  bool atEnd() const { return pos >= size; }
  bool startsWith(QLatin1String s) const {
    return QStringView(text).mid(qMin(pos, size)).startsWith(s);
  }
  static bool isWord(QChar c) { return c.isLetterOrNumber() || c == '_'; }
  static bool isWordStart(QChar c) { return c.isLetter() || c == '_'; }
  int wordEnd(int from) const {
    while (from < size && isWord(text[from]))
      ++from;
    return from;
  }
  int skipSpace(int from) const {
    while (from < size && text[from].isSpace())
      ++from;
    return from;
  }
  void add(int start, int end, SyntaxTokenKind kind) {
    if (end > start)
      m_tokens.append({start, end - start, kind});
  }
  // Text of a comment, with documentation tags such as @param set apart.
  void addComment(int start, int end, bool documentation);

  const QString &text;
  const int size;
  int pos = 0;

private:
  SyntaxTokens &m_tokens;
};

class CppTokenizer : public ILineTokenizer {
public:
  CppTokenizer(const QStringList &keywords, const QStringList &control,
               const QStringList &modifiers);
  int tokenize(const QString &line, int state,
               SyntaxTokens &tokens) const override;

private:
  QSet<QString> m_keywords;
  QSet<QString> m_control;
  QSet<QString> m_modifiers;
};

class RustTokenizer : public ILineTokenizer {
public:
  int tokenize(const QString &line, int state,
               SyntaxTokens &tokens) const override;
};

class LatexTokenizer : public ILineTokenizer {
public:
  int tokenize(const QString &line, int state,
               SyntaxTokens &tokens) const override;
};

#endif
