

#include "theme/themeengine.h"
#include "ui/panels/shellprofile.h"
#include "ui/panels/terminal.h"
#ifndef Q_OS_WIN
#include "ui/panels/terminalpty.h"
#endif
#include <QClipboard>
#include <QDeadlineTimer>
#include <QDir>
#include <QInputMethodEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTextBlock>
#include <QToolButton>
#include <QtTest/QtTest>
#ifdef Q_OS_UNIX
#include <signal.h>
#endif

class TestTerminal : public QObject {
  Q_OBJECT

private slots:
  void initTestCase();
  void cleanupTestCase();

#ifndef Q_OS_WIN
  void testRunStartedFromFinishedHandlerKeepsRunning();
  void testRunThatCannotStartReportsError_data();
  void testRunThatCannotStartReportsError();
#endif
  void testConstruction();
  void testDestructor();

  void testStartAndStopShell();
  void testIsRunning();

  void testSetWorkingDirectory();

  void testClear();
  void testPtyClearRedrawsPrompt();
  void testTerminalDocumentMargin();
  void testPtyGridFitsViewport();
  void testPtyKeepsStandardWidthBeforeLayout();
  void testPtyWidthFollowsWidgetOnceShown();

  void testShellStartedSignal();

  void testMultipleStopCalls();
  void testRestartAfterStop();

  void testShellProfiles();
  void testScrollbackLines();
  void testLargeSingleLineOutputIsBounded();
  void testLargeMultilineOutputKeepsRecentScrollback();
  void testLinkDetection();
  void testSendText();
  void testInterruptActiveRunProcess();
  void testStopEndsTheWholeRun();
  void testInterruptKeepsTheLastOutput();
  void testRunShowsOutputBeforeItEnds();
  void testErrorsHandleCarriageReturns();
  void testControlClickOpensLocations();
#ifndef Q_OS_WIN
  void testPtyComposedTextAndEditorPaste();
  void testPtyMouseAndFocusReports();
  void testPtyTerminalQueries();
  void testPtyReplyBackpressure();
  void testPtyMiddlePasteNeedsLocalPress();
  void testTerminalFindKeepsShellShortcuts();
  void testPtyMouseModeReset();
  void testProgramRequiresWorkingDirectory();
#endif
  void testRunOutputKeepsSplitCharacters();
  void testExternalRunCrashDoesNotBreakTerminal();
  void testNoEmbeddedCloseButton();
  void testCwdLabelExists();
  void testCwdLabelUpdatesOnDirectoryChange();
  void testContextMenuExists();
  void testTerminalFindInScrollback();
  void testCopySelectionToClipboard();
  void testFontZoomIn();
  void testFontZoomOut();
  void testFontZoomReset();
  void testFontZoomLimits();
  void testTypingOutsidePromptAppendsToInput();
  void testInputShortcutsPreserveTranscript();
  void testBackspaceDoesNotDeleteTerminalOutput();
  void testPtyBackspaceErasesEchoedInput();
  void testPtyCarriageReturnCanReplaceLine();
  void testPtyCrLfKeepsOutputHistoryOnSeparateLines();
  void testPtyCursorLeftAllowsMidLineInsert();
  void testPtyDeleteCharactersRemovesLeadingPadding();
  void testAnsiColorsFollowThemePalette();
  void testAnsiReverseVideoSwapsForegroundAndBackground();
  void testPtyAutoWrapsLongLinesAtTerminalWidth();
  void testPtyCharsetDesignatorsDoNotLeakIntoTranscript();
  void testPtyAbsoluteCursorAddressingPlacesTextOnTargetLine();
  void testPtyOutOfBoundsCursorAddressingClampsToVisibleScreen();
  void testPtyCursorStatePersistsAcrossChunks();
  void testPtyAlternateScreenRestoreRemovesTransientUi();
  void testPtyAlternateScreenExitSplitAcrossChunksRestoresPrimaryScreen();
  void testPtyFormFeedActsAsLineFeed();
  void testPtyMouseClickDoesNotMoveInputCursor();
  void testRunProcessAcceptsInteractiveInput();
  void testRunProcessAcceptsMultilinePastedInput();
  void testRunInputIndicatorVisibility();
  void testLooksLikeInputPromptPatterns();
  void testIndicatorNotShownForNonPromptOutput();
  void testIndicatorNotShownOnProcessStart();
  void testIndicatorHiddenAfterNonPromptOutput();
  void testPtyCursorAddressingIsRelativeToScreen();
  void testPtyScrollRegionDeleteAndInsertLines();
  void testPtyLineFeedAtRegionBottomScrollsRegion();
  void testPtyReverseIndexAtTopScrollsDown();
  void testPtyLineFeedKeepsColumn();
  void testPtyBackspaceMovesWithoutErasing();
  void testPtyTabMovesToNextStopWithoutMovingText();
  void testPtyUtf8SplitAcrossReadsIsDecoded();
  void testPtyWideCharactersTakeTwoColumns();
  void testPtyWideCharacterWrapsBeforeRightMargin();
  void testPtyGraphemeRedraw();
  void testPtyEraseAndDeleteUnicodeCells();
  void testPtyUnicodeAtRightMargin();
  void testPtyAlternateScreenRestoresColors();
  void testPtyClearScreenKeepsScrollback();
  void testPtyPrivateModeSgrIsIgnored();
  void testPtyTrueColorSgr();
  void testPtyDiagnosticUnderlines();
  void testPtyRepeatGraphic();
  void testScrollbackTrimKeepsScreenAddressable();
  void testPtyKeySequences();
  void testFullScreenCursorAndShortcuts();
  void testPtyPasteData();
  void testPtyControlKeysOverrideApplicationShortcuts();
  void testNewTerminalStartsInDirectoryWithoutCd();
  void testZoomOverridesApplicationEditorFont();
  void testShrinkingAfterClearKeepsPromptInPlace();
  void testPtyWideCharAtMarginWithoutAutoWrapTerminates();
  void testPtyUnterminatedStringSequenceIsAborted();
  void testPtyOversizedPendingSequenceIsBounded();
  void testPtyHugeCsiCountsAreClamped();
  void testPtyDecSpecialGraphicsDrawsLines();
  void testPtyEraseInLineFillsBackgroundFromCursor();
  void testPtySavedCursorIsPerScreen();
  void testStartShellResetsTerminalModes();
#ifndef Q_OS_WIN
  void testPtyInterruptStopsForegroundJob();
  void testPtyRestartFromFinishedHandler();
  void testPtyLargeWriteIsNotTruncated();
  void testPtyOutputIsDrainedBeforeFinished();
#ifdef Q_OS_LINUX
  void testPtyChildDoesNotInheritDescriptors();
#endif
#endif
};

void TestTerminal::initTestCase() {}

void TestTerminal::cleanupTestCase() {}

void TestTerminal::testConstruction() {
  Terminal *t = new Terminal();
  QVERIFY(t != nullptr);

  t->stopShell();
  QTest::qWait(200);
  delete t;
}

void TestTerminal::testDestructor() {
  Terminal *t = new Terminal();
  t->stopShell();
  QTest::qWait(200);
  delete t;

  QVERIFY(true);
}

void TestTerminal::testStartAndStopShell() {
  Terminal terminal;

  terminal.stopShell();
  QTest::qWait(200);
  QVERIFY(!terminal.isRunning());

  bool started = terminal.startShell();
  QVERIFY(started);
  QVERIFY(terminal.isRunning());

  terminal.stopShell();
  QTest::qWait(200);
  QVERIFY(!terminal.isRunning());
}

void TestTerminal::testIsRunning() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QVERIFY(!terminal.isRunning());
  terminal.startShell();
  QVERIFY(terminal.isRunning());
  terminal.stopShell();
  QTest::qWait(200);
  QVERIFY(!terminal.isRunning());
}

void TestTerminal::testSetWorkingDirectory() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  terminal.setWorkingDirectory("/tmp");
  bool started = terminal.startShell();

  QVERIFY(started);
  QVERIFY(terminal.isRunning());

  terminal.stopShell();
  QTest::qWait(200);
}

void TestTerminal::testClear() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  terminal.startShell();
  QTest::qWait(200);

  terminal.clear();

  terminal.stopShell();
  QTest::qWait(200);
  QVERIFY(true);
}

void TestTerminal::testPtyClearRedrawsPrompt() {
  Terminal terminal;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  QTRY_VERIFY_WITH_TIMEOUT(terminal.isRunning(), 3000);
  terminal.appendOutput("temporary output\n");
  terminal.clear();

  QTRY_VERIFY_WITH_TIMEOUT(!textEdit->toPlainText().trimmed().isEmpty(), 3000);

  terminal.stopShell();
}

void TestTerminal::testTerminalDocumentMargin() {
  Terminal terminal;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  QCOMPARE(qRound(textEdit->document()->documentMargin()), 12);
}

void TestTerminal::testPtyGridFitsViewport() {
  Terminal terminal;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.resize(900, 320);
  terminal.show();
  QTest::qWait(50);
  terminal.updatePtySize();

  const QFontMetrics metrics(textEdit->font());
  const QRect viewport = textEdit->viewport()->rect();
  QVERIFY(terminal.m_terminalColumns *
                  qMax(1, metrics.horizontalAdvance(QLatin1Char('M'))) +
              textEdit->cursorWidth() <=
          viewport.width());
  QVERIFY(terminal.m_terminalRows * qMax(1, metrics.lineSpacing()) <=
          viewport.height());

  terminal.stopShell();
}

void TestTerminal::testPtyKeepsStandardWidthBeforeLayout() {
  Terminal terminal;
  terminal.updatePtySize();

  QCOMPARE(terminal.m_terminalColumns, 80);
  QCOMPARE(terminal.m_terminalRows, 24);

  terminal.stopShell();
}

void TestTerminal::testPtyWidthFollowsWidgetOnceShown() {
  Terminal terminal;
  terminal.resize(900, 320);
  terminal.show();
  QTest::qWait(50);
  terminal.updatePtySize();

  QVERIFY(terminal.m_terminalColumns > 40);
  QVERIFY(terminal.m_terminalRows >= 4);

  terminal.stopShell();
}

void TestTerminal::testShellStartedSignal() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QSignalSpy spy(&terminal, &Terminal::shellStarted);

  terminal.startShell();

  QVERIFY(spy.count() >= 1);

  terminal.stopShell();
  QTest::qWait(200);
}

void TestTerminal::testMultipleStopCalls() {
  Terminal terminal;

  QVERIFY(terminal.isRunning());

  terminal.stopShell();
  terminal.stopShell();
  terminal.stopShell();

  QVERIFY(!terminal.isRunning());
}

void TestTerminal::testRestartAfterStop() {
  Terminal terminal;

  QVERIFY(terminal.isRunning());

  terminal.stopShell();
  QVERIFY(!terminal.isRunning());

  bool started = terminal.startShell();
  QVERIFY(started);
  QVERIFY(terminal.isRunning());

  terminal.stopShell();
  QVERIFY(!terminal.isRunning());

  started = terminal.startShell();
  QVERIFY(started);
  QVERIFY(terminal.isRunning());

  terminal.stopShell();
}

