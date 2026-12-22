#include "builtinadapters.h"

#include "../../run_templates/cargoproject.h"
#include "processbackeddebugadapter.h"

#include <QFileInfo>
#include <QProcessEnvironment>

namespace {
class GdbDebugAdapter : public ProcessBackedDebugAdapter {
public:
  GdbDebugAdapter()
      : ProcessBackedDebugAdapter(createBaseConfig(), "miDebuggerPath",
                                  "Debugger Executable",
                                  "gdb or /usr/bin/gdb") {}

  DebugAdapterConfig configForConfiguration(
      const DebugConfiguration &configuration) const override {
    DebugAdapterConfig cfg =
        ProcessBackedDebugAdapter::configForConfiguration(configuration);
    cfg.arguments += CargoProject::gdbArguments(configuration.program);
    return cfg;
  }

  bool isAvailable() const override {
    const QString gdbPath = config().program;
    if (gdbPath.isEmpty() || !canExecute(gdbPath)) {
      return false;
    }
    return supportsDapInterpreter(gdbPath) && canTraceInferior(gdbPath);
  }

  bool isAvailableForConfiguration(
      const DebugConfiguration &configuration) const override {
    const QString gdbPath = configForConfiguration(configuration).program;
    if (gdbPath.isEmpty() || !canExecute(gdbPath)) {
      return false;
    }
    return supportsDapInterpreter(gdbPath) && canTraceInferior(gdbPath);
  }

  QString statusMessage() const override {
    return statusMessageForConfiguration(DebugConfiguration{});
  }

  QString statusMessageForConfiguration(
      const DebugConfiguration &configuration) const override {
    const QString gdbPath = configForConfiguration(configuration).program;
    if (gdbPath.isEmpty() || !canExecute(gdbPath)) {
      return "GDB not found on system";
    }
    if (!supportsDapInterpreter(gdbPath)) {
      return "GDB found, but this build does not support DAP "
             "(--interpreter=dap). Install GDB 14+.";
    }
    if (!canTraceInferior(gdbPath)) {
      return "GDB DAP is available, but ptrace is restricted on this system. "
             "Debugging cannot control the target process.";
    }

    const ProcessProbeResult probe =
        runProcessProbe(gdbPath, {"--interpreter=dap", "--version"});
    if (!probe.success) {
      return "GDB DAP mode is unavailable";
    }

    const QString firstLine = firstOutputLine(probe.stdoutData);
    const QString capabilities = getGdbCapabilities(gdbPath);
    return QString("Ready - %1%2")
        .arg(firstLine,
             capabilities.isEmpty() ? "" : QString(" (%1)").arg(capabilities));
  }

  // GDB's DAP server leaves the debuggee with /dev/null as stdin, so scanf,
  // getchar, std::cin etc. see EOF immediately. Running the debuggee on its own
  // pseudo terminal makes interactive programs behave as they do in a shell.
  bool needsInferiorTerminal(
      const DebugConfiguration &configuration) const override {
#ifdef Q_OS_WIN
    Q_UNUSED(configuration);
    return false;
#else
    return configuration.request != QLatin1String("attach");
#endif
  }

  QString inferiorTtyCommand(const QString &ttyPath) const override {
    return QStringLiteral("set inferior-tty %1").arg(ttyPath);
  }

