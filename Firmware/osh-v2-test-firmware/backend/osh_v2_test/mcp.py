"""Minimal MCP server (stdio, JSON-RPC 2.0) exposing the board to Claude. Talks to the backend over HTTP."""

from __future__ import annotations

import json
import os
import sys
import time

os.environ.setdefault("OSH_V2_TEST_SRC", "mcp")

from .cli import ensure_backend, http  # noqa: E402

TOOLS = [
    {
        "name": "board_command",
        "description": "Send one command to the OSH Vacuum V2 board (see Firmware/osh-v2-test-firmware/PROTOCOL.md). "
        "Examples: cmd='sw' args={'name':'mot','on':true}; cmd='i2c.scan'; cmd='dev.cmd' args={'dev':'imu','action':'range','g':4}; "
        "cmd='motsig.mode' args={'mode':'pwm'}. Backend commands start with 'bk.' (bk.connect, bk.status, bk.tests).",
        "inputSchema": {
            "type": "object",
            "properties": {"cmd": {"type": "string"}, "args": {"type": "object"}},
            "required": ["cmd"],
        },
    },
    {
        "name": "board_state",
        "description": "Latest telemetry (battery, switches, buttons, temperatures, tacho, motor signal), selected Qwiic devices with live values, recent events.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "board_connect",
        "description": "Connect the backend to the board via 'usb' or 'ble' (optional addr: serial port or BLE address).",
        "inputSchema": {"type": "object", "properties": {"via": {"type": "string", "enum": ["usb", "ble"]}, "addr": {"type": "string"}}, "required": ["via"]},
    },
    {
        "name": "board_test",
        "description": "Start a component test (name from bk.tests, e.g. 'akku', 'i2c', 'dev:imu') or 'check' for the full board check. "
        "Returns when the run finishes or when it waits for an operator answer; then call board_answer or ask the user.",
        "inputSchema": {"type": "object", "properties": {"name": {"type": "string"}}, "required": ["name"]},
    },
    {
        "name": "board_answer",
        "description": "Answer the pending test question (ok=true for yes; pass 'ask' = question id from board_test) and continue following the run. "
        "Steps that wait for hardware input (button press, touching a sensor) can only be skipped by answering, not passed.",
        "inputSchema": {"type": "object", "properties": {"ok": {"type": "boolean"}, "ask": {"type": "integer"}}, "required": ["ok"]},
    },
    {
        "name": "board_check",
        "description": "Run the full board check (all component tests and selected devices). Same as board_test name='check'.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "board_estop",
        "description": "Emergency stop: motor, brush, motor signal off.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "board_log",
        "description": "Shared command/event log (all clients: ui, cli, mcp).",
        "inputSchema": {"type": "object", "properties": {"n": {"type": "integer"}}},
    },
]

_port = 8765
_run: dict = {"run": None, "name": None, "seq": 0}


def _follow(max_s: float = 90) -> dict:
    steps, question = [], None
    end = time.time() + max_s
    while time.time() < end:
        r = http(_port, "/api/wait", {"after": _run["seq"], "timeout": 20}, timeout=30)
        _run["seq"] = r["seq"]
        for msg in r["msgs"]:
            if msg.get("t") != "test" or msg.get("run") != _run["run"]:
                continue
            st = msg.get("st")
            if st in ("pass", "fail", "skip"):
                steps.append(f"{st.upper()} {msg.get('name')}: {msg.get('step')} {msg.get('msg', '')}".strip())
                question = None  # an open question is resolved once a result follows
            elif st == "ask":
                question = {"text": msg.get("ask"), "ask": msg.get("ask_id"), "step": msg.get("step")}
            elif st == "done" and msg.get("name") == _run["name"]:
                return {"run": _run["run"], "done": True, "verdict": msg.get("verdict"), "steps": steps}
        if question:
            return {"run": _run["run"], "done": False, "steps": steps, "question": question}
    return {"run": _run["run"], "done": False, "steps": steps, "question": question}


def call(name: str, a: dict):
    if name == "board_command":
        req = {"cmd": a["cmd"], **(a.get("args") or {})}
        return http(_port, "/api/cmd", req, timeout=40)
    if name == "board_state":
        return http(_port, "/api/state")
    if name == "board_connect":
        return http(_port, "/api/cmd", {"cmd": "bk.connect", "via": a["via"], "addr": a.get("addr")}, timeout=40)
    if name == "board_test":
        n = a["name"]
        _run["seq"] = http(_port, "/api/seq")["seq"]
        res = http(_port, "/api/cmd", {"cmd": "bk.check"} if n == "check" else {"cmd": "bk.test", "name": n})
        if not res.get("ok"):
            return res
        _run.update(run=res["data"]["run"], name=n)
        return _follow()
    if name == "board_answer":
        res = http(_port, "/api/cmd", {"cmd": "bk.answer", "ok": bool(a["ok"]), "ask": a.get("ask")})
        out = _follow()
        out["answer"] = res.get("data")
        return out
    if name == "board_check":
        return call("board_test", {"name": "check"})
    if name == "board_estop":
        return http(_port, "/api/cmd", {"cmd": "estop"})
    if name == "board_log":
        return http(_port, f"/api/log?n={int(a.get('n', 50))}")
    raise ValueError(f"unknown tool {name}")


def serve_stdio(port: int) -> None:
    global _port
    _port = port
    ensure_backend(port)
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except json.JSONDecodeError:
            continue
        mid, method = msg.get("id"), msg.get("method")
        if mid is None:
            continue  # notification
        try:
            if method == "initialize":
                result = {
                    "protocolVersion": msg.get("params", {}).get("protocolVersion", "2025-06-18"),
                    "capabilities": {"tools": {}},
                    "serverInfo": {"name": "osh-v2-test", "version": "0.1.0"},
                }
            elif method == "tools/list":
                result = {"tools": TOOLS}
            elif method == "tools/call":
                p = msg.get("params", {})
                try:
                    out = call(p.get("name"), p.get("arguments") or {})
                    result = {"content": [{"type": "text", "text": json.dumps(out, ensure_ascii=False)}]}
                except Exception as e:
                    result = {"content": [{"type": "text", "text": str(e)}], "isError": True}
            elif method == "ping":
                result = {}
            else:
                raise ValueError(f"method not found: {method}")
            resp = {"jsonrpc": "2.0", "id": mid, "result": result}
        except Exception as e:
            resp = {"jsonrpc": "2.0", "id": mid, "error": {"code": -32601, "message": str(e)}}
        sys.stdout.write(json.dumps(resp, ensure_ascii=False) + "\n")
        sys.stdout.flush()
