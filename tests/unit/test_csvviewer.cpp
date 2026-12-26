#include "ui/viewers/csvdocument.h"
#include "ui/viewers/csvexport.h"
#include "ui/viewers/csvmodel.h"
#include "ui/viewers/csvviewer.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QGuiApplication>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTableView>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

namespace {

Csv::Table parseText(const QString &text, QChar delimiter = QChar(',')) {
  return Csv::parse(text, delimiter);
}

QStringList column(const CsvProxyModel &proxy, int column) {
  QStringList values;
  for (int r = 0; r < proxy.rowCount(); ++r) {
    values
        << proxy.index(r, column).data(CsvTableModel::FullTextRole).toString();
  }
  return values;
}

} // namespace

class TestCsvViewer : public QObject {
  Q_OBJECT

private slots:
  void testAChangedFileKeepsTheReadersPlace();
  void testChangedFileIsReloaded();
  void init();

  // Parser
  void testSupportedFormats();
  void testParseQuotedFields();
  void testParseEmbeddedNewline();
  void testLineEndingsAndBlankLines();
  void testRaggedRows();
  void testMaxRowsTruncation();
  void testUnterminatedQuote();
  void testDetectDelimiter();
  void testIsNumeric();
  void testLooksLikeHeader();
  void testDecode();

  // Models
  void testModelHeaderToggle();
  void testModelNumericColumns();
  void testModelDisplayIsSingleLine();
  void testProxyFilter();
  void testProxySortsNumbersByValue();

  void testProxyOrdersExactDecimals();
  void testProxyTextModesAndScope();
  void testProxyEmptyAndMissingCells();
  void testProxyNumericBoundaries();

  // Viewer
  void testLoadHeaderless();
  void testLoadWithHeader();
  void testControlsFitInASplitPane();
  void testToggleHeaderAndDelimiter();
  void testFilter();
  void testFilterControls();
  void testFilterSurvivesReload();
  void testNumericFilterFeedback();
  void testFilterShowsFirstMatch();
  void testSortClickCycle();
  void testSelectionText();
  void testCopyInVisualOrder();
  void testExportFollowsTheView();
  void testExportHeaderlessAndRagged();
  void testExportCancellationAndErrors();
  void testMenuAppliesPendingFilter();
  void testPreviewDropsPartialRecord();
  void testPreviewRespectsQuotedRecordBoundaries();
  void testPreviewHandlesCrAndSplitUtf8();
  void testPreviewBeforeFirstRecord();
  void testWrapAndRestoreRowHeight();
  void testWrapKeepsScrollPosition();
  void testWrapRefusedOnHugeTables();
  void testDetailsFollowsLongText();
  void testEditAsTextSignal();
  void testMissingAndEmptyFile();
  void testPaletteChangeRestyles();

private:
  QString write(const QString &name, const QByteArray &bytes);
  QTemporaryDir m_dir;
};

void TestCsvViewer::init() { QVERIFY(m_dir.isValid()); }

QString TestCsvViewer::write(const QString &name, const QByteArray &bytes) {
  const QString path = m_dir.filePath(name);
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly)) {
    QTest::qFail("cannot write fixture", __FILE__, __LINE__);
    return QString();
  }
  file.write(bytes);
  return path;
}

// ---------------------------------------------------------------- parser

void TestCsvViewer::testSupportedFormats() {
  QVERIFY(Csv::isSupportedCsvFormat("csv"));
  QVERIFY(Csv::isSupportedCsvFormat("CSV"));
  QVERIFY(Csv::isSupportedCsvFormat("tsv"));
  QVERIFY(!Csv::isSupportedCsvFormat("txt"));
  QVERIFY(!Csv::isSupportedCsvFormat("json"));
  QVERIFY(!Csv::isSupportedCsvFormat("xlsx"));
  QVERIFY(!Csv::isSupportedCsvFormat(""));
}

void TestCsvViewer::testParseQuotedFields() {
  const Csv::Table table =
      parseText(QStringLiteral("a,\"b,c\",\"d \"\"q\"\"\"\n1,2,3\n"));
  QCOMPARE(table.rows.size(), 2);
  QCOMPARE(table.rows[0], (QStringList{"a", "b,c", "d \"q\""}));
  QCOMPARE(table.rows[1], (QStringList{"1", "2", "3"}));
  QCOMPARE(table.columnCount, 3);
  QVERIFY(!table.truncated);
}

void TestCsvViewer::testParseEmbeddedNewline() {
  const Csv::Table table =
      parseText(QStringLiteral("\"line1\nline2\",x\ny,z\n"));
  QCOMPARE(table.rows.size(), 2);
  QCOMPARE(table.rows[0][0], QStringLiteral("line1\nline2"));
  QCOMPARE(table.rows[1], (QStringList{"y", "z"}));
}

void TestCsvViewer::testLineEndingsAndBlankLines() {
  const Csv::Table crlf = parseText(QStringLiteral("a,b\r\n1,2\r\n\r\n3,4"));
  QCOMPARE(crlf.rows.size(), 3);
  QCOMPARE(crlf.rows.last(), (QStringList{"3", "4"}));

  const Csv::Table cr = parseText(QStringLiteral("a,b\r1,2\r"));
  QCOMPARE(cr.rows.size(), 2);

  // An explicit empty quoted field is data; an empty line is not.
  const Csv::Table empties = parseText(QStringLiteral("\"\"\n\nx\n"));
  QCOMPARE(empties.rows.size(), 2);
  QCOMPARE(empties.rows[0], (QStringList{""}));

  QCOMPARE(parseText(QString()).rows.size(), 0);
  QCOMPARE(parseText(QStringLiteral("\n\n")).rows.size(), 0);
}

void TestCsvViewer::testRaggedRows() {
  const Csv::Table table = parseText(QStringLiteral("a,b,c\n1\n1,2,3,4\n,\n"));
  QCOMPARE(table.rows.size(), 4);
  QCOMPARE(table.columnCount, 4);
  QCOMPARE(table.rows[3], (QStringList{"", ""}));
}

