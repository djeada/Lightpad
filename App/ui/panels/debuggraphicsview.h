#ifndef DEBUGGRAPHICSVIEW_H
#define DEBUGGRAPHICSVIEW_H

#include "../../dap/graphicsdata.h"
#include <QWidget>

class DebugGraphicsView : public QWidget {
  Q_OBJECT

public:
  enum Mode { Overlay, Geometry, Pixels, Split, Difference, Alpha, Motion };
  explicit DebugGraphicsView(QWidget *parent);
  void setDraw(const DebugGraphics::Projection &projection,
               const QImage &image);
  void pin(bool checked);
  void setMode(Mode mode);
  void selectVertex(int vertex);
  void selectTriangle(int index);
  void fit();
  const QImage &image() const { return m_image; }
  int changedPixels() const { return m_changed; }
  QRectF viewportRect() const;

signals:
  void vertexPicked(int index);
  void trianglePicked(int index);
  void probeChanged(const QString &details);

protected:
  void paintEvent(QPaintEvent *) override;
  void mousePressEvent(QMouseEvent *event) override;
  void mouseMoveEvent(QMouseEvent *event) override;
  void mouseReleaseEvent(QMouseEvent *event) override;
  void wheelEvent(QWheelEvent *event) override;
  void keyPressEvent(QKeyEvent *event) override;
  void leaveEvent(QEvent *) override;

private:
  bool showsGeometry() const;
  int hitVertex(const QPointF &cursor) const;
  void probe(const QPointF &cursor);
  void zoomAt(double factor, const QPointF &cursor);
  void drawGeometry(QPainter &painter, const QRectF &viewport) const;
  void drawPixels(QPainter &painter, const QRectF &viewport) const;
  void updateComparison();

  DebugGraphics::Projection m_projection, m_pinProjection;
  QImage m_image, m_pinImage, m_difference, m_alpha;
  int m_changed = -1;
  int m_selected = -1;
  int m_triangle = -1;
  Mode m_mode = Overlay;
  QPointF m_pan;
  QPointF m_press;
  QPointF m_last;
  double m_zoom = 1;
  double m_split = 0.5;
  bool m_sliding = false;
  bool m_panning = false;
};

#endif
