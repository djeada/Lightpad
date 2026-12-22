#include "aibenchmark.h"

#include "aicontext.h"
#include "aipatch.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

QJsonObject AiMeasurement::toJson() const {
  return {{"connection", connection},
          {"server", server},
          {"model", model},
          {"task", task},
          {"time", time.toString(Qt::ISODate)},
          {"temperature", sampling.temperature},
          {"seed", sampling.seed},
          {"maxTokens", sampling.maxTokens},
          {"contextTokens", sampling.contextTokens},
          {"error", error},
          {"firstTokenMs", firstTokenMs},
          {"totalMs", totalMs},
          {"outputTokens", outputTokens},
          {"tokensEstimated", tokensEstimated},
          {"tokensPerSecond", tokensPerSecond},
          {"speedMeasured", speedMeasured},
          {"memoryBytes", double(memoryBytes)},
          {"checked", checked},
          {"correct", correct}};
}

AiMeasurement AiMeasurement::fromJson(const QJsonObject &object) {
  AiMeasurement m;
  m.connection = object["connection"].toString();
  m.server = object["server"].toString();
  m.model = object["model"].toString();
  m.task = object["task"].toString();
  m.time = QDateTime::fromString(object["time"].toString(), Qt::ISODate);
  m.sampling.temperature = object["temperature"].toDouble();
  m.sampling.seed = object["seed"].toInt(-1);
  m.sampling.maxTokens = object["maxTokens"].toInt();
  m.sampling.contextTokens = object["contextTokens"].toInt();
  m.error = object["error"].toString();
  m.firstTokenMs = object["firstTokenMs"].toDouble(-1);
  m.totalMs = object["totalMs"].toDouble(-1);
  m.outputTokens = object["outputTokens"].toInt(-1);
  m.tokensEstimated = object["tokensEstimated"].toBool();
  m.tokensPerSecond = object["tokensPerSecond"].toDouble(-1);
  m.speedMeasured = object["speedMeasured"].toBool();
  m.memoryBytes = qint64(object["memoryBytes"].toDouble(-1));
  m.checked = object["checked"].toBool();
  m.correct = object["correct"].toBool();
  return m;
}

AiBenchmark::AiBenchmark(AiService &service, QObject *parent)
    : QObject(parent), m_service(service) {}

const QList<AiBenchmark::Task> &AiBenchmark::tasks() {
  const auto has = [](const QStringList &parts) {
    return [parts](const QString &answer) {
      const QString text = AiPatch::withoutReasoning(answer);
      for (const QString &part : parts) {
        if (!text.contains(part, Qt::CaseInsensitive))
          return false;
      }
      return true;
    };
  };
  static const QList<Task> list{
      {"write", tr("Write a function"),
       "Write a Python function is_prime(n) that returns True for prime "
       "numbers. Only code.",
       200, has({"def is_prime", "return", "False"})},
      {"fix", tr("Find a bug"),
       "This C++ loop reads out of bounds:\nfor (size_t i = 0; i <= v.size(); "
       "++i) sum += v[i];\nWrite the corrected loop. Only code.",
       120, has({"i < v.size()"})},
      {"explain", tr("Explain code"),
       "In one sentence, what does this SQL return?\nSELECT city, COUNT(*) "
       "FROM users GROUP BY city;",
       120, has({"city"})}};
  return list;
}

void AiBenchmark::run(const QList<Target> &targets, int repetitions) {
  if (m_running)
    return;
  m_jobs.clear();
  for (const Target &target : targets) {
    for (int round = 0; round < repetitions; ++round) {
      for (int task = 0; task < tasks().size(); ++task)
        m_jobs.append({target, task});
    }
  }
  m_total = m_jobs.size();
  m_running = true;
  ++m_generation;
  const int generation = m_generation;
  QTimer::singleShot(0, this, [this, generation]() {
    if (generation == m_generation)
      next();
  });
}

void AiBenchmark::cancel() {
  if (!m_running)
    return;
  ++m_generation;
  m_running = false;
  m_jobs.clear();
  if (m_reply) {
    m_reply->disconnect(this);
    m_reply->cancel();
  }
  emit finished(true);
}