void TestCsvViewer::testMaxRowsTruncation() {
  const QString five = QStringLiteral("1\n2\n3\n4\n5\n");
  const Csv::Table cut = Csv::parse(five, ',', 2);
  QCOMPARE(cut.rows.size(), 2);
  QVERIFY(cut.truncated);

  const Csv::Table exact = Csv::parse(QStringLiteral("1\n2\n\n  \n"), ',', 2);
  QCOMPARE(exact.rows.size(), 2);
  QVERIFY(!exact.truncated);

  const Csv::Table noTrailingBreak = Csv::parse(QStringLiteral("1\n2"), ',', 2);
  QCOMPARE(noTrailingBreak.rows.size(), 2);
  QVERIFY(!noTrailingBreak.truncated);

  const Csv::Table lastRowCut = Csv::parse(QStringLiteral("1\n2\n3"), ',', 2);
  QCOMPARE(lastRowCut.rows.size(), 2);
  QVERIFY(lastRowCut.truncated);

  // Tabs delimit fields even when the remaining row contains no text.
  QVERIFY(Csv::parse("1\t2\n\t\n", '\t', 1).truncated);
}

void TestCsvViewer::testUnterminatedQuote() {
  const Csv::Table table = parseText(QStringLiteral("a,\"b\nc"));
  QCOMPARE(table.rows.size(), 1);
  QCOMPARE(table.rows[0], (QStringList{"a", "b\nc"}));
}

void TestCsvViewer::testDetectDelimiter() {
  QCOMPARE(Csv::detectDelimiter(QStringLiteral("a,b,c\n1,2,3\n")), QChar(','));
  QCOMPARE(Csv::detectDelimiter(QStringLiteral("a;b;c\n1;2;3\n")), QChar(';'));
  QCOMPARE(Csv::detectDelimiter(QStringLiteral("a\tb\n1\t2\n")), QChar('\t'));
  QCOMPARE(Csv::detectDelimiter(QStringLiteral("a|b|c\n1|2|3\n")), QChar('|'));
  // A single line is enough, and nothing to split falls back to a comma.
  QCOMPARE(Csv::detectDelimiter(QStringLiteral("a;b;c")), QChar(';'));
  QCOMPARE(Csv::detectDelimiter(QStringLiteral("just one column\nrow\n")),
           QChar(','));
  QCOMPARE(Csv::detectDelimiter(QString()), QChar(','));
  // Commas inside quotes do not count, so the semicolon wins.
  QCOMPARE(Csv::detectDelimiter(
               QStringLiteral("name;note\nx;\"a,b,c,d\"\ny;\"e,f,g\"\n")),
           QChar(';'));
  // The delimiter that gives every row the same width beats one that doesn't.
  QCOMPARE(Csv::detectDelimiter(QStringLiteral("a;b\nc;d\ne;f, g, h, i\n")),
           QChar(';'));
  QCOMPARE(Csv::detectDelimiter("id;note\n1;ok\n2;\"a,b\nc,d\ne,f\n", true),
           QChar(';'));
}

void TestCsvViewer::testIsNumeric() {
  for (const char *yes :
       {"0", "12", "-3.5", "+4", ".5", "5.", "1e6", "2.5E-3", " 7 "}) {
    QVERIFY2(Csv::isNumeric(QString::fromLatin1(yes)), yes);
  }
  for (const char *no : {"", " ", "abc", "1,234", "nan", "inf", "-inf", "1.2.3",
                         "--1", "1e", "0x10", "12abc"}) {
    QVERIFY2(!Csv::isNumeric(QString::fromLatin1(no)), no);
  }
}

void TestCsvViewer::testLooksLikeHeader() {
  QVERIFY(Csv::looksLikeHeader(parseText("id,name\n1,Ann\n2,Bob\n")));
  QVERIFY(Csv::looksLikeHeader(parseText("name,city\nAnn,Oslo\nBob,Rome\n")));
  // A first row of data, even with a text column, is not a header.
  QVERIFY(!Csv::looksLikeHeader(
      parseText("\"3\",\"Fears for pension\"\n\"4\",\"The Race is On\"\n")));
  QVERIFY(!Csv::looksLikeHeader(parseText("1,2\n3,4\n")));
  QVERIFY(!Csv::looksLikeHeader(parseText("only,row\n")));
  QVERIFY(!Csv::looksLikeHeader(parseText("")));
  // Repeated labels read as data, not column names.
  QVERIFY(!Csv::looksLikeHeader(parseText("a,a\nb,c\n")));
  // A header over a column that is partly text is not detected by the number
  // rule, and a lone text column is never a header.
  QVERIFY(!Csv::looksLikeHeader(parseText("x\ny\nz\n")));
}

void TestCsvViewer::testDecode() {
  bool utf8 = false;
  QCOMPARE(Csv::decode("\xEF\xBB\xBF"
                       "a,b",
                       &utf8),
           QStringLiteral("a,b"));
  QVERIFY(utf8);

  QCOMPARE(Csv::decode("caf\xC3\xA9", &utf8), QStringLiteral("café"));
  QVERIFY(utf8);

  // Not valid UTF-8: every byte still survives, as Latin-1.
  QCOMPARE(Csv::decode("caf\xE9", &utf8), QStringLiteral("café"));
  QVERIFY(!utf8);
}

// ---------------------------------------------------------------- models

void TestCsvViewer::testModelHeaderToggle() {
  CsvTableModel model;
  model.setTable(parseText("id,name\n1,Ann\n2,Bob\n"), true);
  QCOMPARE(model.rowCount(), 2);
  QCOMPARE(model.columnCount(), 2);
  QCOMPARE(model.columnName(0), QStringLiteral("id"));
  QCOMPARE(model.cell(0, 1), QStringLiteral("Ann"));
  QCOMPARE(model.headerData(0, Qt::Vertical).toInt(), 1);

  model.setFirstRowIsHeader(false);
  QCOMPARE(model.rowCount(), 3);
  QCOMPARE(model.cell(0, 1), QStringLiteral("name"));
  QCOMPARE(model.columnName(0), QStringLiteral("Column 1"));

  // Out-of-range asks are empty, not crashes.
  QCOMPARE(model.cell(99, 0), QString());
  QCOMPARE(model.cell(0, 99), QString());
  QCOMPARE(model.cell(-1, 0), QString());

  // A header over an empty table is not a thing.
  model.setTable(Csv::Table(), true);
  QVERIFY(!model.firstRowIsHeader());
  QCOMPARE(model.rowCount(), 0);
}

