#ifndef GRAPHICSDATA_H
#define GRAPHICSDATA_H

#include <QImage>
#include <QMatrix4x4>
#include <QPolygonF>
#include <QVector4D>
#include <array>

namespace DebugGraphics {

// A preview of one draw. Keep the amount of work at a stop bounded, including
// adapters that implement each record lookup as a separate protocol request.
constexpr int MaxVertices = 256;
constexpr int MaxIndices = 1536;
constexpr int MaxPixelBytes = 16 * 1024 * 1024;

struct Inputs {
  QString vertices;
  QString matrix;
  QString indices;
  QString pixels;

  // For a flat array of scalars. Structured positions describe their own size.
  int components = 3;
  int stride = 0;        // In scalars, zero means tightly packed.
  int offset = 0;        // Position within each interleaved record.
  bool rowMajor = false; // Raw matrices only. Qt stores columns.
  int width = 0;
  int height = 0;
  int rowBytes = 0;
  enum PixelFormat { RGBA, BGRA, RGB, Red } format = RGBA;
  bool bottomUp = true;

  QString validate() const;
};

struct PixelLayout {
  int width = 0;
  int height = 0;
  int rowBytes = 0;
  int byteCount = 0;
  // Accept a byte array or a pointer with an explicit size. Never infer the
  // size of an allocation from the pointer's own size.
  QString resolve(const QString &type, const Inputs &inputs);
  QImage decode(const QByteArray &bytes) const;

private:
  Inputs::PixelFormat format = Inputs::RGBA;
  bool bottomUp = true;
};

struct Snapshot {
  QList<QVector4D> positions;
  QList<int> indices;
  QMatrix4x4 matrix;
  bool hasMatrix = false;
  QImage image; // Top row first, independent of the source buffer's origin.
};

enum Plane {
  Left = 1,
  Right = 2,
  Bottom = 4,
  Top = 8,
  Near = 16,
  Far = 32,
  AllPlanes = 63,
  Invalid = 64
};

struct Vertex {
  QVector4D clip;
  int outside = 0;
  bool projectable() const { return outside != Invalid && clip.w() > 0; }
  QPointF ndc() const;
  QString description() const;
};

struct Triangle {
  int index = 0;
  std::array<int, 3> corners;
  QPolygonF clipped;
  // The dashed outline, only for a clipped face with three positive w's.
  QPolygonF outline;
  double signedArea = 0;
};

struct Projection {
  QList<Vertex> vertices;
  QList<Triangle> triangles;
  int clipped = 0;
  int partial = 0;
  int degenerate = 0;
  int clockwise = 0;
  int invalid = 0;
  int commonPlanes = 0;
  int remainder = 0;
  QString error;

  Projection() = default;
  explicit Projection(const Snapshot &snapshot);
  QString summary() const;
};

// Absolute per-channel difference, including an opaque marker for alpha-only
// changes. The count compares the original RGBA bytes, even at alpha zero.
QImage difference(const QImage &before, const QImage &after, int *changed);

} // namespace DebugGraphics
#endif
