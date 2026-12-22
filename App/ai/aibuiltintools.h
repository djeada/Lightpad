#ifndef AIBUILTINTOOLS_H
#define AIBUILTINTOOLS_H

#include "aitestrunner.h"
#include "aitools.h"

// The tools every agent has. What they reach is given here and nowhere else.
struct AiToolServices {
  AiWorkspace *workspace = nullptr;
  std::function<AiPathPolicy()> policy;
  AiCheckpointStore *checkpoints = nullptr;
  AiTestRunner *tests = nullptr;
  int maxFileKb = 256;
  // An approved change was written.
  std::function<void(const QString &checkpointId, const AiChangeSet &)> applied;
  std::function<void(const QJsonArray &steps)> planChanged;
};

namespace AiBuiltinTools {
void add(AiToolHost &host, std::shared_ptr<AiToolServices> services);
}

#endif
