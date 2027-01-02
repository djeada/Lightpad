#pragma once

#include <QMatrix4x4>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions_3_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QOpenGLWindow>
#include <QSurfaceFormat>
#include <QVector3D>
#include <memory>

// Render at a fixed size so the pixel readback is the same on HiDPI screens.
class Scene : public QOpenGLWindow, protected QOpenGLFunctions_3_3_Core {
public:
  ~Scene() override {
    if (!context())
      return;
    makeCurrent();
    if (vbo)
      glDeleteBuffers(1, &vbo);
    if (ebo)
      glDeleteBuffers(1, &ebo);
  }

protected:
  static constexpr int Width = 512, Height = 288;

  void initializeGL() override {
    if (!initializeOpenGLFunctions())
      qFatal("A desktop OpenGL 3.3 context is required.");
    target = std::make_unique<QOpenGLFramebufferObject>(Width, Height);
    if (!target->isValid() || !vao.create())
      qFatal("OpenGL 3.3 framebuffer or vertex array unavailable");
    glGenBuffers(1, &vbo);
    glGenBuffers(1, &ebo);
    compile(sky, skyVertex, skyFragment);
    compile(boat, boatVertex, boatFragment, boatGeometry);
  }

  void drawSky() {
    if (!target->bind())
      qFatal("Could not bind the scene framebuffer.");
    glViewport(0, 0, Width, Height);
    vao.bind();
    if (!sky.bind())
      qFatal("Could not bind the sky program.");
    glDrawArrays(GL_TRIANGLES, 0, 3);
  }

  template <size_t N, size_t M>
  void drawBoat(const QVector3D (&vertices)[N], const GLushort (&indices)[M],
                const QMatrix4x4 &mvp) {
    if (!boat.bind())
      qFatal("Could not bind the boat program.");
    boat.setUniformValue("mvp", mvp);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(QVector3D), nullptr);
    glEnableVertexAttribArray(0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(indices), indices,
                 GL_STATIC_DRAW);
    glDrawElements(GL_TRIANGLES, M, GL_UNSIGNED_SHORT, nullptr);
  }

  void present() {
    vao.release();
    target->release();
    const QSize size = this->size() * devicePixelRatio();
    QOpenGLFramebufferObject::blitFramebuffer(
        nullptr, QRect(QPoint(), size), target.get(),
        QRect(0, 0, Width, Height), GL_COLOR_BUFFER_BIT, GL_LINEAR);
  }

private:
  std::unique_ptr<QOpenGLFramebufferObject> target;
  QOpenGLVertexArrayObject vao;
  QOpenGLShaderProgram sky, boat;
  GLuint vbo = 0, ebo = 0;

  static void compile(QOpenGLShaderProgram &program, const char *vertex,
                      const char *fragment, const char *geometry = nullptr) {
    if (!program.addShaderFromSourceCode(QOpenGLShader::Vertex, vertex) ||
        (geometry &&
         !program.addShaderFromSourceCode(QOpenGLShader::Geometry, geometry)) ||
        !program.addShaderFromSourceCode(QOpenGLShader::Fragment, fragment) ||
        !program.link())
      qFatal("%s", qPrintable(program.log()));
  }

  static constexpr auto boatVertex = R"glsl(#version 330 core
    layout(location = 0) in vec3 position;
    uniform mat4 mvp;
    void main() {
      gl_Position = mvp * vec4(position, 1.0);
    }
  )glsl";

  static constexpr auto boatFragment = R"glsl(#version 330 core
    out vec4 color;
    const vec3 paper[6] = vec3[](
      vec3(0.98, 0.44, 0.30), vec3(0.81, 0.16, 0.23),
      vec3(1.0, 0.68, 0.38), vec3(1.0, 0.86, 0.61),
      vec3(0.66, 0.76, 0.92), vec3(1.0, 0.99, 0.88)
    );
    void main() {
      color = vec4(paper[gl_PrimitiveID], 1.0);
    }
  )glsl";

  // Forward each triangle's ID explicitly. Mesa softpipe can drop the
  // draw when the fragment shader reads an implicit gl_PrimitiveID.
  static constexpr auto boatGeometry = R"glsl(#version 330 core
    layout(triangles) in;
    layout(triangle_strip, max_vertices = 3) out;
    void main() {
      for (int i = 0; i < 3; ++i) {
        gl_Position = gl_in[i].gl_Position;
        gl_PrimitiveID = gl_PrimitiveIDIn;
        EmitVertex();
      }
      EndPrimitive();
    }
  )glsl";

  static constexpr auto skyVertex = R"glsl(#version 330 core
    out vec2 uv;
    void main() {
      uv = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
      gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
    }
  )glsl";

  static constexpr auto skyFragment = R"glsl(#version 330 core
    in vec2 uv;
    out vec4 color;
    float hash(vec2 p) { return fract(sin(dot(p, vec2(17.7, 83.3))) * 4937.5); }
    void main() {
      float y = uv.y - 0.34;
      float sun = length((uv - vec2(0.78, 0.57)) * vec2(1.778, 1.0));
      vec3 c = mix(vec3(0.99, 0.52, 0.36), vec3(0.09, 0.11, 0.31),
                   smoothstep(0.0, 0.63, y));
      c += vec3(0.34, 0.2, 0.09) * exp(-sun * 6.0);
      c = mix(c, vec3(1.0, 0.91, 0.65), 1.0 - smoothstep(0.105, 0.11, sun));
      vec2 star = uv * vec2(60.0, 34.0);
      if (hash(floor(star)) > 0.94 && y > 0.3)
        c += vec3(0.7) * (1.0 - smoothstep(0.01, 0.12, length(fract(star)-0.5)));
      if (y < 0.0) {
        vec2 p = vec2(uv.x * 17.0, uv.y * 100.0);
        float wave = hash(floor(p + vec2(hash(vec2(floor(p.y))), 0.0)));
        c = mix(vec3(0.03, 0.12, 0.23), vec3(0.21, 0.46, 0.60),
                smoothstep(-0.4, 0.02, y)) + 0.055 * wave;
        float reflection = 1.0 - smoothstep(0.01, 0.22, abs(uv.x - 0.78));
        c += vec3(0.96, 0.50, 0.20) * reflection * wave * (1.0 + 2.0 * y);
      }
      color = vec4(c, 1.0);
    }
  )glsl";
};
