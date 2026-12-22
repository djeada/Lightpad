#include "syntax/cppsyntaxplugin.h"
#include "syntax/latexsyntaxplugin.h"
#include "syntax/pluginbasedsyntaxhighlighter.h"
#include "syntax/rustsyntaxplugin.h"
#include <QRandomGenerator>
#include <QTextBlock>
#include <QTextDocument>
#include <QtTest/QtTest>

using Kind = SyntaxTokenKind;

// `text` holds the code. Each check names a piece of it, and optionally which
// occurrence, with the kind it must have; Identifier also stands for none.
struct Check {
  const char *piece;
  Kind kind;
  int occurrence = 0;
};

class TestLineTokenizer : public QObject {
  Q_OBJECT

private slots:
  void testCpp();
  void testCppStates();
  void testRust();
  void testRustStates();
  void testLatex();
  void testLatexStates();
  void testTokensAreOrdered();
  void testSemanticTokensFollowEdits();
  void testFormatsOnlyWhatIsVisible();

private:
  static void check(const ILineTokenizer &tokenizer, const QString &text,
                    const QVector<Check> &checks, int endState = 0);
};

void TestLineTokenizer::check(const ILineTokenizer &tokenizer,
                              const QString &text, const QVector<Check> &checks,
                              int endState) {
  QVector<Kind> kinds(text.size() + 1, Kind::Identifier);
  int state = 0;
  int offset = 0;
  for (const QString &line : text.split('\n')) {
    SyntaxTokens tokens;
    state = tokenizer.tokenize(line, state, tokens);
    for (const SyntaxToken &token : tokens)
      for (int i = 0; i < token.length; ++i)
        kinds[offset + token.start + i] = token.kind;
    offset += int(line.size()) + 1;
  }
  for (const Check &check : checks) {
    const QString piece = QString::fromUtf8(check.piece);
    int at = -1;
    for (int i = 0; i <= check.occurrence; ++i)
      at = int(text.indexOf(piece, at + 1));
    QVERIFY2(at >= 0, check.piece);
    for (int i = 0; i < piece.size(); ++i)
      QVERIFY2(kinds[at + i] == check.kind,
               qPrintable(QString("'%1' in '%2' is %3, not %4")
                              .arg(piece, text)
                              .arg(int(kinds[at + i]))
                              .arg(int(check.kind))));
  }
  if (endState >= 0)
    QCOMPARE(state, endState);
}

void TestLineTokenizer::testCpp() {
  CppSyntaxPlugin cpp;
  check(cpp, "#include <vector> // why",
        {{"#include", Kind::Preprocessor},
         {"<vector>", Kind::String},
         {"// why", Kind::Comment}});
  check(cpp, "  # define MAX_SIZE 0x1F'FFu",
        {{"MAX_SIZE", Kind::Macro}, {"0x1F'FFu", Kind::Number}});
  check(cpp, "/// @param name what `x` is",
        {{"/// ", Kind::DocComment},
         {"@param", Kind::DocTag},
         {"`x`", Kind::DocTag}});
  check(cpp, "[[nodiscard]] constexpr int answer() noexcept { return 42; }",
        {{"[[nodiscard]]", Kind::Attribute},
         {"constexpr", Kind::Keyword},
         {"int", Kind::BuiltinType},
         {"answer", Kind::FunctionDefinition},
         {"return", Kind::ControlKeyword},
         {"42", Kind::Number}});
  check(cpp, "std::vector<Shape> shapes = make(kLimit, MAX, nullptr);",
        {{"std", Kind::Namespace},
         {"Shape", Kind::Type},
         {"make", Kind::Function},
         {"kLimit", Kind::Constant},
         {"MAX", Kind::Constant},
         {"nullptr", Kind::Constant}});
  check(cpp, "printf(\"%-8.2f%%\\n{}\", 1.5e-3, 'x', '\\'');",
        {{"%-8.2f", Kind::Escape},
         {"%%", Kind::String},
         {"\\n", Kind::Escape},
         {"1.5e-3", Kind::Number},
         {"'x'", Kind::String}});
  check(cpp, "struct alignas(16) Point final : public Base {",
        {{"16", Kind::Number},
         {"Point", Kind::TypeDefinition},
         {"final", Kind::Modifier},
         {"Base", Kind::Type}});
  check(cpp, "class APP_EXPORT Widget {",
        {{"APP_EXPORT", Kind::Macro}, {"Widget", Kind::TypeDefinition}});
  check(
      cpp, "template <typename T> concept Drawable = requires(T t) {",
      {{"concept", Kind::ControlKeyword}, {"Drawable", Kind::TypeDefinition}});
  check(cpp, "a.size = b->size; if (x) run();",
        {{"size", Kind::Member},
         {"size", Kind::Member, 1},
         {"run", Kind::Function}});
  check(cpp, "x = a / b; /* c */ y",
        {{"/", Kind::Operator},
         {"/* c */", Kind::Comment},
         {"y", Kind::Identifier}});
  check(cpp, "auto s = u8\"text\" + L\"wide\";",
        {{"u8\"text\"", Kind::String}, {"L\"wide\"", Kind::String}});
}

