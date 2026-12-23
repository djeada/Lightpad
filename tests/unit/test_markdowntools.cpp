#include "markdown/markdowntools.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>

class TestMarkdownTools : public QObject {
  Q_OBJECT

private slots:
  void testTabs();
  void testLinkAttributesHoldNoHtml();
  void testLongImageAddresses();
  void testToHtmlDeepNesting();
  void testToHtmlBlocks_data();
  void testToHtmlBlocks();
  void testToHtmlLinkTargets();
  void testInlineLinksAreSanitized();
  void testInlineImageInsideLink();
  void testExtractHeadings();
  void testExtractHeadingsIgnoresFencedBlocks();
  void testGenerateAnchor();
  void testGenerateToc();
  void testInsertOrUpdateToc();
  void testUpdateExistingToc();
  void testToggleCheckbox();
  void testCountTasks();
  void testFormatTable();
  void testNormalizeListNumbering();
  void testLintDuplicateHeadings();
  void testLintInconsistentHeadingLevels();
  void testLintMissingAltText();
  void testLintTrailingSpaces();
  void testLintBrokenLocalLinks();
  void testToHtmlHeadings();
  void testToHtmlInlineFormatting();
  void testToHtmlCodeBlocks();
  void testToHtmlLists();
  void testToHtmlTables();
  void testToHtmlCheckboxes();
  void testToHtmlBlockquotes();
  void testToHtmlWithBasePath();

  void testWrapParagraph();
  void testWrapParagraphPreservesStructure();
  void testNormalizeHeadingSpacing();
  void testNormalizeBulletIndentation();
  void testFormatCodeFences();

  void testExtractLinks();
  void testExtractLinksIgnoresImages();
  void testExtractImages();
  void testExtractFootnotes();
  void testExtractFootnotesOrphanRef();
  void testParseFrontmatter();
  void testParseFrontmatterMissing();
  void testGenerateDocumentOutline();

  void testWordCount();
  void testWordCountIgnoresCodeBlocks();
  void testReadingTimeMinutes();

  void testLintBrokenImagePaths();
  void testLintMalformedLists();
  void testLintOverlongLines();
  void testLintOverlongLinesSkipsExceptions();
};

void TestMarkdownTools::testExtractHeadings() {
  QString md = "# Title\n\nSome text\n\n## Section 1\n\nMore "
               "text\n\n### Subsection\n\n#### Deep";
  QList<MarkdownHeading> headings = MarkdownTools::extractHeadings(md);

  QCOMPARE(headings.size(), 4);
  QCOMPARE(headings[0].level, 1);
  QCOMPARE(headings[0].text, "Title");
  QCOMPARE(headings[0].lineNumber, 0);
  QCOMPARE(headings[1].level, 2);
  QCOMPARE(headings[1].text, "Section 1");
  QCOMPARE(headings[2].level, 3);
  QCOMPARE(headings[2].text, "Subsection");
  QCOMPARE(headings[3].level, 4);
  QCOMPARE(headings[3].text, "Deep");
}

void TestMarkdownTools::testExtractHeadingsIgnoresFencedBlocks() {
  QString md = "# Real Heading\n\n```\n# Not A Heading\n```\n\n## Another Real";
  QList<MarkdownHeading> headings = MarkdownTools::extractHeadings(md);

  QCOMPARE(headings.size(), 2);
  QCOMPARE(headings[0].text, "Real Heading");
  QCOMPARE(headings[1].text, "Another Real");
}

void TestMarkdownTools::testGenerateAnchor() {
  QCOMPARE(MarkdownTools::generateAnchor("Hello World"),
           QString("hello-world"));
  QCOMPARE(MarkdownTools::generateAnchor("Section 1.2"), QString("section-12"));
  QCOMPARE(MarkdownTools::generateAnchor("C++ Guide"), QString("c-guide"));
  QCOMPARE(MarkdownTools::generateAnchor("simple"), QString("simple"));
}

