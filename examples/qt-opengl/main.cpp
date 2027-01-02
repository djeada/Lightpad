#include "scene.h"
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMatrix4x4>
#include <QVector3D>

class PaperBoat : public Scene {
  float boatX = 2.0f;

  void paintGL() override {
    // Positions in model space. Each group of three indices makes one face.
    const QVector3D vertices[] = {
        {-0.62f, -0.22f, 0}, {-0.33f, -0.53f, 0}, {0.35f, -0.53f, 0},
        {0.62f, -0.22f, 0},  {0.00f, -0.35f, 0},  {0.00f, 0.63f, 0},
        {-0.46f, -0.22f, 0}, {0.44f, -0.22f, 0},  {0.00f, -0.22f, 0},
    };
    const GLushort indices[] = {0, 1, 4, 1, 2, 4, 4, 2, 3,
                                0, 4, 3, 6, 8, 5, 8, 7, 5};
    float offsetX = boatX;
    QMatrix4x4 mvp;
    mvp.translate(offsetX, 0.0f);

    drawSky();
    drawBoat(vertices, indices, mvp);
    GLubyte pixels[Height][Width][4];
    glReadPixels(0, 0, Width, Height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    const GLenum glError = glGetError();

    if (offsetX != boatX) { // Break here
      boatX = offsetX;
      update();
    }
    if (glError != GL_NO_ERROR)
      qFatal("OpenGL error 0x%x", glError);
    present();
  }

  void keyPressEvent(QKeyEvent *key) override {
    if (key->key() == Qt::Key_Escape)
      close();
    if (key->key() == Qt::Key_Space)
      update();
  }
};

int main(int argc, char **argv) {
  // Request the desktop core context before Qt creates any shared contexts.
  QSurfaceFormat format;
  format.setRenderableType(QSurfaceFormat::OpenGL);
  format.setVersion(3, 3);
  format.setProfile(QSurfaceFormat::CoreProfile);
  QSurfaceFormat::setDefaultFormat(format);

  QGuiApplication app(argc, argv);
  PaperBoat window;
  window.setTitle("Paper Boat  /  Space to redraw  /  Esc to close");
  window.resize(960, 540);
  window.show();
  return app.exec();
}
