// A sample AI extension. It adds
//  - "count_lines", a read-only tool for the agent, and
//  - "llama.cpp (native API)", a server type that talks to the /completion
//    endpoint of a llama.cpp server.

#include "iaiextension.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QObject>

class SampleAiExtension : public QObject, public IAiExtension {
  Q_OBJECT
  Q_PLUGIN_METADATA(IID IAiExtension_iid)
  Q_INTERFACES(IAiExtension)

public:
  QString id() const override { return QStringLiteral("org.lightpad.sample"); }
  QString displayName() const override { return QStringLiteral("Sample"); }

  // --- Tool ---------------------------------------------------------------

  QList<AiExtensionTool> tools() const override {
    AiExtensionTool tool;
    tool.name = QStringLiteral("count_lines");
    tool.description = QStringLiteral("Counts the lines of a project file.");
    // "workspace-path" makes Lightpad check the path: it is inside the
    // project, exists, and is not excluded from AI use.
    tool.parameters = QJsonObject{
        {"type", "object"},
        {"additionalProperties", false},
        {"required", QJsonArray{"path"}},
        {"properties",
         QJsonObject{{"path", QJsonObject{{"type", "string"},
                                          {"format", "workspace-path"}}}}}};
    tool.readOnly = true;
    return {tool};
  }

  void callTool(std::shared_ptr<IAiExtensionCall> call) override {
    QFile file(QDir(call->projectRoot())
                   .filePath(call->arguments()["path"].toString()));
    if (!file.open(QIODevice::ReadOnly)) {
      call->finish(false, file.errorString());
      return;
    }
    int lines = 0;
    while (!file.atEnd() && !call->isCancelled()) {
      file.readLine();
      ++lines;
    }
    call->finish(true, QStringLiteral("%1 lines").arg(lines));
  }

  // --- Model server -------------------------------------------------------

  QList<AiExtensionProvider> providers() const override {
    return {{QStringLiteral("sample-llamacpp"),
             QStringLiteral("llama.cpp (native API)"),
             QStringLiteral("http://127.0.0.1:8080")}};
  }

  void request(const QString &,
               std::shared_ptr<IAiExtensionStream> stream) override {
    if (stream->kind() == QLatin1String("models"))
      listModels(stream);
    else
      chat(stream);
  }

private:
  using Stream = std::shared_ptr<IAiExtensionStream>;

  // The server has one model; /props describes it.
  static void listModels(const Stream &stream) {
    auto body = std::make_shared<QByteArray>();
    stream->send(
        QStringLiteral("/props"), {},
        [body](const QByteArray &data) { body->append(data); },
        [body, stream](int status, const QString &error) {
          if (status != 200)
            return stream->fail(error);
          const QJsonObject props = QJsonDocument::fromJson(*body).object();
          const int context =
              props["default_generation_settings"]["n_ctx"].toInt();
          stream->done(
              {{"models", QJsonArray{QJsonObject{{"id", "loaded-model"},
                                                 {"context_length", context},
                                                 {"tools", false}}}}});
        });
  }

  static void chat(const Stream &stream) {
    const QJsonObject request = stream->request();
    QString prompt;
    for (const QJsonValue &message : request["messages"].toArray())
      prompt +=
          QStringLiteral("### %1:\n%2\n\n")
              .arg(message["role"].toString(), message["content"].toString());
    prompt += QStringLiteral("### assistant:\n");
    const QJsonObject body{{"prompt", prompt},
                           {"stream", true},
                           {"n_predict", request["max_tokens"].toInt(512)},
                           {"temperature", request["temperature"].toDouble()},
                           {"stop", QJsonArray{"### user:"}}};
    // Server-sent events: "data: {...}" lines, which can arrive in pieces.
    auto buffer = std::make_shared<QByteArray>();
    auto result = std::make_shared<QJsonObject>();
    stream->send(
        QStringLiteral("/completion"),
        QJsonDocument(body).toJson(QJsonDocument::Compact),
        [buffer, result, stream](const QByteArray &data) {
          buffer->append(data);
          qsizetype end;
          while ((end = buffer->indexOf('\n')) >= 0) {
            const QByteArray line = buffer->left(end).trimmed();
            buffer->remove(0, end + 1);
            if (!line.startsWith("data:"))
              continue;
            const QJsonObject event =
                QJsonDocument::fromJson(line.mid(5)).object();
            if (!event["content"].toString().isEmpty())
              stream->text(event["content"].toString());
            if (event["stop"].toBool())
              *result = {{"prompt_tokens", event["tokens_evaluated"]},
                         {"output_tokens", event["tokens_predicted"]}};
          }
        },
        [result, stream](int status, const QString &error) {
          if (status == 200)
            stream->done(*result);
          else
            stream->fail(error);
        });
  }
};

#include "sampleaiextension.moc"