  QJsonObject createLaunchConfig(const QString &filePath,
                                 const QString &workingDir) const override {
    QJsonObject config;
    config["name"] = QString("Debug %1").arg(QFileInfo(filePath).fileName());
    config["type"] = "cppdbg";
    config["request"] = "launch";
    config["program"] = filePath;
    config["MIMode"] = "gdb";

    const QString configuredGdb = debugAdapterSettingValue(
        this->config().id, QStringLiteral("miDebuggerPath"));
    config["miDebuggerPath"] =
        configuredGdb.isEmpty() || configuredGdb == QLatin1String("gdb")
            ? findSystemGdb()
            : configuredGdb;
    config["stopAtEntry"] = false;
    config["externalConsole"] = false;
    config["cwd"] =
        workingDir.isEmpty() ? QFileInfo(filePath).absolutePath() : workingDir;
    config["args"] = QJsonArray();
    config["environment"] = QJsonArray();

    QJsonArray setupCommands;
    QJsonObject prettyPrint;
    prettyPrint["description"] = "Enable pretty-printing for gdb";
    prettyPrint["text"] = "-enable-pretty-printing";
    prettyPrint["ignoreFailures"] = true;
    setupCommands.append(prettyPrint);

    QJsonObject disablePagination;
    disablePagination["description"] = "Disable pagination";
    disablePagination["text"] = "set pagination off";
    disablePagination["ignoreFailures"] = true;
    setupCommands.append(disablePagination);
    config["setupCommands"] = setupCommands;
    return config;
  }

  QJsonObject createAttachConfig(int processId, const QString &host,
                                 int port) const override {
    QJsonObject config;
    config["type"] = "cppdbg";
    config["request"] = "attach";
    config["MIMode"] = "gdb";
    config["miDebuggerPath"] = findSystemGdb();

    if (processId > 0) {
      config["name"] = QString("Attach to process %1").arg(processId);
      config["pid"] = processId;
    } else if (!host.isEmpty() && port > 0) {
      config["name"] = QString("Remote debug %1:%2").arg(host).arg(port);
      config["target"] = QString("%1:%2").arg(host).arg(port);
    } else {
      config["name"] = "Attach to process";
      config["processId"] = "${command:pickProcess}";
    }

    return config;
  }

  QJsonObject
  launchArguments(const DebugConfiguration &configuration) const override {
    QJsonObject arguments =
        ProcessBackedDebugAdapter::launchArguments(configuration);
    const QJsonArray environment = arguments.value("environment").toArray();
    if (arguments.contains("env") || !environment.isEmpty()) {

      QJsonObject merged;
      const QProcessEnvironment inherited =
          QProcessEnvironment::systemEnvironment();
      for (const QString &key : inherited.keys())
        merged[key] = inherited.value(key);
      for (const QJsonValue &entry : environment) {
        const QJsonObject variable = entry.toObject();
        const QString name = variable.value("name").toString();
        if (!name.isEmpty())
          merged[name] = variable.value("value");
      }
      const QJsonObject overrides = arguments.value("env").toObject();
      for (auto it = overrides.begin(); it != overrides.end(); ++it)
        merged[it.key()] = it.value();
      arguments["env"] = merged;
    }
    arguments.remove("environment");
    return arguments;
  }

  QJsonObject
  attachArguments(const DebugConfiguration &configuration) const override {
    QJsonObject arguments =
        ProcessBackedDebugAdapter::attachArguments(configuration);

    if (!arguments.contains("pid") && arguments.contains("processId")) {
      const QJsonValue processId = arguments.value("processId");
      const int pid = processId.isString() ? processId.toString().toInt()
                                           : processId.toInt(0);
      if (pid > 0) {
        arguments["pid"] = pid;
      }
    } else if (arguments.value("pid").isString()) {
      const int pid = arguments.value("pid").toString().toInt();
      if (pid > 0) {
        arguments["pid"] = pid;
      } else {
        arguments.remove("pid");
      }
    }
    arguments.remove("processId");

    if (!arguments.contains("pid") && !arguments.contains("target")) {
      const QString serverAddress =
          arguments.value("miDebuggerServerAddress").toString().trimmed();
      const QString host = arguments.value("host").toString().trimmed();
      const int port = arguments.value("port").toInt();
      if (!serverAddress.isEmpty()) {
        arguments["target"] = serverAddress;
      } else if (port > 0) {
        arguments["target"] = QString("%1:%2").arg(host).arg(port);
      }
    }
    arguments.remove("miDebuggerServerAddress");
    arguments.remove("host");
    arguments.remove("port");

    if (arguments.value("program").toString().isEmpty()) {
      arguments.remove("program");
    }

    return arguments;
  }