void TestCsvViewer::testModelNumericColumns() {
  CsvTableModel model;
  model.setTable(parseText("n,t,mixed,blank\n1,a,1,\n2.5,b,x,\n-3,c,3,\n"),
                 true);
  QVERIFY(model.columnIsNumeric(0));
  QVERIFY(!model.columnIsNumeric(1));
  QVERIFY(!model.columnIsNumeric(2));
  QVERIFY(!model.columnIsNumeric(3));
  QVERIFY(!model.columnIsNumeric(99));

  const int right = int(Qt::AlignRight | Qt::AlignVCenter);
  const int left = int(Qt::AlignLeft | Qt::AlignVCenter);
  QCOMPARE(model.index(0, 0).data(Qt::TextAlignmentRole).toInt(), right);
  QCOMPARE(model.index(0, 1).data(Qt::TextAlignmentRole).toInt(), left);

  // The header row does not count against a numeric column.
  model.setFirstRowIsHeader(false);
  QVERIFY(!model.columnIsNumeric(0));
}

void TestCsvViewer::testModelDisplayIsSingleLine() {
  const QString longText(1000, QChar('x'));
  CsvTableModel model;
  model.setTable(
      parseText(QStringLiteral("\"a\nb\r\nc\",\"%1\"\n").arg(longText)), false);

  const QString shown = model.index(0, 0).data(Qt::DisplayRole).toString();
  QVERIFY(!shown.contains(QChar('\n')));
  QVERIFY(!shown.contains(QChar('\r')));
  QCOMPARE(shown, QStringLiteral("a↵b↵c"));
  QCOMPARE(model.index(0, 0).data(CsvTableModel::FullTextRole).toString(),
           QStringLiteral("a\nb\r\nc"));

  const QString clipped = model.index(0, 1).data(Qt::DisplayRole).toString();
  QCOMPARE(clipped.size(), 401);
  QVERIFY(clipped.endsWith(QStringLiteral("…")));
  QCOMPARE(model.index(0, 1).data(CsvTableModel::FullTextRole).toString(),
           longText);
}

void TestCsvViewer::testProxyFilter() {
  CsvTableModel model;
  model.setTable(parseText("name,city\nAnn,Oslo\nBob,Rome\nann-marie,Paris\n"),
                 true);
  CsvProxyModel proxy;
  proxy.setSourceModel(&model);
  QCOMPARE(proxy.rowCount(), 3);

  proxy.setFilterText("ANN");
  QCOMPARE(column(proxy, 0), (QStringList{"Ann", "ann-marie"}));

  proxy.setFilterText("rome"); // matches in another column
  QCOMPARE(column(proxy, 0), (QStringList{"Bob"}));

  proxy.setFilterText("zzz");
  QCOMPARE(proxy.rowCount(), 0);

  proxy.setFilterText(QString());
  QCOMPARE(proxy.rowCount(), 3);
}

void TestCsvViewer::testProxySortsNumbersByValue() {
  CsvTableModel model;
  model.setTable(parseText("n,t\n10,b\n9,B\n100,a\n,c\n-5,A\n"), true);
  CsvProxyModel proxy;
  proxy.setSourceModel(&model);

  proxy.sort(0, Qt::AscendingOrder);
  QCOMPARE(column(proxy, 0), (QStringList{"", "-5", "9", "10", "100"}));
  proxy.sort(0, Qt::DescendingOrder);
  QCOMPARE(column(proxy, 0), (QStringList{"100", "10", "9", "-5", ""}));

  // Text sorts case-insensitively; equal keys keep their file order.
  proxy.sort(1, Qt::AscendingOrder);
  QCOMPARE(column(proxy, 1), (QStringList{"a", "A", "b", "B", "c"}));

  // Source row numbers stay attached to their rows after sorting.
  proxy.sort(0, Qt::AscendingOrder);
  QCOMPARE(proxy.headerData(4, Qt::Vertical).toInt(), 3);
}

// ---------------------------------------------------------------- viewer

void TestCsvViewer::testProxyOrdersExactDecimals() {
  CsvTableModel model;
  model.setTable(parseText("value\n18446744073709551617\n-1.2e3\n.50\n"
                           "18446744073709551616\n+5E-1\n-0\n-1200.01\n"
                           "1e400\n+0.0\n1e-400\n"),
                 true);
  QVERIFY(model.columnIsNumeric(0));
  CsvProxyModel proxy;
  proxy.setSourceModel(&model);

  // The IDs differ by one. Equal values keep their original spelling and order.
  proxy.sort(0, Qt::AscendingOrder);
  QCOMPARE(column(proxy, 0),
           (QStringList{"-1200.01", "-1.2e3", "-0", "+0.0", "1e-400", ".50",
                        "+5E-1", "18446744073709551616", "18446744073709551617",
                        "1e400"}));
  proxy.setFilter({"18446744073709551616", 0, CsvFilter::Mode::Greater});
  QCOMPARE(column(proxy, 0), (QStringList{"18446744073709551617", "1e400"}));
}

void TestCsvViewer::testProxyTextModesAndScope() {
  using Mode = CsvFilter::Mode;
  CsvTableModel model;
  model.setTable(parseText("name,city\nAnn,Rome\nanna,Oslo\nJoann,Lima\n"
                           "Bob,Ann Arbor\n"),
                 true);
  CsvProxyModel proxy;
  proxy.setSourceModel(&model);

  proxy.setFilter({"ann", 0, Mode::Contains});
  QCOMPARE(column(proxy, 0), (QStringList{"Ann", "anna", "Joann"}));
  proxy.setFilter({"ann", 0, Mode::Contains, Qt::CaseSensitive});
  QCOMPARE(column(proxy, 0), (QStringList{"anna", "Joann"}));
  proxy.setFilter({"ann", 0, Mode::Equals});
  QCOMPARE(column(proxy, 0), (QStringList{"Ann"}));
  proxy.setFilter({"ann", 0, Mode::Equals, Qt::CaseSensitive});
  QCOMPARE(proxy.rowCount(), 0);
  proxy.setFilter({"ann", 0, Mode::StartsWith});
  QCOMPARE(column(proxy, 0), (QStringList{"Ann", "anna"}));
  proxy.setFilter({"ann", 0, Mode::EndsWith});
  QCOMPARE(column(proxy, 0), (QStringList{"Ann", "Joann"}));
  proxy.setFilter({"Ann", -1, Mode::StartsWith, Qt::CaseSensitive});
  QCOMPARE(column(proxy, 0), (QStringList{"Ann", "Bob"}));
  proxy.setFilterText("ANN");
  QCOMPARE(proxy.rowCount(), 4);
}

