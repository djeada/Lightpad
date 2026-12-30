#include "ui/viewers/imageviewer.h"
#include <QApplication>
#include <QImage>
#include <QLabel>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTest>

class TestImageViewer : public QObject {
  Q_OBJECT

private slots:
  void testShowsTheChangedFile();
  void testFitShowsTheActualZoom();
  void initTestCase();
  void testSupportedFormats();
  void testLoadValidImage();
  void testZoomFunctions();
  void cleanupTestCase();

private:
  QString testImagePath;
};

void TestImageViewer::initTestCase() {

  QTemporaryFile tempFile(QDir::tempPath() + "/test_image_XXXXXX.png");
  tempFile.setAutoRemove(false);
  if (tempFile.open()) {
    testImagePath = tempFile.fileName();
    QImage testImage(100, 100, QImage::Format_RGB32);
    testImage.fill(Qt::red);
    testImage.save(testImagePath, "PNG");
    tempFile.close();
  }
}

void TestImageViewer::cleanupTestCase() {

  if (!testImagePath.isEmpty() && QFile::exists(testImagePath)) {
    QFile::remove(testImagePath);
  }
}

void TestImageViewer::testSupportedFormats() {

  QVERIFY(ImageViewer::isSupportedImageFormat("png"));
  QVERIFY(ImageViewer::isSupportedImageFormat("PNG"));
  QVERIFY(ImageViewer::isSupportedImageFormat("jpg"));
  QVERIFY(ImageViewer::isSupportedImageFormat("jpeg"));
  QVERIFY(ImageViewer::isSupportedImageFormat("gif"));
  QVERIFY(ImageViewer::isSupportedImageFormat("bmp"));
  QVERIFY(ImageViewer::isSupportedImageFormat("webp"));
  QVERIFY(ImageViewer::isSupportedImageFormat("svg"));
  QVERIFY(ImageViewer::isSupportedImageFormat("ico"));
  QVERIFY(ImageViewer::isSupportedImageFormat("tiff"));

  QVERIFY(!ImageViewer::isSupportedImageFormat("txt"));
  QVERIFY(!ImageViewer::isSupportedImageFormat("cpp"));
  QVERIFY(!ImageViewer::isSupportedImageFormat("pdf"));
  QVERIFY(!ImageViewer::isSupportedImageFormat("html"));
}

void TestImageViewer::testLoadValidImage() {
  ImageViewer viewer;

  bool result = viewer.loadImage(testImagePath);
  QVERIFY(result);
  QCOMPARE(viewer.getFilePath(), testImagePath);
}

void TestImageViewer::testZoomFunctions() {
  ImageViewer viewer;

  QVERIFY(viewer.loadImage(testImagePath));
  auto *view = viewer.findChild<QGraphicsView *>();
  QVERIFY(view);
  const auto checkZoom = [&](double scale, const QString &percentage) {
    QCOMPARE(view->transform().m11(), scale);
    QCOMPARE(view->transform().m22(), scale);
    for (auto *label : viewer.findChildren<QLabel *>())
      if (label->text() == percentage)
        return;
    QFAIL("Expected zoom percentage was not displayed");
  };

  viewer.actualSize();
  for (int i = 0; i < 12; ++i)
    viewer.zoomIn();
  checkZoom(10.0, "1000%");

  viewer.actualSize();
  for (int i = 0; i < 12; ++i)
    viewer.zoomOut();
  checkZoom(0.1, "10%");

  viewer.fitToWindow();
  viewer.actualSize();
  checkZoom(1.0, "100%");
}

void TestImageViewer::testShowsTheChangedFile() {
  QTemporaryDir dir;
  const QString path = dir.filePath("plot.png");
  const auto draw = [&path](int size) {
    QImage image(size, size, QImage::Format_RGB32);
    image.fill(Qt::blue);
    return image.save(path);
  };
  QVERIFY(draw(20));
  ImageViewer viewer;
  QVERIFY(viewer.loadImage(path));
  const auto shows = [&viewer](const QString &size) {
    for (auto *label : viewer.findChildren<QLabel *>())
      if (label->text().contains(size))
        return true;
    return false;
  };
  QVERIFY(shows("20 x 20"));
  QVERIFY(draw(30));
  QTRY_VERIFY(shows("30 x 30"));

  // Many tools delete the old file first.
  QVERIFY(QFile::remove(path));
  QTest::qWait(700);
  QVERIFY(shows("30 x 30"));
  QVERIFY(draw(40));
  QTRY_VERIFY(shows("40 x 40"));
  QVERIFY(draw(50));
  QTRY_VERIFY(shows("50 x 50"));
}

void TestImageViewer::testFitShowsTheActualZoom() {
  ImageViewer viewer;
  viewer.resize(400, 400);
  QVERIFY(viewer.loadImage(testImagePath));
  viewer.show();
  viewer.fitToWindow();

  auto *view = viewer.findChild<QGraphicsView *>();
  QVERIFY(view);
  const double fitScale = view->transform().m11();
  const int percent = static_cast<int>(fitScale * 100);
  const QString expected = QString("%1%").arg(percent);
  for (auto *label : viewer.findChildren<QLabel *>()) {
    if (label->text().endsWith('%')) {
      QCOMPARE(label->text(), expected);
      viewer.zoomIn();
      QCOMPARE(view->transform().m11(), fitScale * 1.25);
      return;
    }
  }
  QFAIL("Zoom percentage label is missing");
}

QTEST_MAIN(TestImageViewer)

#include "test_imageviewer.moc"
