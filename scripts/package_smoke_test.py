#!/usr/bin/env python3
"""Checks an installed or packaged Lightpad: editor basics and the AI workflow.

Usage: package_smoke_test.py <path-to-Lightpad>

Plays a small Ollama server on the loopback interface, so no model, account or
network is needed. Lightpad runs with "--smoke-test", which keeps its settings
apart from the user's. Exit 2 (ctest SKIP) if the program is missing.
"""
import json
import pathlib
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def chat_messages(request):
    if request.get("tools") and request["messages"][-1]["role"] != "tool":
        edit = {"old_text": "world", "new_text": "there"}
        arguments = {
            "summary": "Greet",
            "files": [{"path": "hello.txt", "edits": [edit]}],
        }
        call = {"function": {"name": "propose_edit", "arguments": arguments}}
        yield {"content": "", "tool_calls": [call]}
    else:
        for piece in ("Hello ", "there."):
            yield {"content": piece}


class FakeOllama(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/api/tags":
            self.reply([{"models": [{"model": "smoke", "size": 1}]}])
        elif self.path == "/api/version":
            self.reply([{"version": "0.0.0"}])
        else:
            self.send_error(404)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        request = json.loads(self.rfile.read(length) or b"{}")
        if self.path == "/api/show":
            info = {"model_info": {"smoke.context_length": 8192}}
            info["capabilities"] = ["completion", "tools"]
            self.reply([info])
        elif self.path == "/api/chat":
            lines = [
                {"message": {"role": "assistant", **message}, "done": False}
                for message in chat_messages(request)
            ]
            end = {"message": {"role": "assistant", "content": ""}}
            self.reply(lines + [{**end, "done": True, "done_reason": "stop"}])
        else:
            self.send_error(404)

    def reply(self, lines):
        body = "".join(json.dumps(line) + "\n" for line in lines).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/x-ndjson")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_):
        pass


def main():
    if len(sys.argv) != 2 or not pathlib.Path(sys.argv[1]).exists():
        print("Lightpad was not found; skipping")
        return 2
    program = str(pathlib.Path(sys.argv[1]).resolve())
    server = ThreadingHTTPServer(("127.0.0.1", 0), FakeOllama)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_port}"

    version = subprocess.run(
        [program, "--version"], capture_output=True, text=True, timeout=60
    )
    print(version.stdout.strip())
    if version.returncode != 0 or "Lightpad" not in version.stdout:
        print(f"FAIL --version\n{version.stdout}{version.stderr}")
        return 1

    with tempfile.TemporaryDirectory(prefix="lightpad-package-") as tmp:
        project = pathlib.Path(tmp) / "project"
        command = [program, "--smoke-test", str(project), "--model-server", url]
        try:
            result = subprocess.run(
                command, capture_output=True, text=True, timeout=120
            )
        except subprocess.TimeoutExpired as error:
            print(f"FAIL: no end after {error.timeout} s\n{error.stdout}")
            return 1
        report = project / "smoke-report.txt"
        print(report.read_text() if report.exists() else "No report was written.")
        if result.returncode != 0 or not report.exists():
            print(f"FAIL: exit code {result.returncode}\n{result.stderr[-4000:]}")
            return 1
    server.shutdown()
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