void TestTerminal::testShellProfiles() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QStringList profiles = terminal.availableShellProfiles();
  QVERIFY(!profiles.isEmpty());

  ShellProfile profile = terminal.shellProfile();
  QVERIFY(profile.isValid());
  QVERIFY(!profile.name.isEmpty());
  QVERIFY(!profile.command.isEmpty());

  if (!profiles.isEmpty()) {
    QString firstName = profiles.first();
    bool result = terminal.setShellProfileByName(firstName);
    QVERIFY(result);
    QCOMPARE(terminal.shellProfile().name, firstName);
  }

  bool result = terminal.setShellProfileByName("NonExistentShell12345");
  QVERIFY(!result);
}

void TestTerminal::testScrollbackLines() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  int defaultLines = terminal.scrollbackLines();
  QVERIFY(defaultLines > 0);

  terminal.setScrollbackLines(5000);
  QCOMPARE(terminal.scrollbackLines(), 5000);

  terminal.setScrollbackLines(0);
  QCOMPARE(terminal.scrollbackLines(), 0);

  terminal.setScrollbackLines(1000);
  QCOMPARE(terminal.scrollbackLines(), 1000);
}

void TestTerminal::testLargeSingleLineOutputIsBounded() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput(QString(3 * 1024 * 1024, QLatin1Char('x')) +
                        "TAIL_MARKER");

  QVERIFY(textEdit->document()->characterCount() <=
          Terminal::kMaxDocumentCharacters + 1);
  QVERIFY(textEdit->toPlainText().size() <=
          Terminal::kMaxOutputChunkCharacters + 4096);
  QVERIFY(textEdit->toPlainText().contains("TAIL_MARKER"));
}

void TestTerminal::testLargeMultilineOutputKeepsRecentScrollback() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.setScrollbackLines(25);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  QString output;
  for (int i = 0; i < 200; ++i) {
    output += QString("line %1\n").arg(i);
  }
  terminal.appendOutput(output);

  QVERIFY(textEdit->document()->blockCount() <= terminal.scrollbackLines());
  QVERIFY(!textEdit->toPlainText().contains("line 0\n"));
  QVERIFY(textEdit->toPlainText().contains("line 199"));
}

void TestTerminal::testLinkDetection() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QVERIFY(terminal.isLinkDetectionEnabled());

  terminal.setLinkDetectionEnabled(false);
  QVERIFY(!terminal.isLinkDetectionEnabled());

  terminal.setLinkDetectionEnabled(true);
  QVERIFY(terminal.isLinkDetectionEnabled());
}

void TestTerminal::testSendText() {
  Terminal terminal;

  QVERIFY(terminal.isRunning());

  terminal.sendText("echo test", false);
  terminal.sendText("ls", true);

  terminal.stopShell();
  QTest::qWait(200);

  terminal.sendText("test", true);

  QVERIFY(true);
}

void TestTerminal::testStopEndsTheWholeRun() {
#ifdef Q_OS_UNIX
  QTemporaryDir dir;
  const QString pidFile = dir.filePath("pid");
  Terminal terminal;
  terminal.executeCommand(
      "sh", {"-c", "sleep 60 & echo $! > pid.new; mv pid.new pid; wait"},
      dir.path());
  QTRY_VERIFY(QFile::exists(pidFile));
  QFile file(pidFile);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const pid_t child = file.readAll().trimmed().toInt();
  QVERIFY(child > 0);
  QCOMPARE(::kill(child, 0), 0);
  terminal.stopProcess();
  QTRY_VERIFY(::kill(child, 0) != 0);
#endif
}

void TestTerminal::testRunOutputKeepsSplitCharacters() {
#ifdef Q_OS_UNIX
  Terminal terminal;
  QSignalSpy finished(&terminal, &Terminal::processFinished);
  terminal.executeCommand(
      "sh", {"-c", "printf 'caf\\303'; sleep 0.3; printf '\\251!'"},
      QDir::tempPath());
  QTRY_COMPARE(finished.count(), 1);
  QVERIFY(terminal.runTranscript().contains(QStringLiteral("café!")));
#endif
}

void TestTerminal::testInterruptActiveRunProcess() {
  Terminal terminal;
  QSignalSpy finishedSpy(&terminal, &Terminal::processFinished);
  QSignalSpy errorSpy(&terminal, &Terminal::processError);
  QVERIFY(finishedSpy.isValid());

  terminal.executeCommand("sh", QStringList() << "-c" << "sleep 30",
                          QDir::tempPath());

  QTRY_VERIFY_WITH_TIMEOUT(terminal.hasActiveRunProcess(), 3000);
  QVERIFY(terminal.canInterruptActiveProcess());
  QVERIFY(terminal.interruptActiveProcess());
  QTRY_VERIFY_WITH_TIMEOUT(!terminal.hasActiveRunProcess(), 5000);
  QCOMPARE(finishedSpy.count(), 1);
  QCOMPARE(finishedSpy.takeFirst().at(0).toInt(), 130);
  // Stopping is not a crash.
  QCOMPARE(errorSpy.count(), 0);

  terminal.stopShell();
  QTest::qWait(200);
}

void TestTerminal::testExternalRunCrashDoesNotBreakTerminal() {
  Terminal terminal;
  QSignalSpy finishedSpy(&terminal, &Terminal::processFinished);
  QSignalSpy errorSpy(&terminal, &Terminal::processError);
  QVERIFY(finishedSpy.isValid());
  QVERIFY(errorSpy.isValid());

#ifdef Q_OS_WIN
  terminal.executeCommand("cmd", QStringList() << "/C" << "exit 1",
                          QDir::tempPath());
#else
  terminal.executeCommand("sh", QStringList() << "-c" << "kill -SEGV $$",
                          QDir::tempPath());
#endif

  QTRY_VERIFY_WITH_TIMEOUT(!terminal.hasActiveRunProcess(), 5000);
  QVERIFY(finishedSpy.count() >= 1);
  QVERIFY(terminal.isRunning());

  terminal.stopShell();
  QTest::qWait(200);
}

void TestTerminal::testNoEmbeddedCloseButton() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QToolButton *closeButton = terminal.findChild<QToolButton *>("closeButton");
  QVERIFY(closeButton == nullptr);
}

void TestTerminal::testCwdLabelExists() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QLabel *cwdLabel = terminal.findChild<QLabel *>("cwdLabel");
  QVERIFY(cwdLabel != nullptr);
  QVERIFY(!cwdLabel->isVisible());
}

void TestTerminal::testCwdLabelUpdatesOnDirectoryChange() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  terminal.setWorkingDirectory("/tmp");

  QLabel *cwdLabel = terminal.findChild<QLabel *>("cwdLabel");
  QVERIFY(cwdLabel != nullptr);
  QVERIFY(!cwdLabel->isVisible());
  QVERIFY(cwdLabel->text().contains("/tmp"));
}

void TestTerminal::testContextMenuExists() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);
  QCOMPARE(textEdit->contextMenuPolicy(), Qt::CustomContextMenu);

  QMenu *contextMenu = terminal.findChild<QMenu *>();
  QVERIFY(contextMenu != nullptr);

  QList<QAction *> actions = contextMenu->actions();
  bool hasCopy = false;
  bool hasPaste = false;
  bool hasSelectAll = false;
  bool hasClear = false;
  for (QAction *action : actions) {
    if (action->text().contains("Copy"))
      hasCopy = true;
    if (action->text().contains("Paste"))
      hasPaste = true;
    if (action->text().contains("Select All"))
      hasSelectAll = true;
    if (action->text().contains("Clear"))
      hasClear = true;
  }
  QVERIFY(hasCopy);
  QVERIFY(hasPaste);
  QVERIFY(hasSelectAll);
  QVERIFY(hasClear);
}

void TestTerminal::testTerminalFindInScrollback() {
  Terminal terminal;
  terminal.stopShell();
  terminal.resize(640, 200);
  terminal.show();
  auto *edit = terminal.findChild<QPlainTextEdit *>();
  const QString text =
      "Trace\n" + QString("log\n").repeated(80) + "trace\nTrace\n$ partial";
  edit->setPlainText(text);
  QTextCursor selection(edit->document());
  selection.setPosition(text.lastIndexOf("Trace"));
  selection.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
  edit->setTextCursor(selection);
  edit->setFocus();
  const auto findKey = Qt::ControlModifier | Qt::ShiftModifier;
  QKeyEvent shortcut(QEvent::ShortcutOverride, Qt::Key_F, findKey);
  QApplication::sendEvent(edit, &shortcut);
  QVERIFY(shortcut.isAccepted());
  QTest::keyClick(edit, Qt::Key_F, findKey);
  auto *query = terminal.findChild<QLineEdit *>("terminalFindEdit");
  auto *matchCase = terminal.findChild<QToolButton *>("terminalFindCase");
  QVERIFY(query && matchCase);
  QTRY_VERIFY(query->isVisible());
  QCOMPARE(query->selectedText(), QString("Trace"));
  auto match = [&]() {
    return edit->extraSelections().value(0).cursor.selectionStart();
  };
  QCOMPARE(edit->extraSelections().size(), 1);
  QCOMPARE(match(), selection.selectionStart());
  QTest::keyClick(query, Qt::Key_Return);
  QCOMPARE(match(), 0);
  QTest::keyClick(query, Qt::Key_Return);
  QCOMPARE(match(), text.indexOf("trace"));
  matchCase->click();
  QCOMPARE(match(), selection.selectionStart());
  QTest::keyClick(query, Qt::Key_Return, Qt::ShiftModifier);
  QCOMPARE(match(), 0);
  QTest::keyClick(query, Qt::Key_Return, Qt::ShiftModifier);
  QCOMPARE(match(), selection.selectionStart());
  query->setText("absent");
  QVERIFY(edit->extraSelections().isEmpty());
  query->setText("partial");
  QCOMPARE(match(), text.indexOf("partial"));
  QTest::keyClick(query, Qt::Key_Escape);
  QVERIFY(!query->isVisible());
  QCOMPARE(terminal.focusWidget(), edit);
  QVERIFY(edit->extraSelections().isEmpty());
  QCOMPARE(edit->textCursor().selectionStart(), selection.selectionStart());
  QCOMPARE(edit->textCursor().selectedText(), QString("Trace"));
  QCOMPARE(edit->toPlainText(), text);

  auto *menu = terminal.findChild<QMenu *>();
  for (auto *action : menu->actions()) {
    if (action->shortcut() == QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F))
      action->trigger();
  }
  QVERIFY(query->isVisible());
  query->setText("later");
  QVERIFY(edit->extraSelections().isEmpty());
  // Search must refresh while build output continues to arrive.
  QTimer output;
  connect(&output, &QTimer::timeout, edit, [edit] {
    edit->appendPlainText("more output");
  });
  edit->appendPlainText("later");
  output.start(20);
  QTRY_COMPARE_WITH_TIMEOUT(edit->extraSelections().size(), 1, 2000);
  output.stop();
  QCOMPARE(match(), text.size() + 1);
  edit->clear();
  QTRY_VERIFY(edit->extraSelections().isEmpty());
}

