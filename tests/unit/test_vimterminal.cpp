#include "ui/panels/terminal.h"
#include "ui/panels/vimprofile.h"
#include <QDir>
#include <QFile>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class TestVimTerminal : public QObject {
  Q_OBJECT

private slots:
  void validateProfile() {
    VimProfile p;
    p.executable = QCoreApplication::applicationFilePath();
    ShellProfile launch;
    QCOMPARE(p.prepare(launch), QString());
    QVERIFY(launch.arguments.isEmpty());
    p.startup = "relative.vim";
    QVERIFY(!p.prepare(launch).isEmpty());
    QVERIFY(!launch.isValid());
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    p.startup = directory.filePath("init.lua");
    QFile file(p.startup);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.close();
    QVERIFY(!p.prepare(launch).isEmpty());
    p.neovim = true;
    p.appName = "../other";
    QVERIFY(!p.prepare(launch).isEmpty());
    p.appName = "nvim-2";
    QCOMPARE(p.prepare(launch), QString());
    QVERIFY(!launch.environment.contains("LIGHTPAD_VIM_ROOTS"));
    QCOMPARE(launch.arguments, QStringList({"-u", p.startup}));
    p.startup = directory.path();
    QCOMPARE(p.prepare(launch), QString());
    QCOMPARE(launch.environment.value("LIGHTPAD_VIM_ROOTS"), directory.path());
    QFile second(directory.filePath("init.vim"));
    QVERIFY(second.open(QIODevice::WriteOnly));
    second.close();
    QVERIFY(!p.prepare(launch).isEmpty());
    p.startup.clear();
    QVERIFY(QDir(directory.path()).mkdir("one,two"));
    p.pluginRoots = {directory.filePath("one,two")};
    QVERIFY(!p.prepare(launch).isEmpty());
    p.pluginRoots = {directory.filePath("missing")};
    QVERIFY(!p.prepare(launch).isEmpty());

    p.clean = true;
    QCOMPARE(p.prepare(launch), QString());
    QCOMPARE(launch.arguments, QStringList({"--clean"}));
    QCOMPARE(launch.environment.size(), 1);
    QCOMPARE(launch.environment.value("LIGHTPAD_EDITOR"), "nvim");
    p.executable = directory.path();
    QVERIFY(!p.prepare(launch).isEmpty());
  }

  void ignoreRelativeSearchPaths() {
#ifndef Q_OS_WIN
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString cwd = QDir::currentPath();
    const QByteArray path = qgetenv("PATH");
    const auto restore = qScopeGuard([&]() {
      QDir::setCurrent(cwd);
      qputenv("PATH", path);
    });
    QVERIFY(QDir::setCurrent(directory.path()));
    QVERIFY(QFile::link("/bin/sh", "vim"));
    qputenv("PATH", ".:bin");
    QVERIFY(VimProfile().detectedExecutable().isEmpty());
#endif
  }

  void useExistingSetup_data() { pluginBuildAndEdit_data(); }

  void useExistingSetup() {
#ifdef Q_OS_WIN
    QSKIP("Interactive terminal editors require a PTY");
#else
    QFETCH(QString, editor);
    if (QStandardPaths::findExecutable(editor).isEmpty())
      QSKIP(qPrintable(editor + " is not installed"));
    QTemporaryDir project;
    QVERIFY(project.isValid());
    const auto write = [&](const QString &name, const QByteArray &data) {
      QFile file(project.filePath(name));
      return QDir().mkpath(QFileInfo(file).absolutePath()) &&
             file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    };
    VimProfile profile;
    profile.neovim = editor == "nvim";
    if (profile.neovim) {
      profile.appName = "lightpad-test";
      QVERIFY(write("my config/lua/greeting.lua", "return 'module'\n"));
      QVERIFY(write("my config/init.lua", "vim.g.result = require('greeting') "
                                          ".. '-' .. vim.env.NVIM_APPNAME\n"));
    } else {
      QVERIFY(write("my config/autoload/greeting.vim",
                    "function! greeting#hello() abort\nreturn "
                    "'autoload'\nendfunction\n"));
      QVERIFY(write("my config/vimrc", "let g:result = greeting#hello()\n"));
    }
    profile.startup = project.filePath("my config");
    const QString plugin = "local plugin's | clone";
    QVERIFY(write(plugin + "/plugin/hello.vim", "let g:result .= '-local'\n"));
    QVERIFY(
        write(plugin + "/after/plugin/last.vim", "let g:result .= '-after'\n"));
    QVERIFY(write("collection/pack/user/start/demo/plugin/pack.vim",
                  "let g:result .= '-pack'\n"));
    QVERIFY(write("collection/pack/user/opt/manual/plugin/optional.vim",
                  "let g:result .= '-opt'\n"));
    profile.pluginRoots = {project.filePath(plugin),
                           project.filePath("collection"),
                           project.filePath(plugin)};
    ShellProfile launch;
    QCOMPARE(profile.prepare(launch), QString());
    for (const auto *variable : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME",
                                 "XDG_STATE_HOME", "XDG_CACHE_HOME"})
      launch.environment.insert(variable, project.path());
    launch.arguments << "-i" << "NONE" << "-n" << "-c" << "packadd manual"
                     << "-c" << "call writefile([g:result], 'result')" << "-c"
                     << "qa!";
    Terminal terminal(nullptr, project.path(), launch);
    QSignalSpy finished(&terminal, &Terminal::shellFinished);
    terminal.show();
    auto *view = terminal.findChild<QPlainTextEdit *>("textEdit");
    QVERIFY(view);
    QTRY_VERIFY2(!finished.isEmpty(), qPrintable(view->toPlainText()));
    QCOMPARE(finished.at(0).at(0).toInt(), 0);
    QFile result(project.filePath("result"));
    QVERIFY2(result.open(QIODevice::ReadOnly), qPrintable(view->toPlainText()));
    const QByteArray start =
        profile.neovim ? "module-lightpad-test" : "autoload";
    QCOMPARE(result.readAll(), start + "-local-pack-after-opt\n");
