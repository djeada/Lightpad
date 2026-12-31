#include "dap/graphicsdata.h"
#include "dap/graphicsreader.h"

#include <QtTest>
#include <limits>

using namespace DebugGraphics;

class TestDebugGraphics : public QObject {
  Q_OBJECT

private slots:
  void simplePathsOnly();
  void transformAndClip();
  void clipBeforeDivide();
  void invalidGeometry();
  void pixelBounds();
  void pixelLayout();
  void changedPixels();
  void readsAreAtomic();
};

void TestDebugGraphics::simplePathsOnly() {
  Inputs inputs;
  QVERIFY(!inputs.validate().isEmpty());
  inputs.indices = "indices";
  QVERIFY(!inputs.validate().isEmpty());
  inputs.vertices = "this->meshes[12].vertices";
  inputs.matrix = "Scene::mvp";
  inputs.pixels = "frame[0]";
  QVERIFY(inputs.validate().isEmpty());
  for (const char *name :
       {"glGetError()", "f(x)", "a++", "a[--counter]", "x = 0", "p.name()",
        "x[0]; g()", "(*f)()", "a[b]", "x[-1]", "name\ncommand", "name\n"}) {
    inputs.vertices = name;
    QVERIFY2(!inputs.validate().isEmpty(), name);
  }
  inputs.vertices = "xyz";
  inputs.stride = 2;
  QVERIFY(!inputs.validate().isEmpty());
  inputs.stride = 6;
  inputs.offset = 3;
  QVERIFY(inputs.validate().isEmpty());
  inputs.offset = 4;
  QVERIFY(!inputs.validate().isEmpty());
  inputs.offset = -1;
  QVERIFY(!inputs.validate().isEmpty());
}

void TestDebugGraphics::transformAndClip() {
  Snapshot scene;
  scene.positions = {{-0.5, -0.5, 0, 1}, {0.5, -0.5, 0, 1}, {0, 0.5, 0, 1}};
  const Projection original(scene);
  QCOMPARE(original.vertices.first().description(), QString("Inside"));
  QCOMPARE(original.triangles.size(), 1);
  QCOMPARE(original.triangles.first().signedArea, 0.5);
  QCOMPARE(original.clockwise, 0);
  scene.indices = {2, 1, 0};
  QCOMPARE(Projection(scene).clockwise, 1);
  scene.matrix.translate(0.75f, 0.0f);
  const Projection partial(scene);
  QCOMPARE(partial.partial, 1);
  QCOMPARE(partial.triangles.first().clipped.size(), 4);
  QCOMPARE(partial.vertices.at(1).outside, int(Right));
  QCOMPARE(partial.commonPlanes, 0);
  scene.matrix.translate(1.25f, 0.0f);
  const Projection outside(scene);
  QCOMPARE(outside.clipped, 1);
  QCOMPARE(outside.commonPlanes, int(Right));
  QVERIFY(outside.summary().contains("x > w"));
  QVERIFY(outside.summary().startsWith("Triangle outside"));
  scene.indices << 0;
  QVERIFY(Projection(scene).summary().contains("unused"));
  QCOMPARE(outside.vertices.at(0).ndc(), QPointF(1.5, -0.5));
}

void TestDebugGraphics::clipBeforeDivide() {
  Snapshot scene;
  scene.positions = {{-4, -4, 0, 1}, {4, -4, 0, 1}, {0, 4, 0, 1}};
  const Projection covers(scene);
  QCOMPARE(covers.partial, 1);
  QCOMPARE(covers.triangles.first().signedArea, 4.0);
  scene.positions[2] = {0, 0.5, 0, -0.1f};
  const Projection behind(scene);
  QVERIFY(!behind.vertices[2].projectable());
  QCOMPARE(behind.vertices[2].description(), QString("Behind eye"));
  QCOMPARE(behind.partial, 1);
  for (const auto &point : behind.triangles.first().clipped) {
    QVERIFY(qAbs(point.x()) <= 1.00001);
    QVERIFY(qAbs(point.y()) <= 1.00001);
  }

  scene.positions = {{0, 0, -1, 1}, {0.5, 0, 0, 1}, {0, 0.5, 2, 1}};
  const Projection depth(scene);
  QCOMPARE(depth.vertices[0].outside, 0);
  QCOMPARE(depth.vertices[2].outside, int(Far));
  QCOMPARE(depth.partial, 1);
}