void TestTerminal::testCopySelectionToClipboard() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  textEdit->setPlainText("first line\nsecond line");
  QTextCursor cursor = textEdit->textCursor();
  cursor.setPosition(0);
  cursor.setPosition(QString("first line\nsecond").size(),
                     QTextCursor::KeepAnchor);
  textEdit->setTextCursor(cursor);

  terminal.show();
  textEdit->setFocus();
  QApplication::clipboard()->clear();
  QTest::keyClick(textEdit, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);

  QCOMPARE(QApplication::clipboard()->text(), QString("first line\nsecond"));
}

void TestTerminal::testFontZoomIn() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  int originalSize = terminal.currentFontSize();
  terminal.zoomIn();
  QCOMPARE(terminal.currentFontSize(), originalSize + 1);
}

void TestTerminal::testFontZoomOut() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  int originalSize = terminal.currentFontSize();
  terminal.zoomOut();
  QCOMPARE(terminal.currentFontSize(), originalSize - 1);
}

void TestTerminal::testFontZoomReset() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  terminal.zoomIn();
  terminal.zoomIn();
  terminal.zoomIn();
  QVERIFY(terminal.currentFontSize() != 11);

  terminal.zoomReset();
  QCOMPARE(terminal.currentFontSize(), 11);
}

void TestTerminal::testFontZoomLimits() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  for (int i = 0; i < 100; ++i) {
    terminal.zoomIn();
  }
  QVERIFY(terminal.currentFontSize() <= 48);

  for (int i = 0; i < 100; ++i) {
    terminal.zoomOut();
  }
  QVERIFY(terminal.currentFontSize() >= 6);
}

void TestTerminal::testTypingOutsidePromptAppendsToInput() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  const QString transcript = "printed output\n$ ";
  textEdit->setPlainText(transcript);
  terminal.m_inputStartPosition = transcript.size();

  terminal.show();
  textEdit->setFocus();
  QTest::qWait(50);

  QTextCursor cursor = textEdit->textCursor();
  cursor.setPosition(1);
  textEdit->setTextCursor(cursor);

  QTest::keyClicks(textEdit, "echo");

  QCOMPARE(textEdit->toPlainText(), transcript + "echo");
}

void TestTerminal::testInputShortcutsPreserveTranscript() {
  Terminal terminal;
  terminal.stopShell();
  auto *edit = terminal.findChild<QPlainTextEdit *>();
  const QString prompt = "printed output\n$ ";
  edit->setPlainText(prompt + "alpha beta");
  terminal.m_inputStartPosition = prompt.size();
  edit->moveCursor(QTextCursor::Start);
  QTest::keyClick(edit, Qt::Key_K, Qt::ControlModifier);
  QCOMPARE(edit->toPlainText(), prompt + "alpha beta");
  edit->selectAll();
  QTest::keyClick(edit, Qt::Key_W, Qt::ControlModifier);
  QCOMPARE(edit->toPlainText(), prompt + "alpha ");

  edit->moveCursor(QTextCursor::Start);
  QApplication::clipboard()->setText("beta");
  QTest::keyClick(edit, Qt::Key_Insert, Qt::ShiftModifier);
  QCOMPARE(edit->toPlainText(), prompt + "alpha beta");
  edit->moveCursor(QTextCursor::Start);
  QInputMethodEvent commit;
  commit.setCommitString(QStringLiteral("字"));
  QApplication::sendEvent(edit, &commit);
  QCOMPARE(edit->toPlainText(), prompt + QStringLiteral("alpha beta字"));
  QInputMethodEvent replace;
  replace.setCommitString("oops", -edit->toPlainText().size(), 5);
  QApplication::sendEvent(edit, &replace);
  QCOMPARE(edit->toPlainText(), prompt + QStringLiteral("alpha beta字"));
}

void TestTerminal::testBackspaceDoesNotDeleteTerminalOutput() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  const QString transcript = "printed output\n$ cmd";
  textEdit->setPlainText(transcript);
  terminal.m_inputStartPosition = QString("printed output\n$ ").size();

  terminal.show();
  textEdit->setFocus();
  QTest::qWait(50);

  QTextCursor cursor = textEdit->textCursor();
  cursor.setPosition(terminal.m_inputStartPosition);
  textEdit->setTextCursor(cursor);
  QTest::keyClick(textEdit, Qt::Key_Backspace);
  QCOMPARE(textEdit->toPlainText(), transcript);

  cursor.setPosition(2);
  textEdit->setTextCursor(cursor);
  QTest::keyClick(textEdit, Qt::Key_Backspace);
  QCOMPARE(textEdit->toPlainText(), transcript);
}

void TestTerminal::testPtyBackspaceErasesEchoedInput() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("$ abc");
  terminal.appendOutput("\b \b");

  QCOMPARE(textEdit->toPlainText(), QString("$ ab"));
}

void TestTerminal::testPtyCarriageReturnCanReplaceLine() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("downloading 99%");
  terminal.appendOutput("\rready\x1b[K");

  QCOMPARE(textEdit->toPlainText(), QString("ready"));
}

void TestTerminal::testPtyCrLfKeepsOutputHistoryOnSeparateLines() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("$ echo hi\r\nhi\r\n$ ");

  QCOMPARE(textEdit->toPlainText(), QString("$ echo hi\nhi\n$ "));
}

void TestTerminal::testPtyCursorLeftAllowsMidLineInsert() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("$ ac");
  terminal.appendOutput("\x1b[D\x1b[1@"
                        "b");

  QCOMPARE(textEdit->toPlainText(), QString("$ abc"));
}

void TestTerminal::testPtyDeleteCharactersRemovesLeadingPadding() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("    alpha");
  terminal.appendOutput("\x1b[1G\x1b[4P");

  QCOMPARE(textEdit->toPlainText(), QString("alpha"));
}

void TestTerminal::testAnsiColorsFollowThemePalette() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("\x1b[31mR\x1b[32mG\x1b[94mB");

  QTextCursor cursor(textEdit->document());
  cursor.setPosition(0);
  cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
  QCOMPARE(cursor.charFormat().foreground().color(),
           ThemeEngine::instance().activeTheme().colors.ansiRed);

  cursor.setPosition(1);
  cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
  QCOMPARE(cursor.charFormat().foreground().color(),
           ThemeEngine::instance().activeTheme().colors.ansiGreen);

  cursor.setPosition(2);
  cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
  QCOMPARE(cursor.charFormat().foreground().color(),
           ThemeEngine::instance().activeTheme().colors.ansiBrightBlue);
}

void TestTerminal::testAnsiReverseVideoSwapsForegroundAndBackground() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("\x1b[31;47;7mX");

  QTextCursor cursor(textEdit->document());
  cursor.setPosition(0);
  cursor.movePosition(QTextCursor::NextCharacter, QTextCursor::KeepAnchor);
  const QTextCharFormat format = cursor.charFormat();
  QCOMPARE(format.foreground().color(),
           ThemeEngine::instance().activeTheme().colors.ansiWhite);
  QCOMPARE(format.background().color(),
           ThemeEngine::instance().activeTheme().colors.ansiRed);
}

void TestTerminal::testPtyAutoWrapsLongLinesAtTerminalWidth() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalColumns = 10;

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("0123456789X");

  QCOMPARE(textEdit->toPlainText(), QString("0123456789\nX"));
}

void TestTerminal::testPtyCharsetDesignatorsDoNotLeakIntoTranscript() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("\x1b(B\x1b)0plain");

  QCOMPARE(textEdit->toPlainText(), QString("plain"));
}

void TestTerminal::testPtyAbsoluteCursorAddressingPlacesTextOnTargetLine() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("\f\x1b[1;1Htop");
  terminal.appendOutput("\x1b[3;1Hbottom");

  QCOMPARE(textEdit->toPlainText(), QString("top\n\nbottom"));
}

void TestTerminal::testPtyOutOfBoundsCursorAddressingClampsToVisibleScreen() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalRows = 5;
  terminal.m_terminalColumns = 20;

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("\f\x1b[80;1Hstatus");

  QCOMPARE(textEdit->toPlainText(), QString("\n\n\n\nstatus"));
}

void TestTerminal::testPtyCursorStatePersistsAcrossChunks() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("\f\x1b[2;3Hhe");
  terminal.appendOutput("llo");

  QCOMPARE(textEdit->toPlainText(), QString("\n  hello"));
}

void TestTerminal::testPtyAlternateScreenRestoreRemovesTransientUi() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("$ vim README.md\n");
  terminal.appendOutput("\x1b[?1049h\x1b[1;1Hvim screen");
  terminal.appendOutput("\x1b[?1049l");

  QCOMPARE(textEdit->toPlainText(), QString("$ vim README.md\n"));
}

void TestTerminal::
    testPtyAlternateScreenExitSplitAcrossChunksRestoresPrimaryScreen() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.appendOutput("$ vim README.md\n");
  terminal.appendOutput("\x1b[?1049h\x1b[1;1Hvim screen\x1b[?1049");
  terminal.appendOutput("l");

  QCOMPARE(textEdit->toPlainText(), QString("$ vim README.md\n"));
}

void TestTerminal::testPtyFormFeedActsAsLineFeed() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  terminal.onPtyReadyRead("stale\fx");

  QCOMPARE(textEdit->toPlainText(), QString("stale\n     x"));
}

void TestTerminal::testPtyMouseClickDoesNotMoveInputCursor() {
  Terminal terminal;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);

  QTRY_VERIFY_WITH_TIMEOUT(terminal.isRunning(), 3000);
  QTRY_VERIFY_WITH_TIMEOUT(!textEdit->toPlainText().trimmed().isEmpty(), 3000);
  const QString beforeClick = textEdit->toPlainText();
  QVERIFY(textEdit->isReadOnly());

  terminal.show();
  textEdit->setFocus();
  QTest::qWait(50);
  QTest::mouseClick(textEdit->viewport(), Qt::LeftButton, Qt::NoModifier,
                    QPoint(4, 4));
  QTest::qWait(100);

  QTextCursor endCursor(textEdit->document());
  endCursor.movePosition(QTextCursor::End);
  QCOMPARE(textEdit->toPlainText(), beforeClick);
  QCOMPARE(textEdit->textCursor().position(), endCursor.position());

  terminal.stopShell();
}

void TestTerminal::testRunProcessAcceptsInteractiveInput() {
  Terminal terminal;
  QSignalSpy finishedSpy(&terminal, &Terminal::processFinished);
  QVERIFY(finishedSpy.isValid());

  terminal.executeCommand(
      "sh",
      QStringList() << "-c"
                    << "printf 'Name: '; read name; printf 'Hello %s\\n' "
                       "\"$name\"",
      QDir::tempPath());

  QTRY_VERIFY_WITH_TIMEOUT(terminal.hasActiveRunProcess(), 3000);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);
  terminal.show();
  textEdit->setFocus();
  QTest::qWait(50);

  QTest::keyClicks(textEdit, "Ada");
  QTest::keyClick(textEdit, Qt::Key_Return);

  QTRY_VERIFY_WITH_TIMEOUT(!terminal.hasActiveRunProcess(), 5000);
  QVERIFY(textEdit->toPlainText().contains("Hello Ada"));
  QVERIFY(finishedSpy.count() >= 1);

  terminal.stopShell();
}

