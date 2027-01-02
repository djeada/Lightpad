# Lightpad User Manual

## Introduction

Lightpad is a modern, lightweight code editor designed for developers. It provides essential features for code editing while maintaining fast performance and a clean interface.

## Getting Started

### Installation

Ready-made packages are described in [INSTALL.md](INSTALL.md). To build from source:

#### Linux (Ubuntu/Debian)
```bash
git clone https://github.com/djeada/Lightpad.git
cd Lightpad
./scripts/install-deps.sh
mkdir build && cd build
cmake ..
cmake --build .

# Run
./App/Lightpad
```

#### Windows
1. Install Qt 6.x development tools
2. Install CMake 3.10 or later
3. Build using CMake GUI or command line

#### macOS
```bash
brew install qt cmake
git clone https://github.com/djeada/Lightpad.git
cd Lightpad
mkdir build && cd build
cmake ..
cmake --build .
./App/Lightpad.app/Contents/MacOS/Lightpad
```

### First Launch

When you first launch Lightpad:
1. A new empty file opens automatically
2. Use `Ctrl+O` to open existing files
3. Use `Ctrl+N` to create new files
4. The Source Control panel is open on the right; `Ctrl+Shift+G` hides it

Lightpad opens again with the panels, tabs and panel sizes you left.

## Basic Usage

### Workspace Controls

Use **Go to file…** (`Ctrl+P`) in the workspace header to find a file. Run,
Debug, and Test show the current target; their arrows open the target menus.
Long names keep their full descriptions in tooltips. The breadcrumb hides at
narrow widths, while the file tabs remain available.

Language, indentation, diagnostics, and cursor position live in the bottom
status bar. Tool panels have Close and Float/Dock buttons. The Tests panel
separates run controls from name/status filters; **Options** contains automatic
runs and configuration settings. **Clear filters** restores hidden results
without losing them.

### Opening Files

- **Menu:** File → Open File (or `Ctrl+O`)
- **Recent files:** File → Open Recent, or `Ctrl+E` to search them
- **Drag and drop:** Drag files from file manager onto Lightpad
- **Command line:** `lightpad filename.txt`

### Working in Split Panes

Use **View → Editor Layout → Open to the Side** (`Ctrl+Enter`) to open a second
view of the current file. To work on a different file, choose **Split Editor
Right** or **Split Editor Down** and open the file in the new group.

Drag the divider to resize the panes. **Close Editor Group** closes the active
group and asks about unsaved edits. If you close the group with the explorer,
the explorer moves to the first remaining group.

### Editing Text

Lightpad works like any standard text editor:
- Click to position cursor
- Type to insert text
- Select text by clicking and dragging
- Use clipboard shortcuts (`Ctrl+C`, `Ctrl+X`, `Ctrl+V`)

### Saving Files

- Use **File → Save** (`Ctrl+S`) to save the active editor.
- Use **File → Save As** (`Ctrl+Shift+S`) to keep the original file and work
  under a new name. The tab switches to the new file after the write succeeds.
- Use **File → Save All** to save modified documents across all editor groups.
  Lightpad asks for a filename for each new document.

An indicator on a tab marks unsaved changes. If two panes have different edits
to the same file, autosave waits and Save All asks you to resolve the conflict.
Use **Save As** in one pane to keep both versions. Saving one version updates
other panes that have no unsaved changes.

Run and Debug save edits to named files first. Cancelling a required save stops
the launch.

### Working with Tabs

- Each file opens in a new tab
- Click tabs to switch between files
- Middle-click or `Ctrl+W` to close a tab
- `Ctrl+K`, `Ctrl+T` reopens the tab closed last, at the same line
- Drag tabs to reorder them

## Features

### Running and Debugging

**Run** (`Ctrl+F5`) and **Debug** (`F5`) in the workspace header start the
same *launch target*. The Run button shows its name; either arrow opens the
launch menu, where you pick the target and reach every launch setting:

- **Current File** (the default) starts the file in the editor, chosen
  automatically: a CMake target that owns a C/C++ file, pytest for test files,
  the project's web server for FastAPI/Flask backends, `cargo run`,
  `go run .`, `npm start`, or the language's run template. **Run With**
  switches the template for this file, **Always Run** pins the file while you
  switch tabs, and **CMake Target** picks the executable when several exist.
- **Saved configurations** start the same program every time, whichever file
  is open: a web server, a CLI with test arguments, an attach to a running
  process. **Compounds** start several configurations together.

Debug always uses what Run uses: the same arguments, environment, working
directory and Python environment. For compiled single files it rebuilds the
program with debug information (`-g -O0`, using the template's compiler, extra
sources and flags) before the debugger starts. Lightpad saves modified files
before every launch.

**Run > Edit Configurations…** opens one dialog for everything:

- **Current File** sets how the file runs: template, arguments, working
  directory, environment variables, before-launch and after-stop commands,
  compiler flags and extra sources (C, C++, Rust), and the Python environment.
  The preview shows the exact command Run executes and what Debug starts.
  **Reset to Defaults** returns to automatic behaviour.
- **Add** creates a configuration from a template (Python file, module,
  pytest, FastAPI, Flask, Django and attach; Node.js, npm scripts and
  TypeScript; C/C++ launch, CMake, make, attach and gdbserver; Rust; Go;
  Java; shell scripts, make targets, Docker Compose and any command). **From
  How file Runs** turns the current file's settings into a saved
  configuration.
