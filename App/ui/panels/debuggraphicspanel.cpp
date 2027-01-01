#include "debuggraphicspanel.h"

#include "../dialogs/styleddialog.h"
#include "../uistylehelper.h"
#include "debuggraphicsview.h"
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPersistentModelIndex>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <utility>

using namespace DebugGraphics;

namespace {
QString number(double n) { return QString::number(n, 'g', 5); }

QString vectorText(const QVector4D &v) {
  return QStringLiteral("(%1, %2, %3, %4)")
      .arg(number(v.x()), number(v.y()), number(v.z()), number(v.w()));
}

QLabel *infoLabel(const QString &name, QWidget *parent) {
  auto *label = new QLabel(parent);
  label->setObjectName(name);
  label->setTextFormat(Qt::PlainText);
  label->setTextInteractionFlags(Qt::TextSelectableByMouse);
  label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  return label;
}

QTableWidget *drawTable(const QString &name, const QStringList &columns,
                        QWidget *parent) {
  auto *table = new QTableWidget(0, columns.size(), parent);
  table->setObjectName(name);
  table->setHorizontalHeaderLabels(columns);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  table->setSelectionMode(QAbstractItemView::SingleSelection);
  table->setWordWrap(false);
  table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
  table->setAlternatingRowColors(true);
  table->verticalHeader()->hide();
  table->horizontalHeader()->setSectionResizeMode(
      QHeaderView::ResizeToContents);
  table->horizontalHeader()->setStretchLastSection(true);
  table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
  return table;
}

QTableWidgetItem *cell(QTableWidget *table, int row, int column,
                       const QString &text) {
  auto *item = new QTableWidgetItem(text);
  item->setToolTip(text);
  table->setItem(row, column, item);
  return item;
}
} // namespace