void TestDebugGraphics::invalidGeometry() {
  Snapshot scene;
  scene.positions = {{0, 0, 0, 1}, {1, 0, 0, 1}, {1, 0, 0, 1}};
  QCOMPARE(Projection(scene).degenerate, 1);
  scene.indices = {0, 1, 2, 1};
  QCOMPARE(Projection(scene).remainder, 1);
  scene.indices[2] = 3;
  const Projection invalidIndex(scene);
  QVERIFY(invalidIndex.error.contains("[2]"));
  QVERIFY(invalidIndex.triangles.isEmpty());
  scene.indices.clear();
  scene.positions[1].setW(0);
  QVERIFY(!Projection(scene).vertices[1].projectable());
  scene.positions[1].setX(std::numeric_limits<float>::quiet_NaN());
  const Projection nan(scene);
  QCOMPARE(nan.invalid, 1);
  QVERIFY(!nan.vertices[1].projectable());
  QVERIFY(nan.triangles.isEmpty());
}

void TestDebugGraphics::pixelBounds() {
  PixelLayout layout;
  Inputs inputs;
  for (const char *type :
       {"float [4][4]", "unsigned char *", "int", "GLubyte [16]", "char **",
        "GLubyte [2][2][3]", "char [2147483647][2147483647][4]"})
    QVERIFY2(!layout.resolve(type, inputs).isEmpty(), type);

  inputs.width = 3;
  inputs.height = 2;
  QVERIFY(!layout.resolve("unsigned char [16]", inputs).isEmpty());
  QVERIFY(layout.resolve("const unsigned char *", inputs).isEmpty());
  QCOMPARE(layout.byteCount, 24);
  inputs.rowBytes = 11;
  QVERIFY(!layout.resolve("uint8_t [24]", inputs).isEmpty());
  inputs.rowBytes = 12;
  QVERIFY(layout.resolve("std::uint8_t [24]", inputs).isEmpty());
  inputs.rowBytes = std::numeric_limits<int>::max();
  QVERIFY(!layout.resolve("GLubyte *", inputs).isEmpty());
  inputs.width = 8192;
  inputs.height = 8192;
  inputs.rowBytes = 0;
  QVERIFY(!layout.resolve("GLubyte *", inputs).isEmpty());
}

void TestDebugGraphics::pixelLayout() {
  PixelLayout layout;
  Inputs inputs;
  QVERIFY(layout.resolve("const GLubyte [2][1][4]", inputs).isEmpty());
  QCOMPARE(layout.width, 1);
  QCOMPARE(layout.height, 2);
  QCOMPARE(layout.rowBytes, 4);
  QVERIFY(layout.decode("short").isNull());
  const QByteArray bytes = QByteArray::fromHex("ff00007f0000ffff");
  const auto image = layout.decode(bytes);
  QCOMPARE(image.pixel(0, 1), qRgba(255, 0, 0, 127));
  QCOMPARE(image.pixel(0, 0), qRgb(0, 0, 255));
  inputs.format = Inputs::BGRA;
  inputs.bottomUp = false;
  QVERIFY(layout.resolve("const GLubyte [2][1][4]", inputs).isEmpty());
  QCOMPARE(layout.decode(bytes).pixel(0, 0), qRgba(0, 0, 255, 127));
  inputs.format = Inputs::RGB;
  inputs.rowBytes = 4;
  QVERIFY(!layout.resolve("unsigned char [2][3]", inputs).isEmpty());
  inputs.width = 1;
  inputs.height = 2;
  QVERIFY(layout.resolve("uint8_t [8]", inputs).isEmpty());
  QCOMPARE(layout.byteCount, 7); // No need to read padding after the last row.
  QCOMPARE(layout.decode(bytes.first(7)).pixel(0, 1), qRgb(0, 0, 255));
  inputs.format = Inputs::Red;
  inputs.rowBytes = 0;
  QVERIFY(layout.resolve("char [2]", inputs).isEmpty());
  QCOMPARE(layout.decode(bytes.first(2)).pixel(0, 0), qRgb(255, 255, 255));
}