void TestMarkdownTools::testGenerateToc() {
  QString md = "# Title\n\n## Section A\n\n## Section B\n\n### Sub B1";
  QString toc = MarkdownTools::generateToc(md, 3);

  QVERIFY(toc.contains("- [Title](#title)"));
  QVERIFY(toc.contains("  - [Section A](#section-a)"));
  QVERIFY(toc.contains("  - [Section B](#section-b)"));
  QVERIFY(toc.contains("    - [Sub B1](#sub-b1)"));
}

void TestMarkdownTools::testInsertOrUpdateToc() {
  QString md = "# Title\n\n## Section A\n\n## Section B";
  QString result = MarkdownTools::insertOrUpdateToc(md);

  QVERIFY(result.contains("<!-- TOC -->"));
  QVERIFY(result.contains("<!-- /TOC -->"));
  QVERIFY(result.contains("[Title]"));
  QVERIFY(result.contains("[Section A]"));
}

void TestMarkdownTools::testUpdateExistingToc() {
  QString md = "<!-- TOC -->\n\nOld content\n\n<!-- /TOC -->\n\n# Title\n\n## "
               "New Section";
  QString result = MarkdownTools::insertOrUpdateToc(md);

  QVERIFY(!result.contains("Old content"));
  QVERIFY(result.contains("[Title]"));
  QVERIFY(result.contains("[New Section]"));
}

void TestMarkdownTools::testToggleCheckbox() {
  QCOMPARE(MarkdownTools::toggleCheckbox("- [ ] Task"), QString("- [x] Task"));
  QCOMPARE(MarkdownTools::toggleCheckbox("- [x] Done"), QString("- [ ] Done"));
  QCOMPARE(MarkdownTools::toggleCheckbox("- [X] Also done"),
           QString("- [ ] Also done"));
  QCOMPARE(MarkdownTools::toggleCheckbox("Not a checkbox"),
           QString("Not a checkbox"));
  QCOMPARE(MarkdownTools::toggleCheckbox("  * [ ] Indented"),
           QString("  * [x] Indented"));
}

void TestMarkdownTools::testCountTasks() {
  QString md = "- [ ] Task 1\n- [x] Task 2\n- [ ] Task 3\n- [X] Task 4";
  int completed = 0;
  int total = MarkdownTools::countTasks(md, &completed);
  QCOMPARE(total, 4);
  QCOMPARE(completed, 2);
}

void TestMarkdownTools::testFormatTable() {
  QString table = "| a | bb |\n| --- | --- |\n| ccc | d |";
  QString formatted = MarkdownTools::formatTable(table);

  QVERIFY(formatted.contains("| a   |"));
  QVERIFY(formatted.contains("| ccc |"));

  QStringList lines = formatted.split('\n');
  QCOMPARE(lines.size(), 3);
  for (const QString &line : lines) {
    QVERIFY(line.startsWith('|'));
    QVERIFY(line.endsWith('|'));
  }
}

void TestMarkdownTools::testNormalizeListNumbering() {
  QString md = "3. First\n7. Second\n2. Third";
  QString result = MarkdownTools::normalizeListNumbering(md);

  QVERIFY(result.startsWith("1. First"));
  QVERIFY(result.contains("2. Second"));
  QVERIFY(result.contains("3. Third"));
}

void TestMarkdownTools::testLintDuplicateHeadings() {
  QString md = "# Title\n\n## Section\n\n## Section";
  QList<LspDiagnostic> diags = MarkdownTools::lint(md);

  bool foundDuplicate = false;
  for (const LspDiagnostic &d : diags) {
    if (d.code == "MD024") {
      foundDuplicate = true;
      QCOMPARE(d.severity, LspDiagnosticSeverity::Warning);
      QVERIFY(d.message.contains("Duplicate heading"));
      break;
    }
  }
  QVERIFY(foundDuplicate);
}

void TestMarkdownTools::testLintInconsistentHeadingLevels() {
  QString md = "# Title\n\n### Skipped Level";
  QList<LspDiagnostic> diags = MarkdownTools::lint(md);

  bool foundSkipped = false;
  for (const LspDiagnostic &d : diags) {
    if (d.code == "MD001") {
      foundSkipped = true;
      QCOMPARE(d.severity, LspDiagnosticSeverity::Warning);
      QVERIFY(d.message.contains("Heading level skipped"));
      break;
    }
  }
  QVERIFY(foundSkipped);
}