void TestCsvViewer::testProxyEmptyAndMissingCells() {
  using Mode = CsvFilter::Mode;
  CsvTableModel model;
  model.setTable(parseText("id,note\n1,\n2\n3,  \n4,ok\n5,\"\"\n"), true);
  CsvProxyModel proxy;
  proxy.setSourceModel(&model);

  proxy.setFilter({"ignored", 1, Mode::Empty});
  QCOMPARE(column(proxy, 0), (QStringList{"1", "2", "5"}));
  proxy.setFilter({"", 1, Mode::NotEmpty});
  QCOMPARE(column(proxy, 0), (QStringList{"3", "4"}));
  proxy.setFilter({"", -1, Mode::NotEmpty});
  QCOMPARE(proxy.rowCount(), 5);
}

void TestCsvViewer::testProxyNumericBoundaries() {
  using Mode = CsvFilter::Mode;
  CsvTableModel model;
  model.setTable(parseText("id,n\na,-3\nb, -2.50 \nc,-25e-1\nd,+1\ne,1e\n"
                           "f,nan\ng,\nh,  \ni\n"),
                 true);
  CsvProxyModel proxy;
  proxy.setSourceModel(&model);

  proxy.setFilter({"-2.5", 1, Mode::Less});
  QCOMPARE(column(proxy, 0), (QStringList{"a"}));
  proxy.setFilter({"-2.5", 1, Mode::AtMost});
  QCOMPARE(column(proxy, 0), (QStringList{"a", "b", "c"}));
  proxy.setFilter({"-2.5", 1, Mode::Greater});
  QCOMPARE(column(proxy, 0), (QStringList{"d"}));
  proxy.setFilter({"-2.5", 1, Mode::AtLeast});
  QCOMPARE(column(proxy, 0), (QStringList{"b", "c", "d"}));

  proxy.setFilter({"-2e+", 1, Mode::AtLeast});
  QVERIFY(!proxy.filterValid());
  QCOMPARE(proxy.rowCount(), 0);
  proxy.setFilter({"", 1, Mode::AtLeast});
  QVERIFY(proxy.filterValid());
  QCOMPARE(proxy.rowCount(), model.rowCount());
}

void TestCsvViewer::testLoadHeaderless() {
  // AG News layout: no header row, class number first, quoted text with commas.
  const QString path = write(
      "news.csv", "\"3\",\"Fears for T N pension after talks\",\"Unions, "
                  "workers say so.\"\n"
                  "\"4\",\"The Race is On\",\"A second team, competing.\"\n"
                  "\"1\",\"Sharon accepts plan\",\"Israeli PM agrees.\"\n");
  CsvViewer viewer;
  QVERIFY2(viewer.loadFile(path), qPrintable(viewer.lastError()));
  QCOMPARE(viewer.getFilePath(), path);
  QVERIFY(!viewer.firstRowIsHeader());
  QCOMPARE(viewer.dataRowCount(), 3);
  QCOMPARE(viewer.columnCount(), 3);
  QCOMPARE(viewer.delimiter(), QChar(','));
  QCOMPARE(viewer.columnName(1), QStringLiteral("Column 2"));
  QCOMPARE(viewer.cellText(0, 2), QStringLiteral("Unions, workers say so."));
  QVERIFY(!viewer.isTruncated());
}

void TestCsvViewer::testLoadWithHeader() {
  const QString path =
      write("people.csv", "id;name;score\n1;Ann;9.5\n2;Bob;7\n");
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path));
  QVERIFY(viewer.firstRowIsHeader());
  QCOMPARE(viewer.delimiter(), QChar(';'));
  QCOMPARE(viewer.dataRowCount(), 2);
  QCOMPARE(viewer.columnName(2), QStringLiteral("score"));
  QCOMPARE(viewer.cellText(1, 1), QStringLiteral("Bob"));
}

void TestCsvViewer::testControlsFitInASplitPane() {
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(write("temperatures.csv", "city,low\nOslo,-6\n")));
  viewer.resize(440, 380);
  viewer.show();
  QVERIFY(QTest::qWaitForWindowExposed(&viewer));
  QCOMPARE(viewer.width(), 440);

  auto *bar = viewer.findChild<QWidget *>("csvBar");
  auto *edit = viewer.findChild<QToolButton *>("csvTextButton");
  auto *table = viewer.findChild<QTableView *>("csvTable");
  QVERIFY(bar && edit && table);
  QVERIFY(edit->isVisible());
  QVERIFY(bar->rect().contains(edit->geometry()));
  QVERIFY(table->viewport()->height() > table->rowHeight(0));
  const int wrappedHeight = bar->height();
  viewer.resize(1400, 380);
  QTRY_VERIFY(bar->height() < wrappedHeight);
  QVERIFY(bar->rect().contains(edit->geometry()));
}

void TestCsvViewer::testToggleHeaderAndDelimiter() {
  const QString path = write("t.csv", "id;name\n1;Ann\n2;Bob\n");
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path));
  QCOMPARE(viewer.dataRowCount(), 2);

  viewer.setFirstRowIsHeader(false);
  QCOMPARE(viewer.dataRowCount(), 3);
  QCOMPARE(viewer.columnName(0), QStringLiteral("Column 1"));

  // A forced delimiter re-parses, and the user's header choice survives it.
  viewer.setDelimiter(QChar(','));
  QCOMPARE(viewer.delimiter(), QChar(','));
  QCOMPARE(viewer.columnCount(), 1);
  QVERIFY(!viewer.firstRowIsHeader());

  viewer.setDelimiter(QChar()); // auto again
  QCOMPARE(viewer.delimiter(), QChar(';'));
  QCOMPARE(viewer.columnCount(), 2);
  QVERIFY(!viewer.firstRowIsHeader());

  viewer.setFirstRowIsHeader(true);
  QCOMPARE(viewer.dataRowCount(), 2);
}

