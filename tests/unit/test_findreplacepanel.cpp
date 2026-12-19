#include "ui/panels/findreplacesearch.h"

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class TestSearchPatterns : public QObject {
  Q_OBJECT

private slots:
  void testBasicPattern();
  void testCaseSensitivePattern();
  void testWholeWordPattern();
  void testRegexPattern();
  void testEscapeSpecialCharacters();
  void testPreserveCase();
  void testSearchResultsLineCalculation();
  void testGlobalResultsPagination();
  void testRegexReplacementReferences();
  void testRegexReplacementIsSinglePass();
  void testRegexReplacementEscapes();
  void testCollectMatchesKeepsExactLengths();
  void testProjectFilesHonorsMask();

private:
  QRegularExpression buildSearchPattern(const QString &searchWord,
                                        bool useRegex, bool wholeWords,
                                        bool matchCase) const;
  QString applyPreserveCase(const QString &replaceWord,
                            const QString &matchedText,
                            bool preserveCase) const;

  QPair<int, int> calculateLineColumn(const QString &text, int position) const;

  static constexpr int kGlobalResultsPageSize = 100;
  int globalResultsPageCount(int totalResults) const;
  int pageStart(int page) const;
  int pageEnd(int page, int totalResults) const;
};

QRegularExpression
TestSearchPatterns::buildSearchPattern(const QString &searchWord, bool useRegex,
                                       bool wholeWords, bool matchCase) const {
  QString pattern = searchWord;

  if (!useRegex) {
    pattern = QRegularExpression::escape(pattern);
  }

  if (wholeWords) {
    pattern = "\\b" + pattern + "\\b";
  }

  QRegularExpression::PatternOptions options =
      QRegularExpression::NoPatternOption;

  if (!matchCase) {
    options |= QRegularExpression::CaseInsensitiveOption;
  }

  return QRegularExpression(pattern, options);
}

QString TestSearchPatterns::applyPreserveCase(const QString &replaceWord,
                                              const QString &matchedText,
                                              bool preserveCase) const {
  if (!preserveCase || matchedText.isEmpty()) {
    return replaceWord;
  }

  QString result = replaceWord;

  bool allUpper = true;
  bool allLower = true;
  bool firstUpper = false;

  const int textLength = matchedText.length();
  for (int i = 0; i < textLength; ++i) {
    QChar c = matchedText.at(i);
    if (c.isLetter()) {
      if (c.isUpper()) {
        allLower = false;
        if (i == 0)
          firstUpper = true;
      } else {
        allUpper = false;
      }
    }
  }

  if (allUpper && !allLower) {

    return result.toUpper();
  } else if (allLower && !allUpper) {

    return result.toLower();
  } else if (firstUpper && textLength > 1) {

    result = result.toLower();
    if (!result.isEmpty()) {
      result[0] = result[0].toUpper();
    }
    return result;
  }

  return replaceWord;
}

void TestSearchPatterns::testBasicPattern() {

  QRegularExpression pattern = buildSearchPattern("hello", false, false, false);

  QString text = "Hello World hello HELLO";
  QRegularExpressionMatchIterator matches = pattern.globalMatch(text);

  int count = 0;
  while (matches.hasNext()) {
    matches.next();
    count++;
  }

  QCOMPARE(count, 3);
}

void TestSearchPatterns::testCaseSensitivePattern() {

  QRegularExpression pattern = buildSearchPattern("hello", false, false, true);

  QString text = "Hello World hello HELLO";
  QRegularExpressionMatchIterator matches = pattern.globalMatch(text);

  int count = 0;
  while (matches.hasNext()) {
    matches.next();
    count++;
  }

  QCOMPARE(count, 1);
}

void TestSearchPatterns::testWholeWordPattern() {

  QRegularExpression pattern = buildSearchPattern("test", false, true, false);

  QString text = "test testing tested test";
  QRegularExpressionMatchIterator matches = pattern.globalMatch(text);

  int count = 0;
  while (matches.hasNext()) {
    matches.next();
    count++;
  }

  QCOMPARE(count, 2);
}