void TestMarkdownTools::testLintMissingAltText() {
  QString md = "![](image.png)\n\n![good alt](other.png)";
  QList<LspDiagnostic> diags = MarkdownTools::lint(md);

  bool foundMissingAlt = false;
  for (const LspDiagnostic &d : diags) {
    if (d.code == "MD045") {
      foundMissingAlt = true;
      QVERIFY(d.message.contains("no alt text"));
      break;
    }
  }
  QVERIFY(foundMissingAlt);
}

void TestMarkdownTools::testLintTrailingSpaces() {
  QString md =
      "Line with trailing spaces   \nClean line\nAnother dirty line   ";
  QList<LspDiagnostic> diags = MarkdownTools::lint(md);

  int trailingCount = 0;
  for (const LspDiagnostic &d : diags) {
    if (d.code == "MD009")
      ++trailingCount;
  }
  QVERIFY(trailingCount >= 1);
}

void TestMarkdownTools::testLintBrokenLocalLinks() {
  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());

  QString mdPath = tempDir.path() + "/test.md";
  QFile mdFile(mdPath);
  QVERIFY(mdFile.open(QIODevice::WriteOnly));
  mdFile.write("[exists](test.md)\n[broken](nonexistent.md)");
  mdFile.close();

  QFile content(mdPath);
  QVERIFY(content.open(QIODevice::ReadOnly));
  QString text = content.readAll();
  content.close();

  QList<LspDiagnostic> diags = MarkdownTools::lint(text, mdPath);

  bool foundBroken = false;
  for (const LspDiagnostic &d : diags) {
    if (d.code == "MD042") {
      foundBroken = true;
      QVERIFY(d.message.contains("nonexistent.md"));
      break;
    }
  }
  QVERIFY(foundBroken);
}

void TestMarkdownTools::testToHtmlHeadings() {
  QString md = "# Title\n\n## Section";
  QString html = MarkdownTools::toHtml(md);

  QVERIFY(html.contains("<h1"));
  QVERIFY(html.contains("Title"));
  QVERIFY(html.contains("<h2"));
  QVERIFY(html.contains("Section"));
}

void TestMarkdownTools::testToHtmlInlineFormatting() {
  QString md = "Some **bold** and *italic* and `code` text";
  QString html = MarkdownTools::toHtml(md);

  QVERIFY(html.contains("<strong>bold</strong>"));
  QVERIFY(html.contains("<em>italic</em>"));
  QVERIFY(html.contains("<code>code</code>"));
}

void TestMarkdownTools::testToHtmlCodeBlocks() {
  QString md = "```cpp\nint main() {}\n```";
  QString html = MarkdownTools::toHtml(md);

  QVERIFY(html.contains("<pre>"));
  QVERIFY(html.contains("<code"));
  QVERIFY(html.contains("language-cpp"));
  QVERIFY(html.contains("int main()"));
}

void TestMarkdownTools::testToHtmlLists() {
  QString md = "- Item 1\n- Item 2\n- Item 3";
  QString html = MarkdownTools::toHtml(md);

  QVERIFY(html.contains("<ul>"));
  QVERIFY(html.contains("<li>"));
  QVERIFY(html.contains("Item 1"));
}

void TestMarkdownTools::testToHtmlTables() {
  QString md = "| H1 | H2 |\n| --- | --- |\n| A | B |";
  QString html = MarkdownTools::toHtml(md);

  QVERIFY(html.contains("<table>"));
  QVERIFY(html.contains("<th>"));
  QVERIFY(html.contains("<td>"));
  QVERIFY(html.contains("H1"));
  QVERIFY(html.contains("A"));
}

void TestMarkdownTools::testToHtmlCheckboxes() {
  QString md = "- [ ] Unchecked\n- [x] Checked";
  QString html = MarkdownTools::toHtml(md);

  QVERIFY(html.contains("task-list-item"));
  QVERIFY(html.contains("type=\"checkbox\""));
  QVERIFY(html.contains("checked"));
  QVERIFY(html.contains("Unchecked"));
}

