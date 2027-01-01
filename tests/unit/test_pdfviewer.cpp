#include "ui/viewers/pdfviewer.h"
#include <QApplication>
#include <QFile>
#include <QLabel>
#include <QPainter>
#include <QPdfDocument>
#include <QPdfPageNavigator>
#include <QPdfView>
#include <QPdfWriter>
#include <QScrollBar>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>

namespace {
QLabel *findLabelByPrefix(PdfViewer &viewer, const QString &prefix) {
  const auto labels = viewer.findChildren<QLabel *>();
  for (QLabel *label : labels) {
    if (label && label->text().startsWith(prefix)) {
      return label;
    }
  }
  return nullptr;
}

QLabel *findLabelBySuffix(PdfViewer &viewer, const QString &suffix) {
  const auto labels = viewer.findChildren<QLabel *>();
  for (QLabel *label : labels) {
    if (label && label->text().endsWith(suffix)) {
      return label;
    }
  }
  return nullptr;
}

void writePdf(const QString &path, int pages) {
  QPdfWriter writer(path);
  QPainter painter(&writer);
  for (int page = 1; page <= pages; ++page) {
    painter.drawText(1000, 1000, QString("Page %1").arg(page));
    if (page < pages)
      writer.newPage();
  }
}
} // namespace

class TestPdfViewer : public QObject {
  Q_OBJECT

private slots:
  void testPageAndZoomFollowTheView();
  void testReloadKeepsThePage();
  void testSupportedFormats();
  void testZoomFunctions();
  void testNavigationFunctions();
};

void TestPdfViewer::testSupportedFormats() {

  QVERIFY(PdfViewer::isSupportedPdfFormat("pdf"));
  QVERIFY(PdfViewer::isSupportedPdfFormat("PDF"));
  QVERIFY(PdfViewer::isSupportedPdfFormat("Pdf"));

  QVERIFY(!PdfViewer::isSupportedPdfFormat("txt"));
  QVERIFY(!PdfViewer::isSupportedPdfFormat("png"));
  QVERIFY(!PdfViewer::isSupportedPdfFormat("doc"));
  QVERIFY(!PdfViewer::isSupportedPdfFormat("docx"));
  QVERIFY(!PdfViewer::isSupportedPdfFormat("html"));
}

void TestPdfViewer::testZoomFunctions() {
  PdfViewer viewer;
  auto *pdfView = viewer.findChild<QPdfView *>();
  QVERIFY(pdfView != nullptr);

  viewer.zoomIn();
  QCOMPARE(pdfView->zoomMode(), QPdfView::ZoomMode::Custom);
  QVERIFY(qFuzzyCompare(pdfView->zoomFactor(), 1.25));

  viewer.zoomOut();
  QVERIFY(qFuzzyCompare(pdfView->zoomFactor(), 1.0));
  QLabel *zoomLabel = findLabelBySuffix(viewer, "%");
  QVERIFY(zoomLabel != nullptr);
  QCOMPARE(zoomLabel->text(), QString("100%"));

  viewer.fitPage();
  QCOMPARE(pdfView->zoomMode(), QPdfView::ZoomMode::FitInView);

  viewer.fitWidth();
  QCOMPARE(pdfView->zoomMode(), QPdfView::ZoomMode::FitToWidth);
}

void TestPdfViewer::testNavigationFunctions() {
  PdfViewer viewer;
  auto *pageSpinBox = viewer.findChild<QSpinBox *>();
  QVERIFY(pageSpinBox != nullptr);

  viewer.goToPage(1);
  QCOMPARE(pageSpinBox->value(), 1);

  viewer.previousPage();
  QCOMPARE(pageSpinBox->value(), 1);

  viewer.nextPage();
  QCOMPARE(pageSpinBox->value(), 1);

  QLabel *pageLabel = findLabelByPrefix(viewer, "Page ");
  QVERIFY(pageLabel != nullptr);
  QCOMPARE(pageLabel->text(), QString("Page 1 of 0"));
}

void TestPdfViewer::testPageAndZoomFollowTheView() {
  QTemporaryDir dir;
  const QString path = dir.filePath("a.pdf");
  writePdf(path, 3);
  PdfViewer viewer;
  viewer.resize(500, 700);
  viewer.show();
  QVERIFY(viewer.loadPdf(path));
  auto *view = viewer.findChild<QPdfView *>();
  auto *spin = viewer.findChild<QSpinBox *>();
  QVERIFY(view && spin);
  view->pageNavigator()->jump(2, {});
  QTRY_COMPARE(spin->value(), 3);

  viewer.fitWidth();
  QVERIFY(!findLabelBySuffix(viewer, "%"));
  viewer.zoomIn();
  const double wide = view->zoomFactor();
  viewer.resize(300, 700);
  QCoreApplication::processEvents();
  viewer.fitWidth();
  viewer.zoomIn();
  // Zooming goes on from the size on screen, not from an old factor.
  QVERIFY2(view->zoomFactor() < wide,
           qPrintable(QString("%1 %2").arg(view->zoomFactor()).arg(wide)));
}

void TestPdfViewer::testReloadKeepsThePage() {
  QTemporaryDir dir;
  const QString path = dir.filePath("a.pdf");
  writePdf(path, 3);
  PdfViewer viewer;
  viewer.resize(500, 700);
  viewer.show();
  QVERIFY(viewer.loadPdf(path));
  auto *view = viewer.findChild<QPdfView *>();
  viewer.zoomIn();
  QCoreApplication::processEvents();
  view->pageNavigator()->jump(1, {});
  auto *vertical = view->verticalScrollBar();
  vertical->setValue(vertical->value() + 70);
  const int position = vertical->value();
  QVERIFY(position > 0);
  const double zoom = view->zoomFactor();
  writePdf(path, 5);
  QTRY_COMPARE(view->document()->pageCount(), 5);
  QTRY_COMPARE(view->pageNavigator()->currentPage(), 1);
  QCOMPARE(viewer.findChild<QSpinBox *>()->value(), 2);
  QCOMPARE(vertical->value(), position);
  QCOMPARE(view->zoomMode(), QPdfView::ZoomMode::Custom);
  QCOMPARE(view->zoomFactor(), zoom);

  // The old document must still render pages when the next build has
  // truncated its output and has yet to write the final PDF trailer.
  const QImage page = view->document()->render(4, QSize(300, 400));
  QVERIFY(!page.isNull());
  writePdf(path, 2);
  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadWrite));
  const auto trailer = file.readAll().lastIndexOf("%%EOF");
  QVERIFY(trailer > 0);
  QVERIFY(file.resize(trailer));
  file.close();
  QTest::qWait(700);
  QCOMPARE(view->document()->pageCount(), 5);
  QCOMPARE(view->document()->render(4, QSize(300, 400)), page);
  QCOMPARE(vertical->value(), position);

  // A later successful build can also replace the whole output file.
  const QString replacement = dir.filePath("new.pdf");
  writePdf(replacement, 1);
  QVERIFY(QFile::remove(path));
  QVERIFY(QFile::rename(replacement, path));
  QTRY_COMPARE(view->document()->pageCount(), 1);
  QCOMPARE(view->pageNavigator()->currentPage(), 0);
  QCOMPARE(viewer.findChild<QSpinBox *>()->value(), 1);
  QVERIFY(findLabelByPrefix(viewer, "Page 1 of 1"));
  QCOMPARE(view->zoomFactor(), zoom);

  writePdf(path, 3);
  QTRY_COMPARE(view->document()->pageCount(), 3);
}

QTEST_MAIN(TestPdfViewer)

#include "test_pdfviewer.moc"