void TestCsvViewer::testFilter() {
  const QString path = write("f.csv", "k,v\nalpha,1\nbeta,2\nBETA-two,3\n");
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path));
  QCOMPARE(viewer.visibleRowCount(), 3);

  viewer.setFilterText("beta");
  QCOMPARE(viewer.visibleRowCount(), 2);
  QCOMPARE(viewer.dataRowCount(), 3);
  QCOMPARE(viewer.cellText(0, 0), QStringLiteral("beta"));
  QCOMPARE(viewer.cellText(1, 0), QStringLiteral("BETA-two"));

  viewer.setFilterText(QString());
  QCOMPARE(viewer.visibleRowCount(), 3);
}

void TestCsvViewer::testFilterControls() {
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(
      write("filters.csv", "id,tag,tag\n1,Ann,Bob\n2,ann,Ann\n3,,Ann\n")));
  auto *scope = viewer.findChild<QComboBox *>("csvFilterColumn");
  auto *mode = viewer.findChild<QComboBox *>("csvFilterMode");
  auto *edit = viewer.findChild<QLineEdit *>("csvFilter");
  auto *matchCase = viewer.findChild<QCheckBox *>("csvFilterCase");
  auto *reset = viewer.findChild<QToolButton *>("csvFilterReset");
  auto *table = viewer.findChild<QTableView *>("csvTable");
  QVERIFY(scope && mode && edit && matchCase && reset && table);
  QCOMPARE(scope->count(), 4);
  QVERIFY(scope->itemText(2) != scope->itemText(3));
  scope->setCurrentIndex(2);
  table->horizontalHeader()->moveSection(1, 0);
  edit->setText("Ann");
  QTRY_COMPARE(viewer.visibleRowCount(), 2);
  matchCase->setChecked(true);
  QCOMPARE(viewer.visibleRowCount(), 1);
  QCOMPARE(viewer.cellText(0, 0), QString("1"));
  scope->setCurrentIndex(3);
  QCOMPARE(viewer.visibleRowCount(), 2);
  scope->setCurrentIndex(2);
  mode->setCurrentIndex(mode->findData(int(CsvFilter::Mode::Empty)));
  QVERIFY(!edit->isEnabled());
  QVERIFY(!matchCase->isEnabled());
  QCOMPARE(viewer.visibleRowCount(), 1);
  QCOMPARE(viewer.cellText(0, 0), QString("3"));
  viewer.setFirstRowIsHeader(false);
  QCOMPARE(scope->currentIndex(), 2);
  QVERIFY(scope->currentText().contains(viewer.columnName(1)));
  reset->click();
  QCOMPARE(viewer.visibleRowCount(), 4);
  QCOMPARE(scope->currentIndex(), 0);
  QCOMPARE(mode->currentIndex(), 0);
  QVERIFY(!matchCase->isChecked());
  QVERIFY(edit->isEnabled() && edit->text().isEmpty());
}

void TestCsvViewer::testFilterSurvivesReload() {
  CsvViewer viewer;
  const QString path = write("scope.csv", "name,city\nAnn,Rome\nRome,Oslo\n");
  QVERIFY(viewer.loadFile(path));
  auto *scope = viewer.findChild<QComboBox *>("csvFilterColumn");
  QVERIFY(scope);
  scope->setCurrentIndex(2);
  viewer.setFilterText("Rome");
  QCOMPARE(viewer.visibleRowCount(), 1);
  write("scope.csv", "name,city\nAnn,Rome\nRome,Oslo\nMo,Rome\n");
  QTRY_COMPARE(viewer.visibleRowCount(), 2);
  QCOMPARE(scope->currentIndex(), 2);
  viewer.setDelimiter(';');
  QCOMPARE(scope->currentIndex(), 0);
  QCOMPARE(viewer.visibleRowCount(), 3);
  QVERIFY(viewer.loadFile(write("another.csv", "id,n\n1,3\n")));
  QCOMPARE(viewer.visibleRowCount(), 1);
}

void TestCsvViewer::testNumericFilterFeedback() {
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(write("numeric.csv", "id,n\n1,10\n2,20\n")));
  auto *mode = viewer.findChild<QComboBox *>("csvFilterMode");
  auto *footer = viewer.findChild<QWidget *>("csvFooter");
  QVERIFY(mode && footer);
  auto *status = footer->findChild<QLabel *>();
  QVERIFY(status);
  mode->setCurrentIndex(mode->findData(int(CsvFilter::Mode::AtLeast)));
  viewer.setFilterText("2e");
  QCOMPARE(viewer.visibleRowCount(), 0);
  QVERIFY(status->text().contains("Enter a number"));
  viewer.setFilterText("2e2");
  QVERIFY(status->text().contains("No matching rows"));
  viewer.setFilterText("2e1");
  QCOMPARE(viewer.visibleRowCount(), 1);
  QCOMPARE(viewer.cellText(0, 0), QString("2"));
}

void TestCsvViewer::testFilterShowsFirstMatch() {
  QByteArray csv = "k,v\n";
  for (int i = 0; i < 400; ++i) {
    csv += (i % 2 ? "drop," : "keep,") + QByteArray::number(i) + "\n";
  }
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(write("first.csv", csv)));
  viewer.resize(700, 400);
  viewer.show();
  QVERIFY(QTest::qWaitForWindowExposed(&viewer));
  auto *table = viewer.findChild<QTableView *>("csvTable");
  QVERIFY(table);

  table->verticalScrollBar()->setValue(table->verticalScrollBar()->maximum());
  QVERIFY(table->verticalScrollBar()->value() > 0);

  viewer.setFilterText("keep");
  QCOMPARE(viewer.visibleRowCount(), 200);
  QCOMPARE(table->verticalScrollBar()->value(), 0);
  QCOMPARE(table->currentIndex().row(), 0);

  // No match: nothing is selected, and that is not a crash.
  viewer.setFilterText("zzz");
  QCOMPARE(viewer.visibleRowCount(), 0);
  QVERIFY(!table->currentIndex().isValid());
}