void TestTerminal::testRunProcessAcceptsMultilinePastedInput() {
  Terminal terminal;
  QSignalSpy finishedSpy(&terminal, &Terminal::processFinished);
  QVERIFY(finishedSpy.isValid());

  terminal.executeCommand(
      "sh",
      QStringList()
          << "-c"
          << "while IFS= read -r line; do printf '<%s>\\n' \"$line\"; "
             "[ \"$line\" = done ] && break; done",
      QDir::tempPath());

  QTRY_VERIFY_WITH_TIMEOUT(terminal.hasActiveRunProcess(), 3000);

  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit != nullptr);
  terminal.show();
  textEdit->setFocus();
  QTest::qWait(50);

  QApplication::clipboard()->setText("alpha\nbeta\ndone");
  QTest::keyClick(textEdit, Qt::Key_V, Qt::ControlModifier);
  QTest::keyClick(textEdit, Qt::Key_Return);

  QTRY_VERIFY_WITH_TIMEOUT(!terminal.hasActiveRunProcess(), 5000);
  const QString transcript = textEdit->toPlainText();
  QVERIFY(transcript.contains("<alpha>"));
  QVERIFY(transcript.contains("<beta>"));
  QVERIFY(transcript.contains("<done>"));
  QVERIFY(finishedSpy.count() >= 1);

  terminal.stopShell();
}

void TestTerminal::testRunInputIndicatorVisibility() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QVERIFY(terminal.m_runInputIndicator != nullptr);
  QVERIFY(terminal.m_runInputIndicatorTimer != nullptr);
  QVERIFY(terminal.m_runInputIndicator->isHidden());
  QVERIFY(!terminal.m_runInputIndicatorTimer->isActive());

  terminal.setRunInputIndicatorActive(true);
  QVERIFY(!terminal.m_runInputIndicator->isHidden());
  QVERIFY(terminal.m_runInputIndicatorTimer->isActive());
  QVERIFY(terminal.m_runInputIndicator->text().contains("Input ready"));

  terminal.setRunInputIndicatorActive(false);
  QVERIFY(terminal.m_runInputIndicator->isHidden());
  QVERIFY(!terminal.m_runInputIndicatorTimer->isActive());
}

void TestTerminal::testLooksLikeInputPromptPatterns() {

  QVERIFY(Terminal::looksLikeInputPrompt("Enter your name: "));
  QVERIFY(Terminal::looksLikeInputPrompt("Password:"));
  QVERIFY(Terminal::looksLikeInputPrompt(">>> "));
  QVERIFY(Terminal::looksLikeInputPrompt("Continue? "));

  QVERIFY(Terminal::looksLikeInputPrompt("some output\nEnter value: \n"));

  QVERIFY(Terminal::looksLikeInputPrompt("Are you sure? [y/n]\n"));
  QVERIFY(Terminal::looksLikeInputPrompt("Overwrite? [Y/n]\n"));
  QVERIFY(Terminal::looksLikeInputPrompt("Continue (yes/no)\n"));

  QVERIFY(Terminal::looksLikeInputPrompt("user@host:~$ \n"));
  QVERIFY(Terminal::looksLikeInputPrompt("root@host:~# \n"));

  QVERIFY(!Terminal::looksLikeInputPrompt("Hello, World!\n"));
  QVERIFY(!Terminal::looksLikeInputPrompt("Processing complete.\n"));
  QVERIFY(!Terminal::looksLikeInputPrompt("file1.txt\nfile2.txt\nfile3.txt\n"));

  QVERIFY(!Terminal::looksLikeInputPrompt(""));
  QVERIFY(!Terminal::looksLikeInputPrompt("\n"));
  QVERIFY(!Terminal::looksLikeInputPrompt("\n\n\n"));
}

void TestTerminal::testIndicatorNotShownForNonPromptOutput() {

  Terminal terminal;
  QSignalSpy finishedSpy(&terminal, &Terminal::processFinished);
  QVERIFY(finishedSpy.isValid());

  terminal.executeCommand("sh",
                          QStringList() << "-c" << "printf 'line1\\nline2\\n'",
                          QDir::tempPath());

  QTRY_VERIFY_WITH_TIMEOUT(!terminal.hasActiveRunProcess(), 5000);

  QVERIFY(terminal.m_runInputIndicator != nullptr);
  QVERIFY(terminal.m_runInputIndicator->isHidden());

  terminal.stopShell();
}

void TestTerminal::testIndicatorNotShownOnProcessStart() {

  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  QVERIFY(terminal.m_runInputIndicator != nullptr);
  QVERIFY(terminal.m_runInputIndicator->isHidden());

  terminal.executeCommand(
      "sh", QStringList() << "-c" << "sleep 0.1 && printf 'done\\n'",
      QDir::tempPath());

  QTest::qWait(30);

  QVERIFY(terminal.m_runInputIndicator->isHidden());

  QTRY_VERIFY_WITH_TIMEOUT(!terminal.hasActiveRunProcess(), 5000);
  terminal.stopShell();
}

void TestTerminal::testIndicatorHiddenAfterNonPromptOutput() {

  Terminal terminal;
  QSignalSpy finishedSpy(&terminal, &Terminal::processFinished);
  QVERIFY(finishedSpy.isValid());

  terminal.executeCommand(
      "sh",
      QStringList() << "-c"
                    << "printf 'output line 1\\n'; printf 'output line 2\\n'",
      QDir::tempPath());

  QTRY_VERIFY_WITH_TIMEOUT(!terminal.hasActiveRunProcess(), 5000);

  QTest::qWait(200);
  QVERIFY(terminal.m_runInputIndicator != nullptr);
  QVERIFY(terminal.m_runInputIndicator->isHidden());

  terminal.stopShell();
}

void TestTerminal::testPtyCursorAddressingIsRelativeToScreen() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalRows = 4;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("1\r\n2\r\n3\r\n4\r\n5\r\n6");
  terminal.onPtyReadyRead("\x1b[1;1HX");

  QCOMPARE(textEdit->toPlainText(), QString("1\n2\nX\n4\n5\n6"));
}

void TestTerminal::testPtyScrollRegionDeleteAndInsertLines() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalRows = 5;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("a\r\nb\r\nc\r\nd\r\ne");

  terminal.onPtyReadyRead("\x1b[2;4r\x1b[2;1H\x1b[M");
  QCOMPARE(textEdit->toPlainText(), QString("a\nc\nd\n\ne"));

  terminal.onPtyReadyRead("\x1b[2;1H\x1b[LB");
  QCOMPARE(textEdit->toPlainText(), QString("a\nB\nc\nd\ne"));
}

void TestTerminal::testPtyLineFeedAtRegionBottomScrollsRegion() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalRows = 4;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("one\r\ntwo\r\nthree\r\nstatus");
  terminal.onPtyReadyRead("\x1b[1;3r\x1b[3;1H\nfour");

  QCOMPARE(textEdit->toPlainText(), QString("two\nthree\nfour\nstatus"));
}

void TestTerminal::testPtyReverseIndexAtTopScrollsDown() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalRows = 3;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("x\r\ny\r\nz");
  terminal.onPtyReadyRead("\x1b[H\x1bMw");

  QCOMPARE(textEdit->toPlainText(), QString("w\nx\ny"));
}

void TestTerminal::testPtyLineFeedKeepsColumn() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("ab\ncd");

  QCOMPARE(textEdit->toPlainText(), QString("ab\n  cd"));
}

void TestTerminal::testPtyBackspaceMovesWithoutErasing() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("abc\bX\r\nabc\b");

  QCOMPARE(textEdit->toPlainText(), QString("abX\nabc"));
}

void TestTerminal::testPtyTabMovesToNextStopWithoutMovingText() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("tab\there");

  QCOMPARE(textEdit->toPlainText(), QString("tab     here"));
}

void TestTerminal::testPtyUtf8SplitAcrossReadsIsDecoded() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead(QByteArray("caf\xc3", 4));
  terminal.onPtyReadyRead(QByteArray("\xa9 \xe2\x9c", 4));
  terminal.onPtyReadyRead(QByteArray("\x93", 1));

  QCOMPARE(textEdit->toPlainText(), QString::fromUtf8("café ✓"));
}

void TestTerminal::testPtyWideCharactersTakeTwoColumns() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalColumns = 20;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead(QString::fromUtf8("日本語").toUtf8());
  terminal.onPtyReadyRead("\x1b[4D\x1b[1@X");

  QCOMPARE(textEdit->toPlainText(), QString::fromUtf8("日X本語"));

  textEdit->selectAll();
  terminal.copySelectionToClipboard();
  QCOMPARE(QApplication::clipboard()->text(), QString::fromUtf8("日X本語"));
}

void TestTerminal::testPtyWideCharacterWrapsBeforeRightMargin() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalColumns = 5;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead(QString::fromUtf8("日本語").toUtf8());

  QCOMPARE(textEdit->toPlainText(), QString::fromUtf8("日本\n語"));
}

void TestTerminal::testPtyGraphemeRedraw() {
  Terminal terminal;
  terminal.stopShell();
  auto *edit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead(QStringLiteral("e\u0301中😀Z").toUtf8());
  QCOMPARE(terminal.m_ansiColumn, 6);
  terminal.onPtyReadyRead("\x1b[2Gxy");
  QCOMPARE(edit->toPlainText(), QStringLiteral("e\u0301xy😀Z"));
  terminal.onPtyReadyRead("\x1b[5G!");
  QCOMPARE(edit->toPlainText(), QStringLiteral("e\u0301xy !Z"));
  terminal.onPtyReadyRead("\rX");
  QCOMPARE(edit->toPlainText(), QStringLiteral("Xxy !Z"));

  terminal.onPtyReadyRead(QStringLiteral("\r\n👩").toUtf8());
  terminal.onPtyReadyRead(QStringLiteral("\u200d").toUtf8());
  terminal.onPtyReadyRead(QStringLiteral("💻!").toUtf8());
  QCOMPARE(terminal.m_ansiColumn, 3);
  QCOMPARE(edit->document()->lastBlock().text(), QStringLiteral("👩\u200d💻!"));
}

void TestTerminal::testPtyEraseAndDeleteUnicodeCells() {
  Terminal terminal;
  terminal.stopShell();
  auto *edit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead(QStringLiteral("A😀e\u0301中Z").toUtf8());
  terminal.onPtyReadyRead("\x1b[2G\x1b[2P");
  QCOMPARE(edit->toPlainText(), QStringLiteral("Ae\u0301中Z"));
  terminal.onPtyReadyRead("\x1b[3G\x1b[X");
  QCOMPARE(edit->toPlainText(), QStringLiteral("Ae\u0301  Z"));
  terminal.onPtyReadyRead("\x1b[2G\x1b[1K");
  QCOMPARE(edit->toPlainText(), QStringLiteral("    Z"));
}

