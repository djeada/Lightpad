#include "imageviewer.h"
#include "../../theme/colorcontrast.h"
#include "../dialogs/themedmessagebox.h"
#include "viewerreload.h"
#include <QEvent>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QShowEvent>
#include <QWheelEvent>
#include <algorithm>

ImageViewer::ImageViewer(QWidget *parent)
    : QWidget(parent), m_graphicsView(nullptr), m_scene(nullptr),
      m_pixmapItem(nullptr), m_toolbar(nullptr), m_zoomLabel(nullptr),
      m_infoLabel(nullptr), m_zoomFactor(1.0), m_initialFitPending(false) {
  setupUi();
}

void ImageViewer::setupUi() {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  setupToolbar();
  layout->addWidget(m_toolbar);

  m_scene = new QGraphicsScene(this);
  m_graphicsView = new QGraphicsView(m_scene, this);
  m_graphicsView->setRenderHints(QPainter::Antialiasing |
                                 QPainter::SmoothPixmapTransform);
  m_graphicsView->setDragMode(QGraphicsView::ScrollHandDrag);
  m_graphicsView->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
  updateBackground();
  layout->addWidget(m_graphicsView, 1);

  auto *infoBar = new QHBoxLayout();
  m_infoLabel = new QLabel(this);
  m_zoomLabel = new QLabel("100%", this);
  m_zoomLabel->setAlignment(Qt::AlignRight);
  infoBar->addWidget(m_infoLabel, 1);
  infoBar->addWidget(m_zoomLabel);
  infoBar->setContentsMargins(5, 2, 5, 2);
  layout->addLayout(infoBar);

  setLayout(layout);
}

void ImageViewer::updateBackground() {
  if (!m_graphicsView) {
    return;
  }
  const QColor base = palette().color(QPalette::Base);
  const QColor alt =
      ColorContrast::mix(base, palette().color(QPalette::Text), 0.06);
  constexpr int cell = 8;
  QPixmap tile(cell * 2, cell * 2);
  tile.fill(base);
  QPainter painter(&tile);
  painter.fillRect(0, 0, cell, cell, alt);
  painter.fillRect(cell, cell, cell, cell, alt);
  painter.end();
  m_graphicsView->setBackgroundBrush(QBrush(tile));
}

void ImageViewer::changeEvent(QEvent *event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::PaletteChange ||
      event->type() == QEvent::ApplicationPaletteChange) {
    updateBackground();
  }
}

void ImageViewer::setupToolbar() {
  m_toolbar = new QToolBar(this);
  m_toolbar->setMovable(false);

  QAction *zoomInAction = m_toolbar->addAction("+");
  zoomInAction->setToolTip("Zoom In (Ctrl++)");
  connect(zoomInAction, &QAction::triggered, this, &ImageViewer::zoomIn);

  QAction *zoomOutAction = m_toolbar->addAction("-");
  zoomOutAction->setToolTip("Zoom Out (Ctrl+-)");
  connect(zoomOutAction, &QAction::triggered, this, &ImageViewer::zoomOut);

  m_toolbar->addSeparator();

  QAction *fitAction = m_toolbar->addAction("Fit");
  fitAction->setToolTip("Fit to Window");
  connect(fitAction, &QAction::triggered, this, &ImageViewer::fitToWindow);

  QAction *actualSizeAction = m_toolbar->addAction("1:1");
  actualSizeAction->setToolTip("Actual Size (100%)");
  connect(actualSizeAction, &QAction::triggered, this,
          &ImageViewer::actualSize);
}

bool ImageViewer::loadImage(const QString &filePath) {
  QImageReader reader(filePath);
  reader.setAutoTransform(true);

  QImage image = reader.read();
  if (image.isNull()) {
    ThemedMessageBox::warning(
        this, tr("Image Viewer"),
        tr("Cannot load image: %1").arg(reader.errorString()));
    return false;
  }

  m_filePath = filePath;
  showImage(image);
  m_initialFitPending = true;
  reloadViewerOnChange(this, filePath, [this]() {
    QImageReader reader(m_filePath);
    reader.setAutoTransform(true);
    const QImage changed = reader.read();
    if (!changed.isNull())
      showImage(changed);
  });

  return true;
}

void ImageViewer::showImage(const QImage &image) {
  m_originalPixmap = QPixmap::fromImage(image);

  m_scene->clear();

  m_pixmapItem = m_scene->addPixmap(m_originalPixmap);
  m_scene->setSceneRect(m_originalPixmap.rect());

  QFileInfo fileInfo(m_filePath);
  m_infoLabel->setText(QString("%1  |  %2 x %3  |  %4")
                           .arg(fileInfo.fileName())
                           .arg(m_originalPixmap.width())
                           .arg(m_originalPixmap.height())
                           .arg(QLocale().formattedDataSize(fileInfo.size())));
}

bool ImageViewer::isSupportedImageFormat(const QString &extension) {
  static const QStringList supportedFormats = {
      "png", "jpg", "jpeg", "gif", "bmp", "webp", "svg", "ico", "tiff", "tif"};
  return supportedFormats.contains(extension.toLower());
}

void ImageViewer::zoomIn() {
  const double nextZoom =
      std::clamp(m_zoomFactor * ZOOM_STEP, MIN_ZOOM, MAX_ZOOM);
  if (nextZoom != m_zoomFactor) {
    m_zoomFactor = nextZoom;
    applyZoom();
  }
}

void ImageViewer::zoomOut() {
  const double nextZoom =
      std::clamp(m_zoomFactor / ZOOM_STEP, MIN_ZOOM, MAX_ZOOM);
  if (nextZoom != m_zoomFactor) {
    m_zoomFactor = nextZoom;
    applyZoom();
  }
}

void ImageViewer::fitToWindow() {
  if (!m_pixmapItem || m_originalPixmap.isNull()) {
    return;
  }

  m_graphicsView->fitInView(m_pixmapItem, Qt::KeepAspectRatio);

  QRectF sceneRect = m_scene->sceneRect();
  QRectF viewRect = m_graphicsView->viewport()->rect();

  double scaleX = viewRect.width() / sceneRect.width();
  double scaleY = viewRect.height() / sceneRect.height();
  m_zoomFactor = qMin(scaleX, scaleY);

  updateZoomLabel();
}

void ImageViewer::actualSize() {
  m_zoomFactor = 1.0;
  applyZoom();
}

void ImageViewer::applyZoom() {
  if (!m_graphicsView) {
    return;
  }

  m_graphicsView->resetTransform();
  m_graphicsView->scale(m_zoomFactor, m_zoomFactor);
  updateZoomLabel();
}

void ImageViewer::updateZoomLabel() {
  if (m_zoomLabel) {
    m_zoomLabel->setText(
        QString("%1%").arg(static_cast<int>(m_zoomFactor * 100)));
  }
}

void ImageViewer::wheelEvent(QWheelEvent *event) {
  if (event->modifiers() & Qt::ControlModifier) {
    if (event->angleDelta().y() > 0) {
      zoomIn();
    } else {
      zoomOut();
    }
    event->accept();
  } else {
    QWidget::wheelEvent(event);
  }
}

void ImageViewer::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);

  if (m_initialFitPending && !m_originalPixmap.isNull()) {
    m_initialFitPending = false;
    fitToWindow();
  }
}