void TestSearchPatterns::testRegexPattern() {

  QRegularExpression pattern = buildSearchPattern("\\d+", true, false, false);

  QString text = "abc 123 def 456 ghi";
  QRegularExpressionMatchIterator matches = pattern.globalMatch(text);

  int count = 0;
  while (matches.hasNext()) {
    matches.next();
    count++;
  }

  QCOMPARE(count, 2);
}

void TestSearchPatterns::testEscapeSpecialCharacters() {

  QRegularExpression pattern =
      buildSearchPattern("test.cpp", false, false, false);

  QString text = "test.cpp testXcpp test.cpp";
  QRegularExpressionMatchIterator matches = pattern.globalMatch(text);

  int count = 0;
  while (matches.hasNext()) {
    matches.next();
    count++;
  }

  QCOMPARE(count, 2);
}

void TestSearchPatterns::testPreserveCase() {

  QString replacement = "world";

  QCOMPARE(applyPreserveCase(replacement, "HELLO", true), "WORLD");

  QCOMPARE(applyPreserveCase(replacement, "hello", true), "world");

  QCOMPARE(applyPreserveCase(replacement, "Hello", true), "World");

  QCOMPARE(applyPreserveCase(replacement, "HELLO", false), "world");
}

QPair<int, int> TestSearchPatterns::calculateLineColumn(const QString &text,
                                                        int position) const {
  QStringList lines = text.split('\n');

  QVector<int> lineStarts;
  int pos = 0;
  for (const QString &line : lines) {
    lineStarts.append(pos);
    pos += line.length() + 1;
  }

  int lineNum = 0;
  for (int j = 0; j < lineStarts.size(); ++j) {
    if (j + 1 < lineStarts.size() && position >= lineStarts[j + 1]) {
      continue;
    }
    lineNum = j;
    break;
  }

  int columnNum = position - lineStarts[lineNum] + 1;
  return qMakePair(lineNum + 1, columnNum);
}

void TestSearchPatterns::testSearchResultsLineCalculation() {

  QString text =
      "first line\nsecond line with test\nthird line\nfourth test line";

  QRegularExpression pattern = buildSearchPattern("test", false, false, false);
  QRegularExpressionMatchIterator matches = pattern.globalMatch(text);

  QVector<QPair<int, int>> results;
  while (matches.hasNext()) {
    QRegularExpressionMatch match = matches.next();
    results.append(calculateLineColumn(text, match.capturedStart()));
  }

  QCOMPARE(results.size(), 2);

  QCOMPARE(results[0].first, 2);
  QCOMPARE(results[0].second, 18);

  QCOMPARE(results[1].first, 4);
  QCOMPARE(results[1].second, 8);
}

int TestSearchPatterns::globalResultsPageCount(int totalResults) const {
  if (totalResults <= 0) {
    return 0;
  }
  return (totalResults + kGlobalResultsPageSize - 1) / kGlobalResultsPageSize;
}

int TestSearchPatterns::pageStart(int page) const {
  return page * kGlobalResultsPageSize;
}

int TestSearchPatterns::pageEnd(int page, int totalResults) const {
  return qMin((page + 1) * kGlobalResultsPageSize, totalResults);
}

void TestSearchPatterns::testGlobalResultsPagination() {

  QCOMPARE(globalResultsPageCount(0), 0);

  QCOMPARE(globalResultsPageCount(50), 1);

  QCOMPARE(globalResultsPageCount(100), 1);

  QCOMPARE(globalResultsPageCount(101), 2);

  QCOMPARE(globalResultsPageCount(300), 3);

  QCOMPARE(globalResultsPageCount(250), 3);

  QCOMPARE(pageStart(0), 0);
  QCOMPARE(pageEnd(0, 250), 100);

  QCOMPARE(pageStart(1), 100);
  QCOMPARE(pageEnd(1, 250), 200);

  QCOMPARE(pageStart(2), 200);
  QCOMPARE(pageEnd(2, 250), 250);

  QCOMPARE(pageStart(1), 100);
  QCOMPARE(pageEnd(1, 101), 101);

  QCOMPARE(150 / kGlobalResultsPageSize, 1);

  QCOMPARE(150 - pageStart(1), 50);

  QCOMPARE(0 / kGlobalResultsPageSize, 0);

  QCOMPARE(99 / kGlobalResultsPageSize, 0);

  QCOMPARE(100 / kGlobalResultsPageSize, 1);
}