DebugGraphicsPanel::DebugGraphicsPanel(QWidget *parent) : QWidget(parent) {
  setObjectName("debugGraphicsPanel");
  setAttribute(Qt::WA_StyledBackground);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(10, 6, 10, 5);
  layout->setSpacing(6);
  m_fields = new QGridLayout;
  m_fields->setSpacing(8);
  m_body = new QBoxLayout(QBoxLayout::TopToBottom);
  layout->addLayout(m_body, 1);
  m_body->addLayout(m_fields);
  const auto field = [this](const QString &label, const QString &name,
                            const QString &hint) {
    auto *group = new QWidget(this);
    auto *row = new QHBoxLayout(group);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    auto *title = new QLabel(label, group);
    auto *edit = new QLineEdit(group);
    edit->setObjectName(name);
    edit->setMinimumWidth(75);
    edit->setMaxLength(256);
    edit->setAccessibleName(label);
    edit->setToolTip(hint);
    edit->setPlaceholderText(tr("Optional"));
    title->setBuddy(edit);
    row->addWidget(title);
    row->addWidget(edit, 1);
    connect(edit, &QLineEdit::textEdited, this,
            &DebugGraphicsPanel::inputChanged);
    connect(edit, &QLineEdit::returnPressed, this, &DebugGraphicsPanel::read);
    m_groups << group;
    return edit;
  };
  m_vertices = field(tr("Vertices"), "debugGraphicsVertices",
                     tr("Up to 256 positions. Use a flat array, vector rows or "
                        "records with a position field."));
  m_indices = field(tr("Indices"), "debugGraphicsIndices",
                    tr("Optional integer indices for GL_TRIANGLES. Empty draws "
                       "vertices in order."));
  m_matrix = field(
      tr("Matrix"), "debugGraphicsMatrix",
      tr("QMatrix4x4 or 16 numbers. Leave empty for clip-space vertices."));
  m_pixels = field(tr("Pixels"), "debugGraphicsPixels",
                   tr("CPU bytes, e.g. pixels after glReadPixels. Set "
                      "dimensions for a pointer or a flat array in Layout."));
  m_vertices->setPlaceholderText(tr("e.g. mesh.pos"));
  auto *actions = new QWidget(this);
  auto *buttons = new QHBoxLayout(actions);
  buttons->setContentsMargins(0, 0, 0, 0);
  buttons->setSpacing(6);
  auto *settings = new QPushButton(tr("Layout…"), actions);
  settings->setObjectName("debugGraphicsLayout");
  m_read = new QPushButton(tr("Read draw"), actions);
  m_read->setObjectName("debugGraphicsRead");
  m_read->setEnabled(false);
  m_read->setToolTip(tr("Read the selected frame using the debugger. No OpenGL "
                        "functions are called."));
  m_live = new QCheckBox(tr("Live"), actions);
  m_live->setObjectName("debugGraphicsLive");
  m_live->setChecked(true);
  m_live->setToolTip(tr("After the first read, refresh in this function and "
                        "thread at each pause while the tab is visible."));
  buttons->addWidget(settings);
  buttons->addWidget(m_read);
  buttons->addWidget(m_live);
  m_groups << actions;
  connect(settings, &QPushButton::clicked, this,
          &DebugGraphicsPanel::editLayout);
  connect(m_read, &QPushButton::clicked, this, &DebugGraphicsPanel::read);
  connect(m_live, &QCheckBox::toggled, this, &DebugGraphicsPanel::follow);

  auto *splitter = new QSplitter(Qt::Horizontal, this);
  splitter->setChildrenCollapsible(false);
  auto *preview = new QWidget(splitter);
  m_preview = new QVBoxLayout(preview);
  m_preview->setContentsMargins(0, 0, 0, 0);
  m_preview->setSpacing(4);
  m_toolbar = new QWidget(preview);
  m_tools = new QHBoxLayout(m_toolbar);
  m_tools->setContentsMargins(0, 0, 0, 0);
  m_tools->setSpacing(6);
  m_view = new DebugGraphicsView(preview);
  m_mode = new QComboBox(preview);
  m_mode->setObjectName("debugGraphicsMode");
  m_mode->setAccessibleName(tr("Preview mode"));
  m_mode->setToolTip(tr("Overlay compares projected triangles with the pixel "
                        "buffer. Split shows pinned pixels on the left."));
  auto *fit = new QPushButton(tr("Fit"), preview);
  fit->setToolTip(tr("Fit the draw (Home). Wheel to zoom, drag to pan."));
  m_pin = new QPushButton(tr("Pin"), preview);
  m_pin->setObjectName("debugGraphicsPin");
  m_pin->setCheckable(true);
  m_pin->setEnabled(false);
  m_pin->setToolTip(tr("Keep this draw across steps. Motion traces a vertex, "
                       "Split and Difference compare pixels."));
  m_copy = new QPushButton(tr("Copy pixels"), preview);
  m_copy->setObjectName("debugGraphicsCopy");
  m_copy->setToolTip(tr("Copy the current pixel buffer at its original "
                        "resolution, without overlays."));
  m_copy->setEnabled(false);
  m_summary = infoLabel("debugGraphicsSummary", this);
  m_summary->setWordWrap(true);
  m_tools->addWidget(m_mode);
  m_tools->addWidget(fit);
  m_tools->addWidget(m_pin);
  m_tools->addWidget(m_copy);
  m_tools->addWidget(m_summary, 1);
  m_preview->addWidget(m_toolbar);
  m_preview->addWidget(m_view, 1);
  m_matrixOnly = infoLabel("debugGraphicsBasis", preview);
  m_matrixOnly->setAlignment(Qt::AlignCenter);
  m_matrixOnly->hide();
  m_preview->addWidget(m_matrixOnly, 1);
  connect(m_view, &DebugGraphicsView::probeChanged, this,
          &DebugGraphicsPanel::updateDetails);
  connect(fit, &QPushButton::clicked, m_view, &DebugGraphicsView::fit);
  connect(m_mode, &QComboBox::currentIndexChanged, this, [this]() {
    m_view->setMode(
        static_cast<DebugGraphicsView::Mode>(m_mode->currentData().toInt()));
    m_view->fit();
    if (m_mode->currentData().toInt() == DebugGraphicsView::Motion &&
        m_tabs->currentWidget() == m_faces)
      m_tabs->setCurrentWidget(m_points);
    updateSelection();
  });
  connect(m_pin, &QPushButton::toggled, this, [this](bool checked) {
    m_pinned = checked ? m_draw : Snapshot{};
    m_view->pin(checked);
    m_pin->setText(checked ? tr("Unpin") : tr("Pin"));
    updateModes();
    updateTables();
    updateSummary();
  });
  connect(m_copy, &QPushButton::clicked, this, [this]() {
    if (!m_draw.image.isNull())
      QApplication::clipboard()->setImage(m_draw.image);
  });

  m_tabs = new QTabWidget(splitter);
  m_tabs->setObjectName("debugGraphicsData");
  m_tabs->setMinimumWidth(230);
  m_points =
      drawTable("debugGraphicsPointTable",
                {tr("ID"), "x/w", "y/w", "z/w", "w", tr("Clip test")}, m_tabs);
  m_transform = drawTable("debugGraphicsMatrixTable",
                          {"x", "y", "z", "w", tr("Clip")}, m_tabs);
  m_transform->verticalHeader()->show();
  m_transform->horizontalHeaderItem(4)->setToolTip(
      tr("Matrix × selected position. Each row gives one clip coordinate."));
  m_transform->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  m_transform->setSelectionBehavior(QAbstractItemView::SelectItems);
  m_faces = drawTable(
      "debugGraphicsFaceTable",
      {tr("ID"), tr("Vertices"), tr("Winding"), tr("Clip test")}, m_tabs);
  m_tabs->addTab(m_points, tr("Vertices"));
  m_tabs->addTab(m_transform, tr("Matrix"));
  m_tabs->addTab(m_faces, tr("Triangles"));
  splitter->addWidget(preview);
  splitter->addWidget(m_tabs);
  splitter->setSizes({660, 460});
  m_body->addWidget(splitter, 1);
  arrangeInputs();
  m_details = infoLabel("debugGraphicsDetails", this);
  m_status = infoLabel("debugGraphicsStatus", this);
  layout->addWidget(m_status);
  layout->addWidget(m_details);

  connect(m_view, &DebugGraphicsView::vertexPicked, this, [this](int index) {
    if (m_tabs->currentWidget() != m_transform)
      m_tabs->setCurrentWidget(m_points);
    m_points->setCurrentCell(index, 0);
    m_points->scrollToItem(m_points->item(index, 0));
    updateSelection();
  });
  connect(m_view, &DebugGraphicsView::trianglePicked, this, [this](int id) {
    for (int row = 0; row < m_projection.triangles.size(); ++row) {
      if (m_projection.triangles.at(row).index == id) {
        m_tabs->setCurrentWidget(m_faces);
        m_faces->setCurrentCell(row, 0);
        break;
      }
    }
  });
  connect(m_points, &QTableWidget::currentCellChanged, this,
          &DebugGraphicsPanel::updateSelection);
  connect(m_faces, &QTableWidget::currentCellChanged, this,
          &DebugGraphicsPanel::updateSelection);
  connect(m_transform, &QTableWidget::currentCellChanged, this,
          [this] { updateDetails(); });
  connect(m_tabs, &QTabWidget::currentChanged, this,
          &DebugGraphicsPanel::updateSelection);
  connect(&m_reader, &Reader::ready, this, &DebugGraphicsPanel::showDraw);
  connect(&m_reader, &Reader::failed, this, [this](const QString &message) {
    m_read->setEnabled(m_frameId >= 0);
    updateStatus(m_haveDraw ? tr("Snapshot · %1").arg(message) : message);
  });
  updateModes();
  updateStatus(tr("Pause to read C++ variables."));
}

