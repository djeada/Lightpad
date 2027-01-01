#include "ui/panels/terminal.h"
#include <QDir>
#include <QFile>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest/QtTest>

class TestVimTerminal : public QObject {
  Q_OBJECT

private slots:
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
  silent make!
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

    ShellProfile profile(editor, program, {"-u", "init.vim", "-i", "NONE",
                                           "-n", "--", "chapter one.txt"});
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
