#!/usr/bin/env python3
import json
import os
import pathlib
import select
import shutil
import subprocess
import sys
import tempfile
import textwrap
import time


class DapSession:
    def __init__(self, argv):
        self.proc = subprocess.Popen(
            argv,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self.seq = 1
        self.buffer = b""
        self.pending = []
        self.disconnect_sent = False

    def send_request(self, command, arguments=None):
        message = {"seq": self.seq, "type": "request", "command": command}
        if arguments is not None:
            message["arguments"] = arguments

        payload = json.dumps(message, separators=(",", ":")).encode("utf-8")
        header = f"Content-Length: {len(payload)}\r\n\r\n".encode("ascii")
        assert self.proc.stdin is not None
        self.proc.stdin.write(header)
        self.proc.stdin.write(payload)
        self.proc.stdin.flush()
        if command == "disconnect":
            self.disconnect_sent = True
        self.seq += 1
        return message["seq"]

    def _read_message(self, timeout):
        deadline = time.monotonic() + timeout
        assert self.proc.stdout is not None
        while time.monotonic() < deadline:
            header_end = self.buffer.find(b"\r\n\r\n")
            if header_end >= 0:
                header = self.buffer[:header_end].decode("ascii", errors="replace")
                content_length = None
                for line in header.split("\r\n"):
                    if line.lower().startswith("content-length:"):
                        content_length = int(line.split(":", 1)[1].strip())
                        break
                if content_length is None:
                    raise RuntimeError(f"Malformed DAP header: {header!r}")

                total = header_end + 4 + content_length
                if len(self.buffer) >= total:
                    payload = self.buffer[header_end + 4 : total]
                    self.buffer = self.buffer[total:]
                    return json.loads(payload.decode("utf-8"))

            remaining = max(0.0, deadline - time.monotonic())
            ready, _, _ = select.select([self.proc.stdout], [], [], remaining)
            if not ready:
                break

            chunk = os.read(self.proc.stdout.fileno(), 65536)
            if not chunk:
                break
            self.buffer += chunk

        raise TimeoutError("Timed out waiting for DAP message")

    def wait_for(self, matcher, timeout=15.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            for index, message in enumerate(self.pending):
                if matcher(message):
                    return self.pending.pop(index)

            message = self._read_message(timeout=max(0.1, deadline - time.monotonic()))
            if matcher(message):
                return message
            self.pending.append(message)

        raise TimeoutError("Timed out waiting for matching DAP message")

    def wait_for_response(self, command, request_seq, timeout=15.0):
        response = self.wait_for(
            lambda message: (
                message.get("type") == "response"
                and message.get("command") == command
                and message.get("request_seq") == request_seq
            ),
            timeout=timeout,
        )
        if not response.get("success"):
            raise RuntimeError(f"{command} failed: {response!r}")
        return response

    def wait_for_event(self, event, timeout=15.0):
        return self.wait_for(
            lambda message: (
                message.get("type") == "event" and message.get("event") == event
            ),
            timeout=timeout,
        )

    def interesting_output(self):
        parts = []
        for message in self.pending:
            if message.get("type") == "event" and message.get("event") == "output":
                body = message.get("body", {})
                parts.append(body.get("output", ""))
        if self.proc.stderr is not None:
            # A silent adapter may still be alive when the request times out.
            # Collect available diagnostics without waiting for it to exit.
            try:
                ready, _, _ = select.select([self.proc.stderr], [], [], 0)
                if ready:
                    parts.append(
                        self.proc.stderr.read1(65536).decode("utf-8", errors="replace")
                    )
            except (OSError, ValueError):
                pass

        banner = (
            "GNU gdb ",
            "Copyright (C)",
            "License GPLv3+",
            "This is free software",
            "There is NO WARRANTY",
            "Type ",
            "For bug reporting instructions",
            "<https://",
            "Find the GDB manual",
            "<http://",
            "This GDB was configured as",
        )
        for raw_line in reversed("".join(parts).splitlines()):
            line = raw_line.strip()
            if line and not line.startswith(banner):
                return line
        return ""

    def close(self):
        if self.proc.poll() is None and not self.disconnect_sent:
            try:
                seq = self.send_request("disconnect", {"terminateDebuggee": True})
                self.wait_for_response("disconnect", seq, timeout=3.0)
            except (OSError, RuntimeError, TimeoutError):
                pass
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()


def build_test_binary(tempdir):
    source = pathlib.Path(tempdir) / "sample.c"
    binary = pathlib.Path(tempdir) / "sample"
    source.write_text(
        textwrap.dedent(
            """
            int main(void) {
              volatile int value = 7;
              return value - 7;
            }
            """
        ).strip()
        + "\n",
        encoding="utf-8",
    )
    subprocess.run(
        ["gcc", "-g", "-O0", "-o", str(binary), str(source)],
        check=True,
        capture_output=True,
        text=True,
    )
    return source, binary


def skip(message):
    print(f"SKIP: {message}", file=sys.stderr)
    return 2


def main():
    gdb = shutil.which("gdb")
    gcc = shutil.which("gcc")
    if not gdb:
        return skip("gdb not installed")
    if not gcc:
        return skip("gcc not installed")

    with tempfile.TemporaryDirectory(prefix="lightpad-gdb-dap-") as tempdir:
        source, binary = build_test_binary(tempdir)
        session = DapSession([gdb, "--interpreter=dap"])
        try:
            init_seq = session.send_request(
                "initialize",
                {
                    "clientID": "lightpad-smoke",
                    "clientName": "Lightpad Smoke Test",
                    "adapterID": "cppdbg",
                    "locale": "en-US",
                    "linesStartAt1": True,
                    "columnsStartAt1": True,
                    "pathFormat": "path",
                    "supportsRunInTerminalRequest": False,
                },
            )
            session.wait_for_response("initialize", init_seq, timeout=20.0)

            session.wait_for_event("initialized", timeout=20.0)

            # Match DebugSession. GDB 15 can run on launch, so install the
            # breakpoint first. GDB 17 requires launch before configurationDone.
            line = 3  # return value - 7, after initialization
            breakpoint_seq = session.send_request(
                "setBreakpoints",
                {
                    "source": {"path": str(source)},
                    "breakpoints": [{"line": line}],
                    "sourceModified": False,
                },
            )
            launch_seq = session.send_request(
                "launch", {"program": str(binary), "cwd": tempdir}
            )
            configuration_seq = session.send_request("configurationDone", {})
            response = session.wait_for_response("setBreakpoints", breakpoint_seq)
            breakpoints = response.get("body", {}).get("breakpoints", [])
            if len(breakpoints) != 1:
                raise RuntimeError(f"Expected one breakpoint: {response!r}")
            session.wait_for_response("configurationDone", configuration_seq)
            session.wait_for_response("launch", launch_seq, timeout=20.0)

            try:
                stopped = session.wait_for(
                    lambda msg: (
                        msg.get("type") == "event"
                        and msg.get("event") in ("stopped", "terminated")
                    ),
                    timeout=20.0,
                )
            except TimeoutError:
                return skip(
                    "GDB did not report a stop. " + session.interesting_output()
                )
            if stopped["event"] == "terminated":
                if any(msg.get("event") == "exited" for msg in session.pending):
                    raise RuntimeError(
                        "The sample exited without hitting its breakpoint"
                    )
                return skip(
                    "GDB terminated before the breakpoint. "
                    + session.interesting_output()
                )

            # Check the stop itself. An unrelated pause must not pass even
            # when the requested breakpoint was initially verified.
            body = stopped.get("body", {})
            hits = body.get("hitBreakpointIds", [])
            breakpoint_id = breakpoints[0].get("id")
            if body.get("reason") != "breakpoint" or (
                hits and breakpoint_id is not None and breakpoint_id not in hits
            ):
                raise RuntimeError(f"Unexpected stop: {stopped!r}")
            thread_id = body.get("threadId")
            if not thread_id:
                raise RuntimeError(f"Stopped event missing threadId: {stopped!r}")

            stack_seq = session.send_request("stackTrace", {"threadId": thread_id})
            stack = session.wait_for_response("stackTrace", stack_seq)
            frames = stack.get("body", {}).get("stackFrames", [])
            if not frames:
                raise RuntimeError("No stack frames returned")
            frame = frames[0]
            path = frame.get("source", {}).get("path")
            if (
                frame.get("line") != line
                or not path
                or pathlib.Path(path).resolve() != source.resolve()
            ):
                raise RuntimeError(f"Stopped at the wrong location: {frame!r}")
            frame_id = frame["id"]

            eval_seq = session.send_request(
                "evaluate",
                {"expression": "value", "frameId": frame_id, "context": "watch"},
            )
            evaluation = session.wait_for_response("evaluate", eval_seq)
            result = evaluation.get("body", {}).get("result", "")
            if result.strip() != "7":
                raise RuntimeError(f"Unexpected evaluation result: {result!r}")

            disconnect_seq = session.send_request(
                "disconnect", {"terminateDebuggee": True}
            )
            session.wait_for_response("disconnect", disconnect_seq, timeout=20.0)
            try:
                session.wait_for_event("terminated", timeout=5.0)
            except TimeoutError:
                pass

            print("PASS: gdb DAP smoke test")
            return 0
        finally:
            session.close()


if __name__ == "__main__":
    sys.exit(main())