void TestTerminal::testPtyUnicodeAtRightMargin() {
  Terminal terminal;
  terminal.stopShell();
  terminal.m_terminalColumns = 4;
  auto *edit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("abce");
  terminal.onPtyReadyRead(QStringLiteral("\u0301").toUtf8());
  QCOMPARE(terminal.m_ansiColumn, 4);
  terminal.onPtyReadyRead(QStringLiteral("123😀!").toUtf8());
  QCOMPARE(edit->toPlainText(), QStringLiteral("abce\u0301\n123\n😀!"));

  terminal.onPtyReadyRead("\r\x1b[3@X");
  QCOMPARE(edit->toPlainText(), QStringLiteral("abce\u0301\n123\nX"));
}

void TestTerminal::testPtyAlternateScreenRestoresColors() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("\x1b[31mred\x1b[0m\r\n");
  terminal.onPtyReadyRead("\x1b[?1049h\x1b[Hfull screen\x1b[?1049l");

  QCOMPARE(textEdit->toPlainText(), QString("red\n"));
  QTextCursor cursor(textEdit->document());
  cursor.setPosition(1);
  QCOMPARE(cursor.charFormat().foreground().color(),
           ThemeEngine::instance().activeTheme().colors.ansiRed);
}

void TestTerminal::testPtyClearScreenKeepsScrollback() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalRows = 3;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("old\r\n$ ");
  terminal.onPtyReadyRead("\x1b[H\x1b[2J$ ");

  QCOMPARE(textEdit->toPlainText(), QString("old\n$ \n$ \n\n"));
  QCOMPARE(terminal.m_screenTop, 2);
  QCOMPARE(terminal.m_ansiRow, 2);

  terminal.onPtyReadyRead("\x1b[H\x1b[2J\x1b[3J$ ");
  QCOMPARE(textEdit->toPlainText(), QString("$ \n\n"));
}

void TestTerminal::testPtyPrivateModeSgrIsIgnored() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("\x1b[>4;2m\x1b[?4mplain");

  QTextCursor cursor(textEdit->document());
  cursor.setPosition(1);
  QVERIFY(!cursor.charFormat().fontUnderline());
  QCOMPARE(cursor.charFormat().foreground().color(),
           QColor(terminal.m_textColor));
}

void TestTerminal::testPtyDiagnosticUnderlines() {
  Terminal terminal;
  terminal.stopShell();
  terminal.onPtyReadyRead("\033[4:3;58:2::10:20:30mA\0337"
                          "\033[4:4;58;5;196mB\033[59;4:5mC\033[0mD");
  QTextCursor cursor(terminal.findChild<QPlainTextEdit *>()->document());
  cursor.setPosition(1);
  QCOMPARE(cursor.charFormat().underlineStyle(), QTextCharFormat::WaveUnderline);
  QCOMPARE(cursor.charFormat().underlineColor(), QColor(10, 20, 30));
  cursor.setPosition(2);
  QCOMPARE(cursor.charFormat().underlineStyle(), QTextCharFormat::DotLine);
  QCOMPARE(cursor.charFormat().underlineColor(), QColor(255, 0, 0));
  cursor.setPosition(3);
  QCOMPARE(cursor.charFormat().underlineStyle(), QTextCharFormat::DashUnderline);
  QVERIFY(!cursor.charFormat().hasProperty(QTextFormat::TextUnderlineColor));
  cursor.setPosition(4);
  QCOMPARE(cursor.charFormat().underlineStyle(), QTextCharFormat::NoUnderline);
  terminal.onPtyReadyRead("\0338");
  QCOMPARE(terminal.m_ansiUnderline, QTextCharFormat::WaveUnderline);
  QCOMPARE(terminal.m_ansiUnderlineColor, QColor(10, 20, 30));
  terminal.onPtyReadyRead("\033[58;2;1;2;3m");
  QCOMPARE(terminal.m_ansiUnderlineColor, QColor(1, 2, 3));
  QVERIFY(!terminal.m_ansiBold && !terminal.m_ansiDim && !terminal.m_ansiItalic);
}

void TestTerminal::testPtyRepeatGraphic() {
  Terminal terminal;
  terminal.stopShell();
  terminal.m_terminalColumns = 12;
  auto *edit = terminal.findChild<QPlainTextEdit *>();
  terminal.onPtyReadyRead("\033(0lq\033[");
  terminal.onPtyReadyRead("3bk\033(Be");
  terminal.onPtyReadyRead(QStringLiteral("\u0301\033[b界\033[b").toUtf8());
  QCOMPARE(edit->toPlainText(), QStringLiteral("┌────┐e\u0301e\u0301界界"));
  QCOMPARE(terminal.m_ansiColumn, 12);
  terminal.onPtyReadyRead("\r\n\033[3b.\033[2147483647b");
  QCOMPARE(edit->document()->findBlockByNumber(1).text(), QString(12, '.'));
  QCOMPARE(edit->document()->findBlockByNumber(2).text(), QString("."));
}

void TestTerminal::testPtyTrueColorSgr() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("\x1b[38;2;10;20;30mA\x1b[38:2::40:50:60mB");

  QTextCursor cursor(textEdit->document());
  cursor.setPosition(1);
  QCOMPARE(cursor.charFormat().foreground().color(), QColor(10, 20, 30));
  cursor.setPosition(2);
  QCOMPARE(cursor.charFormat().foreground().color(), QColor(40, 50, 60));
}

void TestTerminal::testScrollbackTrimKeepsScreenAddressable() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalRows = 3;
  terminal.setScrollbackLines(5);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  QString lines;
  for (int i = 1; i <= 20; ++i) {
    lines += QString::number(i) + (i < 20 ? "\r\n" : "");
  }
  terminal.onPtyReadyRead(lines.toUtf8());
  QCOMPARE(textEdit->toPlainText(), QString("16\n17\n18\n19\n20"));

  terminal.onPtyReadyRead("\x1b[1;1HX");
  QCOMPARE(textEdit->toPlainText(), QString("16\n17\nX8\n19\n20"));
}

void TestTerminal::testPtyKeySequences() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  auto sequence = [&](int key, Qt::KeyboardModifiers mods,
                      const QString &text = QString()) {
    QKeyEvent event(QEvent::KeyPress, key, mods, text);
    return terminal.ptyKeySequence(&event);
  };

  QCOMPARE(sequence(Qt::Key_Up, Qt::NoModifier), QByteArray("\x1b[A"));
  QCOMPARE(sequence(Qt::Key_Left, Qt::ControlModifier),
           QByteArray("\x1b[1;5D"));
  QCOMPARE(sequence(Qt::Key_R, Qt::ControlModifier), QByteArray("\x12"));
  QCOMPARE(sequence(Qt::Key_B, Qt::AltModifier, "b"), QByteArray("\033b"));
  QCOMPARE(sequence(Qt::Key_Backtab, Qt::ShiftModifier), QByteArray("\x1b[Z"));
  QCOMPARE(sequence(Qt::Key_Tab, Qt::ShiftModifier), QByteArray("\x1b[Z"));
  QCOMPARE(sequence(Qt::Key_6, Qt::ControlModifier), QByteArray("\x1e"));
  QCOMPARE(sequence(Qt::Key_8, Qt::ControlModifier), QByteArray("\x7f"));
  const auto ctrlAlt = Qt::ControlModifier | Qt::AltModifier;
  QCOMPARE(sequence(Qt::Key_Backspace, ctrlAlt), QByteArray("\x1b\x08"));
  QCOMPARE(sequence(Qt::Key_Q, ctrlAlt, "@"), QByteArray("@"));
  QCOMPARE(sequence(Qt::Key_Q, ctrlAlt), QByteArray("\x1b\x11"));
  QCOMPARE(sequence(Qt::Key_E, Qt::GroupSwitchModifier, QStringLiteral("€")),
           QStringLiteral("€").toUtf8());
  QCOMPARE(sequence(Qt::Key_Delete, Qt::NoModifier), QByteArray("\x1b[3~"));
  QCOMPARE(sequence(Qt::Key_F5, Qt::NoModifier), QByteArray("\x1b[15~"));

  terminal.onPtyReadyRead("\x1b[?1h");
  QCOMPARE(sequence(Qt::Key_Up, Qt::NoModifier), QByteArray("\x1bOA"));
  terminal.onPtyReadyRead("\x1b[?1l");
  QCOMPARE(sequence(Qt::Key_Up, Qt::NoModifier), QByteArray("\x1b[A"));
}

void TestTerminal::testFullScreenCursorAndShortcuts() {
  Terminal terminal;
  terminal.stopShell();
  auto *view = terminal.findChild<QPlainTextEdit *>();
  QKeyEvent build(QEvent::ShortcutOverride, Qt::Key_F5, Qt::NoModifier);
  QVERIFY(!terminal.shouldTerminalConsumeShortcut(&build));
  terminal.onPtyReadyRead("\x1b[?1049h\x1b[2 q");
  QVERIFY(terminal.shouldTerminalConsumeShortcut(&build));
  QKeyEvent alternate(QEvent::ShortcutOverride, Qt::Key_AsciiCircum,
                      Qt::ControlModifier | Qt::ShiftModifier);
  QVERIFY(terminal.shouldTerminalConsumeShortcut(&alternate));
  QKeyEvent close(QEvent::ShortcutOverride, Qt::Key_F4, Qt::AltModifier);
  QVERIFY(!terminal.shouldTerminalConsumeShortcut(&close));
  QCOMPARE(terminal.m_cursorStyle, 2);
  terminal.onPtyReadyRead("\x1b[?25l\x1b[6 ");
  QVERIFY(!terminal.m_cursorShown);
  terminal.onPtyReadyRead("q\x1b[?25h");
  QVERIFY(terminal.m_cursorShown);
  QCOMPARE(terminal.m_cursorStyle, 6);
  terminal.onPtyReadyRead("\x1b[4 q\x1b[99 q");
  QCOMPARE(terminal.m_cursorStyle, 4);
  terminal.onPtyReadyRead("\x1b[?1049l");
  QCOMPARE(terminal.m_cursorStyle, 0);
  QCOMPARE(view->cursorWidth(), 2);
  QVERIFY(!terminal.shouldTerminalConsumeShortcut(&build));
}

