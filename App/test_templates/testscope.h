#ifndef TESTSCOPE_H
#define TESTSCOPE_H

#include "testconfiguration.h"

// Narrows a configuration that runs a whole workspace, for the tools whose
// command line can say so. Others are returned unchanged.
namespace TestScope {

// The tests below a folder, or in one file.
TestConfiguration forPath(const TestConfiguration &configuration,
                          const QString &workspace, const QString &path);

struct GoTest {
  QString package;
  QString name;
};

// Exactly these Go tests, each in its own package.
TestConfiguration forGoTests(const TestConfiguration &configuration,
                             const QList<GoTest> &tests);

} // namespace TestScope

#endif
