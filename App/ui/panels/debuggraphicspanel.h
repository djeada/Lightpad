#ifndef DEBUGGRAPHICSPANEL_H
#define DEBUGGRAPHICSPANEL_H

#include "../../dap/graphicsreader.h"
#include "../../settings/theme.h"
#include <QWidget>

class DebugGraphicsView;
class QBoxLayout;
class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QPersistentModelIndex;
class QPushButton;
class QTableWidget;
class QTabWidget;

class DebugGraphicsPanel : public QWidget {
  Q_OBJECT

public:
  explicit DebugGraphicsPanel(QWidget *parent = nullptr);
  void applyTheme(const Theme &theme);
  void setFrameContext(DapClient *client, int frameId);
  void suggestInputs(const QList<DapVariable> &locals);
  void dataChanged();
  void addInputMenu(QMenu &menu, const QString &expression,
                    const QPersistentModelIndex &source);

signals:
  void inputChosen();

protected:
  void showEvent(QShowEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;

private:
  void read();
  void follow();
  void inputChanged();
  void editLayout();
  void showDraw(const DebugGraphics::Snapshot &draw);
  void updateModes();
  void updateTables();
  void updateSelection();
  void updateSummary();
  void updateStatus(const QString &message);
  void updateDetails(const QString &probe = {});
  void arrangeInputs();

  DebugGraphics::Reader m_reader;
  QPointer<DapClient> m_client;
  int m_frameId = -1;
  QString m_frame;
  QString m_followFrame;
  bool m_edited = false;
  bool m_stale = false;
  bool m_haveDraw = false;

  DebugGraphics::Inputs m_inputs;
  DebugGraphics::Snapshot m_draw, m_pinned;
  DebugGraphics::Projection m_projection;
  Theme m_theme;
  QBoxLayout *m_body;
  QBoxLayout *m_preview;
  QBoxLayout *m_tools;
  QGridLayout *m_fields;
  QWidget *m_toolbar;
  QList<QWidget *> m_groups;
  int m_columns = 0;
  bool m_compact = false;
  QLineEdit *m_vertices;
  QLineEdit *m_indices;
  QLineEdit *m_matrix;
  QLineEdit *m_pixels;
  QPushButton *m_read;
  QCheckBox *m_live;
  QPushButton *m_pin;
  QPushButton *m_copy;
  QComboBox *m_mode;
  DebugGraphicsView *m_view;
  QTabWidget *m_tabs;
  QTableWidget *m_points;
  QTableWidget *m_transform;
  QTableWidget *m_faces;
  QLabel *m_matrixOnly;
  QLabel *m_summary;
  QLabel *m_status;
  QLabel *m_details;
};

#endif