void DebugGraphicsPanel::arrangeInputs() {
  int full = m_groups.last()->sizeHint().width() + 60;
  for (int i = 0; i < 4; ++i)
    full += m_groups.at(i)->minimumSizeHint().width();
  // In a short bottom dock use the horizontal space for controls and
  // reserve the full remaining height for the preview and tables.
  const bool compact =
      height() < 15 * fontMetrics().height() && width() >= full + 220;
  const int columns = !compact && width() >= full ? 4 : 2;
  if (m_columns == columns && m_compact == compact)
    return;
  m_columns = columns;
  if (m_compact != compact) {
    m_compact = compact;
    m_body->setDirection(compact ? QBoxLayout::LeftToRight
                                 : QBoxLayout::TopToBottom);
    m_fields->setVerticalSpacing(compact ? 4 : 8);
    if (compact) {
      m_preview->removeWidget(m_toolbar);
      m_tools->removeWidget(m_summary);
      m_fields->addWidget(m_toolbar, 3, 0, 1, 2);
      m_preview->insertWidget(0, m_summary);
    } else {
      m_fields->removeWidget(m_toolbar);
      m_preview->removeWidget(m_summary);
      m_preview->insertWidget(0, m_toolbar);
      m_tools->addWidget(m_summary, 1);
    }
    m_toolbar->show();
    m_summary->setVisible(!compact || !m_summary->text().isEmpty());
  }
  for (auto *group : std::as_const(m_groups))
    m_fields->removeWidget(group);
  for (int i = 0; i < 4; ++i)
    m_fields->addWidget(m_groups.at(i), i / columns, i % columns);
  if (compact)
    m_fields->addWidget(m_groups.last(), 2, 0, 1, 2);
  else
    m_fields->addWidget(m_groups.last(), 0, columns, 4 / columns, 1);
}

void DebugGraphicsPanel::resizeEvent(QResizeEvent *event) {
  QWidget::resizeEvent(event);
  arrangeInputs();
}