  QString installCommand() const override {
#ifdef Q_OS_LINUX
    if (QFileInfo::exists("/usr/bin/apt") ||
        QFileInfo::exists("/usr/bin/apt-get")) {
      return "sudo apt install gdb";
    } else if (QFileInfo::exists("/usr/bin/dnf")) {
      return "sudo dnf install gdb";
    } else if (QFileInfo::exists("/usr/bin/yum")) {
      return "sudo yum install gdb";
    } else if (QFileInfo::exists("/usr/bin/pacman")) {
      return "sudo pacman -S gdb";
    } else if (QFileInfo::exists("/usr/bin/zypper")) {
      return "sudo zypper install gdb";
    }
#elif defined(Q_OS_MACOS)
    return "brew install gdb && codesign -s gdb-cert /usr/local/bin/gdb";
#endif
    return "Install GDB using your system's package manager";
  }

  QString documentationUrl() const override {
    return "https://sourceware.org/gdb/current/onlinedocs/gdb/";
  }

private:
  // The std::map and std::set printers in GCC 15.2 declare num_children(slf)
  // but use self, so GDB fails to list any scope that holds such a container.
  // Without the method, GDB counts the children itself. The printers load with
  // libstdc++, which is why this runs on events and not once at startup.
  static QString printerWorkaroundCommand() {
    static const QString script = QStringLiteral(R"(import gdb, sys
def lightpad_fix_printers(event):
    printers = sys.modules.get('libstdcxx.v6.printers')
    for name in ('StdMapPrinter', 'StdSetPrinter'):
        printer = getattr(printers, name, None)
        method = getattr(printer, '__dict__', {}).get('num_children')
        code = getattr(method, '__code__', None)
        if code and 'self' in code.co_names:
            del printer.num_children
gdb.events.new_objfile.connect(lightpad_fix_printers)
gdb.events.stop.connect(lightpad_fix_printers)
)");
    QString escaped = script;
    escaped.replace('\n', QLatin1String("\\n"));
    return QStringLiteral("python exec(\"%1\")").arg(escaped);
  }

  static DebugAdapterConfig createBaseConfig() {
    DebugAdapterConfig cfg;
    cfg.id = "cppdbg-gdb";
    cfg.name = "C/C++ (GDB)";
    cfg.type = "cppdbg";
    cfg.program = findSystemGdb();
    cfg.arguments = QStringList() << "--interpreter=dap" << "-iex"
                                  << printerWorkaroundCommand();
    cfg.languages = QStringList()
                    << "cpp" << "c" << "fortran" << "rust" << "go" << "asm";
    cfg.extensions = QStringList() << ".cpp" << ".cxx" << ".cc" << ".c" << ".h"
                                   << ".hpp" << ".hxx" << ".f" << ".f90"
                                   << ".rs" << ".go" << ".s" << ".S";
    cfg.supportsRestart = true;
    cfg.supportsFunctionBreakpoints = true;
    cfg.supportsConditionalBreakpoints = true;
    cfg.supportsHitConditionalBreakpoints = true;
    cfg.supportsLogPoints = false;
    cfg.defaultLaunchConfig = createDefaultLaunchConfig();
    cfg.defaultAttachConfig = createDefaultAttachConfig();
    return cfg;
  }

  bool canExecute(const QString &gdbPath) const {
    if (gdbPath.isEmpty()) {
      return false;
    }
    return runProcessProbe(gdbPath, {"--version"}).success;
  }

  bool supportsDapInterpreter(const QString &gdbPath) const {
    if (gdbPath.isEmpty()) {
      return false;
    }
    return runProcessProbe(gdbPath, {"--interpreter=dap", "--version"}).success;
  }

