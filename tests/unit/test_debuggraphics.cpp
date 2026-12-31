#include "core/textarea.h"
#include "dap/graphicsdata.h"
#include "dap/graphicsreader.h"
#include "ui/panels/debuggraphicspanel.h"
#include "ui/panels/debuggraphicsview.h"
#include "ui/panels/debugpanel.h"
#include "ui/panels/debugvalueformatter.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QTableWidget>
#include <QTextBlock>
#include <QtTest>
#include <limits>

using namespace DebugGraphics;

class TestDebugGraphics : public QObject {
  Q_OBJECT

private slots:
  void glSymbols();
  void simplePathsOnly();
  void transformAndClip();
  void clipBeforeDivide();
  void invalidGeometry();
  void pixelBounds();
  void pixelLayout();
  void changedPixels();
  void readsAreAtomic();
  void clientDestroyed();
  void resizeWhilePaused();
  void graphicsTabLifecycle();
  void layoutAndLiveRefresh();
  void viewportNavigation();
  void selectClippedGeometry();
  void probePinnedPixels();
};

void TestDebugGraphics::glSymbols() {
  using DebugValueFormatter::withGLSymbol;
  QCOMPARE(withGLSymbol("glError", "const GLenum", "0"),
           QString("GL_NO_ERROR (0)"));
  QCOMPARE(withGLSymbol("draw.gl_error", "GLenum", "1282"),
           QString("GL_INVALID_OPERATION (1282)"));
  QCOMPARE(withGLSymbol("fbStatus", "GLenum", "0x8cd6"),
           QString("GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT (0x8cd6)"));
  QCOMPARE(withGLSymbol("primitive", "GLenum", "0"), QString("0"));
  QCOMPARE(withGLSymbol("glError", "GLenum *", "0"), QString("0"));
  QCOMPARE(withGLSymbol("glError", "int", "1280"), QString("1280"));
  QCOMPARE(withGLSymbol("glError", "GLenum", "99"), QString("99"));
}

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

void TestDebugGraphics::clientDestroyed() {
  DebugGraphicsPanel panel;
  auto *input = panel.findChild<QLineEdit *>("debugGraphicsVertices");
  auto *read = panel.findChild<QPushButton *>("debugGraphicsRead");
  QVERIFY(input && read);
  {
    DapClient client;
    DapVariable local;
    local.name = "positions";
    panel.setFrameContext(&client, 100);
    panel.suggestInputs({local});
    QCOMPARE(input->text(), local.name);
    QVERIFY(read->isEnabled());
  }
  QVERIFY(input->text().isEmpty());
  QVERIFY(!read->isEnabled());

  Reader reader;
  QSignalSpy ready(&reader, &Reader::ready);
  {
    DapClient client;
    QVERIFY(client.start(adapter(), {"--stop-on-launch"}));
    QTRY_COMPARE(client.state(), DapClient::State::Ready);
    client.launch(QJsonObject{{"program", "test"}});
    QTRY_COMPARE(client.state(), DapClient::State::Stopped);
    Inputs inputs;
    inputs.pixels = "glPixels";
    QSignalSpy failed(&reader, &Reader::failed);
    reader.read(&client, 1, inputs);
    QCOMPARE(failed.size(), 1);
    QVERIFY(failed.first().first().toString().contains("cannot read memory"));
    inputs.pixels.clear();
    inputs.vertices = "glPositions";
    reader.read(&client, 1, inputs);
    QVERIFY(reader.busy());
  }
  QVERIFY(!reader.busy());
  QVERIFY(ready.isEmpty());
}

