#ifndef TESTDISCOVERY_H
#define TESTDISCOVERY_H

#include "testconfiguration.h"
#include <QList>
#include <QObject>
#include <QProcess>
#include <QTemporaryDir>
#include <memory>

struct DiscoveredTest {
  QString name;
  QString suite;
  QString id;
  QString filePath;
  int line = -1;
  bool isFile = false;
};

class ITestDiscoveryAdapter : public QObject {
  Q_OBJECT

public:
  explicit ITestDiscoveryAdapter(QObject *parent = nullptr) : QObject(parent) {}
  virtual ~ITestDiscoveryAdapter() = default;

  virtual QString adapterId() const = 0;
  virtual void discover(const QString &buildDir) = 0;
  virtual void cancel() = 0;

signals:
  void discoveryFinished(const QList<DiscoveredTest> &tests);
  void discoveryError(const QString &message);
};

// Lists tests by running a tool once and parsing what it prints.
class ProcessDiscoveryAdapter : public ITestDiscoveryAdapter {
  Q_OBJECT

public:
  using ITestDiscoveryAdapter::ITestDiscoveryAdapter;
  ~ProcessDiscoveryAdapter() override;
  void cancel() override;

protected:
  // The process to set up, or nullptr after reporting a missing directory.
  QProcess *prepare(const QString &workDir);
  void run(const QString &program, const QStringList &arguments);
  void fail(const QString &message);

  virtual QString toolName() const = 0;
  virtual QList<DiscoveredTest> parse(const QString &output,
                                      const QString &workDir) const = 0;
  virtual bool accepts(int exitCode) const { return exitCode == 0; }
  // Whether the output of a failed command still lists tests.
  virtual bool isUsable(const QString &output) const {
    Q_UNUSED(output)
    return false;
  }
  // Reads the reason for a failure from the tool's output.
  virtual QString failureText(const QString &output,
                              const QString &errors) const;
  // Returns true when it started another attempt instead.
  virtual bool retry(const QString &workDir) {
    Q_UNUSED(workDir)
    return false;
  }

private:
  void onProcessFinished(int exitCode, QProcess::ExitStatus status);

  QProcess *m_process = nullptr;
};

class CTestDiscoveryAdapter : public ProcessDiscoveryAdapter {
  Q_OBJECT

public:
  using ProcessDiscoveryAdapter::ProcessDiscoveryAdapter;

  QString adapterId() const override { return "ctest"; }
  void discover(const QString &buildDir) override;

  static QList<DiscoveredTest> parseJsonOutput(const QByteArray &data);
  static QList<DiscoveredTest> parseDashNOutput(const QString &output);

protected:
  QString toolName() const override { return "ctest"; }
  QList<DiscoveredTest> parse(const QString &output,
                              const QString &workDir) const override;
  bool retry(const QString &workDir) override;

private:
  bool m_usingJson = false;
};

class GTestDiscoveryAdapter : public ProcessDiscoveryAdapter {
  Q_OBJECT

public:
  using ProcessDiscoveryAdapter::ProcessDiscoveryAdapter;

  QString adapterId() const override { return "gtest"; }
  void discover(const QString &buildDir) override;

  void setExecutablePath(const QString &path);

  static QList<DiscoveredTest> parseListTestsOutput(const QString &output);

  static QString buildGTestFilter(const QStringList &testNames);

protected:
  QString toolName() const override { return "GoogleTest executable"; }
  QList<DiscoveredTest> parse(const QString &output,
                              const QString &workDir) const override;

private:
  QString m_executablePath;
};

class PytestDiscoveryAdapter : public ProcessDiscoveryAdapter {
  Q_OBJECT

public:
  using ProcessDiscoveryAdapter::ProcessDiscoveryAdapter;

  QString adapterId() const override { return "pytest"; }
  void setTestConfiguration(const TestConfiguration &config,
                            const QString &workspaceFolder) {
    m_configuration = config;
    m_workspaceFolder = workspaceFolder;
  }
  void discover(const QString &workDir) override;

  static QList<DiscoveredTest> parseCollectOutput(const QString &output);

protected:
  QString toolName() const override { return "pytest"; }
  QList<DiscoveredTest> parse(const QString &output,
                              const QString &workDir) const override;
  // 5 means that nothing was collected.
  bool accepts(int exitCode) const override {
    return exitCode == 0 || exitCode == 5;
  }
  QString failureText(const QString &output,
                      const QString &errors) const override;

private:
  TestConfiguration m_configuration;
  QString m_workspaceFolder;
  std::unique_ptr<QTemporaryDir> m_reporterDirectory;
};

class GoTestDiscoveryAdapter : public ProcessDiscoveryAdapter {
  Q_OBJECT

public:
  using ProcessDiscoveryAdapter::ProcessDiscoveryAdapter;

  QString adapterId() const override { return "go_test"; }
  void discover(const QString &workDir) override;

  static QList<DiscoveredTest> parseListOutput(const QString &output);
  // The output of "go test -json -list", which names each test's package.
  static QList<DiscoveredTest> parseJsonListOutput(const QString &output);

protected:
  QString toolName() const override { return "go test"; }
  // One package that does not build must not hide the others.
  bool isUsable(const QString &output) const override {
    return !parse(output, {}).isEmpty();
  }
  QString failureText(const QString &output,
                      const QString &errors) const override;
  QList<DiscoveredTest> parse(const QString &output,
                              const QString &workDir) const override;
};

class CargoTestDiscoveryAdapter : public ProcessDiscoveryAdapter {
  Q_OBJECT

public:
  using ProcessDiscoveryAdapter::ProcessDiscoveryAdapter;

  QString adapterId() const override { return "cargo_test"; }
  void discover(const QString &workDir) override;

  static QList<DiscoveredTest> parseListOutput(const QString &output);

protected:
  QString toolName() const override { return "cargo test"; }
  QList<DiscoveredTest> parse(const QString &output,
                              const QString &workDir) const override;
};

class JestDiscoveryAdapter : public ProcessDiscoveryAdapter {
  Q_OBJECT

public:
  using ProcessDiscoveryAdapter::ProcessDiscoveryAdapter;

  QString adapterId() const override { return "jest"; }
  void discover(const QString &workDir) override;

  static QList<DiscoveredTest> parseListOutput(const QString &output);

protected:
  QString toolName() const override { return "jest"; }
  QList<DiscoveredTest> parse(const QString &output,
                              const QString &workDir) const override;

private:
  std::unique_ptr<QTemporaryDir> m_reporterDirectory;
};

class TestDiscoveryAdapterFactory {
public:
  static ITestDiscoveryAdapter *
  createForConfiguration(const QString &configId, QObject *parent = nullptr);
};

#endif