#endif
  }

  void pluginBuildAndEdit_data() {
    QTest::addColumn<QString>("editor");
    QTest::newRow("Vimscript") << QStringLiteral("vim");
    QTest::newRow("Lua") << QStringLiteral("nvim");
  }

  void pluginBuildAndEdit() {
#ifdef Q_OS_WIN
    QSKIP("Interactive terminal editors require a PTY");
#else
    QFETCH(QString, editor);
    const QString program = QStandardPaths::findExecutable(editor);
    if (program.isEmpty())
      QSKIP(qPrintable(editor + " is not installed"));
    if (QStandardPaths::findExecutable("make").isEmpty())
      QSKIP("make is not installed");

    QTemporaryDir project;
    QVERIFY(project.isValid());
    const auto write = [&](const QString &name, const QByteArray &data) {
      QFile file(project.filePath(name));
      return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
    };
    QVERIFY(write("chapter one.txt", "title\n>alpha\n>beta\n"));
    QVERIFY(write("Makefile",
                  "all:\n"
                  "\t@tr a-z A-Z < 'chapter one.txt' > preview.txt\n"
                  "\t@echo 'chapter one.txt:2:1:remove prefix'\n"));
    QVERIFY(write("init.vim", R"vim(
set nocompatible loadplugins laststatus=2 shell=/bin/sh
let &runtimepath = $VIMRUNTIME
let &packpath = getcwd() . ',' . $VIMRUNTIME
let &errorformat = '%f:%l:%c:%m'
function! BuildPreview() abort
  silent LightpadBuild
  silent cfirst
  copen 3
  wincmd p
  redraw!
endfunction
)vim"));

    // Let each editor discover a package during startup. The status line
    // makes both plugin loading and a subsequent PTY resize observable.
    const QString plugin = "pack/test/start/preview/plugin/";
    QVERIFY(QDir(project.path()).mkpath(plugin));
    // Exercise the same starter plugin developers can load with Add Folder.
    const auto sample =
        QFINDTESTDATA("../../examples/vim-plugin/plugin/lightpad_build.vim");
    QVERIFY(!sample.isEmpty());
    QVERIFY(
        QFile::copy(sample, project.filePath(plugin + "lightpad_build.vim")));
    if (editor == "nvim") {
      QVERIFY(write(plugin + "preview.lua", R"lua(
vim.o.statusline = "Preview-%{&columns}"
vim.keymap.set("n", "<F5>", ":call BuildPreview()<CR>", {silent = true})
local popup
vim.keymap.set("n", "<F6>", function()
  if popup then
    vim.api.nvim_win_close(popup, true)
    popup = nil
    return
  end
  local buf = vim.api.nvim_create_buf(false, true)
  vim.api.nvim_buf_set_lines(buf, 0, -1, false, {"HoverCard"})
  popup = vim.api.nvim_open_win(buf, false,
    {relative = "editor", row = 1, col = 0, width = 12, height = 1})
end)
)lua"));
    } else {
      QVERIFY(write(plugin + "preview.vim", R"vim(
let &statusline = 'Preview-%{&columns}'
nnoremap <silent> <F5> :call BuildPreview()<CR>
)vim"));
    }

    ShellProfile profile(
        editor, program,
        {"-u", "init.vim", "-i", "NONE", "-n", "--", "chapter one.txt"});
    for (const auto *variable : {"HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME",
                                 "XDG_STATE_HOME", "XDG_CACHE_HOME"})
      profile.environment.insert(variable, project.path());
    Terminal terminal(nullptr, project.path(), profile);
    QSignalSpy finished(&terminal, &Terminal::shellFinished);
    terminal.resize(800, 480);
    terminal.show();
    QVERIFY(terminal.isRunning());
    auto *view = terminal.findChild<QPlainTextEdit *>("textEdit");
    QVERIFY(view);

    const QRegularExpression status(R"(Preview-(\d+))");
    const auto columns = [&]() {
      return status.match(view->toPlainText()).captured(1).toInt();
    };
    QTRY_VERIFY2(columns() > 0, qPrintable(view->toPlainText()));
    const int initialColumns = columns();
    terminal.resize(1150, 600);
    QTRY_VERIFY2(columns() > initialColumns, qPrintable(view->toPlainText()));

    if (editor == "nvim") {
      // The non-focused float covers the second line of the source buffer.
      QTest::keyClick(view, Qt::Key_F6);
      QTRY_VERIFY2(view->toPlainText().contains("HoverCard") &&
                       !view->toPlainText().contains(">alpha"),
                   qPrintable(view->toPlainText()));
      QTest::keyClick(view, Qt::Key_F6);
      QTRY_VERIFY2(!view->toPlainText().contains("HoverCard") &&
                       view->toPlainText().contains(">alpha"),
                   qPrintable(view->toPlainText()));
    }

    QTest::keyClick(view, Qt::Key_F5);
    // :make also prints the raw diagnostic to the shell. Wait specifically
    // for the formatted quickfix entry alongside the original buffer.
    const auto quickfixVisible = [&]() {
      const auto screen = view->toPlainText();
      return screen.contains("chapter one.txt|2") &&
             screen.contains("remove prefix") && screen.contains(">alpha");
    };
    QTRY_VERIFY2(quickfixVisible(), qPrintable(view->toPlainText()));
    QFile preview(project.filePath("preview.txt"));
    QVERIFY(preview.open(QIODevice::ReadOnly));
    QCOMPARE(preview.readAll(), QByteArray("TITLE\n>ALPHA\n>BETA\n"));

    // cfirst moved to line 2. Delete the prefix on lines 2 and 3 together.
    QTest::keyClick(view, Qt::Key_V, Qt::ControlModifier);
    QTest::keyClicks(view, "jx:wqa");
    QTest::keyClick(view, Qt::Key_Return);
    QTRY_VERIFY2(!finished.isEmpty(), qPrintable(view->toPlainText()));
    QCOMPARE(finished.first().first().toInt(), 0);
    QFile saved(project.filePath("chapter one.txt"));
    QVERIFY(saved.open(QIODevice::ReadOnly));
    QCOMPARE(saved.readAll(), QByteArray("title\nalpha\nbeta\n"));
#endif
  }
};

QTEST_MAIN(TestVimTerminal)
#include "test_vimterminal.moc"