void DebugGraphicsPanel::setFrameContext(DapClient *client, int frameId) {
  // QPointer can be null already when QObject::destroyed is delivered.
  // Forget even untouched suggestions before another process is selected.
  const bool changed = !client || client != m_client;
  if (changed) {
    if (m_client)
      disconnect(m_client, nullptr, this, nullptr);
    if (client)
      m_client = client;
    else
      m_client.clear();
    m_edited = m_haveDraw = m_stale = false;
    m_followFrame.clear();
    m_inputs = {};
    for (auto *edit : {m_vertices, m_indices, m_matrix, m_pixels})
      edit->clear();
    m_draw = {};
    m_projection = {};
    m_pin->setChecked(false);
    m_pin->setEnabled(false);
    m_copy->setEnabled(false);
    m_view->setDraw(m_projection, {});
    m_view->fit();
    m_tabs->show();
    updateModes();
    updateTables();
    updateSummary();
    if (client) {
      connect(client, &DapClient::inspectionInvalidated, this,
              [this]() { setFrameContext(m_client, -1); });
      connect(client, &QObject::destroyed, this,
              [this]() { setFrameContext(nullptr, -1); });
      connect(client, &DapClient::restarting, this, [this]() {
        m_followFrame.clear();
        m_pin->setChecked(false);
      });
    }
  }
  if (!changed && m_frameId == frameId)
    return;
  m_reader.cancel();
  m_frameId = frameId;
  m_frame.clear();
  if (client && frameId >= 0) {
    if (!m_edited)
      for (auto *edit : {m_vertices, m_indices, m_matrix, m_pixels})
        edit->clear();
    const int thread = client->currentThreadId();
    for (const auto &frame : client->cachedStackFrames(thread)) {
      if (frame.id == frameId && !frame.name.isEmpty()) {
        m_frame = QString::number(thread) + '\n' + frame.source.path + '\n' +
                  frame.name;
        break;
      }
    }
  }
  m_read->setEnabled(m_frameId >= 0);
  m_stale = m_haveDraw;
  if (m_frameId < 0)
    updateStatus(m_haveDraw ? tr("Snapshot · waiting for a pause")
                            : tr("Pause to read C++ variables."));
  else if (!m_haveDraw)
    updateStatus(tr("Choose inputs in this frame, then Read draw."));
  else
    follow();
}

void DebugGraphicsPanel::showEvent(QShowEvent *event) {
  QWidget::showEvent(event);
  follow();
}

void DebugGraphicsPanel::follow() {
  if (!m_stale || m_frameId < 0 || !isVisible() || m_reader.busy())
    return;
  if (!m_live->isChecked() || m_followFrame.isEmpty())
    updateStatus(tr("Snapshot · choose Read draw to refresh"));
  else if (m_followFrame != m_frame)
    updateStatus(tr("Snapshot · different function or thread"));
  else
    read();
}

void DebugGraphicsPanel::dataChanged() {
  if (!m_haveDraw && !m_reader.busy())
    return;
  m_reader.cancel();
  m_read->setEnabled(m_frameId >= 0);
  m_stale = m_haveDraw;
  if (m_stale)
    follow();
  else
    updateStatus(tr("Values changed. Choose Read draw to try again."));
}

void DebugGraphicsPanel::suggestInputs(const QList<DapVariable> &locals) {
  // Suggestions only populate the form. A read always starts with an explicit
  // request, including for a buffer whose dimensions look plausible.
  if (m_edited || m_haveDraw || m_reader.busy())
    return;
  for (const auto &v : locals) {
    const auto name = v.name.toLower();
    if (name == "vertices" || name == "positions")
      m_vertices->setText(v.name);
    else if (name == "indices")
      m_indices->setText(v.name);
    else if (name == "mvp" || name == "transform" ||
             (m_matrix->text().isEmpty() && v.type.contains("QMatrix4x4")))
      m_matrix->setText(v.name);
    else if (name == "pixels" || name == "rgba")
      m_pixels->setText(v.name);
  }
}

void DebugGraphicsPanel::addInputMenu(QMenu &menu, const QString &expression,
                                      const QPersistentModelIndex &source) {
  if (m_frameId < 0 || expression.size() > 256)
    return;
  // DebugValueFormatter parenthesizes each parent in a member path.
  // Unwrap just those prefixes before applying the normal input validation.
  QString path = expression.trimmed();
  while (path.startsWith('(')) {
    const auto end = path.lastIndexOf(')');
    if (end < 1)
      return;
    const auto suffix = path.mid(end + 1);
    if (!suffix.isEmpty() && !suffix.startsWith('.') &&
        !suffix.startsWith("->") && !suffix.startsWith('['))
      return;
    path = path.mid(1, end - 1) + suffix;
  }
  Inputs input;
  input.vertices = path;
  if (!input.validate().isEmpty())
    return;
  auto *submenu = menu.addMenu(tr("Use in OpenGL"));
  for (auto *edit : {m_vertices, m_indices, m_matrix, m_pixels}) {
    auto *action = submenu->addAction(edit->accessibleName());
    connect(action, &QAction::triggered, this, [this, edit, source, path]() {
      if (!source.isValid() || m_frameId < 0)
        return;
      edit->setText(path);
      inputChanged();
      emit inputChosen();
      edit->setFocus();
    });
  }
}

