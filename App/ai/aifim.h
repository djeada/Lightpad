#ifndef AIFIM_H
#define AIFIM_H

#include "aitypes.h"

#include <optional>

// Turning a cursor position into a prompt, and a model's answer into text
// that can be inserted there.
namespace AiFim {

struct Prompt {
  QString text;
  QStringList stop;
};

// The model's own fill-in-the-middle markers, known from its name. No value
// for models without a known format.
std::optional<Prompt> rawPrompt(const QString &model, const QString &prefix,
                                const QString &suffix);

// For models without fill-in-the-middle: a plain chat request.
QList<AiMessage> chatPrompt(const AiCompletionRequest &request);

// Removes markers, code fences, a repeated prefix and an overlap with the
// suffix. Empty when nothing useful is left.
QString clean(const QString &answer, const QString &prefix,
              const QString &suffix);

} // namespace AiFim

#endif