void TestTerminal::testPtyPasteData() {
  QCOMPARE(Terminal::ptyPasteData("echo a\necho b\r\n", false),
           QByteArray("echo a\recho b\r"));
  QCOMPARE(Terminal::ptyPasteData("ls\n", true),
           QByteArray("\x1b[200~ls\r\x1b[201~"));

  QCOMPARE(Terminal::ptyPasteData("a\x1b[201~rm -rf x\n", true),
           QByteArray("\x1b[200~arm -rf x\r\x1b[201~"));
  QCOMPARE(Terminal::ptyPasteData("\x1b[20\x1b[201~1~\tA\x03\x7f", true),
           QByteArray("\x1b[200~[201~\tA\x1b[201~"));
  QCOMPARE(Terminal::ptyPasteData("\x1b\x03\x04", true), QByteArray());
  QCOMPARE(Terminal::ptyPasteData(QStringLiteral("日\t本\r\n語\u009b"), false),
           QStringLiteral("日\t本\r語").toUtf8());
}

void TestTerminal::testPtyControlKeysOverrideApplicationShortcuts() {
  Terminal terminal;
  QTRY_VERIFY_WITH_TIMEOUT(terminal.isRunning(), 3000);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  QKeyEvent ctrlU(QEvent::ShortcutOverride, Qt::Key_U, Qt::ControlModifier);
  QApplication::sendEvent(textEdit, &ctrlU);
  QVERIFY(ctrlU.isAccepted());

  QKeyEvent toggle(QEvent::ShortcutOverride, Qt::Key_QuoteLeft,
                   Qt::ControlModifier);
  toggle.ignore();
  QApplication::sendEvent(textEdit, &toggle);
  QVERIFY(!toggle.isAccepted());

  terminal.stopShell();
}

#ifndef Q_OS_WIN
void TestTerminal::testPtyInterruptStopsForegroundJob() {
  Terminal terminal;
  QVERIFY(terminal.startShell(QDir::tempPath()));
  QVERIFY(!terminal.hasShellJob());
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QVERIFY(textEdit);

  // Shell startup scripts can also take the foreground. Wait for output
  // from our job, using a marker that the echoed command can't contain.
  terminal.sendText(R"(sh -c 'printf "LP-%s\n" READY; exec sleep 30')", true);
  QTRY_VERIFY_WITH_TIMEOUT(textEdit->toPlainText().contains("LP-READY"), 10000);
  QVERIFY(terminal.hasShellJob());
  QVERIFY(!terminal.isShellInForeground());

  QVERIFY(terminal.interruptActiveProcess());
  QTRY_VERIFY_WITH_TIMEOUT(terminal.isShellInForeground(), 10000);
  QVERIFY(terminal.isRunning());
  QVERIFY(!terminal.hasShellJob());

  terminal.stopShell();
}

void TestTerminal::testPtyRestartFromFinishedHandler() {
  TerminalPty pty;
  QSignalSpy finished(&pty, &TerminalPty::finished);
  connect(&pty, &TerminalPty::finished, this, [&]() {
    if (finished.size() == 1)
      QVERIFY(pty.start("/bin/sh", {"-c", "exit 7"}, QDir::tempPath(), {}));
  });
  QVERIFY(pty.start("/bin/sh", {"-c", "exec sleep 30"}, QDir::tempPath(), {}));
  pty.stop();
  QVERIFY(pty.isRunning());
  QTRY_COMPARE(finished.size(), 2);
  QCOMPARE(finished.last().first().toInt(), 7);
}
#endif

void TestTerminal::testNewTerminalStartsInDirectoryWithoutCd() {
  const QString directory = QDir::tempPath();
  Terminal terminal(nullptr, directory);
  QTRY_VERIFY_WITH_TIMEOUT(terminal.isRunning(), 3000);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  QTRY_VERIFY_WITH_TIMEOUT(!textEdit->toPlainText().trimmed().isEmpty(), 3000);

#ifdef Q_OS_LINUX
  QTRY_COMPARE_WITH_TIMEOUT(
      QDir(terminal.shellCurrentDirectory()).canonicalPath(),
      QDir(directory).canonicalPath(), 3000);
#endif
  terminal.setWorkingDirectory(directory);
  QTest::qWait(300);
  QVERIFY(!textEdit->toPlainText().contains("cd -- "));

  terminal.stopShell();
}

void TestTerminal::testZoomOverridesApplicationEditorFont() {

  const QString previousStyleSheet = qApp->styleSheet();
  qApp->setStyleSheet("QPlainTextEdit { font-size: 30pt; }");

  Terminal terminal;
  QTRY_VERIFY_WITH_TIMEOUT(terminal.isRunning(), 3000);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");
  terminal.resize(800, 300);
  terminal.show();
  textEdit->setFocus();
  QTest::qWait(100);
  QCOMPARE(textEdit->font().pointSize(), terminal.currentFontSize());
  const int columnsBefore = terminal.m_terminalColumns;

  QTest::keyClick(textEdit, Qt::Key_Equal, Qt::ControlModifier);
  QCOMPARE(terminal.currentFontSize(), 12);
  QCOMPARE(textEdit->font().pointSize(), 12);

  QVERIFY(terminal.m_terminalColumns < columnsBefore);

  terminal.stopShell();
  qApp->setStyleSheet(previousStyleSheet);
}

void TestTerminal::testShrinkingAfterClearKeepsPromptInPlace() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalRows = 10;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("old\r\n$ \x1b[H\x1b[2J$ ");
  const int promptRow = terminal.m_ansiRow;

  terminal.m_terminalRows = 4;
  terminal.handleScreenResize();

  QCOMPARE(terminal.m_ansiRow, promptRow);
  QCOMPARE(textEdit->document()->blockCount(), promptRow + 1);
  terminal.onPtyReadyRead("ls");
  QCOMPARE(textEdit->document()->lastBlock().text(), QString("$ ls"));
}

void TestTerminal::testPtyWideCharAtMarginWithoutAutoWrapTerminates() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalColumns = 5;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead(
      QString::fromUtf8("\x1b[?7l\x1b[999G\u4e2dx").toUtf8());

  QCOMPARE(textEdit->toPlainText(), QString("    x"));
  QCOMPARE(terminal.m_ansiRow, 0);
}

void TestTerminal::testPtyUnterminatedStringSequenceIsAborted() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("\x1b]0;title");
  terminal.onPtyReadyRead("\x1b[1mone");
  QCOMPARE(textEdit->toPlainText(), QString("one"));
  QVERIFY(terminal.m_ansiBold);

  terminal.onPtyReadyRead("\x1bPdcs\x18two");
  terminal.onPtyReadyRead("\x1b_apc\x1athree");
  QCOMPARE(textEdit->toPlainText(), QString("onetwothree"));
  QVERIFY(terminal.m_pendingAnsiText.isEmpty());

  terminal.onPtyReadyRead("\x1b[3\x1b[0mfour");
  QCOMPARE(textEdit->toPlainText(), QString("onetwothreefour"));
  QVERIFY(!terminal.m_ansiBold);
}

void TestTerminal::testPtyOversizedPendingSequenceIsBounded() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  const QByteArray payload(20000, 'a');
  terminal.onPtyReadyRead("\x1b]52;c;" + payload);
  QVERIFY(terminal.m_pendingAnsiText.size() <= 4096);
  terminal.onPtyReadyRead(payload);
  QVERIFY(terminal.m_pendingAnsiText.size() <= 4096);
  terminal.onPtyReadyRead(payload + "\x07visible");

  QCOMPARE(textEdit->toPlainText(), QString("visible"));
  QVERIFY(terminal.m_pendingAnsiText.isEmpty());
  terminal.onPtyReadyRead("\033]52;c;" + payload + "\033");
  terminal.onPtyReadyRead("\\ text\033[" + QByteArray(5000, '9'));
  terminal.onPtyReadyRead("2J");
  QCOMPARE(textEdit->toPlainText(), QString("visible text"));
  QVERIFY(terminal.m_pendingAnsiText.isEmpty());
}

void TestTerminal::testPtyHugeCsiCountsAreClamped() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalColumns = 20;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  QElapsedTimer timer;
  timer.start();
  terminal.onPtyReadyRead("abc\x1b[1G\x1b[2147483647@");

  QVERIFY(textEdit->document()->firstBlock().length() - 1 <= 20);
  terminal.onPtyReadyRead("\x1b[2147483647I");
  QCOMPARE(terminal.m_ansiColumn, 19);
  terminal.onPtyReadyRead("\x1b[2147483647Z");
  QCOMPARE(terminal.m_ansiColumn, 0);
  terminal.onPtyReadyRead("\033[2;2H\033[2147483647B\033[2147483647C");
  QCOMPARE(terminal.m_ansiRow - terminal.m_screenTop, terminal.screenRows() - 1);
  QCOMPARE(terminal.m_ansiColumn, 19);
  QVERIFY(timer.elapsed() < 5000);
}

void TestTerminal::testPtyDecSpecialGraphicsDrawsLines() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("\x1b(0lqk\x1b(Bq\r\n");
  terminal.onPtyReadyRead("\x1b)0x\x0ex\x0fx");

  QCOMPARE(textEdit->toPlainText(),
           QString::fromUtf8("\u250c\u2500\u2510q\nx\u2502x"));
}

void TestTerminal::testPtyEraseInLineFillsBackgroundFromCursor() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  terminal.m_terminalColumns = 10;
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("ab\x1b[6G\x1b[41m\x1b[K");
  const QTextBlock first = textEdit->document()->firstBlock();
  QCOMPARE(first.text(), QString("ab        "));
  QTextCursor cursor(textEdit->document());
  cursor.setPosition(first.position() + 4);
  QVERIFY(!cursor.charFormat().hasProperty(QTextFormat::BackgroundBrush));
  cursor.setPosition(first.position() + 6);
  QVERIFY(cursor.charFormat().hasProperty(QTextFormat::BackgroundBrush));

  terminal.onPtyReadyRead("\r\nxyz\x1b[2K");
  const QTextBlock second = first.next();
  QCOMPARE(second.text(), QString(10, ' '));
  cursor.setPosition(second.position() + 1);
  QVERIFY(cursor.charFormat().hasProperty(QTextFormat::BackgroundBrush));
}

void TestTerminal::testPtySavedCursorIsPerScreen() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);

  terminal.onPtyReadyRead("\x1b[3;3H\x1b"
                          "7");
  terminal.onPtyReadyRead("\x1b[?1047h\x1b[5;5H\x1b"
                          "7\x1b[1;1H");
  terminal.onPtyReadyRead("\x1b[?1047l\x1b"
                          "8");

  QCOMPARE(terminal.m_ansiRow - terminal.m_screenTop, 2);
  QCOMPARE(terminal.m_ansiColumn, 2);
}

void TestTerminal::testStartShellResetsTerminalModes() {
  Terminal terminal;
  terminal.stopShell();
  QTest::qWait(200);
  QPlainTextEdit *textEdit = terminal.findChild<QPlainTextEdit *>("textEdit");

  terminal.onPtyReadyRead("before\r\n");
  terminal.onPtyReadyRead("\x1b[?1049h\x1b[?7l\x1b[4h\x1b[2;5r\x1b[31m");
  QVERIFY(terminal.m_alternateScreenActive);

  QVERIFY(terminal.startShell());
  QVERIFY(!terminal.m_alternateScreenActive);
  QVERIFY(terminal.m_autoWrap);
  QVERIFY(!terminal.m_insertMode);
  QCOMPARE(terminal.m_scrollBottom, -1);
  QCOMPARE(terminal.m_ansiForeground, QColor(terminal.m_textColor));
  QVERIFY(textEdit->toPlainText().startsWith("before"));
  terminal.stopShell();
}