void TestMarkdownTools::testToHtmlBlockquotes() {
  QString md = "> This is a quote";
  QString html = MarkdownTools::toHtml(md);

  QVERIFY(html.contains("<blockquote>"));
  QVERIFY(html.contains("This is a quote"));
}

void TestMarkdownTools::testToHtmlWithBasePath() {
  QString md = "![img](pic.png)";
  QString html = MarkdownTools::toHtml(md, "/tmp/docs");

  QVERIFY(html.contains("file:///tmp/docs"));
}

void TestMarkdownTools::testWrapParagraph() {
  QString md = "This is a very long paragraph that should be wrapped at a "
               "reasonable width to improve readability.";
  QString result = MarkdownTools::wrapParagraph(md, 40);

  QStringList lines = result.split('\n');
  QVERIFY(lines.size() > 1);
  for (const QString &line : lines) {
    QVERIFY(line.length() <= 40 || !line.contains(' '));
  }
}

void TestMarkdownTools::testWrapParagraphPreservesStructure() {
  QString md = "# Heading\n\n- List item\n\n```\ncode block\n```\n\n> "
               "blockquote\n\nShort line";
  QString result = MarkdownTools::wrapParagraph(md, 40);

  QVERIFY(result.contains("# Heading"));
  QVERIFY(result.contains("- List item"));
  QVERIFY(result.contains("```\ncode block\n```"));
  QVERIFY(result.contains("> blockquote"));
}

void TestMarkdownTools::testNormalizeHeadingSpacing() {
  QString md = "# Title\nSome text\n## Section\n\n\n\nMore text";
  QString result = MarkdownTools::normalizeHeadingSpacing(md);

  QVERIFY(result.contains("# Title\n\nSome text"));
  QVERIFY(result.contains("## Section\n\n"));
}

void TestMarkdownTools::testNormalizeBulletIndentation() {
  QString md = "- Item 1\n   * Nested\n      + Deep nested";
  QString result = MarkdownTools::normalizeBulletIndentation(md);

  QVERIFY(result.contains("- Item 1"));
  QVERIFY(result.contains("  - Nested"));
  QVERIFY(result.contains("    - Deep nested"));
}

void TestMarkdownTools::testFormatCodeFences() {
  QString md = "````python\nprint('hello')\n````";
  QString result = MarkdownTools::formatCodeFences(md);

  QVERIFY(result.contains("```python"));
  QVERIFY(result.contains("print('hello')"));
  QVERIFY(result.endsWith("```"));
}

void TestMarkdownTools::testExtractLinks() {
  QString md = "Check [Google](https://google.com) and [local](file.md).\n\n"
               "![image](pic.png)";
  QList<MarkdownLink> links = MarkdownTools::extractLinks(md);

  QCOMPARE(links.size(), 2);
  QCOMPARE(links[0].text, QString("Google"));
  QCOMPARE(links[0].target, QString("https://google.com"));
  QCOMPARE(links[0].lineNumber, 0);
  QVERIFY(!links[0].isImage);
  QCOMPARE(links[1].text, QString("local"));
  QCOMPARE(links[1].target, QString("file.md"));
}

void TestMarkdownTools::testExtractLinksIgnoresImages() {
  QString md = "![alt](image.png)\n[real link](page.md)";
  QList<MarkdownLink> links = MarkdownTools::extractLinks(md);

  QCOMPARE(links.size(), 1);
  QCOMPARE(links[0].text, QString("real link"));
}

void TestMarkdownTools::testExtractImages() {
  QString md = "![Screenshot](./images/screen.png)\n![Logo](logo.svg)\n[not "
               "image](link.md)";
  QList<MarkdownLink> images = MarkdownTools::extractImages(md);

  QCOMPARE(images.size(), 2);
  QCOMPARE(images[0].text, QString("Screenshot"));
  QCOMPARE(images[0].target, QString("./images/screen.png"));
  QVERIFY(images[0].isImage);
  QCOMPARE(images[1].text, QString("Logo"));
  QCOMPARE(images[1].target, QString("logo.svg"));
}

