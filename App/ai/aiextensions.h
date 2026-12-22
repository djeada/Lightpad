#ifndef AIEXTENSIONS_H
#define AIEXTENSIONS_H

#include "aiprovider.h"
#include "aisettings.h"
#include "aitools.h"
#include "iaiextension.h"

#include <QProcess>
#include <QTemporaryDir>

// A program that speaks the Model Context Protocol over its standard input
// and output. It is started with a small environment in an empty folder and
// is told nothing about the project. Its tools always need approval.
class AiMcpClient : public QObject {
  Q_OBJECT
public:
  enum class State { Stopped, Starting, Ready, Failed };

  AiMcpClient(const AiSettings::McpServer &server, AiToolHost *host,
              QObject *parent = nullptr);
  ~AiMcpClient() override;

  void start();
  void stop();
  State state() const { return m_state; }
  QString error() const { return m_error; }
  QString name() const { return m_server.name; }
  QStringList tools() const { return m_tools; }
  static QString toolName(const QString &server, const QString &tool);

  static constexpr qint64 MaxMessageBytes = 4 * 1024 * 1024;

signals:
  void changed();

private:
  using Answer =
      std::function<void(const QJsonObject &result, const QString &error)>;
  int request(const QString &method, const QJsonObject &params, Answer answer);
  void write(const QJsonObject &message);
  void onOutput();
  void onMessage(const QJsonObject &message);
  void onTools(const QJsonObject &result);
  void fail(const QString &message);

  AiSettings::McpServer m_server;
  AiToolHost *m_host;
  QProcess *m_process = nullptr;
  std::unique_ptr<QTemporaryDir> m_folder;
  State m_state = State::Stopped;
  QString m_error;
  QByteArray m_buffer;
  QByteArray m_errors;
  QHash<int, Answer> m_pending;
  QStringList m_tools;
  int m_nextId = 0;
};

// Plugins and MCP servers. Nothing is loaded or started unless the user
// turned extensions on, and one that fails leaves everything else working.
class AiExtensions : public QObject {
  Q_OBJECT
public:
  struct Status {
    QString name;
    QString source; // File or command.
    bool loaded = false;
    QString message; // What it provides, or why it was not loaded.
  };

  AiExtensions(AiProviderRegistry &providers, AiToolHost &host,
               std::function<QString()> projectRoot, QObject *parent = nullptr);
  ~AiExtensions() override;

  // Follows the settings. Plugins stay in memory once loaded.
  void apply(const AiSettings &settings);
  bool loadPlugin(const QString &file);
  // For tests and for extensions that are part of the application.
  bool add(IAiExtension *extension, const QString &source);
  void remove(const QString &id);

  QList<Status> status() const;
  AiMcpClient *mcpClient(const QString &name) const;

signals:
  void changed();
  void providersChanged();

private:
  AiProviderRegistry &m_providers;
  AiToolHost &m_host;
  std::function<QString()> m_root;
  QMap<QString, IAiExtension *> m_extensions;
  QList<Status> m_status;
  QList<AiMcpClient *> m_mcp;
  QSet<QString> m_triedFiles;
};

#endif