void TestDebugGraphics::resizeWhilePaused() {
  TextArea editor;
  editor.resize(720, 480);
  editor.setPlainText(QStringLiteral("draw();\n").repeated(100));
  const QTextCursor stop(editor.document()->findBlockByNumber(49));
  editor.setTextCursor(stop);
  editor.setDebugExecutionLine(50);
  editor.centerCursor();
  QVERIFY(editor.viewport()->rect().contains(editor.cursorRect()));

  // Growing the Debug dock should leave the paused statement on screen.
  editor.resize(720, 118);
  QVERIFY(editor.viewport()->rect().contains(editor.cursorRect()));
  QCOMPARE(editor.textCursor().position(), stop.position());

  // Respect an intentional scroll to another part of the function.
  editor.resize(720, 480);
  editor.verticalScrollBar()->setValue(0);
  QVERIFY(editor.cursorRect().top() > editor.viewport()->height());
  editor.resize(720, 118);
  QCOMPARE(editor.verticalScrollBar()->value(), 0);

  editor.resize(720, 480);
  editor.verticalScrollBar()->setValue(65);
  const int scrolled = editor.verticalScrollBar()->value();
  QVERIFY(editor.cursorRect().bottom() < 0);
  editor.resize(720, 118);
  QCOMPARE(editor.verticalScrollBar()->value(), scrolled);
}

void TestDebugGraphics::graphicsTabLifecycle() {
  DapClient client, python;
  client.setAdapterMetadata("cppdbg-gdb", "cppdbg");
  python.setAdapterMetadata("debugpy", "python");
  DebugPanel panel;
  panel.applyTheme(Theme());
  panel.resize(1160, 460);
  panel.show();
  auto *page = panel.findChild<DebugGraphicsPanel *>();
  auto *view = panel.findChild<DebugGraphicsView *>();
  auto *input = panel.findChild<QLineEdit *>("debugGraphicsPixels");
  auto *pin = panel.findChild<QPushButton *>("debugGraphicsPin");
  auto *read = panel.findChild<QPushButton *>("debugGraphicsRead");
  auto *status = panel.findChild<QLabel *>("debugGraphicsStatus");
  QToolButton *tab = nullptr, *console = nullptr, *threads = nullptr,
              *stack = nullptr;
  for (auto *button : panel.findChildren<QToolButton *>("debugInspectorTab")) {
    if (button->text() == "OpenGL")
      tab = button;
    if (button->text() == "Console")
      console = button;
    if (button->text() == "Concurrency")
      threads = button;
    if (button->text() == "Stack")
      stack = button;
  }
  QVERIFY(page && view && input && pin && read && status && tab && console &&
          threads && stack);
  QVERIFY(!tab->isVisible());
  panel.setDapClient(&client);
  QVERIFY(tab->isVisible());
  QVERIFY(client.start(adapter(), arguments));
  QTRY_COMPARE(client.state(), DapClient::State::Ready);
  client.launch(QJsonObject{{"program", "test"}});
  QTRY_VERIFY(read->isEnabled());
  auto *tree = panel.findChild<QTreeWidget *>("debugVariablesTree");
  QTRY_VERIFY(tree->topLevelItemCount() > 0 &&
              tree->topLevelItem(0)->childCount() > 0);
  const QPersistentModelIndex row =
      tree->indexFromItem(tree->topLevelItem(0)->child(0));
  QMenu menu;
  page->addInputMenu(menu, "mesh.update()", row);
  QVERIFY(menu.isEmpty());
  page->addInputMenu(menu, "((scene).meshes)[0].image", row);
  QVERIFY(!menu.isEmpty());
  auto *select = menu.actions().first()->menu();
  QVERIFY(select && select->actions().size() == 4);
  select->actions().last()->trigger();
  QVERIFY(page->isVisible());
  QCOMPARE(input->text(), QString("scene.meshes[0].image"));
  QVERIFY(!pin->isEnabled());
  input->selectAll();
  QTest::keyClicks(input, "glPixels");
  read->click();
  QTRY_VERIFY(pin->isEnabled());
  pin->click();
  QCOMPARE(view->image().size(), QSize(2, 2));
  QCOMPARE(view->changedPixels(), 0);

  input->selectAll();
  QTest::keyClicks(input, "glTruncated");
  read->click();
  QTRY_VERIFY(status->text().contains("Incomplete pixel buffer"));
  QCOMPARE(view->image().pixel(1, 0), qRgba(12, 13, 14, 15));
  QVERIFY(pin->isChecked());
  input->selectAll();
  QTest::keyClicks(input, "glGetError()");
  read->click();
  QVERIFY(status->text().contains("variable, field or constant index"));
  QVERIFY(read->isEnabled());

  // Both of the pages after Console must still open when it is detached.
  QAction *detach = nullptr;
  for (auto *action : panel.findChildren<QAction *>())
    if (action->text() == "Detach")
      detach = action;
  QVERIFY(detach);
  detach->trigger();
  threads->click();
  QVERIFY(!page->isVisible());
  tab->click();
  QVERIFY(page->isVisible());
  console->click();
  QVERIFY(page->isVisible() && tab->isChecked());
  detach->trigger();
  tab->click();
  QVERIFY(page->isVisible());

  // OpenGL drivers create worker threads. Resuming the whole process must
  // remove the last stop's "Paused" label next to the "Running" status.
  auto *selector = panel.findChild<QComboBox *>("debugThreadSelector");
  QVERIFY(selector);
  client.threadsReceived({{1, "PaperBoat"}, {2, "worker"}});
  QVERIFY(selector->isVisible());
  QVERIFY(selector->currentText().contains("Paused"));
  QVERIFY(!stack->text().contains('/'));
  QVERIFY(stack->accessibleDescription().contains("Process threads (2)"));
  client.continueExecution(1);
  QTRY_COMPARE(client.state(), DapClient::State::Running);
  QVERIFY(!selector->isVisible());
  QCOMPARE(selector->count(), 0);
  QCOMPARE(stack->text(), QString("Stack"));
  QVERIFY(stack->toolTip().isEmpty());
  QVERIFY(pin->isChecked() && status->text().contains("Snapshot"));

  panel.setDapClient(&python);
  QVERIFY(!tab->isVisible() && !page->isVisible());
  QVERIFY(input->text().isEmpty() && view->image().isNull());
  QVERIFY(!pin->isChecked() && !pin->isEnabled());
  client.stop(true);
}