void TestDebugGraphics::changedPixels() {
  QImage a(3, 1, QImage::Format_ARGB32);
  a.fill(qRgba(10, 20, 30, 0));
  QImage b = a;
  b.setPixel(0, 0, qRgba(10, 20, 30, 100));
  b.setPixel(2, 0, qRgba(5, 40, 30, 0));
  int changed = -1;
  const auto delta = difference(a, b, &changed);
  QCOMPARE(changed, 2);
  QCOMPARE(delta.pixel(0, 0), qRgb(100, 100, 100));
  QCOMPARE(delta.pixel(1, 0), qRgb(0, 0, 0));
  QCOMPARE(delta.pixel(2, 0), qRgb(5, 20, 0));
  QVERIFY(difference(a, b.scaled(5, 2), &changed).isNull());
  QCOMPARE(changed, 0);
}

namespace {
const auto adapter = [] {
  return QCoreApplication::applicationDirPath() + "/fakedap_adapter";
};
const QStringList arguments = {"--stop-on-launch", "--caps",
                               R"({"supportsReadMemoryRequest":true})"};
} // namespace

void TestDebugGraphics::readsAreAtomic() {
  DapClient client;
  Inputs inputs;
  inputs.vertices = "glPositions";
  inputs.stride = 3;
  inputs.components = 2;
  inputs.matrix = "glTransform";
  inputs.rowMajor = true;
  inputs.pixels = "glPixels";
  Reader reader;
  QSignalSpy read(&reader, &Reader::ready);
  QSignalSpy failed(&reader, &Reader::failed);
  reader.read(&client, 1, inputs);
  QCOMPARE(failed.size(), 1);
  QVERIFY(!reader.busy());
  failed.clear();

  QVERIFY(client.start(adapter(), arguments));
  QTRY_COMPARE(client.state(), DapClient::State::Ready);
  client.launch(QJsonObject{{"program", "test"}});
  QTRY_COMPARE(client.state(), DapClient::State::Stopped);
  reader.read(&client, 1, inputs);
  QTRY_COMPARE(read.size(), 1);
  QCOMPARE(failed.size(), 0);
  const auto draw = read.takeFirst().first().value<Snapshot>();
  QCOMPARE(draw.positions.size(), 3);
  QCOMPARE(draw.positions.at(2), QVector4D(0, 1, 0, 1));
  QCOMPARE(draw.matrix(0, 3), 2.0f);
  QCOMPARE(draw.image.pixel(1, 0), qRgba(12, 13, 14, 15));

  inputs.offset = 1;
  reader.read(&client, 1, inputs);
  QTRY_COMPARE(read.size(), 1);
  const auto shifted = read.takeFirst().first().value<Snapshot>();
  QCOMPARE(shifted.positions.at(2), QVector4D(1, 99, 0, 1));

  // The incomplete memory response cannot publish a half-updated draw.
  inputs.pixels = "glTruncated";
  reader.read(&client, 1, inputs);
  QTRY_COMPARE(failed.size(), 1);
  QVERIFY(
      failed.first().first().toString().contains("Incomplete pixel buffer"));
  QVERIFY(read.isEmpty());
  QVERIFY(!reader.busy());

  // Supersede one request before its first reply. Old errors and child
  // responses cannot leak into the new, matrix-only result.
  reader.read(&client, 1, inputs);
  inputs = {};
  inputs.matrix = "glTransform";
  reader.read(&client, 1, inputs);
  QTRY_COMPARE(read.size(), 1);
  const auto columnMajor = read.takeFirst().first().value<Snapshot>();
  QCOMPARE(columnMajor.matrix(3, 0), 2.0f);
  QVERIFY(columnMajor.positions.isEmpty() && columnMajor.image.isNull());
  QCOMPARE(failed.size(), 1);

  reader.read(&client, 1, inputs);
  QVERIFY(reader.busy());
  client.continueExecution(1);
  QVERIFY(!reader.busy());
  QTRY_COMPARE(client.state(), DapClient::State::Running);
  QVERIFY(read.isEmpty());
  client.stop(true);
}

QTEST_MAIN(TestDebugGraphics)
#include "test_debuggraphics.moc"
