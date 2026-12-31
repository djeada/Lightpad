#include "debuggraphicsview.h"

#include "../../theme/colorcontrast.h"
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

using namespace DebugGraphics;

namespace {
QPointF screenPoint(const QPointF &ndc, const QRectF &view) {
  // Very small positive w can place a point far beyond the rasterizer range.
  const QPointF p = view.center() + QPointF(ndc.x() * view.width() / 2,
                                            -ndc.y() * view.height() / 2);
  return {qBound(-32000.0, p.x(), 32000.0), qBound(-32000.0, p.y(), 32000.0)};
}

QColor translucent(QColor color, int alpha) {
  color.setAlpha(alpha);
  return color;
}

QString rgba(QRgb color) {
  return QStringLiteral("%1, %2, %3, %4")
      .arg(qRed(color))
      .arg(qGreen(color))
      .arg(qBlue(color))
      .arg(qAlpha(color));
}

struct Ruler {
  QPointF edge;
  QString label;
};

Ruler viewportGap(const Vertex &vertex, const QSize &image) {
  if (!vertex.projectable() ||
      !(vertex.outside & (Left | Right | Bottom | Top)))
    return {};
  const QPointF point = vertex.ndc();
  const QPointF edge(qBound(-1.0, point.x(), 1.0),
                     qBound(-1.0, point.y(), 1.0));
  const QPointF gap = point - edge;
  // Measure in framebuffer pixels, independent of the widget's zoom and
  // device pixel ratio. Without a buffer we only know normalized distances.
  const double distance = image.isEmpty()
                              ? std::hypot(gap.x(), gap.y())
                              : std::hypot(gap.x() * image.width() / 2,
                                           gap.y() * image.height() / 2);
  return {edge, QString::number(distance, 'g', 4) +
                    (image.isEmpty() ? QStringLiteral(" NDC")
                                     : QStringLiteral(" px"))};
}

QList<int> facesAt(const Projection &shape, const QPointF &point,
                   bool *outline = nullptr) {
  // A dashed face clipped by the near/far plane may overlap a visible one.
  // Give the solid polygons priority, just as when painting.
  QList<int> matches;
  for (const bool dashed : {false, true}) {
    for (const auto &face : shape.triangles) {
      const auto &polygon = dashed ? face.outline : face.clipped;
      if (polygon.containsPoint(point, Qt::OddEvenFill))
        matches << face.index;
    }
    if (!matches.isEmpty()) {
      if (outline)
        *outline = dashed;
      break;
    }
  }
  return matches;
}
} // namespace