void TestDebugGraphics::layoutAndLiveRefresh() {
  DapClient client;
  QVERIFY(client.start(adapter(), arguments));
  QTRY_COMPARE(client.state(), DapClient::State::Ready);
  client.launch(QJsonObject{{"program", "test"}});
  QTRY_COMPARE(client.state(), DapClient::State::Stopped);
  client.getStackTrace(client.currentThreadId());
  QTRY_VERIFY(!client.cachedStackFrames(client.currentThreadId()).isEmpty());
  const auto frame = client.cachedStackFrames(client.currentThreadId()).first();
  DebugGraphicsPanel panel;
  panel.applyTheme(Theme());
  panel.resize(1420, 450);
  panel.show();
  panel.setFrameContext(&client, frame.id);
  auto *layout = panel.findChild<QPushButton *>("debugGraphicsLayout");
  auto *read = panel.findChild<QPushButton *>("debugGraphicsRead");
  auto *live = panel.findChild<QCheckBox *>("debugGraphicsLive");
  auto *points = panel.findChild<QTableWidget *>("debugGraphicsPointTable");
  auto *matrix = panel.findChild<QTableWidget *>("debugGraphicsMatrixTable");
  auto *status = panel.findChild<QLabel *>("debugGraphicsStatus");
  auto *basis = panel.findChild<QLabel *>("debugGraphicsBasis");
  auto *vertices = panel.findChild<QLineEdit *>("debugGraphicsVertices");
  auto *transform = panel.findChild<QLineEdit *>("debugGraphicsMatrix");
  auto *view = panel.findChild<DebugGraphicsView *>();
  QVERIFY(layout && read && live && points && matrix && status && basis &&
          vertices && transform && view);
  QTest::keyClicks(vertices, "glPositions");
  QTest::keyClicks(transform, "glTransform");
  bool configured = false;
  QTimer::singleShot(0, &panel, [&]() {
    auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
    if (!dialog)
      return;
    const auto spins = dialog->findChildren<QSpinBox *>();
    auto *buttons = dialog->findChild<QDialogButtonBox *>();
    auto *order = dialog->findChild<QComboBox *>();
    if (spins.size() < 3 || !buttons || !order) {
      dialog->reject();
      return;
    }
    spins.at(0)->setValue(2);
    spins.at(1)->setValue(3);
    order->setCurrentIndex(1);
    configured = true;
    buttons->button(QDialogButtonBox::Ok)->click();
  });
  layout->click();
  QVERIFY(configured);
  read->click();
  QVERIFY(!read->isEnabled());
  panel.dataChanged();
  QVERIFY(read->isEnabled());
  QVERIFY(status->text().contains("Values changed"));
  read->click();
  QTRY_VERIFY(read->isEnabled());
  QCOMPARE(points->rowCount(), 3);
  QCOMPARE(points->item(2, 1)->text(), QString("2"));
  QCOMPARE(matrix->item(0, 3)->text(), QString("2"));
  QVERIFY(!status->isVisible());
  QVERIFY(read->mapTo(&panel, QPoint()).y() <
          view->mapTo(&panel, QPoint()).y());
  panel.resize(1420, 165);
  QTRY_VERIFY(read->mapTo(&panel, QPoint()).x() <
              view->mapTo(&panel, QPoint()).x());
  panel.resize(1420, 500);
  QTRY_VERIFY(read->mapTo(&panel, QPoint()).y() <
              view->mapTo(&panel, QPoint()).y());

  live->setChecked(false);
  panel.dataChanged();
  QVERIFY(status->text().contains("Snapshot"));
  QVERIFY(read->isEnabled());
  live->setChecked(true);
  QVERIFY(!read->isEnabled());
  QTRY_VERIFY(read->isEnabled());
  QVERIFY(!status->isVisible());
  panel.setFrameContext(&client, frame.id + 1);
  QVERIFY(status->text().contains("different function or thread"));
  panel.hide();
  panel.setFrameContext(&client, frame.id);
  QVERIFY(read->isEnabled());
  panel.show();
  QTRY_VERIFY(!status->isVisible());

  // A matrix on its own describes the origin and three basis directions.
  points->setCurrentCell(2, 0);
  vertices->selectAll();
  QTest::keyClick(vertices, Qt::Key_Backspace);
  read->click();
  QTRY_VERIFY(basis->isVisible());
  QVERIFY(basis->text().contains("Origin → (2, 0, 0, 1)"));
  QVERIFY(!view->isVisible());
  QCOMPARE(points->rowCount(), 0);
  QCOMPARE(matrix->item(0, 4)->text(), QString("2"));
  client.stop(true);
}