- Each configuration has a **Debugger** (or **None (run only)**), a launch or
  attach mode, program or module, arguments, working directory, environment,
  **Before launch** and **After stop** shell commands, debugger options, and
  an **Advanced** box for any other launch.json property.
- **Run** and **Debug** in the dialog save and start the selected entry.

Configurations are saved in `.lightpad/debug/launch.json` (VS Code's
launch.json format, so configurations copied from VS Code work) and the
current file settings in `.lightpad/run_config.json`. Fields accept variables
such as `${file}`, `${fileDirname}`, `${workspaceFolder}`, `${relativeFile}`,
`${python}` and `${env:NAME}`; see [Run and Debug](RUN_AND_DEBUG.md) for the
full list, the file formats and how to add your own templates.

#### Building CMake Projects Before Debugging

When you debug a C/C++ file inside a project with a `CMakeLists.txt`, or a
saved C/C++ configuration whose program names a CMake target, Lightpad builds
it first:

1. The project is configured on first use (`cmake -S . -B build`); results are
   cached in `build/`.
2. `cmake --build build -j<nproc>` compiles the target, with live output in
   the terminal.
3. If `CMakeLists.txt` declares exactly one executable target, it is selected
   automatically; with several targets a picker dialog appears.
4. The debug session launches against the freshly built binary.

Override the build directory per configuration with `"cmakeBinaryDir"` in
its Advanced properties. A configuration's **Before launch** command runs
before the CMake step (useful for code generators); its output appears in the
terminal, and a failure stops the launch with the errors in the Problems
panel.

### Inspecting Debugger Values

While paused at a breakpoint, double-click a variable or watch (or choose
**Inspect Value…** in its context menu) to open a resizable value inspector.
The debug console also shows an inspector beside the latest expression result;
drag the divider to resize it or use **Inspector** to hide it. **Detach** opens
the console and inspector together in a larger window.

Debug trees, console text, headers and value inspectors follow the editor font
size, including changes made with `Ctrl++` and `Ctrl+-`. The console uses its
full width until an expression opens the value inspector. The debug section
tabs scroll horizontally when they do not fit. Use **Expand** in a panel's title
bar to open it in a full-size window, then **Restore** to return it to the workspace.

- **Tree** expands nested lists, dictionaries, and objects on demand. Large
  indexed collections load 100 items at a time; double-click **Load next 100
  items…** or select it and press Enter for the next page.
- **Table** aligns nested sequences by column index and records by field name.
  Nested lists open here automatically. Row and column headers identify each
  element, and ragged rows leave missing cells blank. The preview shows up to
  50 rows and 50 columns; use Tree for more. Select cells and use **Copy** or
  `Ctrl+C` to copy tab-separated values into a spreadsheet.
  Double-click a cell (or press Enter) to open its value in Tree, including
  nested objects and task-frame locals.
- **Text** shows the selected value with nested containers indented. The
  formatter preserves quoted strings and leaves incomplete adapter output
  unchanged. Text previews are limited to 65,536 characters.

To change a value while paused, select it in **Variables** and press `F2` (or
choose **Set Value…**). Console assignments and calls such as `x = 5` or
`items.append(5)` work too; the variables and watches are read again afterwards.
Whether a particular value can be changed is up to the debugger.

The filter searches loaded names, values, and types without fetching the whole
object. **Add to Watches** follows an expression while stepping. Variable trees
remember expanded paths across steps, and full values remain available in
tooltips and the inspector even when their inline previews are shortened.

After execution resumes, an open inspector keeps its loaded values as a
clearly marked snapshot. Evaluate the expression again at the next pause to
refresh it; old object references are never used to fetch new children.

For Python, install `debugpy` into the Python environment selected for the
project (for example, `.venv/bin/python -m pip install debugpy`).

Adapters may impose their own container limits; evaluate a narrower slice to
inspect a different part of a large array. Reproducible VTK and OpenGL debugger
tests are documented in [the graphics fixtures](../tests/fixtures/debugger/README.md).

![VTK coordinates in the debugger value inspector](debugger-vtk-inspector.png)

### Inspecting an OpenGL draw

Pause in a native C++ frame where the draw inputs are in scope. Open
**Debug → OpenGL**, check the suggested names and choose **Read draw**.
You can also right-click an entry in **Variables** or **Watches** and choose
**Use in OpenGL**. Use simple paths such as `mesh.vertices`, `this->mvp` or
`frames[0].pixels`. Calls and assignments are rejected.