void AiBenchmark::next() {
  if (m_jobs.isEmpty()) {
    m_running = false;
    emit finished(false);
    return;
  }
  const Job job = m_jobs.takeFirst();
  const Task task = tasks()[job.task];
  emit progress(m_total - int(m_jobs.size()) - 1, m_total,
                tr("%1: %2").arg(job.target.model, task.title));

  AiMeasurement measurement;
  const AiConnection *connection =
      m_service.settings().connection(job.target.connectionId);
  measurement.model = job.target.model;
  measurement.task = task.id;
  measurement.time = QDateTime::currentDateTime();
  measurement.sampling.temperature = 0;
  measurement.sampling.seed = 42;
  measurement.sampling.maxTokens = task.maxTokens;
  measurement.sampling.contextTokens = 2048;
  IAiProvider *provider =
      connection ? m_service.provider(job.target.connectionId) : nullptr;
  if (connection) {
    measurement.connection = connection->name;
    measurement.server = connection->provider + QLatin1String(" at ") +
                         AiNetworkPolicy::origin(connection->url);
  }
  const int generation = m_generation;
  if (!provider) {
    measurement.error = tr("This server is not available.");
    emit measured(measurement);
    QTimer::singleShot(0, this, [this, generation]() {
      if (generation == m_generation)
        next();
    });
    return;
  }
  AiChatRequest request;
  request.model = job.target.model;
  request.messages = {AiMessage::user(task.prompt)};
  request.sampling = measurement.sampling;
  request.timeouts.firstByteMs =
      m_service.settings().answerTimeoutSeconds * 1000;
  auto clock = std::make_shared<QElapsedTimer>();
  auto first = std::make_shared<double>(-1);
  clock->start();
  AiReply *reply =
      m_service.track(job.target.connectionId, provider->chat(request));
  m_reply = reply;
  connect(reply, &AiReply::textReceived, this, [clock, first]() {
    if (*first < 0)
      *first = clock->nsecsElapsed() / 1e6;
  });
  connect(reply, &AiReply::finished, this, [=](const AiResult &result) {
    if (generation != m_generation)
      return;
    AiMeasurement done = measurement;
    done.totalMs = clock->nsecsElapsed() / 1e6;
    done.firstTokenMs = *first;
    if (!result.ok()) {
      done.error = result.error.message;
      emit measured(done);
      next();
      return;
    }
    done.outputTokens = result.usage.outputTokens;
    if (done.outputTokens < 0) {
      done.outputTokens = AiContextBuilder::estimateTokens(result.text);
      done.tokensEstimated = true;
    }
    if (result.usage.generationMs > 0) {
      done.tokensPerSecond =
          done.outputTokens * 1000.0 / result.usage.generationMs;
    } else if (done.firstTokenMs >= 0 && done.outputTokens > 1 &&
               done.totalMs > done.firstTokenMs) {
      done.tokensPerSecond =
          (done.outputTokens - 1) * 1000.0 / (done.totalMs - done.firstTokenMs);
      done.speedMeasured = true;
    }
    done.checked = true;
    done.correct = task.check(result.text);
    AiReply *memory = provider->loadedModels();
    if (!memory) {
      emit measured(done);
      next();
      return;
    }
    m_reply = m_service.track(job.target.connectionId, memory);
    connect(memory, &AiReply::finished, this, [=](const AiResult &loaded) {
      if (generation != m_generation)
        return;
      AiMeasurement complete = done;
      for (const AiModelInfo &info : loaded.models) {
        if (info.id == complete.model && info.sizeBytes > 0)
          complete.memoryBytes = info.sizeBytes;
      }
      emit measured(complete);
      next();
    });
  });
}

QString AiBenchmark::resultsFile() {
  return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
         QStringLiteral("/ai/benchmarks.json");
}

QList<AiMeasurement> AiBenchmark::loadResults(const QString &file) {
  QList<AiMeasurement> results;
  QFile source(file.isEmpty() ? resultsFile() : file);
  if (source.open(QIODevice::ReadOnly)) {
    for (const QJsonValue &value :
         QJsonDocument::fromJson(source.readAll()).array())
      results.append(AiMeasurement::fromJson(value.toObject()));
  }
  return results;
}

bool AiBenchmark::saveResults(const QList<AiMeasurement> &results,
                              const QString &file) {
  const QString path = file.isEmpty() ? resultsFile() : file;
  QDir().mkpath(QFileInfo(path).absolutePath());
  QJsonArray list;
  for (const AiMeasurement &result :
       results.mid(qMax<qsizetype>(0, results.size() - 500)))
    list.append(result.toJson());
  QSaveFile target(path);
  return target.open(QIODevice::WriteOnly) &&
         target.write(QJsonDocument(list).toJson()) >= 0 && target.commit();
}