void TestDebugGraphics::viewportNavigation() {
  DebugGraphicsView view(nullptr);
  view.resize(600, 400);
  view.show();
  Snapshot draw;
  draw.positions = {{-1, -1, 0, 1}, {1, -1, 0, 1}, {0, 1, 0, 1}};
  draw.image = QImage(16, 8, QImage::Format_ARGB32);
  draw.image.fill(qRgb(100, 120, 255));
  view.setDraw(Projection(draw), draw.image);
  const QRectF fit = view.viewportRect();
  QTest::keyClick(&view, Qt::Key_Plus);
  QVERIFY(view.viewportRect().width() > fit.width());
  const auto center = view.viewportRect().center();
  QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, QPoint(250, 150));
  QTest::mouseMove(&view, QPoint(270, 180));
  QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, QPoint(270, 180));
  QCOMPARE(view.viewportRect().center(), center + QPointF(20, 30));
  QTest::keyClick(&view, Qt::Key_Home);
  QCOMPARE(view.viewportRect(), fit);
  QSignalSpy vertex(&view, &DebugGraphicsView::vertexPicked);
  QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier,
                    fit.bottomLeft().toPoint());
  QCOMPARE(vertex.size(), 1);
  QCOMPARE(vertex.first().first().toInt(), 0);
}