void DebugGraphicsPanel::inputChanged() {
  m_reader.cancel();
  m_read->setEnabled(m_frameId >= 0);
  m_edited = true;
  m_followFrame.clear();
  m_stale = m_haveDraw;
  if (m_haveDraw)
    updateStatus(tr("Snapshot · inputs changed"));
  else if (m_frameId >= 0)
    updateStatus(tr("Choose inputs in this frame, then Read draw."));
}

void DebugGraphicsPanel::read() {
  if (!m_client || m_frameId < 0 || m_reader.busy())
    return;
  m_inputs.vertices = m_vertices->text().trimmed();
  m_inputs.indices = m_indices->text().trimmed();
  m_inputs.matrix = m_matrix->text().trimmed();
  m_inputs.pixels = m_pixels->text().trimmed();
  m_edited = true;
  m_read->setEnabled(false);
  updateStatus(m_haveDraw ? tr("Refreshing snapshot…") : tr("Reading draw…"));
  m_reader.read(m_client, m_frameId, m_inputs);
}

void DebugGraphicsPanel::showDraw(const Snapshot &draw) {
  const bool first = !m_haveDraw;
  if (first) {
    const QSignalBlocker blocker(m_mode);
    m_mode->setCurrentIndex(-1);
    m_view->fit();
  }
  m_draw = draw;
  m_projection = Projection(draw);
  m_followFrame = m_frame;
  m_haveDraw = true;
  m_stale = false;
  m_read->setEnabled(true);
  m_copy->setEnabled(!draw.image.isNull());
  m_pin->setEnabled(true);
  m_view->setDraw(m_projection, draw.image);
  updateModes();
  updateTables();
  if (first && !draw.positions.isEmpty())
    m_tabs->setCurrentWidget(m_points);
  updateSummary();
  updateStatus({});
}

void DebugGraphicsPanel::updateModes() {
  const QSignalBlocker blocker(m_mode);
  const int selected = m_mode->currentData().toInt();
  m_mode->clear();
  const bool geometry = !m_draw.positions.isEmpty();
  const bool pixels = !m_draw.image.isNull();
  if (pixels && geometry)
    m_mode->addItem(tr("Overlay"), int(DebugGraphicsView::Overlay));
  if (geometry || !pixels)
    m_mode->addItem(tr("Geometry"), int(DebugGraphicsView::Geometry));
  if (geometry && m_pinned.positions.size() == m_draw.positions.size() &&
      m_pinned.indices == m_draw.indices)
    m_mode->addItem(tr("Motion"), int(DebugGraphicsView::Motion));
  if (pixels) {
    m_mode->addItem(tr("Pixels"), int(DebugGraphicsView::Pixels));
    m_mode->addItem(tr("Alpha"), int(DebugGraphicsView::Alpha));
    if (m_view->changedPixels() >= 0) {
      m_mode->addItem(tr("Split"), int(DebugGraphicsView::Split));
      m_mode->addItem(tr("Difference"), int(DebugGraphicsView::Difference));
    }
  }
  m_mode->setCurrentIndex(qMax(0, m_mode->findData(selected)));
  m_view->setMode(
      static_cast<DebugGraphicsView::Mode>(m_mode->currentData().toInt()));
  m_mode->setEnabled(pixels || geometry);
}

