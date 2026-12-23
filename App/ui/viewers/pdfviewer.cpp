#include "pdfviewer.h"
#include "../dialogs/themedmessagebox.h"
#include "viewerreload.h"
#include <QFileInfo>
#include <QPdfPageNavigator>

PdfViewer::PdfViewer(QWidget *parent)
    : QWidget(parent), m_document(nullptr), m_pdfView(nullptr),
      m_toolbar(nullptr), m_pageLabel(nullptr), m_zoomLabel(nullptr),
      m_pageSpinBox(nullptr), m_zoomFactor(1.0) {
  setupUi();
}

void PdfViewer::setupUi() {
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  setupToolbar();
  layout->addWidget(m_toolbar);

  m_document = new QPdfDocument(this);
  m_pdfView = new QPdfView(this);
  m_pdfView->setDocument(m_document);
  m_pdfView->setPageMode(QPdfView::PageMode::MultiPage);
  m_pdfView->setZoomMode(QPdfView::ZoomMode::FitToWidth);

  layout->addWidget(m_pdfView, 1);

  auto *infoBar = new QHBoxLayout();
  m_pageLabel = new QLabel(this);
  m_zoomLabel = new QLabel("100%", this);
  m_zoomLabel->setAlignment(Qt::AlignRight);
  infoBar->addWidget(m_pageLabel, 1);
  infoBar->addWidget(m_zoomLabel);
  infoBar->setContentsMargins(5, 2, 5, 2);
  layout->addLayout(infoBar);

  setLayout(layout);

  connect(m_document, &QPdfDocument::statusChanged, this,
          [this](QPdfDocument::Status status) {
            if (status == QPdfDocument::Status::Ready) {
              updatePageLabel();
              if (m_pageSpinBox) {
                m_pageSpinBox->setRange(1, m_document->pageCount());
                m_pageSpinBox->setValue(1);
              }
            }
          });
  connect(m_pdfView->pageNavigator(), &QPdfPageNavigator::currentPageChanged,
          this, [this](int page) {
            const QSignalBlocker blocker(m_pageSpinBox);
            m_pageSpinBox->setValue(page + 1);
            updatePageLabel();
          });
}

PdfViewer::~PdfViewer() {
  // The view may still scroll while its parts are deleted.
  m_pdfView->pageNavigator()->disconnect(this);
  m_document->disconnect(this);
}

void PdfViewer::setupToolbar() {
  m_toolbar = new QToolBar(this);
  m_toolbar->setMovable(false);

  QAction *prevAction = m_toolbar->addAction("◀");
  prevAction->setToolTip("Previous Page");
  connect(prevAction, &QAction::triggered, this, &PdfViewer::previousPage);

  m_pageSpinBox = new QSpinBox(this);
  m_pageSpinBox->setMinimum(1);
  m_pageSpinBox->setMaximum(1);
  m_pageSpinBox->setToolTip("Go to page");
  connect(m_pageSpinBox, QOverload<int>::of(&QSpinBox::valueChanged), this,
          &PdfViewer::goToPage);
  m_toolbar->addWidget(m_pageSpinBox);

  QAction *nextAction = m_toolbar->addAction("▶");
  nextAction->setToolTip("Next Page");
  connect(nextAction, &QAction::triggered, this, &PdfViewer::nextPage);

  m_toolbar->addSeparator();

  QAction *zoomOutAction = m_toolbar->addAction("-");
  zoomOutAction->setToolTip("Zoom Out");
  connect(zoomOutAction, &QAction::triggered, this, &PdfViewer::zoomOut);

  QAction *zoomInAction = m_toolbar->addAction("+");
  zoomInAction->setToolTip("Zoom In");
  connect(zoomInAction, &QAction::triggered, this, &PdfViewer::zoomIn);

  m_toolbar->addSeparator();

  QAction *fitWidthAction = m_toolbar->addAction("Fit Width");
  fitWidthAction->setToolTip("Fit to Width");
  connect(fitWidthAction, &QAction::triggered, this, &PdfViewer::fitWidth);

  QAction *fitPageAction = m_toolbar->addAction("Fit Page");
  fitPageAction->setToolTip("Fit Whole Page");
  connect(fitPageAction, &QAction::triggered, this, &PdfViewer::fitPage);
}

bool PdfViewer::loadPdf(const QString &filePath) {
  if (!m_document) {
    return false;
  }

  QPdfDocument::Error error = m_document->load(filePath);
  if (error != QPdfDocument::Error::None) {
    QString errorMsg;
    switch (error) {
    case QPdfDocument::Error::FileNotFound:
      errorMsg = tr("File not found");
      break;
    case QPdfDocument::Error::InvalidFileFormat:
      errorMsg = tr("Invalid PDF format");
      break;
    case QPdfDocument::Error::IncorrectPassword:
      errorMsg = tr("Password protected PDF");
      break;
    case QPdfDocument::Error::UnsupportedSecurityScheme:
      errorMsg = tr("Unsupported security scheme");
      break;
    default:
      errorMsg = tr("Unknown error");
      break;
    }
    ThemedMessageBox::warning(this, tr("PDF Viewer"),
                              tr("Cannot load PDF: %1").arg(errorMsg));
    return false;
  }

  m_filePath = filePath;
  updatePageLabel();
  updateZoomLabel();
  reloadViewerOnChange(this, filePath, [this]() { reloadPdf(); });

  return true;
}

