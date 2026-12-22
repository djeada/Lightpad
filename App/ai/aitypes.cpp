#include "aitypes.h"

#include <QCoreApplication>
#include <QLocale>

namespace {
QString tr(const char *text) {
  return QCoreApplication::translate("AiTypes", text);
}
} // namespace

QString AiTasks::id(AiTask task) {
  switch (task) {
  case AiTask::Chat:
    return QStringLiteral("chat");
  case AiTask::Edit:
    return QStringLiteral("edit");
  case AiTask::Completion:
    return QStringLiteral("completion");
  case AiTask::Agent:
    return QStringLiteral("agent");
  }
  return {};
}

QString AiTasks::displayName(AiTask task) {
  switch (task) {
  case AiTask::Chat:
    return tr("Chat");
  case AiTask::Edit:
    return tr("Inline edit");
  case AiTask::Completion:
    return tr("Completion");
  case AiTask::Agent:
    return tr("Agent");
  }
  return {};
}

QList<AiTask> AiTasks::all() {
  return {AiTask::Chat, AiTask::Edit, AiTask::Completion, AiTask::Agent};
}

QString AiModelInfo::summary() const {
  QStringList parts;
  if (!parameterSize.isEmpty())
    parts << parameterSize;
  if (!quantization.isEmpty())
    parts << quantization;
  if (sizeBytes > 0)
    parts << QLocale().formattedDataSize(sizeBytes);
  parts << (contextLength > 0
                ? tr("context %1 tokens").arg(QLocale().toString(contextLength))
                : tr("context unknown"));
  const auto support = [&](const char *name, AiSupport value) {
    parts << tr(name) + QLatin1String(": ") +
                 (value == AiSupport::Yes  ? tr("yes")
                  : value == AiSupport::No ? tr("no")
                                           : tr("unknown"));
  };
  support("tools", tools);
  support("fill-in-middle", fillInMiddle);
  return parts.join(QStringLiteral(" · "));
}