void DebugGraphicsPanel::updateTables() {
  const int current = m_points->currentRow();
  const QSignalBlocker block(m_points), faces(m_faces), matrix(m_transform),
      tabs(m_tabs);
  const int face = m_faces->currentRow();
  const int selectedRow = m_transform->currentRow();
  const int selectedColumn = m_transform->currentColumn();
  m_points->clearContents();
  m_points->setRowCount(m_projection.vertices.size());
  for (int i = 0; i < m_projection.vertices.size(); ++i) {
    const auto &v = m_projection.vertices.at(i);
    cell(m_points, i, 0, QString::number(i))
        ->setToolTip(
            tr("Input %1\nClip %2")
                .arg(vectorText(m_draw.positions.at(i)), vectorText(v.clip)));
    for (int j = 0; j < 3; ++j) {
      const QString text = v.projectable()
                               ? number(double(v.clip[j]) / v.clip.w())
                               : QStringLiteral("—");
      cell(m_points, i, j + 1, text);
    }
    cell(m_points, i, 4, number(v.clip.w()));
    auto *test = cell(m_points, i, 5, v.description());
    if (v.outside || !v.projectable())
      test->setForeground(m_theme.warningColor);
  }
  if (current >= 0 && current < m_points->rowCount())
    m_points->setCurrentCell(current, 0);

  m_transform->clearContents();
  m_transform->setRowCount(m_draw.hasMatrix ? 4 : 0);
  if (m_draw.hasMatrix) {
    m_transform->setVerticalHeaderLabels({"x", "y", "z", "w"});
    for (int row = 0; row < 4; ++row) {
      for (int col = 0; col < 4; ++col) {
        const auto value = m_draw.matrix(row, col);
        auto *item = cell(m_transform, row, col, number(value));
        item->setTextAlignment(Qt::AlignCenter);
        QString tip = tr("Row %1, column %2 · %3")
                          .arg(row)
                          .arg(col)
                          .arg(value, 0, 'g', 9);
        if (m_pinned.hasMatrix && m_pinned.matrix(row, col) != value) {
          tip += tr("\nPinned %1").arg(m_pinned.matrix(row, col), 0, 'g', 9);
          item->setBackground(m_theme.accentSoftColor);
          item->setForeground(
              UIStyleHelper::readableText(m_theme, m_theme.accentSoftColor));
          QFont bold = item->font();
          bold.setBold(true);
          item->setFont(bold);
        }
        item->setToolTip(tip);
      }
    }
  }

  if (selectedRow >= 0 && m_draw.hasMatrix)
    m_transform->setCurrentCell(selectedRow, selectedColumn);
  m_faces->clearContents();
  m_faces->setRowCount(m_projection.triangles.size());
  for (int i = 0; i < m_projection.triangles.size(); ++i) {
    const auto &triangle = m_projection.triangles.at(i);
    const auto &v = triangle.corners;
    cell(m_faces, i, 0, QString::number(triangle.index));
    cell(m_faces, i, 1,
         QStringLiteral("%1, %2, %3").arg(v[0]).arg(v[1]).arg(v[2]));
    const double area = triangle.signedArea;
    cell(m_faces, i, 2,
         area == 0  ? QStringLiteral("—")
         : area > 0 ? tr("CCW")
                    : tr("CW"))
        ->setToolTip(
            tr("Signed area after clipping in NDC · %1").arg(number(area)));
    const bool partial = std::any_of(v.begin(), v.end(), [this](int index) {
      return m_projection.vertices.at(index).outside != 0;
    });
    cell(m_faces, i, 3,
         triangle.clipped.isEmpty() ? tr("Outside")
         : area == 0                ? tr("Zero area")
         : partial                  ? tr("Partial")
                                    : tr("Inside"));
  }
  if (face >= 0 && face < m_faces->rowCount())
    m_faces->setCurrentCell(face, 0);
  const bool points = m_points->rowCount() > 0;
  m_tabs->setTabEnabled(0, points);
  m_tabs->setTabEnabled(1, m_draw.hasMatrix);
  m_tabs->setTabEnabled(2, m_faces->rowCount() > 0);
  m_tabs->setVisible(points || m_draw.hasMatrix);
  const bool matrixOnly = m_draw.hasMatrix && !points && m_draw.image.isNull();
  m_view->setVisible(!matrixOnly);
  m_matrixOnly->setVisible(matrixOnly);
  if (matrixOnly) {
    m_matrixOnly->setText(
        tr("Matrix × column vector\n\nOrigin → %1\nX direction → %2\nY "
           "direction → %3\nZ direction → %4")
            .arg(vectorText(m_draw.matrix.column(3)),
                 vectorText(m_draw.matrix.column(0)),
                 vectorText(m_draw.matrix.column(1)),
                 vectorText(m_draw.matrix.column(2))));
  }
  updateSelection();
}

void DebugGraphicsPanel::updateSelection() {
  const int vertex = qMax(0, m_points->currentRow());
  const int face = m_faces->currentRow();
  if (m_tabs->currentWidget() == m_faces && face >= 0 &&
      face < m_projection.triangles.size())
    m_view->selectTriangle(m_projection.triangles.at(face).index);
  else {
    const bool trace =
        m_mode->currentData().toInt() == DebugGraphicsView::Motion;
    m_view->selectVertex(trace || m_tabs->currentWidget() == m_transform
                             ? vertex
                             : m_points->currentRow());
  }
  if (m_draw.hasMatrix) {
    const QSignalBlocker block(m_transform);
    const auto position = m_draw.positions.value(vertex, QVector4D(0, 0, 0, 1));
    const auto clip = m_draw.matrix * position;
    for (int row = 0; row < 4; ++row) {
      auto *result = cell(m_transform, row, 4, number(clip[row]));
      result->setTextAlignment(Qt::AlignCenter);
      QStringList terms;
      for (int i = 0; i < 4; ++i)
        terms << QString("%1 × %2").arg(number(m_draw.matrix(row, i)),
                                        number(position[i]));
      result->setToolTip(terms.join(" + ") + " = " + result->text());
      const bool outside =
          row == 3 ? clip.w() <= 0 : qAbs(clip[row]) > clip.w();
      result->setForeground(outside ? m_theme.warningColor
                                    : m_theme.successColor);
    }
  }
  updateDetails();
}