void TestMarkdownTools::testExtractFootnotes() {
  QString md =
      "Some text[^1] and more[^note].\n\n[^1]: First footnote\n[^note]: "
      "A longer footnote";
  QList<MarkdownFootnote> footnotes = MarkdownTools::extractFootnotes(md);

  QCOMPARE(footnotes.size(), 2);

  bool found1 = false, foundNote = false;
  for (const MarkdownFootnote &fn : footnotes) {
    if (fn.label == "1") {
      found1 = true;
      QCOMPARE(fn.text, QString("First footnote"));
      QVERIFY(fn.definitionLine >= 0);
      QVERIFY(!fn.referenceLines.isEmpty());
    }
    if (fn.label == "note") {
      foundNote = true;
      QCOMPARE(fn.text, QString("A longer footnote"));
    }
  }
  QVERIFY(found1);
  QVERIFY(foundNote);
}

void TestMarkdownTools::testExtractFootnotesOrphanRef() {
  QString md = "Text with[^orphan] reference but no definition.";
  QList<MarkdownFootnote> footnotes = MarkdownTools::extractFootnotes(md);

  QCOMPARE(footnotes.size(), 1);
  QCOMPARE(footnotes[0].label, QString("orphan"));
  QCOMPARE(footnotes[0].definitionLine, -1);
}

void TestMarkdownTools::testParseFrontmatter() {
  QString md = "---\ntitle: My Document\ndate: 2024-01-15\ntags: [a, "
               "b]\n---\n\n# Content";
  MarkdownFrontmatter fm = MarkdownTools::parseFrontmatter(md);

  QCOMPARE(fm.startLine, 0);
  QCOMPARE(fm.endLine, 4);
  QVERIFY(fm.fields.contains("title"));
  QCOMPARE(fm.fields["title"], QString("My Document"));
  QVERIFY(fm.fields.contains("date"));
  QCOMPARE(fm.fields["date"], QString("2024-01-15"));
  QVERIFY(!fm.rawContent.isEmpty());
}

void TestMarkdownTools::testParseFrontmatterMissing() {
  QString md = "# Just a heading\n\nSome content";
  MarkdownFrontmatter fm = MarkdownTools::parseFrontmatter(md);

  QCOMPARE(fm.startLine, -1);
  QCOMPARE(fm.endLine, -1);
  QVERIFY(fm.fields.isEmpty());
}

void TestMarkdownTools::testGenerateDocumentOutline() {
  QString md = "# Root\n\n## Child 1\n\n### Grandchild\n\n## Child 2";
  QList<MarkdownOutlineEntry> outline =
      MarkdownTools::generateDocumentOutline(md);

  QCOMPARE(outline.size(), 1);
  QCOMPARE(outline[0].text, QString("Root"));
  QCOMPARE(outline[0].children.size(), 2);
  QCOMPARE(outline[0].children[0].text, QString("Child 1"));
  QCOMPARE(outline[0].children[0].children.size(), 1);
  QCOMPARE(outline[0].children[0].children[0].text, QString("Grandchild"));
  QCOMPARE(outline[0].children[1].text, QString("Child 2"));
}

void TestMarkdownTools::testWordCount() {
  QString md = "# Title\n\nThis is a paragraph with seven words here.";
  int count = MarkdownTools::wordCount(md);

  QCOMPARE(count, 9);
}

void TestMarkdownTools::testWordCountIgnoresCodeBlocks() {
  QString md = "One two three\n\n```\nnot counted words here\n```\n\nFour five";
  int count = MarkdownTools::wordCount(md);

  QCOMPARE(count, 5);
}

void TestMarkdownTools::testReadingTimeMinutes() {

  QString md;
  for (int i = 0; i < 200; ++i) {
    md += "word ";
  }
  int time = MarkdownTools::readingTimeMinutes(md, 200);
  QCOMPARE(time, 1);

  int shortTime = MarkdownTools::readingTimeMinutes("Hello world", 200);
  QCOMPARE(shortTime, 1);
}