The [Qt paper boat example](../examples/qt-opengl) starts with a clear sky,
no boat and no OpenGL error. Select the orange sail tip and the **Matrix**
tab. Its clip-space x value is 2 while w is 1, so it lies beyond the right
edge. Select a matrix row to see the dot product in the footer.
[Lesson 11 in the Qt OpenGL course](https://github.com/djeada/OpenGL/tree/main/projects/11_debugging)
walks through the same breakpoint and includes the images you should see
when you change `offsetX` to `0.75` and then `0`.

![Six triangles to the right of the viewport, with the selected sail tip and matrix calculation](images/opengl-clipping.png)

Use any combination of the following inputs. Start with one if you are
unsure how the debugger presents your types.

| Input | Data visible to the debugger |
| --- | --- |
| **Vertices** | Up to 256 positions in a flat array, vector rows such as `QVector3D`, or records with `position`, `pos` or x and y fields. For flat arrays, **Layout…** sets 2–4 components, stride and offset in scalars. A flat array can contain up to 4,096 scalars. |
| **Indices** | Optional integer array of up to 1,536 entries. With no indices, consecutive groups of three positions form triangles. |
| **Matrix** | A [`QMatrix4x4`](https://doc.qt.io/qt-6/qmatrix4x4.html) or a 16-element or 4 × 4 array. Raw arrays default to column-major order. Choose row-major in **Layout…** when appropriate. With no matrix, positions are already in clip space. |
| **Pixels** | An in-memory byte buffer such as `GLubyte pixels[height][width][4]` after `glReadPixels`. Requires adapter support for reading memory. Specify width and height for flat arrays and pointers. Check the allocation size before reading a pointer. |

With GDB and Qt 6 debug information, you can also use `QVector` or `QList`
for positions and indices, and a `QByteArray` with explicit dimensions for
pixels. Lightpad uses the container's visible storage and size fields and
[GDB's array view](https://sourceware.org/gdb/current/onlinedocs/gdb.html/Arrays.html).
For STL containers such as `std::vector`, the debugger needs to expose indexed
elements.

Pixel formats are RGBA8, BGRA8, RGB8 and R8. By default the first row is
the bottom row. Use **Layout…** to change the origin or set a padded row
stride in bytes. The read limit is 16 MiB including padding. **Copy pixels**
copies the current image at its original resolution without annotations.

**Overlay** draws the projected triangles over the buffer. Click a vertex to
select its table row. If it lies beyond a viewport edge, hover to read the
distance. A ruler appears when there is room. Distances use framebuffer
pixels when you supply an image and normalized device coordinates (NDC)
otherwise. Zooming preserves the measurement.

Click inside a triangle, even a dashed outline outside the viewport, to
inspect its clipping, winding and signed area. When faces overlap, the
solid area takes precedence over a dashed outline. Hover over the image
to inspect coordinates and color. The pixel origin is the bottom left.
Zoom with the wheel or `+` and `-`, drag to pan, and press `Home` to fit
the draw.

Choose **Pin** before stepping or changing a value. With **Live** enabled,
the next pause in the same function and thread refreshes the draw while
the tab is visible. A snapshot label tells you when data is from an earlier
stop. **Unpin** releases the comparison.

![Motion shows where vertex 5 moved, the changed matrix entry and the matching pixels](images/opengl-motion.png)

- **Motion** traces a selected vertex when both draws have the same vertex
  count and indices. The dashed outline represents the pinned geometry.
- **Split** compares equal-sized images. Drag the divider or use the arrow
  keys. Hover to read both RGBA samples at the same coordinate.
- **Difference** shows absolute component changes and marks alpha changes
  in brightness. **Alpha** displays current opacity in grayscale.

The projection assumes `GL_TRIANGLES`, a matrix times a column vector,
the standard OpenGL clip volume and a viewport covering the buffer. The
debugger reads C++ data without making OpenGL calls. Check the pixel buffer
for the actual result of shaders, culling, depth tests, scissoring and blending.

### Processes, Threads, and Async Tasks

The debugger toolbar has separate process and thread selectors. Selecting a
paused thread changes the stack, variables, watches, console frame, and the
thread used by Continue and Step. Switching context clears old values before
loading the new frame.

Open **Concurrency → Processes & threads** for the process hierarchy, thread
names and IDs, and paused/running states. Double-click a process to focus it,
a paused thread to inspect its stack, or a running thread to request a pause.
Each process has its own output; the last 20 finished sessions retain recent
output here. **Pause all processes**, **Continue all processes**, and **Stop all**
operate across sessions. Stopping a parent also stops its child sessions.

Python debugpy sessions automatically follow subprocesses when `subProcess`
is enabled (the Python quick configuration enables it). Source, function,
and exception breakpoint edits reach background child sessions as well.
Data watchpoints stay with the process that created them.
Automatically attached Python children capture stdout and stderr for their own
consoles unless `redirectOutput` is explicitly disabled. The parent's inherited
stream can also include worker output.

![Processes and paused worker threads](debugger-processes.png)

**Run selected thread only** enables single-thread Continue and Step when
the adapter advertises support. Otherwise the control is disabled and the
adapter's normal execution behavior applies. A partial resume keeps other
paused threads available for inspection. Python threads blocked in native
calls may not suspend until they return to Python; debugpy can expose their
stack while refusing variable evaluation. Lightpad displays that failure
instead of presenting empty locals as a successful result.

For asyncio, pause in a Python frame inside the event-loop thread, then open
**Concurrency → Async tasks → Inspect asyncio tasks**. The table shows up to
50 unfinished tasks in that loop with names, states, coroutines, await objects,
and up to 12 stack frames each. Open a **Frames** cell to expand frame locals;
**Object** exposes the task itself. Inspection is explicit and evaluates in
the selected frame. It does not run or resume a coroutine. The result becomes
a snapshot when execution resumes or the selected frame changes; inspect
again at the next pause. Completed tasks and other event loops are outside
this snapshot.

![Asyncio task table](debugger-async-tasks.png)

### Syntax Highlighting

Lightpad automatically detects the programming language based on file extension:

| Extension | Language |
|-----------|----------|
| `.cpp`, `.cc`, `.h`, `.hpp` | C++ |
| `.py` | Python |
| `.js`, `.jsx` | JavaScript |
| `.ts`, `.tsx` | TypeScript |
| `.java` | Java |
| `.rs` | Rust |
| `.go` | Go |

### Source Control: Commit History

The Source Control panel shows recent commits for the current repository. Right-click a commit in the history list to:
- **Checkout Commit** to view files at that revision (detached HEAD)
- **Create Branch** to start a new branch from that commit
- **Open This Revision…** to look at it, check it out in a second folder, or
  start a branch there, with a note on what each choice does to your files
- **It Still Worked Here: Find What Broke It…** to search the commits after it
  with `git bisect`. Mark each step good or bad, or give a test command and let
  Git search by itself. **Tools → Find the commit that broke it…** opens the same
  search, also to go on with one that is running.

### Merging Branches

Press **Merge…** in the Source Control panel to combine two branches. The merge
screen asks four questions in order and answers each one before anything runs:

1. **Which work do you want to bring in?** Pick a branch. When the same branch
   name exists both on this machine and on a remote, Lightpad asks which copy you
   mean and warns you when the two are not at the same commit.
2. **Where it lands.** The branch you are standing on. It is the only one that
   changes; the branch you are merging from is left untouched.
3. **What will happen.** How many commits come in, how many files they touch,
   and which files are likely to need a decision from you. If the merge cannot
   start — uncommitted edits, another half-finished operation — it says so
   instead of failing halfway.
4. **If the same lines disagree.** Decide each one yourself (the default), or
   have one side always win. This step is hidden when the merge cannot conflict.

### Resolving Merge Conflicts

When a merge stops, the **Merge Conflicts** panel opens by itself
(`Ctrl+Shift+K`, or **View → Toggle Merge Conflicts**). It lists every file the
merge is waiting on, how many separate spots inside each file still need an
answer, why each one clashed, and how far along you are. It stays up until the
merge is finished, so the **Finish the merge** button is where you left it once
the last file is settled.

A rebase, cherry-pick, revert or patch series that stops on conflicts uses the
same panel. Its buttons follow the operation — **Continue the rebase** and
**Undo the whole rebase**, for example — and continuing may stop again at a
later commit.

Opening a conflicted file does not show you raw `<<<<<<<` markers. Instead the
file becomes a list of numbered cards, one per disagreement, showing:

- **YOUR VERSION** — what is on the branch you are standing on
- **THEIR VERSION** — what is coming in

Each side names the branch it came from and how many lines it is. For every
disagreement you can keep one side, keep both in either order, keep neither, see
what both branches started from, or type the replacement yourself. Long stretches
of unchanged code are folded away and can be unfolded on demand.

Every choice is undoable (`Ctrl+Z`), a decided card can be reopened with **Change
my mind**, and `Alt+Down` / `Alt+Up` walk between disagreements. **Save and mark
fixed** only becomes available once nothing is left undecided; until then the
file stays unmerged as far as Git is concerned, so partial work is never
mistaken for a finished file.

### Markdown Preview

**View → Preview Markdown** (`Ctrl+Shift+V`) shows the current Markdown
file as you type: nested and numbered lists, task lists, tables with aligned
columns, quotes, fenced and indented code, images and links. **Sync Scroll** in
its toolbar keeps the preview at the same place as the editor. Raw HTML is shown
as text, and scripts never run.

### LaTeX

Open a saved document or chapter and choose **View → LaTeX Build**. Click
**Build** to save changed LaTeX files in the document folder and compile
the main file. If saving fails, the build stops. Errors appear in **Problems**.
**Auto-build** runs on save and queues one more build if you save while
compilation is running. **Stop** cancels a build.

Install a TeX distribution and put its tools on your PATH. **Auto** uses
[latexmk](https://ctan.org/pkg/latexmk) to repeat passes and run BibTeX,
Biber or MakeIndex when needed. Install the packages, fonts and tools your
document uses. Without latexmk, Auto can run a single pass of a PDF engine.
You can also select a single-pass engine explicitly.

#### Chapters and engines

Lightpad looks for a main document through nearby inputs, includes, subfiles,
imports and bibliography references. The search is limited. If you have several
books, a large project or generated file names, put a root comment at the top
of each chapter. Paths are relative to the file containing the comment.

```latex
% !TeX root = ../thesis.tex
```

Set the program in the **main file**, before the first line of TeX.

```latex
% !TeX program = xelatex
\documentclass{article}
\usepackage{fontspec}
\begin{document}
A résumé with Unicode text.
\end{document}
```

| Program in Auto | Typical use |
| --- | --- |
| `pdflatex` or omitted | Papers, equations, tables, TikZ and Beamer overlays |
| `xelatex` or `lualatex` | Unicode and OpenType fonts with fontspec |
| `latex` | DVI through dvips and ps2pdf for PostScript graphics, requires latexmk |
| `latexmk` | Require latexmk with pdfLaTeX |

An explicit engine selection overrides the comment. **Run** uses Auto for
unconfigured LaTeX files. Assigned run templates keep their own commands.
For projects with custom initialization files, assign a latexmk run template
to the main file after reviewing the project scripts.

#### Build options and preview

- **Write output in build/** keeps generated files in a folder beside the
  main document. **Open PDF** and **Clean** use that location. Clean removes
  common auxiliary files for the main document and keeps the PDF and any
  supplied bibliography (`.bbl`).
- **Run makeglossaries** processes glossary and acronym entries between
  builds for documents that use `\makeglossaries`.
- The panel skips latexmk startup files and disables shell escape by
  default. **Allow shell escape** lets a trusted document run external
  commands, including during auto-build. It resets when you switch main
  documents. Only build projects you trust.
- **Open PDF** opens a tab that follows rebuilds. In builds without Qt PDF
  support it launches the system viewer. In the built-in viewer, **SyncTeX**
  jumps from the editor line to the corresponding PDF page. Press it from
  that PDF to find the source near the current page location. Reverse lookup
  only opens project files. Install the `synctex` command for navigation.

#### Testing the toolchain

The real-build tests use the engines above, latexmk, BibTeX, Biber, MakeIndex,
makeglossaries, SyncTeX, Ghostscript, pdftotext and the document packages in
[the workflow tests](../tests/unit/test_latexworkflows.cpp). After building
the test targets, run them with

```sh
LIGHTPAD_TEST_TEX=1 ctest --test-dir build -R "Latex|PdfViewer|MainWindow" --output-on-failure
```

### Image, PDF and Table Viewers

Images, PDF files and CSV tables reload when another program writes them, so a
plot or a LaTeX document in a tab stays up to date. A PDF keeps its page, and a
table keeps the selected cell, the scroll position and the column widths.

### Git Objects and Packfiles

Use **View → Git → Objects & Packfiles…** to search full or abbreviated hashes
across packfiles and loose objects. Select a pack to browse its index, inspect
text or binary contents, follow object relationships, or verify its integrity.
**Object DAG** explores dependencies; **Commit Graph (DAG)** shows branch and
merge topology. See [Git objects, packfiles, and DAGs](GIT_OBJECT_EXPLORER.md)
for storage scopes, navigation, and shortcuts.

### Opening Large or Binary Files

Reading a file into the editor costs far more memory than the file itself: the
bytes, then a UTF-16 copy, then the document built on top — roughly seven times
the file size. A few hundred megabytes is therefore enough to exhaust memory and
end the process, and binary files are worse still, because they have no line
breaks and land on a single enormous line.

Lightpad now checks a file before reading it:

- **Large text files** (8 MB or more) offer a read-only preview of the first
  2 MB, opening the whole file anyway, or cancelling.
- **Binary files** (detected by a NUL byte in the opening 8 KB, the same rule
  Git uses) offer a read-only look or cancelling.

All previews are read-only, including binary files that fit within the 2 MB
limit. Save, Save All, and autosave skip previews so that a partial view can
never overwrite the full file.

### CSV and TSV Files

`.csv` and `.tsv` files open as a read-only table. Choose **Edit as text**
to work with the file in the editor. In a narrow pane the table controls wrap
onto additional lines.

- **Header row** — Lightpad guesses whether the first record is column names
  (a numeric column under a text first cell, or a row of distinct short labels)
  and shows the guess in **First row is header**. Tick or untick it to
  override; your choice is kept when you change the delimiter.
- **Delimiter** — comma, semicolon, tab or pipe, detected from the first rows.
  Pick one from the list to force it; **Auto-detect** goes back to the guess.
- **Sort** — click a column header to sort, click again to reverse, then a
  third time to restore file order. Numeric columns compare decimal values
  exactly, even for long IDs. Row numbers stay attached to their source rows.
- **Wrap text** — shows long cells over several lines in tables of up to
  20,000 rows. **Row details** shows the selected row one field per paragraph.
  It opens automatically for long cells in the first 200 rows.

#### Filter rows

Start typing to find text in **Any column**, or pick a numbered column to
search just that field. The numbers distinguish repeated column names. Dragging
a column keeps the filter on the same field.

| Rule | What matches |
| --- | --- |
| Contains, Equals, Starts with, Ends with | Literal text. Turn on **Match case** to distinguish uppercase and lowercase. |
| Is empty, Is not empty | An empty field or a missing field in a short row counts as empty. Spaces count as text. |
| Less than, At most, Greater than, At least | Numeric cells only. Use a decimal point or scientific notation like `1.5e3`. |

For example, to find orders of 100 or more, choose the amount column, select
**At least** and enter `100`. The first match is selected. The footer shows
how many rows remain and flags invalid numbers. **Reset filter** restores all
rows and the default search settings. A refresh keeps the filter. If the
delimiter changes or the selected column disappears, the scope returns to
**Any column**.

#### Copy or export

- Use `Ctrl+C` for selected cells or choose **Copy & export → Copy selection
  with headers** to include the column names. The clipboard uses tabs between
  fields and leaves gaps in a selected row empty.
- Choose **Copy & export → Export visible rows as CSV** or **TSV** to save
  every matching row, including those outside the viewport. The output follows
  your sort order and the order of the columns on screen. It includes the
  original header only when **First row is header** is checked.
- Choose a different path from the source file. Lightpad writes UTF-8 and
  keeps an existing destination intact if you cancel. The saved values come
  from the table as it was when you chose the export command.

Both operations use the full cell text. A field containing a delimiter, line
break or double quote is quoted, and double quotes inside it are doubled.
Values are preserved literally, including formulas that a spreadsheet may
interpret when opening the file.

#### Large files and previews

Lightpad reads UTF-8 and falls back to Latin-1 for invalid input. The footer
shows the encoding. Files of 8 MB or more prompt before opening. **Preview**
shows complete records in the first 2 MB, even when a quoted field spans
multiple lines. A table holds up to 1,000,000 records. If either limit cuts
the table short, Lightpad asks before exporting the partial results.

### Line Numbers

Line numbers are displayed by default. Toggle them in:
- **Preferences** → **Display** → **Show line numbers**

### Auto-Indentation

Enter preserves the current indentation and adds a level for Python block
headers (`if`, `def`, `class`, and similar statements ending in `:`). Continued
expressions keep their indentation; opening brackets can create an indented
line with the closing bracket on its own line. Colons and brackets inside
comments or strings do not start new blocks.

Backspace within leading spaces or tabs returns to the previous indentation
stop. With a tab width of 4, eight leading spaces become four, and six become
four. After code, Backspace keeps its normal character deletion behavior.
Enter and indentation deletion also work with multiple cursors and undo in
one step. Tab indents selected lines and Shift+Tab outdents them, preserving the
selection direction and leaving an unselected following line untouched. Without
a selection, Tab advances to the next tab stop when spaces are enabled. Select
**Preferences → Editor → Insert spaces instead of tab characters** to choose
your indentation style. Python uses spaces and Makefiles use literal tabs.

Configure the indentation width and automatic indentation in:
- **Preferences** → **Editor** → **Auto indent**
- **Preferences** → **Editor** → **Tab width**

### Bracket Matching

Matching brackets are highlighted when the cursor is on a bracket. Toggle:
- **Preferences** → **Display** → **Highlight matching brackets**

### Current Line Highlighting

The current line is subtly highlighted. Toggle:
- **Preferences** → **Display** → **Highlight current line**

### Git Blame Annotations

Right-click the line-number gutter and enable **Git Blame** to show grouped
annotations beside the code. Each group shows the author and age; longer
groups also show the commit summary. Click an annotation to inspect the
change, open its commit diff, copy the full SHA, or open the file history.

Use the Up and Down keys in the annotations to select a line, Enter to inspect
it, and Escape to return to the editor. Right-click an annotation to hide
blame. Editing retires old attribution without moving the code column; save
the file to refresh it. Uncommitted lines are marked explicitly.

### Inline Git Blame

To show who last changed the current line and its commit details beside the
code, enable **Preferences** → **Display** → **Show inline Git blame**. It is
off by default. Changes apply immediately to all open editors and are saved
for future sessions.

### Databases

Open **Database → Database Panel** (`Ctrl+Shift+D`) to connect to SQLite,
SQL Server, PostgreSQL or MySQL/MariaDB - directly or inside a Docker
container - browse tables, run SQL from `.sql` files (`F9`) or the console, and
inspect, export and profile results. **New connection** lists the databases
your project already describes (`DATABASE_URL` in `.env`, compose services,
SQLite files), running Docker containers, and templates for local servers and
cloud services (Supabase, Neon, RDS, Cloud SQL, Azure, PlanetScale, …); you
can also paste any connection URL. See [DATABASE_TOOLS.md](DATABASE_TOOLS.md).

The SQL console shares the editor's tab width and spaces/tabs preference. Tab and Shift+Tab indent or outdent selected lines; Enter preserves
indentation, and Backspace in leading whitespace returns to the previous tab
stop. Ctrl+Enter runs the selection when one is active, including multiline
selections, and Ctrl+Shift+Enter runs the whole script.

Drag editor or result tabs to reorder them. Ctrl+PageUp/PageDown switches tabs;
Ctrl+Shift+PageUp/PageDown moves the current tab left or right. In the Database
panel these shortcuts operate on result tabs.

### Autocompletion

Trigger autocompletion with `Ctrl+Space`. Enter or Tab accepts a highlighted
suggestion. Selecting text or pressing Shift+Tab dismisses the popup so you
can indent or outdent selected lines. See
[AUTOCOMPLETION.md](../App/AUTOCOMPLETION.md) for details.

### AI Assistant

**AI → Set Up Local AI…** connects Lightpad to a model server on your computer,
such as Ollama. Nothing is contacted before that. Afterwards:

- **AI → AI Assistant** (`Ctrl+Shift+A`) opens the chat. Switch it to *Agent*
  to let the model change files and run tests and commands. It does so without
  asking, unless you choose *Asks first* below the message.
- `Ctrl+Alt+E` changes the selection, or the file, from an instruction and
  shows the difference first.
- `Alt+\` suggests code at the cursor.

[AI_ASSISTANT.md](AI_ASSISTANT.md) explains the features, and what stays on your
computer.

## Recover Unsaved Work

Use **File → Recover Unsaved Documents…** to review recovery drafts from interrupted
sessions. Preview and select drafts, then restore them into new unsaved tabs.
Untitled documents are protected too, even when Auto Save is off. Source files
remain unchanged until you choose where to save the recovered text.

See [Document Recovery](DOCUMENT_RECOVERY.md) for checkpoint timing, limits,
Save / Don't Save / Cancel behavior, and storage details.

## Find and Replace

### Basic Find

1. Press `Ctrl+F` or go to Edit → Find
2. Type your search term
3. Press `Enter` or click Find Next
4. Use `F3` for next match, `Shift+F3` for previous

### Find and Replace

1. Press `Ctrl+H` or go to Edit → Replace
2. Enter search term and replacement
3. Choose Current file, Selection, Open files, or Project in the scope selector
4. Click Replace to change the selected match, or Preview changes to review a batch
5. In the preview, uncheck matches or files to exclude, then click Apply replacements

Open editors remain unsaved; closed project files are saved with atomic writes.
Undo replacement restores the last batch if the affected files have not changed.
See [Search and Replace](SEARCH_REPLACE.md) for matching rules, file filters,
keyboard shortcuts, supported encodings, and replacement safeguards.

### Find Options

- **Case Sensitive:** Match exact case
- **Whole Word:** Match complete words only
- **Regular Expression:** Use regex patterns

## Customization

### Color Themes

Change the editor theme:
1. Go to **Preferences** → **Appearance**
2. Select a theme from the dropdown
3. Changes apply immediately

### Font Settings

Customize the editor font:
1. Go to **Preferences** → **Editor**
2. Choose font family and size
3. Enable/disable font ligatures

### Editor Settings

Configure editor behavior:
- **Tab width:** Number of spaces per tab (default: 4)
- **Insert spaces:** Use spaces instead of tabs
- **Word wrap:** Wrap long lines
- **Show whitespace:** Display space/tab characters

## Integrated terminal

Use **View → Toggle Terminal** to open the panel. **+ New** opens another
shell in the active pane. The arrow beside it lists the detected shell
profiles and offers **Split Terminal Right** or **Merge Terminal Tabs**.
Click a pane before using the shared **Clear** or **Stop** buttons.

Press `Ctrl+Shift+F` to search the current terminal's scrollback. Select text
first to search for it. **Aa** matches case, Enter and Shift+Enter move between
matches, and Escape returns to the terminal. The search wraps, keeps your
input intact and leaves `Ctrl+F` available to the running program.

Use `Ctrl+Shift+C` and `Ctrl+Shift+V` for the desktop clipboard. In a
full-screen terminal editor, `Ctrl+V` goes to the editor. When a program
captures the mouse, hold Shift to select text locally. Use `Ctrl++`,
`Ctrl+-` and `Ctrl+0` to adjust or reset the terminal font.

When you replace a project, Lightpad opens a fresh terminal in the new
directory. It keeps detected foreground jobs and running programs in their
own tabs. Close a busy tab with its × button to confirm stopping the program.
On Windows the built-in shell uses pipes, which limits foreground job
detection. Save your work and exit interactive programs before quitting.

## VIM Mode

Lightpad supports VIM-style modal editing:

1. Enable VIM mode in **Preferences** → **Editor** → **Built-in Vim mode**
2. The editor starts in Normal mode
3. See [KEYBOARD_SHORTCUTS.md](KEYBOARD_SHORTCUTS.md) for VIM commands
4. Put your own mappings, abbreviations and `:set` options in the `vimrc` file next to Lightpad's `settings.json` (on Linux `~/.config/Lightpad/Lightpad/vimrc`); Lightpad runs it when Vim mode starts (`:e $MYVIMRC` opens it, `:source` reloads a file)

### Vim and Neovim plugins

Install `vim` or `nvim` on your PATH or select its executable in Setup. Choose **View → Open in Vim** or
**Open in Neovim**. Both actions are also in the command palette. From
Lightpad's built-in Vim mode, type `:Vim` or `:Nvim`. You can leave that mode
off and still use the menu.

Lightpad asks to save a modified file before opening it at the current line.
Cancel to keep working on the draft. A blank untitled buffer starts an empty
session. The working directory is the project root, or the file's directory
when no project is open. Check it with `:pwd` before building.

On Linux and macOS the editor runs in its own Lightpad terminal window.
The Windows action opens a separate console. By default each session runs the installed
editor's usual startup files, including its plugin manager. Use trusted
configurations and projects. Plugins and build commands run as your user.

#### Bring an existing setup

If your plugins already work in your usual terminal, try **Open in Vim** or
**Open in Neovim** first. Leave the configuration fields empty to keep your
normal startup files and plugin manager.

For a separate setup, open **View → Vim and Neovim Setup…**, use the same
button in **Preferences → Editor**, or type `:VimSetup` in built-in Vim mode.
Settings are separate for each editor and apply to future sessions.

1. Choose **Vim** or **Neovim**. Set **Executable** if the detected path is
   missing or you need another version.
2. Use **File…** for a single startup script. Use **Folder…** for a trusted
   config directory with sibling modules, plugins or packages. The folder
   should contain one of `vimrc`, `.vimrc` or `_vimrc` for Vim, or one of
   `init.lua` or `init.vim` for Neovim. For a named Neovim 0.9+ setup,
   enter its `NVIM_APPNAME` such as `nvim-work` and leave Configuration blank.
3. For an unpacked plugin, use **Add Folder…** on the checkout containing
   `plugin/`, `lua/` or `autoload/`. For a package collection, select the
   directory containing `pack/`. Drag rows to set their order. Avoid adding
   plugins already loaded by your plugin manager.
4. Choose **Try Once**. This starts a blank session in your home directory.
   Check `:scriptnames` and `:messages`. Your Lightpad draft and saved profile
   stay unchanged. Startup scripts and plugins can still read and write files.
5. Choose **Save**, then open a file from the View menu. To troubleshoot,
   check **Start clean** and try again. **Reset This Editor** followed by
   **Save** restores automatic discovery and leaves your files in place.

See [porting Vim and Neovim plugins](PLUGIN_DEVELOPMENT.md#bringing-a-vim-or-neovim-plugin)
for a working example, load order and how to share mappings with built-in mode.

#### Work in the installed editor

| Task | In the Vim or Neovim session |
| --- | --- |
| Check configuration | Run `:echo $MYVIMRC`, `:scriptnames` and `:set runtimepath?`. Check a mapping with `:verbose nmap <F5>`. |
| Load a package | Packages under `pack/*/start` load at startup. Use `:packadd name` for an optional package. |
| Build and navigate errors | With a Makefile, run `:make`, then `:copen`, `:cnext` and `:cprev`. Use `:compiler`, `makeprg` and `errorformat` for other tools. |
| Work across files | Use `:vsplit path`, `Ctrl+W` then `w`, or a configured picker. Try `:terminal` for an interactive build. |
| Edit a rectangle | Press `Ctrl+V`, select with motions, then `x` to remove the block. Use `Ctrl+Shift+V` to paste from the desktop in the Lightpad terminal. |
| Use a mouse | With `:set mouse=a`, the editor handles clicks, drags and scrolling. Hold Shift to select text locally in Lightpad. |
| Render a document | Use the editor's configured preview plugin, or write with `:w` and switch to Lightpad's [Markdown preview](#markdown-preview) or [LaTeX build](#latex). |
| Finish | Use `:wqa` to save and exit, or `:qa` to quit when there are no modified buffers. |

For a CMake project with a configured `build` directory, try the following
in the installed editor. This sets the build command for the current buffer.

```vim
:setlocal makeprg=cmake\ --build\ build
:make!
:cwindow
```

Lightpad and the editor have independent undo histories and unsaved buffers.
Saving writes to disk. Lightpad reloads clean files and asks how to handle
conflicting edits. Build diagnostics from `:make` stay in the editor's
quickfix list. Terminal plugins may need additional tools, language servers,
parsers or fonts. GUI-only extensions and inline image protocols are outside
the Lightpad terminal's capabilities.

To stay in Lightpad's built-in mode, use `:MarkdownPreview` or `:LatexBuild`
to open its own panels. These commands also work in Lightpad mappings.
The built-in mode uses the Lightpad `vimrc` described above and does not
execute third-party Vimscript or Lua plugins.

## Language Server Protocol (LSP)

For enhanced code intelligence:

1. Install a language server for your language
2. Configure the language server path in Preferences
3. Features include:
   - Code completion
   - Hover information
   - Go to definition
   - Find references (`Shift+F12`), listed by file with a filter
   - Quick fixes and refactorings (`Ctrl+.`)
   - Parameter hints while you type a call (`Ctrl+Shift+Space`)
   - Inferred types at the end of a line
   - All uses of the name at the cursor marked
   - Precise colours for parameters, members and code that is left out
   - Inline diagnostics

These commands are in **Edit → Code**, where **Show Inferred Types** turns the
grey types off and on.

### Go to Definition

Lightpad supports Go to Definition for C/C++, Python, Rust, Go, TypeScript/JavaScript, and Java via dedicated language servers. Each server is auto-detected and started on demand.

See [Go to Definition](GO_TO_DEFINITION.md) for installation instructions for each language server.

## Plugins

The following directories are for native Lightpad plugins. Use [Vim and Neovim Setup](#vim-and-neovim-plugins) for Vimscript or Lua plugins.

### Installing Plugins

Place plugin files in:
- Linux: `~/.local/share/lightpad/plugins/`
- Windows: `%APPDATA%/Local/Lightpad/plugins/`
- macOS: `~/Library/Application Support/Lightpad/plugins/`

### Available Plugin Types

- **Syntax Plugins:** Add highlighting for new languages
- **Theme Plugins:** Add custom color themes
- **Tool Plugins:** Add new features and tools

## Troubleshooting

### Lightpad Won't Start

1. Check Qt libraries are installed
2. Run from terminal to see error messages
3. Try deleting config: `~/.config/lightpad/`

### Slow Performance

1. Check file size (very large files may be slow)
2. Disable syntax highlighting for large files
3. Check for running language servers

### Syntax Highlighting Wrong

1. Check file extension matches language
2. Manually set language: View → Set Language
3. Report issue if language not supported

## Accessibility

### High Contrast Themes

Use high contrast themes for better visibility:
- **Preferences** → **Appearance** → **High Contrast**

### Font Scaling

Increase font size for readability:
- `Ctrl++` to zoom in
- `Ctrl+-` to zoom out
- `Ctrl+0` to reset

The Debug and Database panels use the same size for inspection text. Their
rows, headers and controls grow with the font, including SQL results and
detached inspectors. Splitter handles can be dragged to give a view more room.

### Keyboard Navigation

All features are accessible via keyboard shortcuts. See [KEYBOARD_SHORTCUTS.md](KEYBOARD_SHORTCUTS.md).

## Getting Help

- **Documentation:** https://github.com/djeada/Lightpad/docs
- **Issues:** https://github.com/djeada/Lightpad/issues
- **Contributing:** See [CONTRIBUTING.md](../CONTRIBUTING.md)
