# Release check of the AI features

## 1. Automated tests

```bash
cmake -S . -B build -DBUILD_TESTS=ON && cmake --build build
ctest --test-dir build -j8 -R '^(Ai|PackageSmoke)' --output-on-failure
```

They use a scripted server on the loopback interface, so no model or network is
needed.

| Test | Covers |
|---|---|
| `AiProviderTests` | Ollama and OpenAI-compatible servers, cancelling, timeouts, the offline rule |
| `AiEditTests` | Differences, atomic changes, checkpoints, excluded paths |
| `AiAgentTests` | Context, permissions, limits, test repair |
| `AiFeatureTests` | Debugger, database, history, workbench, plugins and MCP |
| `AiGhostTextTests` | Suggestions while typing |
| `AiMainWindowTests` | The whole workflow in the real window |
| `PackageSmoke` | What the release workflow runs on each package |

## 2. No network

On Linux, run the same tests where only the loopback interface exists:

```bash
unshare --net --map-root-user sh -c '
  ip link set lo up
  ! ip route get 192.0.2.1 2>/dev/null &&
  ctest --test-dir build -j8 -R "^(Ai|PackageSmoke)" --output-on-failure'
```

If user namespaces are restricted, use `sudo unshare --net` and run ctest with
`sudo -u $USER`, as `.github/workflows/build-and-test.yml` does.

To see that Lightpad itself contacts nothing, start it with a new profile and
trace its connections. No `AF_INET` or `AF_INET6` line may appear before *Look
for Local Servers* is pressed, and then only `127.0.0.1` and `::1`:

```bash
XDG_CONFIG_HOME=$(mktemp -d) XDG_DATA_HOME=$(mktemp -d) \
  strace -f -e trace=connect,sendto build/App/Lightpad 2>&1 | grep AF_INET
```

Do this without opening a project, since language servers and Git can have
connections of their own.

## 3. Demonstration with a real model

This follows `AiMainWindowTests::testWholeWorkflow`. Use a copy of a small
project with tests.

1. Turn the network off. Start Lightpad with a new profile.
   *Expected: "Set Up AI" in the status bar, and no error.*
2. **AI → Set Up Local AI…**, look for servers, choose a model with tool calls.
   *Expected: a green dot and the model's name.*
3. Select a function, **AI → Add Selection to Chat**, and ask what it does.
   *Expected: the context list names the selection only; the answer streams and
   can be stopped.*
4. Mention `@.env`. *Expected: listed as left out, with the reason.*
5. Press `Ctrl+Alt+E` and describe a change. *Expected: a difference; the file
   changes on Apply, and one Undo restores it.*
   Ask about another file without adding it. *Expected: the model finds it.*
6. Switch to *Agent*, choose *Asks first*, and ask for a change in two files. *Expected: nothing is
   written before Apply.* Refuse once, then approve.
7. Let it run the tests. *Expected: the command is shown before it runs.*
8. Edit one of the files elsewhere, then *Revert this change*. *Expected: the
   agent's edit is gone and yours is still there.*
9. Stop the model server and ask again. *Expected: a clear error; the message
   and the files are unchanged.*
10. Restart Lightpad. *Expected: the chat is in History.*

## 4. Responsiveness

`AiMainWindowTests::testUiStaysResponsive` streams an answer of 1500 pieces as
fast as the loopback interface allows and prints the longest pause of the event
loop. `AiGhostTextTests::testTypingIsNotDelayed` covers typing.

| Date | Machine | Longest pause |
|---|---|---|
| 2026-12-22 | 20 threads, Linux, Qt 6.4.2, offscreen | 15 ms |

The test fails at 1500 ms, which leaves room for slow CI machines. Look into any
result above 100 ms on a desktop.

## 5. Packages

Run the *Release* workflow by hand to build and test all packages without
publishing. For a release, push a tag such as `v0.2.0`: packages are published
with `SHA256SUMS` only if every smoke test passed. A package can also be tested
locally:

```bash
python3 scripts/package_smoke_test.py path/to/Lightpad
```
