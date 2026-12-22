#include "aifim.h"

namespace {

struct Format {
  const char *model; // Lower-case part of the model name.
  const char *prefix;
  const char *suffix;
  const char *middle;
  bool suffixFirst;
};

// Order matters: the first match wins.
const Format kFormats[] = {
    {"deepseek-coder", "<｜fim▁begin｜>", "<｜fim▁hole｜>", "<｜fim▁end｜>",
     false},
    {"codestral", "[PREFIX]", "[SUFFIX]", "", true},
    {"devstral", "[PREFIX]", "[SUFFIX]", "", true},
    {"codellama", "<PRE> ", " <SUF>", " <MID>", false},
    {"codegemma", "<|fim_prefix|>", "<|fim_suffix|>", "<|fim_middle|>", false},
    {"coder", "<|fim_prefix|>", "<|fim_suffix|>", "<|fim_middle|>", false},
    {"starcoder", "<fim_prefix>", "<fim_suffix>", "<fim_middle>", false},
    {"stable-code", "<fim_prefix>", "<fim_suffix>", "<fim_middle>", false},
    {"granite", "<fim_prefix>", "<fim_suffix>", "<fim_middle>", false},
};

} // namespace

std::optional<AiFim::Prompt> AiFim::rawPrompt(const QString &model,
                                              const QString &prefix,
                                              const QString &suffix) {
  const QString name = model.toLower();
  for (const Format &format : kFormats) {
    if (!name.contains(QLatin1String(format.model)))
      continue;
    // "coder" alone is only known for Qwen's models.
    if (qstrcmp(format.model, "coder") == 0 && !name.contains("qwen"))
      continue;
    const QString pre = QString::fromUtf8(format.prefix);
    const QString suf = QString::fromUtf8(format.suffix);
    const QString mid = QString::fromUtf8(format.middle);
    Prompt prompt;
    prompt.text = format.suffixFirst ? suf + suffix + pre + prefix
                                     : pre + prefix + suf + suffix + mid;
    for (const QString &marker : {pre, suf, mid}) {
      if (!marker.trimmed().isEmpty())
        prompt.stop << marker.trimmed();
    }
    prompt.stop << QStringLiteral("<|endoftext|>");
    return prompt;
  }
  return std::nullopt;
}

QList<AiMessage> AiFim::chatPrompt(const AiCompletionRequest &request) {
  return {AiMessage::system(QStringLiteral(
              "You complete code at the cursor. Answer with only the text to "
              "insert at <CURSOR>: no explanation, no code fence, and do not "
              "repeat the code around it. Answer with nothing if no text is "
              "needed.")),
          AiMessage::user(
              QStringLiteral("Language: %1\n\n%2<CURSOR>%3")
                  .arg(request.languageId, request.prefix, request.suffix))};
}

QString AiFim::clean(const QString &answer, const QString &prefix,
                     const QString &suffix) {
  QString text = answer;
  text.replace(QLatin1String("\r\n"), QLatin1String("\n"));

  static const QString markers[] = {QStringLiteral("<|endoftext|>"),
                                    QStringLiteral("<|fim_prefix|>"),
                                    QStringLiteral("<|fim_suffix|>"),
                                    QStringLiteral("<|fim_middle|>"),
                                    QStringLiteral("<|fim_pad|>"),
                                    QStringLiteral("<|file_sep|>"),
                                    QStringLiteral("<EOT>"),
                                    QStringLiteral("<CURSOR>"),
                                    QStringLiteral("<｜end▁of▁sentence｜>")};
  for (const QString &marker : markers) {
    const qsizetype at = text.indexOf(marker);
    if (at >= 0)
      text.truncate(at);
  }

  const QString trimmed = text.trimmed();
  if (trimmed.startsWith(QLatin1String("```"))) {
    const qsizetype firstLine = trimmed.indexOf('\n');
    if (firstLine < 0)
      return {};
    text = trimmed.mid(firstLine + 1);
    const qsizetype close = text.lastIndexOf(QLatin1String("```"));
    if (close >= 0)
      text.truncate(close);
    if (text.endsWith('\n'))
      text.chop(1);
  }

  // Chat models like to start the current line again.
  const QString line = prefix.mid(prefix.lastIndexOf('\n') + 1);
  qsizetype indent = 0;
  while (indent < line.size() && line.at(indent).isSpace())
    ++indent;
  const QString code = line.mid(indent);
  if (code.trimmed().size() >= 3) {
    if (text.startsWith(line))
      text.remove(0, line.size());
    else if (text.startsWith(code))
      text.remove(0, code.size());
  }

  // Drop an ending that is already there after the cursor.
  const qsizetype limit = qMin<qsizetype>(text.size(), suffix.size());
  for (qsizetype length = limit; length > 0; --length) {
    if (QStringView(text).right(length) == QStringView(suffix).left(length)) {
      text.chop(length);
      break;
    }
  }
  while (text.endsWith('\n') || text.endsWith(' ') || text.endsWith('\t'))
    text.chop(1);
  return text.trimmed().isEmpty() ? QString() : text;
}