void TestLineTokenizer::testCppStates() {
  CppSyntaxPlugin cpp;
  check(cpp, "/* one\n\nreturn */ return",
        {{"return", Kind::Comment}, {"return", Kind::ControlKeyword, 1}});
  check(cpp, "/** doc\n * @return x */ int",
        {{"@return", Kind::DocTag}, {"int", Kind::BuiltinType}});
  check(cpp, "R\"x(a )\" b\nreturn )x\"; return",
        {{"return", Kind::String}, {"return", Kind::ControlKeyword, 1}});
}

void TestLineTokenizer::testRust() {
  RustSyntaxPlugin rust;
  check(rust, "pub fn longest<'a>(x: &'a str, c: char) -> &'static str {",
        {{"pub", Kind::Keyword},
         {"longest", Kind::FunctionDefinition},
         {"'a", Kind::Lifetime},
         {"'a", Kind::Lifetime, 1},
         {"str", Kind::BuiltinType},
         {"'static", Kind::Lifetime}});
  check(rust,
        "let c = 'a'; let n = '\\n'; let q = '\\''; let u = '\\u{1F600}';",
        {{"'a'", Kind::String},
         {"\\n", Kind::Escape},
         {"\\'", Kind::Escape},
         {"\\u{1F600}", Kind::Escape},
         {"let", Kind::Keyword, 3}});
  check(rust, "let r = r#\"a \"quote\" b\"#; let x = br\"raw\\\"; y",
        {{"r#\"a \"quote\" b\"#", Kind::String},
         {"br\"raw\\\"", Kind::String},
         {"let", Kind::Keyword, 1}});
  check(rust, "let v = 0xFF_u8 + 1_000.5e3f64 + 0..10 + 1.max(2);",
        {{"0xFF_u8", Kind::Number},
         {"1_000.5e3f64", Kind::Number},
         {"..", Kind::Operator},
         {"10", Kind::Number},
         {"max", Kind::Function}});
  check(rust, "#[derive(Debug)] #![allow(dead_code)]",
        {{"#[derive(Debug)]", Kind::Attribute},
         {"#![allow(dead_code)]", Kind::Attribute}});
  check(rust, "println!(\"{name:>8} {{x}} {}\", self.value);",
        {{"println!", Kind::Macro},
         {"{name:>8}", Kind::Escape},
         {"{{x}}", Kind::String},
         {"self", Kind::Modifier},
         {"value", Kind::Member}});
  check(rust, "if a != b { Some(MAX_LEN) } else { None }",
        {{"a", Kind::Identifier},
         {"Some", Kind::Constant},
         {"MAX_LEN", Kind::Constant},
         {"None", Kind::Constant}});
  check(rust, "use std::collections::HashMap;",
        {{"std", Kind::Namespace},
         {"collections", Kind::Namespace},
         {"HashMap", Kind::Type}});
  check(rust, "struct Parser<T: Clone> { inner: T }",
        {{"Parser", Kind::TypeDefinition},
         {"Clone", Kind::Type},
         {"T", Kind::Type}});
  check(rust, "let v = it.collect::<Vec<_>>().await?;",
        {{"collect", Kind::Function},
         {"Vec", Kind::Type},
         {"await", Kind::ControlKeyword}});
}

void TestLineTokenizer::testRustStates() {
  RustSyntaxPlugin rust;
  check(rust, "/* a /* b */\nfn */ fn main",
        {{"fn", Kind::Comment},
         {"fn", Kind::Keyword, 1},
         {"main", Kind::FunctionDefinition}});
  check(rust, "let s = r##\"one\nfn \"# two\n\"##; fn",
        {{"fn", Kind::String}, {"fn", Kind::Keyword, 1}});
  check(rust, "let s = \"one\ntwo {}\"; fn",
        {{"two ", Kind::String}, {"{}", Kind::Escape}, {"fn", Kind::Keyword}});
}

void TestLineTokenizer::testLatex() {
  LatexSyntaxPlugin latex;
  check(latex, "\\section{An \\emph{odd} title} text % note",
        {{"\\section", Kind::Keyword},
         {"An ", Kind::Heading},
         {" title", Kind::Heading},
         {"text", Kind::Identifier},
         {"% note", Kind::Comment}});
  check(latex, "\\url{http://a.b/50%25} 50\\% % real",
        {{"http://a.b/50%25", Kind::String},
         {"\\%", Kind::Escape},
         {"% real", Kind::Comment}});
  check(latex, "See \\ref{fig:one} and $a^2 + \\alpha$ then",
        {{"fig:one", Kind::Link},
         {"$", Kind::MathDelimiter},
         {"a", Kind::Math, 1},
         {"2", Kind::Number},
         {"\\alpha", Kind::MathCommand},
         {"then", Kind::Identifier}});
  check(latex, "\\includegraphics[width=0.8\\textwidth]{plot.pdf}",
        {{"width", Kind::Member},
         {"0.8", Kind::Number},
         {"\\textwidth", Kind::Function},
         {"plot.pdf", Kind::String}});
  check(latex, "\\textbf{strong} \\verb|a%b| x",
        {{"strong", Kind::Strong},
         {"|a%b|", Kind::String},
         {"x", Kind::Identifier, 1}});
  check(latex, "@article{knuth84,\n  title = {TeX},",
        {{"@article", Kind::Keyword},
         {"knuth84", Kind::TypeDefinition},
         {"title", Kind::Member}});
}