void DebugGraphicsPanel::updateSummary() {
  QStringList parts, changes;
  const auto geometry = m_projection.summary();
  if (!geometry.isEmpty())
    parts << geometry;
  if (m_pinned.hasMatrix && m_draw.hasMatrix) {
    for (int row = 0; row < 4; ++row)
      for (int col = 0; col < 4; ++col)
        if (m_pinned.matrix(row, col) != m_draw.matrix(row, col))
          changes << tr("M(%1, %2)  %3 → %4")
                         .arg(row)
                         .arg(col)
                         .arg(number(m_pinned.matrix(row, col)),
                              number(m_draw.matrix(row, col)));
  }
  if (changes.size() == 1)
    parts << changes.first();
  else if (!changes.isEmpty())
    parts << tr("%1 matrix values changed").arg(changes.size());
  m_summary->setText(parts.join("  ·  "));
  m_summary->setToolTip(changes.size() > 1 ? changes.join('\n')
                                           : m_summary->text());
  m_summary->setAccessibleName(m_summary->text());
  m_summary->setVisible(!m_compact || !parts.isEmpty());
}

void DebugGraphicsPanel::updateStatus(const QString &message) {
  m_status->setText(message);
  m_status->setToolTip(message);
  m_status->setVisible(!message.isEmpty());
  m_details->setVisible(message.isEmpty());
}

void DebugGraphicsPanel::updateDetails(const QString &probe) {
  QStringList parts;
  if (!probe.isEmpty())
    parts << probe;
  else if (m_tabs->currentWidget() == m_faces && m_faces->currentRow() >= 0 &&
           m_faces->currentRow() < m_projection.triangles.size()) {
    const auto &face = m_projection.triangles.at(m_faces->currentRow());
    parts << tr("Triangle %1 · signed area in NDC %2")
                 .arg(face.index)
                 .arg(number(face.signedArea));
  } else if (m_mode->currentData().toInt() == DebugGraphicsView::Motion &&
             !m_draw.positions.isEmpty() &&
             m_pinned.positions.size() == m_draw.positions.size()) {
    const int i = qMax(0, m_points->currentRow());
    const auto before = m_pinned.matrix * m_pinned.positions.at(i);
    const auto after = m_projection.vertices.at(i).clip;
    parts << tr("Vertex %1 · pinned %2 → current %3")
                 .arg(i)
                 .arg(vectorText(before), vectorText(after));
  } else if (m_tabs->currentWidget() == m_points &&
             m_points->currentRow() >= 0 &&
             m_points->currentRow() < m_projection.vertices.size()) {
    const int i = m_points->currentRow();
    parts << tr("Vertex %1 · input %2 → clip %3")
                 .arg(i)
                 .arg(vectorText(m_draw.positions[i]),
                      vectorText(m_projection.vertices[i].clip));
  } else if (m_tabs->currentWidget() == m_transform && m_draw.hasMatrix) {
    const int i = qMax(0, m_points->currentRow());
    if (m_draw.positions.isEmpty())
      parts << tr("Origin → %1").arg(vectorText(m_draw.matrix.column(3)));
    else
      parts << tr("Vertex %1 · position %2")
                   .arg(i)
                   .arg(vectorText(m_draw.positions.at(i)));
    if (m_transform->currentRow() >= 0) {
      const int row = m_transform->currentRow();
      if (auto *result = m_transform->item(row, 4))
        parts << tr("clip.%1 = %2")
                     .arg(QStringLiteral("xyzw").at(row))
                     .arg(result->toolTip());
    }
    if (m_draw.matrix.determinant() == 0)
      parts << tr("Singular matrix");
  } else if (!m_draw.positions.isEmpty()) {
    parts << tr("%1 vertices").arg(m_draw.positions.size());
    parts << tr("%1 triangles")
                 .arg(m_projection.triangles.size() + m_projection.invalid);
  }
  if (probe.isEmpty() && !m_draw.image.isNull()) {
    parts << tr("%1 × %2 pixels")
                 .arg(m_draw.image.width())
                 .arg(m_draw.image.height());
    if (m_view->changedPixels() >= 0)
      parts << tr("%1 changed").arg(m_view->changedPixels());
    else if (!m_pinned.image.isNull())
      parts << tr("Pinned size differs");
  }
  m_details->setText(parts.join("  ·  "));
  m_details->setToolTip(m_details->text());
}