DebugGraphicsView::DebugGraphicsView(QWidget *parent) : QWidget(parent) {
  setObjectName("debugGraphicsView");
  setAccessibleName(tr("OpenGL draw preview"));
  setAccessibleDescription(
      tr("Wheel or + and − to zoom. Drag to pan. Home to fit. "
         "Click a vertex to select its row. In Split, use the arrow keys to "
         "compare."));
  setFocusPolicy(Qt::StrongFocus);
  setMouseTracking(true);
  setMinimumSize(220, 76);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void DebugGraphicsView::setDraw(const Projection &projection,
                                const QImage &image) {
  m_projection = projection;
  m_image = image;
  m_alpha = {};
  updateComparison();
  setMode(m_mode);
}

void DebugGraphicsView::pin(bool checked) {
  m_pinProjection = checked ? m_projection : Projection();
  m_pinImage = checked ? m_image : QImage();
  m_split = 0.5;
  updateComparison();
  update();
}

void DebugGraphicsView::updateComparison() {
  m_difference = difference(m_pinImage, m_image, &m_changed);
  if (m_difference.isNull())
    m_changed = -1;
}

void DebugGraphicsView::setMode(Mode mode) {
  if (mode == Alpha && !m_image.isNull() && m_alpha.isNull()) {
    m_alpha = QImage(m_image.size(), QImage::Format_RGB32);
    if (!m_alpha.isNull()) {
      for (int y = 0; y < m_image.height(); ++y) {
        auto *row = reinterpret_cast<QRgb *>(m_alpha.scanLine(y));
        for (int x = 0; x < m_image.width(); ++x) {
          const int a = qAlpha(m_image.pixel(x, y));
          row[x] = qRgb(a, a, a);
        }
      }
    }
  }
  m_mode = mode;
  setCursor(mode == Split ? Qt::SplitHCursor : Qt::CrossCursor);
  update();
}

void DebugGraphicsView::selectVertex(int vertex) {
  m_selected = vertex;
  m_triangle = -1;
  update();
}

void DebugGraphicsView::selectTriangle(int index) {
  m_selected = -1;
  m_triangle = index;
  update();
}

void DebugGraphicsView::fit() {
  m_zoom = 1;
  m_pan = {};
  update();
}

bool DebugGraphicsView::showsGeometry() const {
  return m_mode == Geometry || m_mode == Overlay || m_mode == Motion;
}

QRectF DebugGraphicsView::viewportRect() const {
  QRectF extent(-1, -1, 2, 2);
  const auto include = [&extent](const Projection &shape) {
    for (const auto &vertex : shape.vertices) {
      if (!vertex.projectable())
        continue;
      const QPointF point = vertex.ndc();
      // Keep the viewport legible even if an outlier is thousands of units
      // away.
      if (qAbs(point.x()) > 6 || qAbs(point.y()) > 6)
        continue;
      extent.setLeft(qMin(extent.left(), point.x()));
      extent.setRight(qMax(extent.right(), point.x()));
      extent.setTop(qMin(extent.top(), point.y()));
      extent.setBottom(qMax(extent.bottom(), point.y()));
    }
  };
  if (showsGeometry())
    include(m_projection);
  if (m_mode == Motion)
    include(m_pinProjection);
  const int margin = showsGeometry() && height() >= fontMetrics().height() * 7
                         ? fontMetrics().height() + 10
                         : 6;
  const double aspect =
      m_image.isNull() ? 1 : double(m_image.width()) / m_image.height();
  const double scale =
      qMin(qMax(1, width() - 2 * margin) / (extent.width() * aspect),
           qMax(1, height() - 2 * margin) / extent.height()) *
      m_zoom;
  const auto center = extent.center();
  const auto origin = QRectF(rect()).center() + m_pan -
                      QPointF(center.x() * aspect, -center.y()) * scale;
  return {origin.x() - scale * aspect, origin.y() - scale, 2 * scale * aspect,
          2 * scale};
}

void DebugGraphicsView::drawPixels(QPainter &p, const QRectF &view) const {
  p.save();
  p.setClipRect(view);
  if (m_mode != Alpha && m_mode != Difference) {
    // Limit the checkerboard to visible pixels even at maximum zoom.
    p.fillRect(rect(), QColor("#313944"));
    for (int y = 0; y < height(); y += 12)
      for (int x = (y / 12 % 2) * 12; x < width(); x += 24)
        p.fillRect(QRect(x, y, 12, 12), QColor("#414b58"));
  }
  const QImage &image = m_mode == Difference ? m_difference
                        : m_mode == Alpha    ? m_alpha
                                             : m_image;
  if (m_mode == Split) {
    const double split = view.left() + m_split * view.width();
    p.setClipRect(
        QRectF(view.left(), view.top(), split - view.left(), view.height()));
    p.drawImage(view, m_pinImage);
    p.setClipRect(
        QRectF(split, view.top(), view.right() - split, view.height()));
    p.drawImage(view, image);
    p.setClipRect(view);
    p.setPen(QPen(Qt::black, 3));
    p.drawLine(QPointF(split, view.top()), QPointF(split, view.bottom()));
    p.setPen(Qt::white);
    p.drawLine(QPointF(split, view.top()), QPointF(split, view.bottom()));
    for (const bool left : {true, false}) {
      const QString text = left ? tr("Pinned") : tr("Current");
      const auto size =
          p.fontMetrics().size(Qt::TextSingleLine, text) + QSize(16, 8);
      const QRectF box(left ? view.left() + 6 : view.right() - 6 - size.width(),
                       view.top() + 6, size.width(), size.height());
      if ((left && box.right() < split) || (!left && box.left() > split)) {
        p.fillRect(box, QColor(0, 0, 0, 175));
        p.drawText(box, Qt::AlignCenter, text);
      }
    }
  } else {
    p.drawImage(view, image);
  }
  p.restore();
}

void DebugGraphicsView::drawGeometry(QPainter &p, const QRectF &view) const {
  const QColor bg = palette().color(QPalette::Window);
  const QColor text = palette().color(QPalette::WindowText);
  const bool overlay = m_mode != Geometry && !m_image.isNull();
  const QColor visible = overlay ? QColor("#50f9e3")
                                 : ColorContrast::ensure(QColor("#00c8ba"), bg);
  const QColor outside = ColorContrast::ensure(QColor("#fc994e"), bg);
  if (!overlay) {
    p.fillRect(view, ColorContrast::mix(bg, text, 0.035));
    for (int k = 1; k < 8; ++k) {
      p.setPen(translucent(text, k == 4 ? 90 : 28));
      const double x = view.left() + k * view.width() / 8;
      const double y = view.top() + k * view.height() / 8;
      p.drawLine(QPointF(x, view.top()), QPointF(x, view.bottom()));
      p.drawLine(QPointF(view.left(), y), QPointF(view.right(), y));
    }
  }
  p.setPen(translucent(text, 155));
  p.drawRect(view);
  const int h = fontMetrics().height();
  if (height() >= 7 * h && view.width() > 5 * h && view.height() > 2 * h) {
    p.setPen(text);
    p.drawText(QRectF(view.left() - h, view.bottom() + 3, 2 * h, h),
               Qt::AlignCenter, QStringLiteral("−1"));
    p.drawText(QRectF(view.right() - h, view.bottom() + 3, 2 * h, h),
               Qt::AlignCenter, QStringLiteral("+1"));
    p.drawText(QRectF(view.left(), view.top() - h - 4, view.width(), h),
               Qt::AlignCenter, tr("Viewport"));
  }

  p.setRenderHint(QPainter::Antialiasing);
  const auto wireframe = [&](const Projection &shape, const QColor &color,
                             bool ghost) {
    for (const auto &face : shape.triangles) {
      const auto &polygon =
          ghost && face.outline.isEmpty() ? face.clipped : face.outline;
      if (polygon.isEmpty())
        continue;
      QPolygonF outline;
      for (const auto &point : polygon)
        outline << screenPoint(point, view);
      const bool highlight = !ghost && face.index == m_triangle;
      p.setPen(QPen(color, ghost ? 1.4 : highlight ? 3 : 2, Qt::DashLine));
      p.setBrush(translucent(color, highlight ? 60 : 0));
      p.drawPolygon(outline);
    }
  };
  if (m_mode == Motion)
    wireframe(m_pinProjection, outside, true);
  wireframe(m_projection, outside, false);

  for (const auto &face : m_projection.triangles) {
    if (face.clipped.isEmpty())
      continue;
    QPolygonF inside;
    for (const auto &point : face.clipped)
      inside << screenPoint(point, view);
    const bool highlight = face.index == m_triangle ||
                           std::find(face.corners.begin(), face.corners.end(),
                                     m_selected) != face.corners.end();
    if (overlay) {
      p.setPen(QPen(QColor(0, 0, 0, 150), 3.5));
      p.setBrush(Qt::NoBrush);
      p.drawPolygon(inside);
    }
    p.setPen(QPen(visible, highlight ? 2.5 : 1.5));
    p.setBrush(translucent(visible, highlight ? 65 : overlay ? 0 : 28));
    p.drawPolygon(inside);
  }
  // Compare matching vertex IDs. One vector at a time keeps dense draws
  // legible.
  if (m_mode == Motion && m_selected >= 0 &&
      m_selected < m_pinProjection.vertices.size() &&
      m_selected < m_projection.vertices.size()) {
    const auto &before = m_pinProjection.vertices.at(m_selected);
    const auto &after = m_projection.vertices.at(m_selected);
    if (before.projectable() && after.projectable()) {
      const auto a = screenPoint(before.ndc(), view);
      const auto b = screenPoint(after.ndc(), view);
      const double length = QLineF(a, b).length();
      if (length > 24) {
        const auto axis = (b - a) / length;
        const auto tip = b - axis * 11;
        const QPointF wing(-axis.y() * 5, axis.x() * 5);
        p.setPen(QPen(QColor(0, 0, 0, 170), 4));
        p.drawLine(a, tip);
        p.setPen(QPen(outside, 2));
        p.drawLine(a, tip);
        p.setBrush(outside);
        p.drawPolygon(
            QPolygonF{tip, tip - axis * 10 + wing, tip - axis * 10 - wing});
        p.drawEllipse(a, 5, 5);
      }
    }
  }

  QList<QRectF> labels;
  if (m_mode != Motion && m_selected >= 0 &&
      m_selected < m_projection.vertices.size()) {
    const auto &vertex = m_projection.vertices.at(m_selected);
    const auto ruler = viewportGap(vertex, m_image.size());
    if (!ruler.label.isEmpty()) {
      const QPointF a = screenPoint(ruler.edge, view);
      const QPointF b = screenPoint(vertex.ndc(), view);
      const double length = QLineF(a, b).length();
      const int width = p.fontMetrics().horizontalAdvance(ruler.label) + 12;
      if (length > width + 36 && rect().contains(b.toPoint())) {
        const auto axis = (b - a) / length;
        const QPointF tick(-axis.y() * 5, axis.x() * 5);
        p.setPen(QPen(outside, 1.5));
        p.drawLine(a - tick, a + tick);
        p.drawLine(a, b - axis * 11);
        QRectF box(0, 0, width, h + 4);
        box.moveCenter((a + b) / 2);
        p.fillRect(box, bg);
        p.drawText(box, Qt::AlignCenter, ruler.label);
        labels << box;
      }
    }
  }
  const auto drawPoint = [&](int i) {
    const auto &vertex = m_projection.vertices.at(i);
    if (!vertex.projectable())
      return;
    const auto pos = screenPoint(vertex.ndc(), view);
    const bool selected = i == m_selected;
    const auto color = vertex.outside ? outside : visible;
    const int radius = selected ? 6 : 4;
    p.setBrush(color);
    p.setPen(QPen(overlay ? QColor(Qt::black) : bg, 1.5));
    p.drawEllipse(pos, radius, radius);
    if (selected) {
      p.setPen(QPen(color, 2));
      p.setBrush(Qt::NoBrush);
      p.drawEllipse(pos, 9, 9);
    }
    if (selected || (m_mode != Motion && m_projection.vertices.size() <= 12 &&
                     view.width() > 320)) {
      const QString label = QString::number(i);
      const int w = p.fontMetrics().horizontalAdvance(label) + 8;
      QRectF badge(pos.x() + 7, pos.y() - h - 4, w, h + 2);
      if (m_mode == Motion && i < m_pinProjection.vertices.size()) {
        const auto &start = m_pinProjection.vertices.at(i);
        if (start.projectable() && start.ndc().x() > vertex.ndc().x())
          badge.moveRight(pos.x() - 7);
      }
      const auto overlaps = [&](const QRectF &box) {
        return !rect().contains(box.toAlignedRect()) ||
               std::any_of(labels.cbegin(), labels.cend(),
                           [&](const QRectF &existing) {
                             return existing.intersects(box);
                           });
      };
      if (overlaps(badge))
        badge.moveTop(pos.y() + 4);
      if (overlaps(badge))
        badge.moveRight(pos.x() - 7);
      if (overlaps(badge) && !selected)
        return;
      labels << badge;
      p.setPen(Qt::NoPen);
      p.setBrush(selected ? color : translucent(bg, 220));
      p.drawRoundedRect(badge, 3, 3);
      p.setPen(selected ? ColorContrast::bestOf(color, {Qt::black, Qt::white})
                        : text);
      p.drawText(badge, Qt::AlignCenter, label);
    }
  };
  for (int i = 0; i < m_projection.vertices.size(); ++i)
    if (i != m_selected)
      drawPoint(i);
  if (m_selected >= 0 && m_selected < m_projection.vertices.size())
    drawPoint(m_selected);
}

void DebugGraphicsView::paintEvent(QPaintEvent *) {
  QPainter painter(this);
  painter.fillRect(rect(), palette().color(QPalette::Window));
  if (m_projection.vertices.isEmpty() && m_image.isNull()) {
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(
        rect().adjusted(16, 4, -16, -4), Qt::AlignCenter | Qt::TextWordWrap,
        tr("Read a vertex array to see its projected triangles.\n"
           "Add a pixel buffer to compare them with the rendered frame."));
    return;
  }
  const QRectF view = viewportRect();
  if (m_mode != Geometry && !m_image.isNull())
    drawPixels(painter, view);
  if (showsGeometry())
    drawGeometry(painter, view);
  if (hasFocus()) {
    painter.setPen(palette().color(QPalette::Highlight));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(rect().adjusted(0, 0, -1, -1));
  }
}

int DebugGraphicsView::hitVertex(const QPointF &cursor) const {
  if (!showsGeometry())
    return -1;
  const auto view = viewportRect();
  double best = 12;
  int hit = -1;
  for (int i = 0; i < m_projection.vertices.size(); ++i) {
    const auto &v = m_projection.vertices.at(i);
    if (!v.projectable())
      continue;
    const auto distance = QLineF(screenPoint(v.ndc(), view), cursor).length();
    if (distance < best) {
      best = distance;
      hit = i;
    }
  }
  return hit;
}

void DebugGraphicsView::probe(const QPointF &cursor) {
  const auto view = viewportRect();
  const double u = (cursor.x() - view.left()) / view.width();
  const double v = (cursor.y() - view.top()) / view.height();
  const QPointF ndc(2 * u - 1, 1 - 2 * v);
  const int vertex = hitVertex(cursor);
  QStringList parts;
  if (vertex >= 0) {
    parts << tr("Vertex %1 · %2")
                 .arg(vertex)
                 .arg(m_projection.vertices[vertex].description());
    const auto gap = viewportGap(m_projection.vertices[vertex], m_image.size());
    if (!gap.label.isEmpty())
      parts << tr("%1 beyond viewport").arg(gap.label);
  }
  if (!m_image.isNull() && m_mode != Geometry && u >= 0 && u < 1 && v >= 0 &&
      v < 1) {
    const int x = int(u * m_image.width());
    const int y = int(v * m_image.height());
    parts << tr("Pixel (%1, %2)").arg(x).arg(m_image.height() - 1 - y);
    const auto current = m_image.pixel(x, y);
    if (m_changed >= 0) {
      const auto before = m_pinImage.pixel(x, y);
      parts
          << tr("Pinned RGBA %1 → current %2").arg(rgba(before), rgba(current));
      if (m_mode == Difference) {
        const auto delta = qRgba(qAbs(qRed(current) - qRed(before)),
                                 qAbs(qGreen(current) - qGreen(before)),
                                 qAbs(qBlue(current) - qBlue(before)),
                                 qAbs(qAlpha(current) - qAlpha(before)));
        parts << tr("Absolute change %1").arg(rgba(delta));
      }
    } else {
      parts << tr("RGBA %1").arg(rgba(current));
    }
  }
  if (showsGeometry() && !m_projection.vertices.isEmpty()) {
    parts << tr("NDC (%1, %2)").arg(ndc.x(), 0, 'f', 3).arg(ndc.y(), 0, 'f', 3);
    bool outline = false;
    QStringList faces;
    for (const int index : facesAt(m_projection, ndc, &outline))
      faces << QString::number(index);
    if (!faces.isEmpty())
      parts << (outline ? tr("Clipped faces %1") : tr("Projected faces %1"))
                   .arg(faces.join(", "));
  }
  emit probeChanged(parts.join("  ·  "));
}

void DebugGraphicsView::mousePressEvent(QMouseEvent *event) {
  if (event->button() != Qt::LeftButton)
    return;
  m_last = m_press = event->position();
  m_sliding = m_mode == Split;
  m_panning = !m_sliding;
  if (m_sliding)
    mouseMoveEvent(event);
}

void DebugGraphicsView::mouseMoveEvent(QMouseEvent *event) {
  const auto cursor = event->position();
  if (m_sliding) {
    const auto view = viewportRect();
    m_split = qBound(0.0, (cursor.x() - view.left()) / view.width(), 1.0);
    update();
  } else if (m_panning) {
    m_pan += cursor - m_last;
    m_last = cursor;
    update();
  }
  probe(cursor);
}

void DebugGraphicsView::mouseReleaseEvent(QMouseEvent *event) {
  if (event->button() != Qt::LeftButton)
    return;
  if (m_panning && (event->position() - m_press).manhattanLength() <
                       QApplication::startDragDistance()) {
    const int index = hitVertex(event->position());
    if (index >= 0) {
      emit vertexPicked(index);
    } else if (showsGeometry()) {
      const auto view = viewportRect();
      const QPointF point(
          2 * (event->position().x() - view.left()) / view.width() - 1,
          1 - 2 * (event->position().y() - view.top()) / view.height());
      const auto faces = facesAt(m_projection, point);
      if (!faces.isEmpty())
        emit trianglePicked(faces.first());
    }
  }
  m_panning = m_sliding = false;
}

void DebugGraphicsView::zoomAt(double factor, const QPointF &cursor) {
  const double next = qBound(0.125, m_zoom * factor, 32.0);
  const auto center = QRectF(rect()).center();
  m_pan = (m_pan + center - cursor) * (next / m_zoom) + cursor - center;
  m_zoom = next;
  update();
}

void DebugGraphicsView::wheelEvent(QWheelEvent *event) {
  zoomAt(std::pow(1.2, event->angleDelta().y() / 120.0), event->position());
  probe(event->position());
  event->accept();
}

void DebugGraphicsView::keyPressEvent(QKeyEvent *event) {
  switch (event->key()) {
  case Qt::Key_Home:
    fit();
    return;
  case Qt::Key_Plus:
  case Qt::Key_Equal:
    zoomAt(1.25, rect().center());
    return;
  case Qt::Key_Minus:
    zoomAt(0.8, rect().center());
    return;
  case Qt::Key_Left:
  case Qt::Key_Right:
    if (m_mode == Split) {
      m_split = qBound(
          0.0, m_split + (event->key() == Qt::Key_Left ? -0.05 : 0.05), 1.0);
      update();
      return;
    }
    break;
  default:
    break;
  }
  QWidget::keyPressEvent(event);
}

void DebugGraphicsView::leaveEvent(QEvent *) { emit probeChanged({}); }