void TestLineTokenizer::testLatexStates() {
  LatexSyntaxPlugin latex;
  check(latex, "\\begin{align*}\n x &= 1 \\\\\n\\end{align*}\nx",
        {{"align*", Kind::Type},
         {"x", Kind::Math},
         {"&=", Kind::Operator},
         {"x", Kind::Identifier, 1}});
  check(latex, "\\begin{verbatim}\n$x % \\foo\n\\end{verbatim} y",
        {{"$x % \\foo", Kind::String},
         {"\\end", Kind::ControlKeyword},
         {"y", Kind::Identifier}});
  check(latex, "\\[\n x\n\\] y", {{"x", Kind::Math}, {"y", Kind::Identifier}});
}

void TestLineTokenizer::testTokensAreOrdered() {
  CppSyntaxPlugin cpp;
  RustSyntaxPlugin rust;
  LatexSyntaxPlugin latex;
  // Any text must end, in order and inside the line, from any state.
  const QStringList parts = {
      "\"",     "'",   "/*",     "*/", "//",
      "\\",     "{",   "}",      "r#", "R\"",
      "(",      ")",   "$",      "%",  "[[",
      "]]",     "#[",  "a",      "0x", "1.",
      " ",      "<",   "::",     "é",  "\\begin{verbatim}",
      "\\end{", "\\(", "\\verb|"};
  QRandomGenerator random(7);
  for (const ILineTokenizer *tokenizer :
       std::initializer_list<const ILineTokenizer *>{&cpp, &rust, &latex}) {
    int state = 0;
    for (int n = 0; n < 4000; ++n) {
      QString line;
      for (int i = random.bounded(12); i > 0; --i)
        line += parts[random.bounded(int(parts.size()))];
      SyntaxTokens tokens;
      state = tokenizer->tokenize(line, state, tokens);
      QVERIFY(state >= 0);
      int end = 0;
      for (const SyntaxToken &token : tokens) {
        QVERIFY2(token.start >= end && token.length > 0, qPrintable(line));
        end = token.start + token.length;
      }
      QVERIFY2(end <= line.size(), qPrintable(line));
    }
  }
}

static QColor colorAt(const QTextDocument &document, int block, int column) {
  for (const auto &range :
       document.findBlockByNumber(block).layout()->formats())
    if (column >= range.start && column < range.start + range.length)
      return range.format.foreground().color();
  return {};
}

void TestLineTokenizer::testSemanticTokensFollowEdits() {
  Theme theme;
  CppSyntaxPlugin plugin;
  QTextDocument document;
  document.documentLayout();
  PluginBasedSyntaxHighlighter highlighter(&plugin, theme, "", &document);
  document.setPlainText("call(count, other);\nplain;");
  highlighter.rehighlight();
  const QColor member = theme.keywordFormat_2;
  QVERIFY(colorAt(document, 0, 5) != member);
  highlighter.setSemanticTokens({{0, 5, 5, Kind::Member, false, false}});
  QCOMPARE(colorAt(document, 0, 5), member);

  QTextCursor cursor(&document);
  cursor.insertText("x");
  QCOMPARE(colorAt(document, 0, 6), member); // Moved with the text.
  QVERIFY(colorAt(document, 0, 5) != member);
  cursor.setPosition(0);
  cursor.insertText("first;\n");
  QCOMPARE(colorAt(document, 1, 6), member); // Moved with the line.
  cursor.setPosition(document.findBlockByNumber(1).position() + 8);
  cursor.insertText("X");
  QVERIFY(colorAt(document, 1, 6) != member); // No longer the same name.
  highlighter.setSemanticTokens({});
  QVERIFY(colorAt(document, 1, 6) != member);
}

void TestLineTokenizer::testFormatsOnlyWhatIsVisible() {
  Theme theme;
  CppSyntaxPlugin plugin;
  QTextDocument document;
  document.documentLayout();
  PluginBasedSyntaxHighlighter highlighter(&plugin, theme, "", &document);
  highlighter.setVisibleBlockRange(0, 10);
  document.setPlainText("/*\n" + QString("x\n").repeated(500) + "*/\n" +
                        QString("return;\n").repeated(500));
  highlighter.setVisibleBlockRange(0, 10);
  QCOMPARE(colorAt(document, 5, 0), theme.singleLineCommentFormat);
  QVERIFY(!colorAt(document, 900, 0).isValid());

  QSignalSpy changes(&document, &QTextDocument::contentsChanged);
  highlighter.setVisibleBlockRange(895, 905);
  QCOMPARE(colorAt(document, 900, 0), theme.keywordFormat_1);
  QCOMPARE(changes.count(), 0); // Colours are not edits.
}

QTEST_MAIN(TestLineTokenizer)
#include "test_linetokenizer.moc"