void TestSearchPatterns::testRegexReplacementReferences() {
  const QRegularExpression pattern("(a)(b)");
  const QRegularExpressionMatch match = pattern.match("xaby");
  QVERIFY(match.hasMatch());

  QCOMPARE(FindReplaceSearch::expandRegexReplacement("\\2\\1", match),
           QString("ba"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("$2$1", match),
           QString("ba"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("${1}0", match),
           QString("a0"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("<$0>", match),
           QString("<ab>"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("<\\0>", match),
           QString("<ab>"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("$10", match),
           QString("a0"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("$5", match),
           QString("$5"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("${7}", match),
           QString("${7}"));
}

void TestSearchPatterns::testRegexReplacementIsSinglePass() {
  const QRegularExpression pattern("\\[(.*)\\]");
  const QRegularExpressionMatch dollar = pattern.match("[$1 \\1]");
  QVERIFY(dollar.hasMatch());
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("<$1>", dollar),
           QString("<$1 \\1>"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("<\\1>", dollar),
           QString("<$1 \\1>"));
}

void TestSearchPatterns::testRegexReplacementEscapes() {
  const QRegularExpression pattern("(x)");
  const QRegularExpressionMatch match = pattern.match("x");
  QVERIFY(match.hasMatch());

  QCOMPARE(FindReplaceSearch::expandRegexReplacement("\\\\1", match),
           QString("\\1"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("$$1", match),
           QString("$1"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("a\\nb", match),
           QString("a\\nb"));
  QCOMPARE(FindReplaceSearch::expandRegexReplacement("cost $", match),
           QString("cost $"));
}

void TestSearchPatterns::testCollectMatchesKeepsExactLengths() {
  const QVector<GlobalSearchResult> digits =
      FindReplaceSearch::collectMatchesInContent("f", "ab 12345\n7",
                                                 QRegularExpression("\\d+"));
  QCOMPARE(digits.size(), 2);
  QCOMPARE(digits[0].matchStart, 3);
  QCOMPARE(digits[0].matchLength, 5);
  QCOMPARE(digits[1].lineNumber, 2);
  QCOMPARE(digits[1].matchLength, 1);

  const QVector<GlobalSearchResult> anchors =
      FindReplaceSearch::collectMatchesInContent("f", "abc",
                                                 QRegularExpression("^"));
  QCOMPARE(anchors.size(), 1);
  QCOMPARE(anchors[0].matchStart, 0);
  QCOMPARE(anchors[0].matchLength, 0);
}

void TestSearchPatterns::testProjectFilesHonorsMask() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QVERIFY(QDir(dir.path()).mkpath("src/sub"));
  for (const QString &name :
       {QString("src/a.cpp"), QString("src/sub/b.py"), QString("src/c.bin")}) {
    QFile file(dir.filePath(name));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("x");
  }

  QStringList all = FindReplaceSearch::projectFiles(dir.path(), QString());
  all.sort();
  QCOMPARE(all, QStringList(
                    {dir.filePath("src/a.cpp"), dir.filePath("src/sub/b.py")}));

  const QStringList masked =
      FindReplaceSearch::projectFiles(dir.path(), " *.py ");
  QCOMPARE(masked, QStringList({dir.filePath("src/sub/b.py")}));

  QVERIFY(FindReplaceSearch::projectFiles(QString(), QString()).isEmpty());
}

QTEST_MAIN(TestSearchPatterns)
#include "test_findreplacepanel.moc"