void PdfViewer::reloadPdf() {
  // Keep the pages on screen while a tool is still writing the file.
  QPdfDocument finished;
  if (finished.load(m_filePath) != QPdfDocument::Error::None)
    return;
  auto *navigator = m_pdfView->pageNavigator();
  const int page = navigator->currentPage();
  const QPointF location = navigator->currentLocation();
  if (m_document->load(m_filePath) != QPdfDocument::Error::None)
    return;
  navigator->jump(qBound(0, page, m_document->pageCount() - 1), location);
}

double PdfViewer::shownZoom() const {
  if (m_pdfView->zoomMode() == QPdfView::ZoomMode::Custom ||
      m_document->pageCount() == 0)
    return m_zoomFactor;
  // The view does not say how far it zoomed to fit the page.
  const int page = qMax(0, m_pdfView->pageNavigator()->currentPage());
  const QSizeF points = m_document->pagePointSize(page);
  const QMargins margins = m_pdfView->documentMargins();
  const QSize room = m_pdfView->viewport()->size();
  const double width = (room.width() - margins.left() - margins.right()) /
                       (points.width() * logicalDpiX() / 72);
  const double height = (room.height() - m_pdfView->pageSpacing()) /
                        (points.height() * logicalDpiY() / 72);
  const double zoom = m_pdfView->zoomMode() == QPdfView::ZoomMode::FitToWidth
                          ? width
                          : qMin(width, height);
  return qBound(MIN_ZOOM, zoom, MAX_ZOOM);
}

bool PdfViewer::isSupportedPdfFormat(const QString &extension) {
  return extension.toLower() == "pdf";
}

void PdfViewer::zoomIn() {
  m_zoomFactor = shownZoom();
  if (m_zoomFactor < MAX_ZOOM) {
    m_zoomFactor *= ZOOM_STEP;
    m_pdfView->setZoomMode(QPdfView::ZoomMode::Custom);
    m_pdfView->setZoomFactor(m_zoomFactor);
    updateZoomLabel();
  }
}

void PdfViewer::zoomOut() {
  m_zoomFactor = shownZoom();
  if (m_zoomFactor > MIN_ZOOM) {
    m_zoomFactor /= ZOOM_STEP;
    m_pdfView->setZoomMode(QPdfView::ZoomMode::Custom);
    m_pdfView->setZoomFactor(m_zoomFactor);
    updateZoomLabel();
  }
}

void PdfViewer::goToPage(int page) {
  if (!m_pdfView || !m_document) {
    return;
  }

  int pageIndex = page - 1;
  if (pageIndex >= 0 && pageIndex < m_document->pageCount()) {
    auto *navigator = m_pdfView->pageNavigator();
    if (navigator) {
      navigator->jump(pageIndex, QPointF());
    }
  }
  updatePageLabel();
}

void PdfViewer::previousPage() {
  if (m_pageSpinBox && m_pageSpinBox->value() > 1) {
    m_pageSpinBox->setValue(m_pageSpinBox->value() - 1);
  }
}

void PdfViewer::nextPage() {
  if (m_pageSpinBox && m_document &&
      m_pageSpinBox->value() < m_document->pageCount()) {
    m_pageSpinBox->setValue(m_pageSpinBox->value() + 1);
  }
}

void PdfViewer::fitWidth() {
  if (m_pdfView) {
    m_pdfView->setZoomMode(QPdfView::ZoomMode::FitToWidth);
    updateZoomLabel();
  }
}

void PdfViewer::fitPage() {
  if (m_pdfView) {
    m_pdfView->setZoomMode(QPdfView::ZoomMode::FitInView);
    updateZoomLabel();
  }
}

void PdfViewer::updatePageLabel() {
  if (!m_document || !m_pageLabel) {
    return;
  }

  int currentPage = 1;
  if (m_pageSpinBox) {
    currentPage = m_pageSpinBox->value();
  }

  m_pageLabel->setText(
      QString("Page %1 of %2").arg(currentPage).arg(m_document->pageCount()));
}

void PdfViewer::updateZoomLabel() {
  if (!m_zoomLabel) {
    return;
  }
  switch (m_pdfView->zoomMode()) {
  case QPdfView::ZoomMode::FitToWidth:
    m_zoomLabel->setText(tr("Fit width"));
    break;
  case QPdfView::ZoomMode::FitInView:
    m_zoomLabel->setText(tr("Fit page"));
    break;
  default:
    m_zoomLabel->setText(QString("%1%").arg(qRound(m_zoomFactor * 100)));
  }
}