void TestMarkdownTools::testLintBrokenImagePaths() {
  QTemporaryDir tempDir;
  QVERIFY(tempDir.isValid());

  QString imgPath = tempDir.path() + "/real.png";
  QFile img(imgPath);
  QVERIFY(img.open(QIODevice::WriteOnly));
  img.write("PNG");
  img.close();

  QString mdPath = tempDir.path() + "/test.md";
  QString text = "![exists](real.png)\n![broken](nonexistent.png)";

  QList<LspDiagnostic> diags = MarkdownTools::lint(text, mdPath);

  bool foundBrokenImage = false;
  for (const LspDiagnostic &d : diags) {
    if (d.code == "MD041") {
      foundBrokenImage = true;
      QVERIFY(d.message.contains("nonexistent.png"));
      QCOMPARE(d.severity, LspDiagnosticSeverity::Warning);
      break;
    }
  }
  QVERIFY(foundBrokenImage);
}

void TestMarkdownTools::testLintMalformedLists() {
  QString md = "Some text\n- List without blank line before";
  QList<LspDiagnostic> diags = MarkdownTools::lint(md);

  bool foundMalformed = false;
  for (const LspDiagnostic &d : diags) {
    if (d.code == "MD032") {
      foundMalformed = true;
      QVERIFY(d.message.contains("blank lines"));
      break;
    }
  }
  QVERIFY(foundMalformed);
}

void TestMarkdownTools::testLintOverlongLines() {
  QString longLine(150, 'x');
  QString md = "Short line\n\n" + longLine;
  QList<LspDiagnostic> diags = MarkdownTools::lint(md);

  bool foundOverlong = false;
  for (const LspDiagnostic &d : diags) {
    if (d.code == "MD013") {
      foundOverlong = true;
      QVERIFY(d.message.contains("exceeds"));
      QCOMPARE(d.severity, LspDiagnosticSeverity::Hint);
      break;
    }
  }
  QVERIFY(foundOverlong);
}

void TestMarkdownTools::testLintOverlongLinesSkipsExceptions() {

  QString longHeading = "# " + QString(150, 'H');
  QString longTable = "| " + QString(150, 'T') + " |";
  QString longLink = "[text](" + QString(150, 'u') + ")";
  QString md = longHeading + "\n\n" + longTable + "\n\n" + longLink;
  QList<LspDiagnostic> diags = MarkdownTools::lint(md);

  for (const LspDiagnostic &d : diags) {
    QVERIFY(d.code != "MD013");
  }
}

void TestMarkdownTools::testInlineLinksAreSanitized() {
  const QString js =
      MarkdownTools::processInlineFormatting("[click](javascript:alert(1))");
  QVERIFY(js.contains("href=\"#\""));
  QVERIFY(!js.contains("javascript"));

  const QString spaced =
      MarkdownTools::processInlineFormatting("[x]( JaVa\tScRiPt:alert(1))");
  QVERIFY(!spaced.contains("alert"));

  const QString breakout = MarkdownTools::processInlineFormatting(
      "![x\" onerror=\"alert(1)](a.png) [y](b\" onmouseover=\"z)");
  QVERIFY(!breakout.contains("onerror=\""));
  QVERIFY(!breakout.contains("onmouseover=\""));
  QVERIFY(breakout.contains("&quot;"));

  const QString nested = MarkdownTools::processInlineFormatting(
      "![a](x.png)](javascript:alert(1))");
  QVERIFY(!nested.contains("href=\"javascript"));

  const QString code =
      MarkdownTools::processInlineFormatting("`[a](javascript:b)`");
  QCOMPARE(code, QString("<code>[a](javascript:b)</code>"));

  const QString ok = MarkdownTools::processInlineFormatting(
      "[a](https://example.com/?a=1&b=2) [m](mailto:x@y.z) [r](docs/x.md) "
      "[h](#top)");
  QVERIFY(ok.contains("href=\"https://example.com/?a=1&amp;b=2\""));
  QVERIFY(ok.contains("href=\"mailto:x@y.z\""));
  QVERIFY(ok.contains("href=\"docs/x.md\""));
  QVERIFY(ok.contains("href=\"#top\""));
}

void TestMarkdownTools::testInlineImageInsideLink() {
  const QString html = MarkdownTools::processInlineFormatting(
      "[![badge](https://img.example/b.svg)](https://example.com) **bold**");
  QCOMPARE(html,
           QString("<a href=\"https://example.com\"><img "
                   "src=\"https://img.example/b.svg\" alt=\"badge\" "
                   "style=\"max-width:100%;\"></a> <strong>bold</strong>"));
}