void TestCsvViewer::testSortClickCycle() {
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(write("cycle.csv", "n,t\n2,b\n3,c\n1,a\n")));
  viewer.resize(500, 300);
  viewer.show();
  QVERIFY(QTest::qWaitForWindowExposed(&viewer));
  auto *table = viewer.findChild<QTableView *>("csvTable");
  QVERIFY(table);
  QHeaderView *header = table->horizontalHeader();
  const QPoint click(header->sectionViewportPosition(0) + 10,
                     header->height() / 2);

  QCOMPARE(viewer.cellText(0, 0), QString("2")); // file order
  QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier, click);
  QCOMPARE(viewer.cellText(0, 0), QString("1")); // ascending
  QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier, click);
  QCOMPARE(viewer.cellText(0, 0), QString("3")); // descending
  QTest::mouseClick(header->viewport(), Qt::LeftButton, Qt::NoModifier, click);
  QCOMPARE(viewer.cellText(0, 0),
           QString("2")); // third click: file order again
  QCOMPARE(header->sortIndicatorSection(), -1);
}

void TestCsvViewer::testSelectionText() {
  const QString path =
      write("s.csv", "a,b\n\"x\ty\",\"say \"\"hi\"\"\"\n2,3\n");
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path));
  auto *table = viewer.findChild<QTableView *>("csvTable");
  QVERIFY(table);
  table->selectAll();
  QCOMPARE(viewer.selectionText(),
           QStringLiteral("\"x\ty\"\t\"say \"\"hi\"\"\"\n2\t3"));

  QGuiApplication::clipboard()->clear();
  viewer.copySelection();
  QCOMPARE(QGuiApplication::clipboard()->text(), viewer.selectionText());

  table->clearSelection();
  QCOMPARE(viewer.selectionText(), QString());
}

void TestCsvViewer::testCopyInVisualOrder() {
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(
      write("sparse.csv", "id,tag,city\n1,XX,Oslo\n2,YY,Rome\n3,ZZ,Lima\n")));
  auto *table = viewer.findChild<QTableView *>("csvTable");
  auto *copy = viewer.findChild<QAction *>("csvCopyWithHeaders");
  QVERIFY(table && copy);
  table->horizontalHeader()->moveSection(2, 0); // city, id, tag
  table->sortByColumn(0, Qt::DescendingOrder);
  auto *selection = table->selectionModel();
  selection->clearSelection();
  for (int c : {1, 2}) {
    selection->select(table->model()->index(0, c), QItemSelectionModel::Select);
  }
  selection->select(table->model()->index(2, 0), QItemSelectionModel::Select);
  QCOMPARE(viewer.selectionText(), QString("Lima\t\tZZ\n\t1\t"));
  copy->trigger();
  QCOMPARE(QGuiApplication::clipboard()->text(),
           QString("city\tid\ttag\nLima\t\tZZ\n\t1\t"));
  selection->clearSelection();
  QVERIFY(viewer.selectionText(true).isEmpty());
}

void TestCsvViewer::testExportFollowsTheView() {
  const QByteArray longText(502, 'x');
  const auto path = write("original.csv",
                          "id,label,note\n10,keep,\"a,b\"\n9,drop,no\n"
                          "2,keep,\"café\t\"\"yes\"\"\r\n" + longText + "\"\n");
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path));
  viewer.setFilterText("keep");
  auto *table = viewer.findChild<QTableView *>("csvTable");
  auto *proxy = viewer.findChild<CsvProxyModel *>();
  QVERIFY(table && proxy);
  table->horizontalHeader()->moveSection(2, 0);
  table->sortByColumn(0, Qt::AscendingOrder);
  const Csv::ViewExport snapshot(*proxy, *table->horizontalHeader(), path);
  QCOMPARE(snapshot.recordCount(), 3); // header and two matches

  // Replacing the underlying table cannot change the pending export.
  QVERIFY(viewer.loadFile(write("replacement.csv", "a,b\n1,2\n")));
  QVERIFY(QFile::remove(path));
  for (QChar delimiter : {QChar(','), QChar('\t')}) {
    QFile out(m_dir.filePath(delimiter == ',' ? "result.csv" : "result.tsv"));
    QString error;
    QVERIFY2(snapshot.save(out.fileName(), delimiter, error), qPrintable(error));
    QVERIFY(out.open(QIODevice::ReadOnly));
    const auto data = Csv::parse(QString::fromUtf8(out.readAll()), delimiter);
    QCOMPARE(data.rows.size(), 3);
    QCOMPARE(data.rows.at(0), (QStringList{"note", "id", "label"}));
    const auto note = QStringLiteral("café\t\"yes\"\r\n") +
                      QString::fromLatin1(longText);
    QCOMPARE(data.rows.at(1), (QStringList{note, "2", "keep"}));
    QCOMPARE(data.rows.at(2), (QStringList{"a,b", "10", "keep"}));
  }
}

void TestCsvViewer::testExportHeaderlessAndRagged() {
  CsvViewer viewer;
  const auto path = write("ragged.csv", "1,cat\n2\n3,dog\n");
  QVERIFY(viewer.loadFile(path));
  viewer.setFirstRowIsHeader(false);
  auto *table = viewer.findChild<QTableView *>("csvTable");
  auto *proxy = viewer.findChild<CsvProxyModel *>();
  QVERIFY(table && proxy);
  const Csv::ViewExport ragged(*proxy, *table->horizontalHeader(), path);
  QFile out(m_dir.filePath("ragged-export.tsv"));
  QString error;
  QVERIFY2(ragged.save(out.fileName(), '\t', error), qPrintable(error));
  QVERIFY(out.open(QIODevice::ReadOnly));
  QCOMPARE(out.readAll(), QByteArray("1\tcat\n2\t\n3\tdog\n"));
  out.close();

  const auto one = write("single.csv", "\"\"\n7\n");
  QVERIFY(viewer.loadFile(one));
  viewer.setFirstRowIsHeader(false);
  const Csv::ViewExport single(*proxy, *table->horizontalHeader(), one);
  QVERIFY2(single.save(out.fileName(), '\t', error), qPrintable(error));
  QVERIFY(out.open(QIODevice::ReadOnly));
  QCOMPARE(out.readAll(), QByteArray("\"\"\n7\n"));
}

