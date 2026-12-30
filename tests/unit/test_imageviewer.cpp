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
  void initTestCase();
  void testSupportedFormats();
  void testLoadValidImage();
  void testZoomFunctions_data();
  void testZoomFunctions();
  void testFitOutsideManualZoomLimits();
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

void TestImageViewer::testZoomFunctions_data() {
  QTest::addColumn<bool>("zoomIn");
  QTest::addColumn<double>("expectedScale");
  QTest::addColumn<QString>("expectedLabel");

  QTest::newRow("zoom in") << true << 10.0 << QString("1000%");
  QTest::newRow("zoom out") << false << 0.1 << QString("10%");
}

void TestImageViewer::testZoomFunctions() {
  QFETCH(bool, zoomIn);
  QFETCH(double, expectedScale);
  QFETCH(QString, expectedLabel);

  ImageViewer viewer;
  QVERIFY(viewer.loadImage(testImagePath));
  auto *view = viewer.findChild<QGraphicsView *>();
  QVERIFY(view);
  viewer.actualSize();
  QLabel *zoomLabel = nullptr;
  for (auto *label : viewer.findChildren<QLabel *>()) {
    if (label->text() == "100%") {
      zoomLabel = label;
      break;
    }
  }
  QVERIFY(zoomLabel);

  const auto zoom = zoomIn ? &ImageViewer::zoomIn : &ImageViewer::zoomOut;
  for (int step = 0; step < 11; ++step)
    (viewer.*zoom)();

  for (int step = 0; step < 2; ++step) {
    QCOMPARE(view->transform().m11(), expectedScale);
    QCOMPARE(view->transform().m22(), expectedScale);
    QCOMPARE(zoomLabel->text(), expectedLabel);
    (viewer.*zoom)();
  }

  viewer.actualSize();
  QCOMPARE(view->transform(), QTransform());
  QCOMPARE(zoomLabel->text(), QString("100%"));
}

void TestImageViewer::testFitOutsideManualZoomLimits() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath("small.png");
  QImage image(10, 10, QImage::Format_RGB32);
  image.fill(Qt::red);
  QVERIFY(image.save(path));

  ImageViewer viewer;
  viewer.resize(400, 400);
  QVERIFY(viewer.loadImage(path));
  auto *view = viewer.findChild<QGraphicsView *>();
  QVERIFY(view);
  viewer.show();
  viewer.fitToWindow();
  QVERIFY(view->transform().m11() > 10.0);

  viewer.zoomOut();
  QCOMPARE(view->transform().m11(), 10.0);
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

QTEST_MAIN(TestImageViewer)

#include "test_imageviewer.moc"
