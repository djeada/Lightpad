# AI assistant

Lightpad works with language models that run on your own computer. There is no
account and no default server: until you add one, the AI features contact
nothing.

## Set up

1. Install a model server, for example [Ollama](https://ollama.com). LM Studio,
   the llama.cpp server and others with an OpenAI-compatible API work too.
2. Get a model: `ollama pull qwen2.5-coder:7b`. This download is made by the
   server, not by Lightpad.
3. Choose **AI → Set Up Local AI… → Look for Local Servers**. Lightpad asks
   ports 11434, 1234 and 8080 on this computer. Pick a model, try it, and
   choose *Use This Model*.

**AI → AI Preferences…** has everything else: more servers, a model for each
task, the context window, and the rules described below. The dot in the status
bar shows whether the chat model can be reached. **AI → Model Workbench…**
compares the speed and answers of your models on a few small prompts.

The agent needs a model that supports tool calls. Suggestions while typing need
one with fill-in-the-middle support, and are off until you choose a model for
them.

## Features

### Chat

`Ctrl+Shift+A` opens the panel. Just ask: with a model server on this computer,
the model finds and reads the files it needs, and knows which file is open.
Each file it reads is listed in the answer. This needs a model that supports
tool calls.

To point it at something, use **+**, **AI → Add Selection to Chat**, or write
`@src/main.cpp` or `@src/main.cpp:10-40`. For a server on another computer, and
for models without tool calls, this is the only way: they get what you add and
nothing else. The line above the message shows how much that is. Click it for
the exact text, and for what was left out and why.

Chat never changes files. A code block in an answer can be copied, inserted, or
reviewed as an edit.

### Inline edits

`Ctrl+Alt+E` takes an instruction for the selection, or for the whole file.
**Edit Current Symbol…** takes the function around the cursor. You see the
difference before anything changes, and one *Undo* takes it back. If the text
changed in the meantime, the edit is refused.

### Suggestions while typing

`Tab` accepts a suggestion, `Ctrl+Right` one word of it, and `Escape` dismisses
it. `Alt+\` asks for one right away. They can be turned off for each language.

### Agent

In *Agent* mode the model works in steps: it reads files, changes them and runs
tests and commands. It stops at the limits for steps, time and repeated tests, when it
repeats itself, or when you press *Stop*. You can send a correction while it
works. The activity list shows every tool call.

An edit can cover several files. They are changed together or not at all, and
you can leave files out. Each change makes a checkpoint, and *Revert this
change* restores the files. Checkpoints do not use Git, and your later edits
in other parts of a file are kept. What a command changed is not covered by a
checkpoint.

**The agent does this without asking you first.** The button next to the model's
name changes that:

| Choice | What happens |
|---|---|
| **Auto: all** | Edits, tests and commands happen right away. This is the default |
| **Auto: edits** | Files are changed right away. Tests and commands are asked |
| **Asks first** | You see every edit and command before it happens |

The diff of an automatic edit appears in the conversation, with *Revert this
change*. Your choice is saved for all projects. The rules for files, the limits
and the database questions stay the same. A command can do anything you can do,
so read [Permissions](#permissions), and choose *Asks first* for projects or
texts you do not trust.

### Switching models

Click the model's name below the message, or press `Ctrl+Alt+M`, to see
the models of all your servers and pick one. The conversation goes on with the
new model, and each answer names the model that wrote it. The line above the
message counts the tokens of the chat, in and out. Point at it for the numbers
of each model. Every step sends the conversation again, so the input grows
quickly. Chat and agent switch
together unless you chose different models for them in the preferences.

### Failing tests

Right-click a failed test and choose **Explain and Fix with AI…**. The agent
gets the failure, changes the code and runs that test again. With *Asks first*,
both wait for your approval.

### Debugging

When the program is paused, **AI → Explain This Failure…** collects the stack,
the variables that are visible and the code around the current line. You see
the text before it is sent. Values that look like credentials are hidden unless
you include them. The assistant does not evaluate expressions and does not
continue the program.

### Databases

Connect to a database, choose **Add → Database Schema** in the chat, and ask for
a query. The model gets table and column names, not rows. For an SQL block in the
answer, *Open as query* makes a draft in an editor. It does not run by itself.
If a draft may change data, Lightpad asks before running it.

Rows are only sent when you right-click a result and choose *Add selection to AI
chat*, or when you approve a query of the agent.

## What stays on your computer, and what can leave

**Offline only** is on by default. AI requests can then only go to `localhost`,
`127.0.0.0/8` and `::1`. The address is checked right before each request, and
redirects are not followed.

If you turn it off, you can add a server on another computer. Lightpad asks for
your consent to that address. Until you withdraw it, these can be sent there:

- your messages, and earlier messages of the same chat,
- the context listed for a message,
- for inline edits, the text to change with some code around it,
- for suggestions, up to 6000 characters before and 2000 after the cursor, as
  you type,
- what the agent's tools return: file contents, search results, problems, test
  and command output, and database results you approved.

Lightpad collects no usage data, and does not send anything to its developers.

Three things are outside these rules:

- **The model server.** It is a separate program. It may have cloud models or
  network access of its own.
- **Commands and tests of the agent**, and **plugins and MCP servers** that
  you turn on. They run with your rights and can use the network.
- **Other parts of Lightpad.** Git, databases, language servers and package
  managers connect where you tell them to.

### Files that are not shared

- Files that usually hold credentials, such as `.env`, `*.pem`, `id_rsa` and
  `secrets.*`.
- Files ignored by `.gitignore` or `.aiignore`, and build folders.
- Everything outside the project folder, also through links.
- Files above the size limit (256 KB).

You can change the lists under *Project files*. Text that looks like a password,
token or private key is replaced before it is sent. This works by pattern and
will miss some, so do not rely on it.

### API keys

For servers that need a key, name an environment variable, or type a key that is
forgotten when Lightpad closes. Keys are not written to the settings. A key is
not sent over an unencrypted connection to another computer.

### What is stored

In the data folder ([INSTALL.md](INSTALL.md#remove)), under `Lightpad/ai`:

| | Contents | Limit |
|---|---|---|
| `chats` | Messages and names of the attached files, not their contents | 100 for each project |
| `checkpoints` | The changed files before and after | 50 |
| `benchmarks.json` | Workbench results | |

The files are not encrypted. Answers can quote your code. Turn off *Keep chats
when Lightpad closes* to store none; the same page deletes chats and
checkpoints.

## Permissions

| Tool | Default | Without asking |
|---|---|---|
| Read files, list, search, problems, symbols | Allowed | Always |
| Edit files | As in the panel | With *Auto: edits* or *Auto: all* |
| Run tests | As in the panel | With *Auto: all* |
| Run a command | As in the panel | With *Auto: all* |
| Read a database schema | Ask | Never |
| Run SQL | Ask; twice if it may change data | Never |
| Tools of plugins and MCP servers | Ask | Never |

In the preferences, any of them can be denied, or set to always ask.

Text in files or test output may try to instruct the model, and a command is
not confined to the project. With *Auto: all*, the default, nobody looks at a
command before it runs, and *Revert this change* does not undo what it did. Use
it in projects you could restore, for example from Git, and with text you
trust. Otherwise choose *Asks first*.

## Limits

- Small models make mistakes, invent functions and miscount lines. Review their
  edits.
- Token counts are estimates.
- A server that loads a large model may take minutes for the first words. Raise
  *Wait for the first words* if requests time out. Before the first suggestion,
  Lightpad loads the model with a request that has none of your code.

## Problems

| Message or symptom | What to do |
|---|---|
| No server was found | Start it: `ollama serve`, then look again |
| The model is missing | `ollama pull <model>`, then *Connect* in the preferences |
| The answer was cut off | Raise *Longest answer*. Models that reason first, such as Qwen3, need 8192 or more |
| No suggestions | Choose a *Completion* model with fill-in-the-middle support |
| The agent only talks | The model may not support tool calls; try another |
| Answers ignore the context | Raise *Context window to use*, within your memory |

Developers: [AI_EXTENSIONS.md](AI_EXTENSIONS.md) describes the interface for
servers and tools, and [AI_RELEASE_CHECKLIST.md](AI_RELEASE_CHECKLIST.md) the
check before a release.