void TestCsvViewer::testExportCancellationAndErrors() {
  CsvViewer viewer;
  const auto path = write("source.csv", "a,b\n1,2\n");
  QVERIFY(viewer.loadFile(path));
  auto *table = viewer.findChild<QTableView *>("csvTable");
  auto *proxy = viewer.findChild<CsvProxyModel *>();
  QVERIFY(table && proxy);
  const Csv::ViewExport snapshot(*proxy, *table->horizontalHeader(), path);
  QString error;
  QVERIFY(!snapshot.save(path, '\t', error));
  QVERIFY(!error.isEmpty());
  QFile source(path);
  QVERIFY(source.open(QIODevice::ReadOnly));
  QCOMPARE(source.readAll(), QByteArray("a,b\n1,2\n"));
  QVERIFY(!snapshot.save(m_dir.filePath("missing/data.csv"), ',', error));
  QVERIFY(!error.isEmpty());
  QFile existing(write("existing.csv", "original\n"));
  QVERIFY(!snapshot.save(existing.fileName(), ',', error,
                         [](int) { return false; }));
  QVERIFY(error.isEmpty());
  viewer.setFilterText("absent");
  const Csv::ViewExport empty(*proxy, *table->horizontalHeader(), path);
  QVERIFY(!empty.save(existing.fileName(), ',', error));
  QVERIFY(!error.isEmpty());
  QVERIFY(existing.open(QIODevice::ReadOnly));
  QCOMPARE(existing.readAll(), QByteArray("original\n"));
}

void TestCsvViewer::testMenuAppliesPendingFilter() {
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(write("menu.csv", "id,x\n1,a\n2,b\n")));
  auto *edit = viewer.findChild<QLineEdit *>("csvFilter");
  auto *button = viewer.findChild<QToolButton *>("csvExport");
  auto *csv = viewer.findChild<QAction *>("csvSaveCsv");
  auto *tsv = viewer.findChild<QAction *>("csvSaveTsv");
  QVERIFY(edit && button && button->menu() && csv && tsv);
  edit->setText("absent");
  QVERIFY(QMetaObject::invokeMethod(button->menu(), "aboutToShow"));
  QCOMPARE(viewer.visibleRowCount(), 0);
  QVERIFY(!csv->isEnabled() && !tsv->isEnabled());
  edit->setText("b");
  QVERIFY(QMetaObject::invokeMethod(button->menu(), "aboutToShow"));
  QCOMPARE(viewer.visibleRowCount(), 1);
  QVERIFY(csv->isEnabled() && tsv->isEnabled());
}

void TestCsvViewer::testPreviewRespectsQuotedRecordBoundaries() {
  const QByteArray complete = "id;note\r\n1;\"one\r\ntwo\"\r\n";
  const QByteArray partial = "2;\"a \"\"quote\"\"\r\n";
  const QString path =
      write("quoted.csv", complete + partial + "and more\";extra\r\n");

  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path, complete.size() + partial.size()));
  QVERIFY(viewer.isTruncated());
  QCOMPARE(viewer.delimiter(), QChar(';'));
  QVERIFY(viewer.firstRowIsHeader());
  QCOMPARE(viewer.dataRowCount(), 1);
  QCOMPARE(viewer.columnCount(), 2);
  QCOMPARE(viewer.cellText(0, 1), QStringLiteral("one\r\ntwo"));

  // On a delimiter change the same bytes must be parsed again as a preview.
  viewer.setDelimiter(';');
  QCOMPARE(viewer.dataRowCount(), 1);
  QVERIFY(viewer.loadFile(path));
  QCOMPARE(viewer.dataRowCount(), 2);
  QCOMPARE(viewer.columnCount(), 3);
  QCOMPARE(viewer.cellText(1, 1), QStringLiteral("a \"quote\"\r\nand more"));
}

void TestCsvViewer::testPreviewHandlesCrAndSplitUtf8() {
  const QByteArray prefix = "id,name\r1,caf\xC3\xA9\r2,\xF0\x9F";
  const QString path = write("cr.csv", prefix + "\x8C\x8D\r");
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path, prefix.size()));
  QVERIFY(viewer.isTruncated());
  QCOMPARE(viewer.dataRowCount(), 1);
  QCOMPARE(viewer.cellText(0, 1), QStringLiteral("café"));

  // A genuinely invalid byte earlier in a preview still selects Latin-1.
  bool utf8 = true;
  QCOMPARE(Csv::decode("caf\xE9\r2,x", &utf8, true),
           QStringLiteral("café\r2,x"));
  QVERIFY(!utf8);
}

void TestCsvViewer::testPreviewBeforeFirstRecord() {
  const QString path = write("short.csv", "first,second\none,two\n");
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path, 8));
  QVERIFY(viewer.isTruncated());
  QCOMPARE(viewer.dataRowCount(), 0);
  QCOMPARE(viewer.columnCount(), 0);

  // A partial tail with many commas must not outweigh the complete header.
  QCOMPARE(Csv::detectDelimiter("name;note\none;a,b,c,d,e", true), QChar(';'));
}

void TestCsvViewer::testPreviewDropsPartialRecord() {
  QByteArray csv = "id,text\n";
  for (int i = 0; i < 400; ++i) {
    csv += QByteArray::number(i) + ",caf\xC3\xA9 number " +
           QByteArray::number(i) + "\n";
  }
  const QString path = write("big.csv", csv);

  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path, 1000));
  QVERIFY(viewer.isTruncated());
  QVERIFY(viewer.dataRowCount() > 5);
  QVERIFY(viewer.dataRowCount() < 400);
  // The cut lands mid-record and often mid-character; neither leaks through.
  const int last = viewer.dataRowCount() - 1;
  QCOMPARE(viewer.cellText(last, 1),
           QStringLiteral("café number %1").arg(last));

  QVERIFY(viewer.loadFile(path));
  QVERIFY(!viewer.isTruncated());
  QCOMPARE(viewer.dataRowCount(), 400);
}