void TestMarkdownTools::testToHtmlBlocks_data() {
  QTest::addColumn<QString>("markdown");
  QTest::addColumn<QString>("body");
  QTest::newRow("lines of a paragraph")
      << "one\ntwo\n\nthree" << "<p>one two</p>\n<p>three</p>\n";
  QTest::newRow("line breaks")
      << "one  \ntwo\\\nthree" << "<p>one<br>\ntwo<br>\nthree</p>\n";
  QTest::newRow("nested list")
      << "- a\n  - b\n    - c\n- d"
      << "<ul>\n<li>a\n<ul>\n<li>b\n<ul>\n<li>c</li>\n</ul></li>\n</ul></li>\n"
         "<li>d</li>\n</ul>\n";
  QTest::newRow("numbers go on after code")
      << "3. a\n\n   ```sh\n   ls\n   ```\n4. b"
      << "<ol start=\"3\">\n<li><p>a</p>\n<pre><code class=\"language-sh\">ls\n"
         "</code></pre></li>\n<li><p>b</p></li>\n</ol>\n";
  QTest::newRow("list item over two lines")
      << "- one\n  two\n- three"
      << "<ul>\n<li>one two</li>\n<li>three</li>\n</ul>\n";
  QTest::newRow("dash in a paragraph")
      << "In\n2024. it was\nwarm" << "<p>In 2024. it was warm</p>\n";
  QTest::newRow("underlined headings")
      << "Title\n=====\nPart\n---"
      << "<h1 id=\"title\">Title</h1>\n<h2 id=\"part\">Part</h2>\n";
  QTest::newRow("rule") << "a\n\n* * *\nb" << "<p>a</p>\n<hr>\n<p>b</p>\n";
  QTest::newRow("indented code")
      << "text\n\n    if (a < b)\n\n      c;\n\nend"
      << "<p>text</p>\n<pre><code>if (a &lt; b)\n\n  c;\n</code></pre>\n"
         "<p>end</p>\n";
  QTest::newRow("open fence")
      << "```\n# x" << "<pre><code># x\n</code></pre>\n";
  QTest::newRow("fence inside a longer fence")
      << "````\n```\n````\nx" << "<pre><code>```\n</code></pre>\n<p>x</p>\n";
  QTest::newRow("quote with a list")
      << "> - a\n> - b\n\nc"
      << "<blockquote>\n<ul>\n<li>a</li>\n<li>b</li>\n</ul>\n</blockquote>\n"
         "<p>c</p>\n";
  QTest::newRow("table") << "a | b\n:-: | --:\n1 \\| 2 | 3\n4"
                         << "<table>\n<thead><tr>"
                            "<th style=\"text-align:center\">a</th>"
                            "<th style=\"text-align:right\">b</th></tr>"
                            "</thead><tbody>\n<tr>"
                            "<td style=\"text-align:center\">1 | 2</td>"
                            "<td style=\"text-align:right\">3</td></tr>\n<tr>"
                            "<td style=\"text-align:center\">4</td>"
                            "<td style=\"text-align:right\"></td></tr>\n"
                            "</tbody></table>\n";
  QTest::newRow("header and comment")
      << "---\ntitle: x\n---\n<!-- a\nb -->\ntext" << "<p>text</p>\n";
  QTest::newRow("same heading twice")
      << "# A\n# A" << "<h1 id=\"a\">A</h1>\n<h1 id=\"a-1\">A</h1>\n";
  QTest::newRow("windows line ends") << "a\r\n\r\nb" << "<p>a</p>\n<p>b</p>\n";
  QTest::newRow("nothing") << "" << "";
  QTest::newRow("empty items")
      << "-\n- a" << "<ul>\n<li></li>\n<li>a</li>\n</ul>\n";
}

void TestMarkdownTools::testToHtmlBlocks() {
  QFETCH(QString, markdown);
  QFETCH(QString, body);
  const QString html = MarkdownTools::toHtml(markdown);
  const qsizetype start = html.indexOf("<body>\n") + 7;
  QCOMPARE(html.mid(start, html.indexOf("</body>") - start), body);
}

