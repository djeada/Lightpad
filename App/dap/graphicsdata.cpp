#include "graphicsdata.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <cmath>
#include <utility>

namespace DebugGraphics {
namespace {
QString tr(const char *text) {
  return QCoreApplication::translate("DebugGraphics", text);
}

QString planeName(int planes) {
  QStringList result;
  if (planes & Left)
    result << tr("left (x < −w)");
  if (planes & Right)
    result << tr("right (x > w)");
  if (planes & Bottom)
    result << tr("bottom (y < −w)");
  if (planes & Top)
    result << tr("top (y > w)");
  if (planes & Near)
    result << tr("near (z < −w)");
  if (planes & Far)
    result << tr("far (z > w)");
  return result.join(", ");
}

double distance(const QVector4D &point, int plane) {
  const double coordinate = point[plane / 2];
  return double(point.w()) + (plane % 2 ? -coordinate : coordinate);
}

int outsidePlanes(const QVector4D &clip) {
  for (int i = 0; i < 4; ++i)
    if (!std::isfinite(clip[i]))
      return Invalid;
  int planes = 0;
  for (int i = 0; i < 6; ++i)
    if (distance(clip, i) < 0)
      planes |= 1 << i;
  return planes;
}

// Clip the polygon in homogeneous coordinates before dividing by w. Counting
// outside vertices alone would discard triangles that cover the entire screen.
QPolygonF clipTriangle(QList<QVector4D> polygon) {
  for (int plane = 0; plane < 6 && !polygon.isEmpty(); ++plane) {
    QList<QVector4D> next;
    QVector4D a = polygon.last();
    double da = distance(a, plane);
    for (const QVector4D &b : std::as_const(polygon)) {
      const double db = distance(b, plane);
      if ((da < 0) != (db < 0)) {
        const double t = da / (da - db);
        next << a * float(1 - t) + b * float(t);
      }
      if (db >= 0)
        next << b;
      a = b;
      da = db;
    }
    polygon = std::move(next);
  }
  QPolygonF result;
  for (const auto &point : std::as_const(polygon))
    if (point.w() > 0)
      result << Vertex{point}.ndc();
  return result;
}
} // namespace

QString Inputs::validate() const {
  if (vertices.isEmpty() && matrix.isEmpty() && pixels.isEmpty())
    return tr("Enter a vertex array, transform or pixel buffer.");
  if (!indices.isEmpty() && vertices.isEmpty())
    return tr("Indices need a vertex array.");
  if (!vertices.isEmpty() &&
      (components < 2 || components > 4 || stride < 0 || offset < 0 ||
       offset > (stride ? stride : components) - components || stride > 64))
    return tr("Check Layout. The offset and position components must fit in "
              "each vertex stride.");

  // The expressions can be read again at every stop. Only accept simple C++
  // paths, including fields and constant subscripts. No calls or assignments.
  static const QRegularExpression path(QStringLiteral(
      R"(^[A-Za-z_]\w*(?:(?:\.|->|::)[A-Za-z_]\w*|\[[0-9]+\])*\z)"));
  for (const auto &name : {vertices, matrix, indices, pixels})
    if (!name.isEmpty() && (name.size() > 256 || !path.match(name).hasMatch()))
      return tr("Use a variable, field or constant index, such as "
                "scene.vertices or frames[0].");
  return {};
}

QString PixelLayout::resolve(const QString &type, const Inputs &inputs) {
  *this = {};
  static const QRegularExpression array(QStringLiteral(
      R"(^(?:(?:const|volatile)\s+)*(?:unsigned\s+char|char|GLubyte|uint8_t|std::uint8_t|quint8|uchar|std::byte)\s*(?:(?:const|volatile)\s*)*(\*(?:\s*const)?|(?:\[\s*\d+\s*\]\s*)+)$)"));
  const auto match = array.match(type.trimmed());
  if (!match.hasMatch())
    return tr("Pixels need a byte array or a byte pointer, such as "
              "GLubyte[H][W][4].");

  const int channels = inputs.format == Inputs::Red   ? 1
                       : inputs.format == Inputs::RGB ? 3
                                                      : 4;
  QList<int> dimensions;
  qint64 capacity = 1;
  static const QRegularExpression dimension(QStringLiteral("[0-9]+"));
  auto it = dimension.globalMatch(match.captured(1));
  while (it.hasNext()) {
    const int size = it.next().captured().toInt();
    if (size <= 0)
      return tr("The pixel array has an invalid dimension.");
    capacity = qMin<qint64>(MaxPixelBytes, capacity * size);
    dimensions << size;
  }

  width = inputs.width;
  height = inputs.height;
  if (width == 0 && height == 0) {
    if (dimensions.size() == 3 && dimensions.last() == channels) {
      height = dimensions.at(0);
      width = dimensions.at(1);
    } else if (dimensions.size() == 2 && dimensions.last() % channels == 0) {
      height = dimensions.at(0);
      width = dimensions.at(1) / channels;
    }
  }
  if (width <= 0 || height <= 0)
    return tr("Set pixel width and height in Layout, or use a matching "
              "[H][W][channels] array.");
  const qint64 tight = qint64(width) * channels;
  if (tight > MaxPixelBytes || height > MaxPixelBytes)
    return tr("The pixel preview is limited to 16 MiB.");
  rowBytes = inputs.rowBytes == 0 ? int(tight) : inputs.rowBytes;
  if (rowBytes < tight)
    return tr("The row stride is smaller than the selected width and format.");
  const qint64 needed = (height - 1LL) * rowBytes + tight;
  if (needed > MaxPixelBytes)
    return tr("The pixel preview is limited to 16 MiB.");
  if (!dimensions.isEmpty() && needed > capacity)
    return tr("This layout would read past the end of the pixel array.");
  format = inputs.format;
  bottomUp = inputs.bottomUp;
  byteCount = int(needed);
  return {};
}

QImage PixelLayout::decode(const QByteArray &bytes) const {
  if (byteCount <= 0 || bytes.size() != byteCount)
    return {};
  QImage image(width, height, QImage::Format_ARGB32);
  if (image.isNull())
    return {};
  for (int y = 0; y < height; ++y) {
    const auto *p = reinterpret_cast<const uchar *>(bytes.constData()) +
                    qsizetype(y) * rowBytes;
    auto *row =
        reinterpret_cast<QRgb *>(image.scanLine(bottomUp ? height - 1 - y : y));
    for (int x = 0; x < width; ++x) {
      switch (format) {
      case Inputs::RGBA:
        row[x] = qRgba(p[0], p[1], p[2], p[3]);
        p += 4;
        break;
      case Inputs::BGRA:
        row[x] = qRgba(p[2], p[1], p[0], p[3]);
        p += 4;
        break;
      case Inputs::RGB:
        row[x] = qRgb(p[0], p[1], p[2]);
        p += 3;
        break;
      case Inputs::Red:
        row[x] = qRgb(*p, *p, *p);
        ++p;
        break;
      }
    }
  }
  return image;
}

QPointF Vertex::ndc() const {
  return {double(clip.x()) / clip.w(), double(clip.y()) / clip.w()};
}

QString Vertex::description() const {
  if (outside == Invalid)
    return tr("Non-finite");
  if (clip.w() <= 0)
    return clip.w() == 0 ? tr("w = 0") : tr("Behind eye");
  return outside == 0 ? tr("Inside") : planeName(outside);
}

Projection::Projection(const Snapshot &snapshot) {
  for (const auto &position : snapshot.positions) {
    const QVector4D clip = snapshot.matrix * position;
    vertices << Vertex{clip, outsidePlanes(clip)};
  }
  const int count =
      snapshot.indices.isEmpty() ? vertices.size() : snapshot.indices.size();
  remainder = count % 3;
  commonPlanes = count >= 3 ? AllPlanes : 0;
  Triangle triangle;
  for (int i = 0; i < count; ++i) {
    const int index = snapshot.indices.isEmpty() ? i : snapshot.indices.at(i);
    if (index < 0 || index >= vertices.size()) {
      error = tr("Index [%1] is %2. Valid vertices are 0 to %3.")
                  .arg(i)
                  .arg(index)
                  .arg(vertices.size() - 1);
      triangles.clear();
      return;
    }
    triangle.corners[i % 3] = index;
    if (i % 3 != 2)
      continue;
    triangle.index = i / 3;

    const auto &a = vertices.at(triangle.corners[0]);
    const auto &b = vertices.at(triangle.corners[1]);
    const auto &c = vertices.at(triangle.corners[2]);
    commonPlanes &= a.outside & b.outside & c.outside;
    const int outside = a.outside | b.outside | c.outside;
    if (outside & Invalid) {
      ++invalid;
      continue;
    }
    triangle.outline = {};
    if (outside && a.projectable() && b.projectable() && c.projectable())
      triangle.outline = QPolygonF{a.ndc(), b.ndc(), c.ndc()};
    triangle.clipped = clipTriangle({a.clip, b.clip, c.clip});
    triangle.signedArea = 0;
    for (int j = 0; j < triangle.clipped.size(); ++j) {
      const auto &u = triangle.clipped.at(j);
      const auto &v = triangle.clipped.at((j + 1) % triangle.clipped.size());
      triangle.signedArea += (u.x() * v.y() - v.x() * u.y()) / 2;
    }
    if (triangle.clipped.isEmpty())
      ++clipped;
    else if (triangle.signedArea == 0)
      ++degenerate;
    else {
      if (outside)
        ++partial;
      if (triangle.signedArea < 0)
        ++clockwise;
    }
    triangles << triangle;
  }
}

QString Projection::summary() const {
  if (!error.isEmpty())
    return error;
  QStringList parts;
  const int inside = triangles.size() - clipped - degenerate - partial;
  if (inside)
    parts << tr("%1 inside").arg(inside);
  if (partial)
    parts << tr("%1 partly clipped").arg(partial);
  if (commonPlanes && clipped == 1)
    parts << tr("Triangle outside · %1").arg(planeName(commonPlanes));
  else if (commonPlanes)
    parts << tr("All %1 triangles outside · %2")
                 .arg(clipped)
                 .arg(planeName(commonPlanes));
  else if (clipped)
    parts << tr("%1 outside").arg(clipped);
  if (degenerate)
    parts << tr("%1 zero area").arg(degenerate);
  if (invalid)
    parts << tr("%1 non-finite").arg(invalid);
  if (clockwise)
    parts << tr("%1 clockwise").arg(clockwise);
  if (remainder)
    parts << tr("%1 unused at end").arg(remainder);
  return parts.join(" · ");
}

QImage difference(const QImage &before, const QImage &after, int *changed) {
  *changed = 0;
  if (before.isNull() || before.size() != after.size())
    return {};
  QImage result(after.size(), QImage::Format_RGB32);
  if (result.isNull())
    return {};
  const auto left = before.convertToFormat(QImage::Format_ARGB32);
  const auto right = after.convertToFormat(QImage::Format_ARGB32);
  if (left.isNull() || right.isNull())
    return {};
  for (int y = 0; y < after.height(); ++y) {
    const auto *old = reinterpret_cast<const QRgb *>(left.constScanLine(y));
    const auto *now = reinterpret_cast<const QRgb *>(right.constScanLine(y));
    auto *row = reinterpret_cast<QRgb *>(result.scanLine(y));
    for (int x = 0; x < after.width(); ++x) {
      const auto a = old[x];
      const auto b = now[x];
      if (a != b)
        ++*changed;
      const int alpha = qAbs(qAlpha(a) - qAlpha(b));
      row[x] = qRgb(qMax(alpha, qAbs(qRed(a) - qRed(b))),
                    qMax(alpha, qAbs(qGreen(a) - qGreen(b))),
                    qMax(alpha, qAbs(qBlue(a) - qBlue(b))));
    }
  }
  return result;
}
} // namespace DebugGraphics