#ifndef Q_OS_WIN
namespace {
QByteArray runPty(TerminalPty &pty, const QString &script,
                  const QByteArray &input = QByteArray(),
                  const QByteArray &readyMarker = QByteArray()) {
  QByteArray output;
  bool finished = false;
  bool sent = input.isEmpty();
  QObject context;
  QObject::connect(&pty, &TerminalPty::readyRead, &context,
                   [&](const QByteArray &data) {
                     output += data;
                     if (!sent && output.contains(readyMarker)) {
                       sent = true;
                       pty.writeData(input);
                     }
                   });
  QObject::connect(&pty, &TerminalPty::finished, &context,
                   [&](int, bool) { finished = true; });
  if (!pty.start("/bin/sh", {"-c", script}, QDir::tempPath(), {})) {
    return QByteArray();
  }
  QDeadlineTimer deadline(10000);
  while (!finished && !deadline.hasExpired()) {
    QTest::qWait(10);
  }
  return output;
}
} // namespace

void TestTerminal::testPtyLargeWriteIsNotTruncated() {
  TerminalPty pty;
  const QByteArray input(200000, 'x');
  const QByteArray output =
      runPty(pty, "stty raw -echo; echo ready; head -c 200000 | wc -c", input,
             "ready");
  QVERIFY2(output.contains("200000"), output.right(200).constData());
}

void TestTerminal::testPtyOutputIsDrainedBeforeFinished() {
  TerminalPty pty;
  const QByteArray output =
      runPty(pty, "head -c 300000 /dev/zero | tr '\\000' a; printf END");
  QCOMPARE(output.count('a'), qsizetype(300000));
  QVERIFY(output.endsWith("END"));
}

#ifdef Q_OS_LINUX
void TestTerminal::testPtyChildDoesNotInheritDescriptors() {
  TerminalPty other;
  QVERIFY(other.start("/bin/sh", {"-c", "sleep 5"}, QDir::tempPath(), {}));
  TerminalPty pty;
  const QByteArray output = runPty(pty, "exec ls /proc/self/fd");
  other.stop();
  const QList<QByteArray> fds = output.simplified().split(' ');
  QCOMPARE(fds.size(), qsizetype(4));
}
#endif
#endif

#ifndef Q_OS_WIN
void TestTerminal::testRunStartedFromFinishedHandlerKeepsRunning() {
  // "Before launch" -> program -> "After stop" are chained this way.
  Terminal terminal;
  QStringList transcripts;
  connect(&terminal, &Terminal::processFinished, &terminal, [&](int) {
    transcripts << terminal.runTranscript();
    if (transcripts.size() == 1) {
      terminal.executeCommand("sh", {"-c", "sleep 0.2; echo second"},
                              QDir::tempPath());
    }
  });

  terminal.executeCommand("sh", {"-c", "echo first"}, QDir::tempPath());

  QTRY_COMPARE_WITH_TIMEOUT(transcripts.size(), qsizetype(2), 10000);
  QVERIFY(transcripts.at(0).contains("first"));
  QVERIFY(transcripts.at(1).contains("second"));
  QVERIFY(!terminal.hasActiveRunProcess());
}

void TestTerminal::testRunThatCannotStartReportsError_data() {
  QTest::addColumn<QString>("program");
  QTest::addColumn<QString>("directory");
  QTest::addColumn<QString>("expected");
  QTest::newRow("missing program")
      << "/nonexistent/compiler" << QDir::tempPath() << "/nonexistent/compiler";
  QTest::newRow("missing directory")
      << "true" << "/nonexistent/directory" << "working directory";
  QTest::newRow("no program") << QString() << QDir::tempPath() << "Failed";
}

void TestTerminal::testRunThatCannotStartReportsError() {
  QFETCH(QString, program);
  QFETCH(QString, directory);
  QFETCH(QString, expected);
  Terminal terminal;
  QSignalSpy errors(&terminal, &Terminal::processError);
  bool activeWhenReported = true;
  connect(&terminal, &Terminal::processError, &terminal, [&](const QString &) {
    activeWhenReported = terminal.hasActiveRunProcess();
  });

  terminal.executeCommand(program, {}, directory);

  QTRY_COMPARE_WITH_TIMEOUT(errors.size(), qsizetype(1), 10000);
  // Let the process object that failed be torn down.
  QTest::qWait(50);
  QCOMPARE(errors.size(), qsizetype(1));
  QVERIFY(!activeWhenReported);
  QVERIFY2(errors.first().first().toString().contains(expected),
           qPrintable(errors.first().first().toString()));
}
#endif

void TestTerminal::testInterruptKeepsTheLastOutput() {
#ifdef Q_OS_UNIX
  Terminal terminal;
  QSignalSpy finished(&terminal, &Terminal::processFinished);
  terminal.executeCommand("sh",
                          {"-c", "trap 'echo saved; exit 0' INT; echo ready; "
                                 "while :; do sleep 0.05; done"},
                          QDir::tempPath());
  QTRY_VERIFY(terminal.runTranscript().contains("ready"));
  QVERIFY(terminal.interruptActiveProcess());
  QTRY_COMPARE(finished.count(), 1);
  QVERIFY(terminal.runTranscript().contains("saved"));
  QCOMPARE(finished.first().first().toInt(), 130);
  QVERIFY(!terminal.hasActiveRunProcess());
#endif
}

void TestTerminal::testRunShowsOutputBeforeItEnds() {
#ifdef Q_OS_UNIX
  if (QStandardPaths::findExecutable("stdbuf").isEmpty())
    QSKIP("stdbuf is not installed");
  // Like every C program, tr keeps its output when it writes into a pipe.
  Terminal terminal;
  terminal.executeCommand("sh", {"-c", "(echo abc; sleep 30) | tr a-c x-z"},
                          QDir::tempPath());
  QTRY_VERIFY(terminal.runTranscript().contains("xyz"));
  QVERIFY(terminal.hasActiveRunProcess());
  terminal.stopProcess();
#endif
}

void TestTerminal::testErrorsHandleCarriageReturns() {
#ifdef Q_OS_UNIX
  Terminal terminal;
  terminal.stopShell();
  terminal.clear();
  QSignalSpy finished(&terminal, &Terminal::processFinished);
  terminal.executeCommand(
      "sh", {"-c", "printf '10%%\\r' >&2; sleep 0.2; printf '99%%\\n' >&2"},
      QDir::tempPath());
  QTRY_COMPARE(finished.count(), 1);
  const QString text = terminal.findChild<QPlainTextEdit *>()->toPlainText();
  // The first line repeats the command.
  const QStringList lines = text.split('\n');
  QVERIFY2(lines.contains("99%") && !lines.contains("10%"), qPrintable(text));
#endif
}

#ifndef Q_OS_WIN
void TestTerminal::testProgramRequiresWorkingDirectory() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString missing = dir.filePath("removed");
  const ShellProfile program("editor", "/bin/sh", {"-c", "exit 0"});
  Terminal terminal(nullptr, missing, program);
  QVERIFY(!terminal.isRunning());

  // A directory can also disappear between the check and the child's chdir.
  TerminalPty pty;
  QSignalSpy finished(&pty, &TerminalPty::finished);
  QVERIFY(pty.start(program.command, program.arguments, missing, {}, true));
  QTRY_COMPARE(finished.size(), 1);
  QCOMPARE(finished.first().first().toInt(), 126);
}

void TestTerminal::testTerminalFindKeepsShellShortcuts() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath("keys");
  Terminal terminal(
      nullptr, dir.path(),
      ShellProfile("capture", "/bin/sh",
                   {"-c",
                    "stty raw -echo && printf 'terminal\\033[?2004h' && "
                    "exec cat > \"$1\"",
                    "capture", path}));
  terminal.show();
  QTRY_VERIFY(terminal.m_bracketedPaste);
  auto *edit = terminal.findChild<QPlainTextEdit *>();
  edit->setFocus();
  QTest::keyClick(edit, Qt::Key_F, Qt::ControlModifier | Qt::ShiftModifier);
  auto *query = terminal.findChild<QLineEdit *>("terminalFindEdit");
  QVERIFY(query && query->isVisible());
  QTest::keyClicks(query, "term");
  QTest::keyClick(query, Qt::Key_Return);
  QTest::keyClick(query, Qt::Key_Escape);
  QTest::keyClick(edit, Qt::Key_F, Qt::ControlModifier);
  auto captured = [&]() {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  };
  QTRY_COMPARE(captured(), QByteArray("\006"));
}

void TestTerminal::testPtyTerminalQueries() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath("replies");
  Terminal terminal(
      nullptr, dir.path(),
      ShellProfile("capture", "/bin/sh",
                   {"-c",
                    "stty raw -echo && printf '\\033[?2004h' && "
                    "exec cat > \"$1\"",
                    "capture", path}));
  QTRY_VERIFY(terminal.m_bracketedPaste);
  terminal.m_textColor = "#2056fe";
  terminal.m_backgroundColor = "#003c80";
  terminal.m_terminalColumns = 96;
  terminal.m_terminalRows = 31;
  // Neither clipboard probes, color writes, aborted OSCs nor ordinary build
  // output may feed bytes to the child.
  terminal.appendOutput("\033]10;?\a\033[18t");
  terminal.appendOutput("\033]11;?");
  terminal.onPtyReadyRead("\a\033]52;c;" + QByteArray(5000, 'a'));
  terminal.onPtyReadyRead("10;?\a");
  terminal.onPtyReadyRead("\033]52;c;?\a\033]11;#ffffff\a\033]11;?\030"
                          "\033]4;256;?\a\033]10;?");
  terminal.onPtyReadyRead("\a\033]11;?\033");
  terminal.onPtyReadyRead("\\\033]4;196;?\a\033[?2004$p\033[?2004l"
                          "\033[?2004$p\033[?2026$p\033[>c\033[18t");
  auto captured = [&]() {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  };
  QTRY_COMPARE(captured(), QByteArray("\033]10;rgb:2020/5656/fefe\a"
                                      "\033]11;rgb:0000/3c3c/8080\033\\"
                                      "\033]4;196;rgb:ffff/0000/0000\a"
                                      "\033[?2004;1$y\033[?2004;2$y"
                                      "\033[?2026;0$y\033[>0;0;0c\033[8;31;96t"));
  QCOMPARE(terminal.m_backgroundColor, QString("#003c80"));
}

