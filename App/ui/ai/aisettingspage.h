#ifndef AISETTINGSPAGE_H
#define AISETTINGSPAGE_H

#include "../../ai/aiservice.h"

#include <QWidget>

class AiExtensions;
class AiToolHost;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTableWidget;

// The AI page of the preferences. Changes apply at once.
class AiSettingsPage : public QWidget {
  Q_OBJECT
public:
  // `tools` and `extensions` may be null; their sections are then left out.
  AiSettingsPage(AiService &service, AiToolHost *tools,
                 AiExtensions *extensions, QWidget *parent = nullptr);

private:
  void load();
  void apply(const std::function<void(AiSettings &)> &change);
  void updateServers();
  void updateModels();
  void updateExtensions();
  void editConnection(const QString &id);
  QString selectedConnection() const;

  AiService &m_service;
  AiToolHost *m_tools;
  AiExtensions *m_extensions;
  bool m_loading = false;

  QCheckBox *m_offline;
  QTableWidget *m_servers;
  QPushButton *m_edit;
  QPushButton *m_remove;
  QPushButton *m_connect;
  QPushButton *m_disconnect;
  QMap<AiTask, QComboBox *> m_models;
  QSpinBox *m_context;
  QSpinBox *m_output;
  QSpinBox *m_timeout;
  QCheckBox *m_completion;
  QSpinBox *m_debounce;
  QLineEdit *m_disabledLanguages;
  QLineEdit *m_exclude;
  QLineEdit *m_include;
  QLineEdit *m_sensitive;
  QSpinBox *m_maxFile;
  QCheckBox *m_history;
  QSpinBox *m_steps;
  QSpinBox *m_minutes;
  QSpinBox *m_testRuns;
  QTableWidget *m_permissions = nullptr;
  QCheckBox *m_extensionsEnabled = nullptr;
  QListWidget *m_extensionList = nullptr;
};

#endif