void TestDebugGraphics::selectClippedGeometry() {
  DebugGraphicsView view(nullptr);
  view.resize(420, 300);
  view.show();
  Snapshot draw;
  // The tip is at x/w = 2. A 512 pixel viewport ends 256 pixels before it.
  draw.positions = {{1.5, -0.5, 0, 1}, {2.5, -0.5, 0, 1}, {4, 1, 0, 2}};
  draw.image = QImage(512, 288, QImage::Format_ARGB32);
  draw.image.fill(Qt::black);
  view.setDraw(Projection(draw), draw.image);
  QSignalSpy faces(&view, &DebugGraphicsView::trianglePicked);
  QSignalSpy probe(&view, &DebugGraphicsView::probeChanged);
  const auto screen = [&view](double x, double y) {
    const auto frame = view.viewportRect();
    return (frame.center() +
            QPointF(x * frame.width() / 2, -y * frame.height() / 2))
        .toPoint();
  };
  QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, screen(2, 0));
  QCOMPARE(faces.size(), 1);
  QCOMPARE(faces.first().first().toInt(), 0);
  view.selectVertex(2);
  QTest::mouseMove(&view, screen(2, 0.5));
  QTRY_VERIFY(!probe.isEmpty());
  QVERIFY(probe.last().first().toString().contains("256 px beyond viewport"));
  QVERIFY(!probe.last().first().toString().contains("RGBA"));

  QTest::keyClick(&view, Qt::Key_Minus);
  probe.clear();
  QTest::mouseMove(&view, screen(2, 0.5));
  QTRY_VERIFY(!probe.isEmpty());
  QVERIFY(probe.last().first().toString().contains("256 px beyond viewport"));
  view.fit();
  view.setDraw(Projection(draw), {});
  probe.clear();
  QTest::mouseMove(&view, screen(2, 0.5));
  QTRY_VERIFY(!probe.isEmpty());
  QVERIFY(probe.last().first().toString().contains("1 NDC beyond viewport"));

  // Measure vertical gaps against height, even for a non-square image.
  draw.positions[2] = {0, 1.5, 0, 1};
  view.setDraw(Projection(draw), draw.image);
  probe.clear();
  QTest::mouseMove(&view, screen(0, 1.5));
  QTRY_VERIFY(!probe.isEmpty());
  QVERIFY(probe.last().first().toString().contains("72 px beyond viewport"));

  // A face clipped in depth can overlap a visible one. Pick the visible
  // surface first, independent of the order of the input triangles.
  draw.positions = {{-1, -1, 2, 1}, {1, -1, 2, 1}, {0, 1, 2, 1},
                    {-1, -1, 0, 1}, {1, -1, 0, 1}, {0, 1, 0, 1}};
  view.setDraw(Projection(draw), {});
  QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, screen(0, 0));
  QCOMPARE(faces.size(), 2);
  QCOMPARE(faces.last().first().toInt(), 1);
}

void TestDebugGraphics::probePinnedPixels() {
  DebugGraphicsView view(nullptr);
  view.resize(600, 400);
  view.show();
  QImage image(2, 2, QImage::Format_ARGB32);
  image.fill(qRgba(5, 6, 8, 0));
  view.setDraw({}, image);
  view.pin(true);
  image.setPixel(0, 1, qRgba(20, 2, 8, 150));
  view.setDraw({}, image);
  QCOMPARE(view.changedPixels(), 1);
  view.setMode(DebugGraphicsView::Difference);
  const QRectF fit = view.viewportRect();
  const auto sample =
      fit.center() + QPointF(-fit.width() / 4, fit.height() / 4);
  QSignalSpy probe(&view, &DebugGraphicsView::probeChanged);
  QTest::mouseMove(&view, sample.toPoint());
  QTRY_VERIFY(!probe.isEmpty());
  const auto text = probe.last().first().toString();
  QVERIFY(text.contains("Pixel (0, 0)"));
  QVERIFY(text.contains("Pinned RGBA 5, 6, 8, 0 → current 20, 2, 8, 150"));
  QVERIFY(text.contains("Absolute change 15, 4, 0, 150"));
  view.setMode(DebugGraphicsView::Alpha);
  const QImage alpha = view.grab().toImage();
  QCOMPARE(alpha.pixelColor((sample * alpha.devicePixelRatio()).toPoint()),
           QColor(150, 150, 150));
  view.pin(false);
  QCOMPARE(view.changedPixels(), -1);
}

QTEST_MAIN(TestDebugGraphics)
#include "test_debuggraphics.moc"