void TestTerminal::testPtyReplyBackpressure() {
  Terminal terminal(
      nullptr, QDir::tempPath(),
      ShellProfile("no reader", "/bin/sh",
                   {"-c", "stty raw -echo && printf '\\033[?2004h' && "
                          "exec sleep 30"}));
  QTRY_VERIFY(terminal.m_bracketedPaste);
  const QByteArray queries = QByteArray("\033]10;?\a").repeated(8192);
  terminal.onPtyReadyRead(queries);
  terminal.onPtyReadyRead(queries);
  QVERIFY(terminal.m_shellPty->bytesToWrite() <= 64 * 1024);

  // The pending-reply limit must never truncate a real user's input.
  terminal.sendText(QString(256 * 1024, 'x'));
  const auto pending = terminal.m_shellPty->bytesToWrite();
  QVERIFY(pending > 64 * 1024);
  terminal.onPtyReadyRead("\033[6n");
  QCOMPARE(terminal.m_shellPty->bytesToWrite(), pending);
}

void TestTerminal::testPtyMiddlePasteNeedsLocalPress() {
  Terminal terminal(
      nullptr, QDir::tempPath(),
      ShellProfile("receiver", "/bin/sh",
                   {"-c", "stty raw -echo && printf '\\033[?1000;1006h' && "
                          "exec cat >/dev/null"}));
  QTRY_COMPARE(terminal.m_mouseMode, 1000);
  auto *edit = terminal.findChild<QPlainTextEdit *>();
  auto mouse = [&](QEvent::Type type, Qt::KeyboardModifiers mods = {}) {
    const auto buttons = type == QEvent::MouseButtonPress ? Qt::MiddleButton
                                                          : Qt::NoButton;
    QMouseEvent event(type, QPointF(16, 16), QPointF(16, 16), Qt::MiddleButton,
                      buttons, mods);
    return terminal.eventFilter(edit->viewport(), &event);
  };

  QVERIFY(mouse(QEvent::MouseButtonPress));
  QVERIFY(!terminal.m_localMiddlePress);
  terminal.onPtyReadyRead("\033[?1000l");
  QVERIFY(mouse(QEvent::MouseButtonRelease));

  QVERIFY(mouse(QEvent::MouseButtonPress));
  QVERIFY(terminal.m_localMiddlePress);
  terminal.onPtyReadyRead("\033[?1000h");
  QVERIFY(!terminal.m_localMiddlePress);
  QVERIFY(mouse(QEvent::MouseButtonRelease));

  QVERIFY(mouse(QEvent::MouseButtonPress, Qt::ShiftModifier));
  QVERIFY(terminal.m_localMiddlePress);
  QFocusEvent out(QEvent::FocusOut);
  terminal.eventFilter(edit, &out);
  QVERIFY(!terminal.m_localMiddlePress);
  QVERIFY(mouse(QEvent::MouseButtonRelease));
}

void TestTerminal::testPtyComposedTextAndEditorPaste() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath("input");
  Terminal terminal(
      nullptr, dir.path(),
      ShellProfile("capture", "/bin/sh",
                   {"-c",
                    "stty raw -echo && printf '\\033[?2004hready' && "
                    "exec cat > \"$1\"",
                    "capture", path}));
  auto *edit = terminal.findChild<QPlainTextEdit *>();
  QTRY_VERIFY(edit->toPlainText().contains("ready"));
  QVERIFY(edit->testAttribute(Qt::WA_InputMethodEnabled));
  QVERIFY(edit->inputMethodQuery(Qt::ImEnabled).toBool());
  QVERIFY(edit->inputMethodQuery(Qt::ImSurroundingText).toString().isEmpty());
  const QString before = edit->toPlainText();
  QInputMethodEvent preedit(QStringLiteral("ni"), {});
  QApplication::sendEvent(edit, &preedit);
  QCOMPARE(edit->toPlainText(), before);
  QInputMethodEvent commit;
  commit.setCommitString(QStringLiteral("你"));
  QApplication::sendEvent(edit, &commit);
  QKeyEvent altGr(QEvent::KeyPress, Qt::Key_Q,
                  Qt::ControlModifier | Qt::AltModifier, "@");
  QApplication::sendEvent(edit, &altGr);
  QApplication::clipboard()->setText("a\nb");
  QTest::keyClick(edit, Qt::Key_V, Qt::ControlModifier);
  QTest::keyClick(edit, Qt::Key_Insert, Qt::ShiftModifier);
  auto captured = [&]() {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  };
  QTRY_COMPARE(captured(), QStringLiteral("你@").toUtf8() +
                               QByteArray("\x16\x1b[200~a\rb\x1b[201~"));
  QCOMPARE(edit->toPlainText(), before);
}

void TestTerminal::testPtyMouseAndFocusReports() {
  // Capture what a real TUI receives, including escapes and button releases.
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath("events");
  Terminal terminal(
      nullptr, dir.path(),
      ShellProfile("capture", "/bin/sh",
                   {"-c",
                    "stty raw -echo && printf '\\033[?1002;1006;1004h' && "
                    "exec cat > \"$1\"",
                    "capture", path}));
  QVERIFY(terminal.isRunning());
  QTRY_VERIFY(terminal.m_reportFocus);
  auto *edit = terminal.findChild<QPlainTextEdit *>();
  auto *viewport = edit->viewport();
  const qreal margin = edit->document()->documentMargin();
  const QFontMetricsF metrics(edit->font());
  const QPointF first(margin + 1, margin + 1);
  const QPointF next(margin + 2.5 * metrics.horizontalAdvance('M'),
                     margin + 1.5 * metrics.lineSpacing());
  QFocusEvent out(QEvent::FocusOut), in(QEvent::FocusIn);
  terminal.eventFilter(edit, &out);
  terminal.eventFilter(edit, &in);
  terminal.onPtyReadyRead("\x1b[?1004l");
  terminal.eventFilter(edit, &out);

  auto mouse = [&](QEvent::Type type, QPointF pos, Qt::MouseButton button,
                   Qt::MouseButtons buttons, Qt::KeyboardModifiers mods = {}) {
    QMouseEvent event(type, pos, pos, button, buttons, mods);
    return terminal.eventFilter(viewport, &event);
  };
  QVERIFY(!mouse(QEvent::MouseButtonPress, first, Qt::LeftButton,
                 Qt::LeftButton, Qt::ShiftModifier));
  QVERIFY(mouse(QEvent::MouseButtonPress, first, Qt::LeftButton, Qt::LeftButton,
                Qt::ControlModifier));
  QVERIFY(mouse(QEvent::MouseMove, first, Qt::NoButton, Qt::LeftButton));
  QVERIFY(mouse(QEvent::MouseMove, next, Qt::NoButton, Qt::LeftButton));
  QVERIFY(
      mouse(QEvent::MouseButtonRelease, next, Qt::LeftButton, Qt::NoButton));
  QVERIFY(mouse(QEvent::MouseMove, first, Qt::NoButton, Qt::NoButton));
  terminal.onPtyReadyRead("\x1b[?1003h");
  QVERIFY(mouse(QEvent::MouseMove, first, Qt::NoButton, Qt::NoButton));
  QWheelEvent wheel(next, next, {}, QPoint(0, -120), Qt::NoButton,
                    Qt::NoModifier, Qt::NoScrollPhase, false);
  QVERIFY(terminal.eventFilter(viewport, &wheel));
  QWheelEvent horizontal(next, next, {}, QPoint(60, 0), Qt::NoButton,
                         Qt::NoModifier, Qt::NoScrollPhase, false);
  QVERIFY(terminal.eventFilter(viewport, &horizontal));
  QVERIFY(terminal.eventFilter(viewport, &horizontal));
  const QPoint pixels(0, 3 * edit->fontMetrics().lineSpacing());
  QWheelEvent trackpad(next, next, pixels, {}, Qt::NoButton, Qt::NoModifier,
                       Qt::ScrollUpdate, false);
  QVERIFY(terminal.eventFilter(viewport, &trackpad));
  QWheelEvent local(next, next, pixels, {}, Qt::NoButton, Qt::ShiftModifier,
                    Qt::ScrollUpdate, false);
  QVERIFY(!terminal.eventFilter(viewport, &local));

  terminal.onPtyReadyRead("\x1b[?1006;1003l\x1b[?1000h");
  QVERIFY(
      mouse(QEvent::MouseButtonPress, first, Qt::RightButton, Qt::RightButton));
  QVERIFY(mouse(QEvent::MouseMove, next, Qt::NoButton, Qt::RightButton));
  QVERIFY(
      mouse(QEvent::MouseButtonRelease, first, Qt::RightButton, Qt::NoButton));
  auto captured = [&]() {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
  };
  QTRY_COMPARE(captured(), QByteArray("\x1b[O\x1b[I\x1b[<16;1;1M"
                                      "\x1b[<32;3;2M\x1b[<0;3;2m"
                                      "\x1b[<35;1;1M\x1b[<65;3;2M"
                                      "\x1b[<66;3;2M\x1b[<64;3;2M"
                                      "\x1b[M\"!!\x1b[M#!!"));
}

void TestTerminal::testPtyMouseModeReset() {
  Terminal terminal;
  terminal.stopShell();
  auto *viewport = terminal.findChild<QPlainTextEdit *>()->viewport();
  for (const auto &reset : {QByteArray("\x1b[?1003;1004;1006l"),
                            QByteArray("\x1b[!p"), QByteArray("\033c")}) {
    terminal.onPtyReadyRead("\x1b[?1003;1004;1006h");
    QVERIFY(viewport->hasMouseTracking());
    terminal.onPtyReadyRead(reset);
    QCOMPARE(terminal.m_mouseMode, 0);
    QVERIFY(!terminal.m_reportFocus);
    QVERIFY(!terminal.m_sgrMouse);
    QVERIFY(!viewport->hasMouseTracking());
  }
  terminal.onPtyReadyRead("\033[?1;2004h");
  QVERIFY(terminal.m_applicationCursorKeys);
  QVERIFY(terminal.m_bracketedPaste);
  terminal.onPtyReadyRead("\033c");
  QVERIFY(!terminal.m_applicationCursorKeys);
  QVERIFY(!terminal.m_bracketedPaste);
}
#endif

void TestTerminal::testControlClickOpensLocations() {
  QTemporaryDir dir;
  QFile file(dir.filePath("main.cpp"));
  QVERIFY(file.open(QIODevice::WriteOnly));
  file.close();
  Terminal terminal;
  terminal.resize(900, 400);
  terminal.show();
  terminal.stopShell();
  terminal.setWorkingDirectory(dir.path());
  auto *text = terminal.findChild<QPlainTextEdit *>();
  text->setPlainText("main.cpp:12:5: error: oops");
  QSignalSpy clicked(&terminal, &Terminal::linkClicked);
  QTextCursor cursor(text->document());
  cursor.setPosition(4);
  const QPoint at = text->cursorRect(cursor).center();
  QTest::mouseClick(text->viewport(), Qt::LeftButton, {}, at);
  QCOMPARE(clicked.count(), 0);
  QTest::mouseClick(text->viewport(), Qt::LeftButton, Qt::ControlModifier, at);
  QCOMPARE(clicked.count(), 1);
  QCOMPARE(clicked.first().first().toString(),
           QDir::cleanPath(file.fileName()) + ":12:5");
}

QTEST_MAIN(TestTerminal)
#include "test_terminal.moc"