  bool canTraceInferior(const QString &gdbPath) const {
    if (gdbPath.isEmpty()) {
      return false;
    }
#ifdef Q_OS_WIN
    Q_UNUSED(gdbPath);
    return true;
#else
    const ProcessProbeResult probe = runProcessProbe(
        gdbPath, {"-q", "-batch", "-ex", "file /bin/true", "-ex", "starti"});
    if (probe.stdoutData.isEmpty() && probe.stderrData.isEmpty() &&
        !probe.success) {
      return false;
    }
    const QString output =
        QString::fromUtf8(probe.stdoutData + probe.stderrData);
    const bool ptraceBlocked =
        output.contains("Could not trace the inferior process",
                        Qt::CaseInsensitive) ||
        output.contains("ptrace", Qt::CaseInsensitive) ||
        output.contains("Operation not permitted", Qt::CaseInsensitive);
    if (ptraceBlocked) {
      return false;
    }
    return probe.success;
#endif
  }

  static QString findSystemGdb() {
    const QStringList candidates = {"/usr/bin/gdb", "/usr/local/bin/gdb",
                                    "/opt/homebrew/bin/gdb",
                                    "/opt/local/bin/gdb"};
    for (const QString &path : candidates) {
      if (QFileInfo::exists(path) && QFileInfo(path).isExecutable()) {
        return path;
      }
    }

#ifdef Q_OS_WIN
    const ProcessProbeResult probe = runProcessProbe("where", {"gdb"}, 3000);
#else
    const ProcessProbeResult probe = runProcessProbe("which", {"gdb"}, 3000);
#endif
    if (probe.success) {
      const QString path = QString::fromUtf8(probe.stdoutData).trimmed();
      if (!path.isEmpty() && path.split('\n').first().length() > 0) {
        return path.split('\n').first().trimmed();
      }
    }
    return "gdb";
  }

  QString getGdbCapabilities(const QString &gdbPath) const {
    if (gdbPath.isEmpty()) {
      return {};
    }

    QStringList capabilities;
    if (runProcessProbe(gdbPath, {"-batch", "-ex", "python print('ok')"}, 3000)
            .success) {
      capabilities << "Python";
    }

    const ProcessProbeResult archProbe =
        runProcessProbe(gdbPath, {"-batch", "-ex", "set architecture"}, 3000);
    if (!archProbe.stdoutData.isEmpty() || !archProbe.stderrData.isEmpty() ||
        archProbe.success) {
      const QString output =
          QString::fromUtf8(archProbe.stdoutData + archProbe.stderrData);
      if (output.contains("auto")) {
        capabilities << "Multi-arch";
      }
    }

    return capabilities.join(", ");
  }

  static QJsonObject createDefaultLaunchConfig() {
    QJsonObject config;
    config["type"] = "cppdbg";
    config["request"] = "launch";
    config["program"] = "${workspaceFolder}/a.out";
    config["args"] = QJsonArray();
    config["stopAtEntry"] = false;
    config["cwd"] = "${workspaceFolder}";
    config["environment"] = QJsonArray();
    config["externalConsole"] = false;
    config["MIMode"] = "gdb";
    config["miDebuggerPath"] = findSystemGdb();

    QJsonArray setupCommands;
    QJsonObject prettyPrint;
    prettyPrint["description"] = "Enable pretty-printing for gdb";
    prettyPrint["text"] = "-enable-pretty-printing";
    prettyPrint["ignoreFailures"] = true;
    setupCommands.append(prettyPrint);
    config["setupCommands"] = setupCommands;
    return config;
  }

  static QJsonObject createDefaultAttachConfig() {
    QJsonObject config;
    config["type"] = "cppdbg";
    config["request"] = "attach";
    config["program"] = "${workspaceFolder}/a.out";
    config["processId"] = "${command:pickProcess}";
    config["MIMode"] = "gdb";
    config["miDebuggerPath"] = findSystemGdb();
    return config;
  }
};
} // namespace

std::shared_ptr<IDebugAdapter> createGdbDebugAdapter() {
  return std::make_shared<GdbDebugAdapter>();
}