void DebugGraphicsPanel::editLayout() {
  StyledDialog dialog(this);
  dialog.setWindowTitle(tr("OpenGL input layout"));
  auto *layout = new QFormLayout(&dialog);
  const auto spin = [&](const QString &label, int min, int max, int value) {
    auto *box = new QSpinBox(&dialog);
    box->setRange(min, max);
    box->setValue(value);
    box->setKeyboardTracking(false);
    layout->addRow(label, box);
    return box;
  };
  auto *components =
      spin(tr("Flat position components"), 2, 4, m_inputs.components);
  auto *stride = spin(tr("Vertex stride (scalars)"), 0, 64, m_inputs.stride);
  stride->setSpecialValueText(tr("Tightly packed"));
  auto *offset = spin(tr("Position offset (scalars)"), 0, 62, m_inputs.offset);
  offset->setToolTip(
      tr("Scalars to skip at the start of each flat vertex record."));
  auto *order = new QComboBox(&dialog);
  order->addItems({tr("Column-major"), tr("Row-major")});
  order->setCurrentIndex(m_inputs.rowMajor ? 1 : 0);
  order->setToolTip(
      tr("Only for raw arrays. QMatrix4x4 always stores columns."));
  layout->addRow(tr("Raw matrix order"), order);
  auto *format = new QComboBox(&dialog);
  format->addItems({"RGBA8", "BGRA8", "RGB8", "R8"});
  format->setCurrentIndex(int(m_inputs.format));
  layout->addRow(tr("Pixel format"), format);
  auto *width = spin(tr("Width (pixels)"), 0, MaxPixelBytes, m_inputs.width);
  auto *height = spin(tr("Height (pixels)"), 0, MaxPixelBytes, m_inputs.height);
  for (auto *box : {width, height})
    box->setSpecialValueText(tr("From array"));
  auto *rowBytes =
      spin(tr("Row stride (bytes)"), 0, MaxPixelBytes, m_inputs.rowBytes);
  rowBytes->setSpecialValueText(tr("Tightly packed"));
  auto *bottomUp =
      new QCheckBox(tr("First row is the bottom row (OpenGL)"), &dialog);
  bottomUp->setChecked(m_inputs.bottomUp);
  layout->addRow(bottomUp);
  auto *hint = new QLabel(
      tr("Set both dimensions for a pointer or a flat array. "
         "Use the row stride to include any padding. Maximum read is 16 MiB."),
      &dialog);
  hint->setWordWrap(true);
  layout->addRow(hint);
  auto *buttons = new QDialogButtonBox(
      QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
  layout->addRow(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
  dialog.applyTheme(m_theme);
  const QPointer<DapClient> client = m_client;
  if (dialog.exec() != QDialog::Accepted || !client || client != m_client)
    return;
  m_inputs.components = components->value();
  m_inputs.stride = stride->value();
  m_inputs.offset = offset->value();
  m_inputs.rowMajor = order->currentIndex() == 1;
  m_inputs.format = static_cast<Inputs::PixelFormat>(format->currentIndex());
  m_inputs.width = width->value();
  m_inputs.height = height->value();
  m_inputs.rowBytes = rowBytes->value();
  m_inputs.bottomUp = bottomUp->isChecked();
  inputChanged();
}

void DebugGraphicsPanel::applyTheme(const Theme &theme) {
  m_theme = theme;
  setStyleSheet(
      UIStyleHelper::panelStyle(theme, objectName()) +
      UIStyleHelper::lineEditStyle(theme) +
      UIStyleHelper::comboBoxStyle(theme) +
      UIStyleHelper::tabWidgetStyle(theme) +
      UIStyleHelper::tableWidgetStyle(theme) +
      UIStyleHelper::checkBoxStyle(theme) +
      UIStyleHelper::secondaryButtonStyle(theme) +
      UIStyleHelper::scrollBarStyle(theme) +
      QString("QLineEdit, QPushButton { padding: 3px 8px; }"
              "QComboBox { padding-top: 3px; padding-bottom: 3px; }"
              "QWidget#debugGraphicsView { background: %1; color: %2; }"
              "QHeaderView, QTableCornerButton::section { background: %3; "
              "border: none; }"
              "QLabel#debugGraphicsSummary { color: %2; font-weight: bold; }")
          .arg(theme.backgroundColor.name(), theme.foregroundColor.name(),
               theme.surfaceColor.name()));
  m_read->setStyleSheet(UIStyleHelper::primaryButtonStyle(theme) +
                        "QPushButton { padding: 3px 10px; }");
  QPalette palette = m_view->palette();
  palette.setColor(QPalette::Base, theme.backgroundColor);
  palette.setColor(QPalette::Text, theme.foregroundColor);
  palette.setColor(QPalette::Highlight, theme.accentColor);
  m_view->setPalette(palette);
  if (m_haveDraw)
    updateTables();
  arrangeInputs();
}