void TestCsvViewer::testWrapAndRestoreRowHeight() {
  const QString longText(300, QChar('w'));
  const QString path =
      write("wrap.csv", QStringLiteral("a,b\n1,%1 %1\n2,short\n")
                            .toUtf8()
                            .replace("%1", longText.toUtf8()));
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path));
  auto *table = viewer.findChild<QTableView *>("csvTable");
  QVERIFY(table);
  const int plain = table->rowHeight(1);

  viewer.setWrapText(true);
  QVERIFY(viewer.wrapText());
  QVERIFY(table->rowHeight(0) > plain);

  viewer.setWrapText(false);
  QVERIFY(!viewer.wrapText());
  QCOMPARE(table->rowHeight(0), plain);
}

void TestCsvViewer::testWrapKeepsScrollPosition() {
  QByteArray csv = "id,text\n";
  for (int i = 0; i < 7600; ++i) {
    csv += QByteArray::number(i) + "," + QByteArray(240, 'a' + i % 26) + "\n";
  }
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(write("scroll.csv", csv)));
  viewer.resize(900, 500);
  viewer.show();
  QVERIFY(QTest::qWaitForWindowExposed(&viewer));
  auto *table = viewer.findChild<QTableView *>("csvTable");
  QVERIFY(table);
  QCOMPARE(table->verticalScrollBar()->value(), 0);

  viewer.setWrapText(true);
  QTest::qWait(250);
  QCOMPARE(table->verticalScrollBar()->value(), 0);
  QCOMPARE(table->rowAt(1), 0);

  viewer.setWrapText(false);
  QTest::qWait(250);
  QCOMPARE(table->verticalScrollBar()->value(), 0);
  QCOMPARE(table->rowAt(1), 0);
}

void TestCsvViewer::testWrapRefusedOnHugeTables() {
  QByteArray csv = "n\n";
  for (int i = 0; i < 20001; ++i) {
    csv += QByteArray::number(i) + "\n";
  }
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(write("huge.csv", csv)));
  QCOMPARE(viewer.dataRowCount(), 20001);
  viewer.setWrapText(true);
  QVERIFY(!viewer.wrapText());
}

void TestCsvViewer::testDetailsFollowsLongText() {
  CsvViewer shortCells;
  QVERIFY(shortCells.loadFile(write("short.csv", "a,b\n1,2\n")));
  QVERIFY(!shortCells.detailsVisible());

  CsvViewer longCells;
  QVERIFY(longCells.loadFile(
      write("long.csv", "a,b\n1," + QByteArray(200, 'x') + "\n")));
  QVERIFY(longCells.detailsVisible());

  longCells.setDetailsVisible(false);
  QVERIFY(!longCells.detailsVisible());
}

void TestCsvViewer::testEditAsTextSignal() {
  const QString path = write("e.csv", "a,b\n1,2\n");
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path));
  QSignalSpy spy(&viewer, &CsvViewer::editAsTextRequested);
  auto *button = viewer.findChild<QToolButton *>("csvTextButton");
  QVERIFY(button);
  button->click();
  QCOMPARE(spy.count(), 1);
  QCOMPARE(spy.takeFirst().at(0).toString(), path);
}

void TestCsvViewer::testMissingAndEmptyFile() {
  CsvViewer viewer;
  QVERIFY(!viewer.loadFile(m_dir.filePath("does-not-exist.csv")));
  QVERIFY(!viewer.lastError().isEmpty());

  QVERIFY(viewer.loadFile(write("empty.csv", QByteArray())));
  QVERIFY(viewer.lastError().isEmpty());
  QCOMPARE(viewer.dataRowCount(), 0);
  QCOMPARE(viewer.columnCount(), 0);
  QVERIFY(!viewer.isTruncated());
}

void TestCsvViewer::testPaletteChangeRestyles() {
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(write("p.csv", "a,b\n1,2\n")));
  const QString before = viewer.styleSheet();
  QVERIFY(!before.isEmpty());

  QPalette palette = viewer.palette();
  palette.setColor(QPalette::Base, QColor("#102030"));
  palette.setColor(QPalette::Text, QColor("#f0e0d0"));
  viewer.setPalette(palette);
  QVERIFY(viewer.styleSheet() != before);
  QVERIFY(viewer.styleSheet().contains(QStringLiteral("#102030")));
}

void TestCsvViewer::testChangedFileIsReloaded() {
  const QString path = write("live.csv", "a;b\n1;2\n");
  CsvViewer viewer;
  QVERIFY(viewer.loadFile(path));
  auto *table = viewer.findChild<QTableView *>();
  QVERIFY(table);
  const int before = table->model()->rowCount();
  write("live.csv", "a;b\n1;2\n3;4\n5;6\n");
  QTRY_COMPARE(table->model()->rowCount(), before + 2);
}

void TestCsvViewer::testAChangedFileKeepsTheReadersPlace() {
  QByteArray data = "name,amount\n";
  for (int i = 0; i < 2000; ++i)
    data += "row" + QByteArray::number(i) + ',' + QByteArray::number(i) + '\n';
  const QString path = write("log.csv", data);
  CsvViewer viewer;
  viewer.resize(500, 400);
  viewer.show();
  QVERIFY(viewer.loadFile(path));
  auto *table = viewer.findChild<QTableView *>();
  table->setColumnWidth(0, 333);
  table->setCurrentIndex(table->model()->index(1500, 1));
  const int top = table->rowAt(0);
  QVERIFY(top > 1000);
  write("log.csv", data + "last,1\n");
  QTRY_COMPARE(table->model()->rowCount(), 2001);
  QCOMPARE(table->currentIndex().row(), 1500);
  QCOMPARE(table->currentIndex().column(), 1);
  QCOMPARE(table->rowAt(0), top);
  QCOMPARE(table->columnWidth(0), 333);
}

QTEST_MAIN(TestCsvViewer)

#include "test_csvviewer.moc"