void TestMarkdownTools::testToHtmlLinkTargets() {
  const auto shown = [](const QString &text) {
    return MarkdownTools::processInlineFormatting(text);
  };
  QCOMPARE(shown("[x](https://a.org/b_(c) \"A title\")."),
           QString("<a href=\"https://a.org/b_(c)\" title=\"A title\">x</a>."));
  QCOMPARE(shown("[x](<my file.md>) (y)"),
           QString("<a href=\"my file.md\">x</a> (y)"));
  QVERIFY(shown("![p](a.png \"T\")").contains("src=\"a.png\""));
  QVERIFY(shown("![p](a.png \"T\")").contains("title=\"T\""));
  QVERIFY(!shown("[x](javascript:alert(1))").contains("javascript:"));
  QVERIFY(!shown("[x](https://a.org \"a\\\" onclick=\\\"b\")")
               .contains("\" onclick=\""));
}

void TestMarkdownTools::testToHtmlDeepNesting() {
  // Once overflowed the stack.
  for (const char *marker : {"* ", "> ", ">", "1. "}) {
    const QString html =
        MarkdownTools::toHtml(QString(marker).repeated(20000) + "<x>");
    QVERIFY(html.contains("&lt;x&gt;") && html.endsWith("</html>"));
  }
}

void TestMarkdownTools::testLongImageAddresses() {
  const QString data = "data:image/png;base64," + QString(200000, 'A');
  const QString html =
      MarkdownTools::processInlineFormatting("![a](" + data + ")");
  QVERIFY(html.startsWith("<img src=\"" + data + "\" alt=\"a\""));
  QElapsedTimer timer;
  timer.start();
  MarkdownTools::processInlineFormatting("[a](" + QString(50000, ' ') +
                                         "x (y)");
  MarkdownTools::processInlineFormatting(QString("[a](").repeated(20000));
  MarkdownTools::processInlineFormatting(QString(80000, '['));
  QVERIFY2(timer.elapsed() < 4000,
           qPrintable(QString::number(timer.elapsed())));
}

void TestMarkdownTools::testLinkAttributesHoldNoHtml() {
  const auto html = [](const QString &text) {
    return MarkdownTools::processInlineFormatting(text);
  };
  QCOMPARE(html("[x](u \"![b](c onmouseover=1)\")"),
           QString("<a href=\"u\" title=\"![b](c onmouseover=1)\">x</a>"));
  QCOMPARE(html("[x](u \"see `a` (b)\")"),
           QString("<a href=\"u\" title=\"see `a` (b)\">x</a>"));
  QCOMPARE(html("[x](<a b.md>) [`y`](z_(1).md)"),
           QString("<a href=\"a b.md\">x</a> "
                   "<a href=\"z_(1).md\"><code>y</code></a>"));
  QCOMPARE(html("[x](open"), QString("[x](open"));
}

void TestMarkdownTools::testTabs() {
  const auto body = [](const QString &markdown) {
    const QString html = MarkdownTools::toHtml(markdown);
    const auto start = html.indexOf("<body>\n") + 7;
    return html.mid(start, html.indexOf("</body>") - start);
  };
  QCOMPARE(body("1.\tone\n2.\ttwo"),
           QString("<ol>\n<li>one</li>\n<li>two</li>\n</ol>\n"));
  QCOMPARE(body("- a\n\t- b\n\t\t- c"),
           QString("<ul>\n<li>a\n<ul>\n<li>b\n<ul>\n<li>c</li>\n</ul></li>\n"
                   "</ul></li>\n</ul>\n"));
  // A Makefile needs its tabs.
  QCOMPARE(body("```make\nall:\n\techo hi\n```"),
           QString("<pre><code class=\"language-make\">all:\n\techo hi\n"
                   "</code></pre>\n"));
  QCOMPARE(body("\tall:\n\t\techo hi"),
           QString("<pre><code>all:\n\techo hi\n</code></pre>\n"));
  QCOMPARE(body(">\tquoted"),
           QString("<blockquote>\n<p>quoted</p>\n</blockquote>\n"));
}

QTEST_MAIN(TestMarkdownTools)
#include "test_markdowntools.moc"
