# AI providers, tools and MCP servers

There are two ways to extend the [AI assistant](AI_ASSISTANT.md):

- a **plugin**, a C++ library that adds model servers or tools, and
- an **MCP server**, a separate program in any language that adds tools.

Both are off until the user turns on *Allow plugins and MCP servers* in the AI
preferences.

## What the user can expect

| | Plugin | MCP server |
|---|---|---|
| Runs | Inside Lightpad, with the user's rights | As its own process, with the user's rights |
| Starts | When extensions are on | Only when the user presses *Start* |
| Told about the project | Its folder, with an approved call | Nothing |
| Environment | Lightpad's | `PATH` and similar basics, and the variables the user listed |

**Neither is a sandbox.** A plugin can do anything Lightpad can, and an MCP
server anything a program can. Only install those you trust. The rules below hold
for what goes through the interface:

- Each tool call needs the user's approval, also when the tool says it only
  reads. No setting changes that.
- Arguments are checked against the tool's JSON Schema first.
- Results are cut to 24000 characters, and known credential patterns are
  removed, before the model sees them.
- Requests made with `send()` follow the offline rule and only go to the address
  of the user's connection.

## Write a plugin

The interface is one header, [`App/ai/iaiextension.h`](../App/ai/iaiextension.h).
It needs QtCore only, and a plugin does not link against Lightpad.
[`examples/ai-extension`](../examples/ai-extension) has a read-only tool and a
provider:

```bash
cmake -S examples/ai-extension -B build-example
cmake --build build-example
mkdir -p ~/.local/share/Lightpad/Lightpad/plugins
cp build-example/libsampleaiextension.so ~/.local/share/Lightpad/Lightpad/plugins/
```

Build with the compiler and a Qt version that fit the Lightpad you use: the same
major version, and a minor version that is not newer.

### Tools

`tools()` describes them and `callTool()` runs one approved call.

- Names have letters, digits, `_` and `-`. A name that is taken is refused.
- Give a string argument `"format": "workspace-path"` if it is a file. Lightpad
  then makes sure that it is in the project and not excluded from AI use.
- Call `finish()` once, on the main thread. Do long work elsewhere, and stop
  when `isCancelled()` is true.

### Model servers

`providers()` lists server types, which appear in the *Add Server* dialog.
`request()` answers two kinds of request:

| `kind()` | `done()` gets |
|---|---|
| `models` | `{"models": [{"id", "context_length", "tools"}]}` |
| `chat` | `{"tool_calls": [{"id", "name", "arguments"}], "prompt_tokens", "output_tokens"}`, all optional; the text goes to `text()` as it arrives |

Use `send()` for HTTP. A socket of your own would bypass the offline rule. End
each request with `done()` or `fail()`. Extension servers can be used for chat,
edits and the agent, not for suggestions while typing.

### Compatibility

`AiExtensionApiVersion` (now 1) is increased when a change to the header breaks
existing plugins. A plugin that reports another version is not used, and the
preferences say so. The interface identifier ends in the same version. The
sample is compiled and loaded by `AiFeatureTests`, which also covers the version
check, name conflicts and approval, so an accidental change is noticed.

## Write an MCP server

Lightpad speaks JSON-RPC 2.0, one message per line, over standard input and
output. It uses `initialize`, `tools/list` and `tools/call`; resources, prompts
and HTTP servers are not supported.
[`examples/ai-mcp-server/server.py`](../examples/ai-mcp-server/server.py) needs
only Python. Add it in the AI preferences with *Add MCP Server…* and the command
`python3 /path/to/server.py`, then press *Start*.

- Print nothing else to standard output. Errors go to standard error.
- A message may have at most 4 MB.
- The server starts in an empty folder. To give it a token, let the user list
  the variable's name under *Environment*.

## When something does not load

The list in the AI preferences shows each extension with its state and the
reason for a failure, such as a missing library, another interface version or a
program that ended. The rest of Lightpad goes on working. After a plugin was
replaced, restart Lightpad: libraries stay loaded until then.
