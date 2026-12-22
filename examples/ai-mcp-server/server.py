#!/usr/bin/env python3
"""A sample MCP server with one read-only tool, for Lightpad's AI agent.

It uses only the standard library. Messages are JSON-RPC 2.0, one per line, on
standard input and output, so nothing else may be printed to standard output.
"""

import json
import sys

TOOLS = [
    {
        "name": "text_stats",
        "description": "Counts the lines, words and characters of a text.",
        "inputSchema": {
            "type": "object",
            "properties": {"text": {"type": "string"}},
            "required": ["text"],
            "additionalProperties": False,
        },
    }
]


def text_stats(arguments):
    text = arguments["text"]
    return (
        f"{len(text.splitlines())} lines, {len(text.split())} words, "
        f"{len(text)} characters"
    )


def handle(method, params):
    if method == "initialize":
        return {
            "protocolVersion": params.get("protocolVersion", "2025-06-18"),
            "capabilities": {"tools": {}},
            "serverInfo": {"name": "lightpad-sample", "version": "1.0"},
        }
    if method == "ping":
        return {}
    if method == "tools/list":
        return {"tools": TOOLS}
    if method == "tools/call":
        if params.get("name") != "text_stats":
            raise ValueError("unknown tool")
        text = text_stats(params.get("arguments", {}))
        return {"content": [{"type": "text", "text": text}]}
    raise LookupError(method)


def main():
    for line in sys.stdin:
        if not line.strip():
            continue
        request = json.loads(line)
        if "id" not in request:  # A notification needs no answer.
            continue
        answer = {"jsonrpc": "2.0", "id": request["id"]}
        try:
            answer["result"] = handle(request["method"], request.get("params", {}))
        except LookupError as error:
            answer["error"] = {"code": -32601, "message": f"no method {error}"}
        except Exception as error:  # Reported to the client, not fatal.
            answer["error"] = {"code": -32602, "message": str(error)}
        print(json.dumps(answer), flush=True)


if __name__ == "__main__":
    main()
