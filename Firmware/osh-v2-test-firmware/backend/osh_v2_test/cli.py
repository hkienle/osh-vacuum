"""Command line: `osh-v2-test` starts the backend + UI; subcommands talk to a running backend over HTTP."""

from __future__ import annotations

import argparse
import asyncio
import json
import os
import subprocess
import sys
import time
import urllib.error
import urllib.request
import webbrowser
from pathlib import Path

from . import DEFAULT_PORT

BASE = Path(__file__).resolve().parents[1]
LOGDIR = BASE / "logs"


def url(port: int, path: str) -> str:
    return f"http://127.0.0.1:{port}{path}"


def http(port: int, path: str, body: dict | None = None, timeout: float = 30) -> dict:
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request(url(port, path), data=data, method="POST" if data else "GET",
                                 headers={"Content-Type": "application/json", "X-Source": os.environ.get("OSH_V2_TEST_SRC", "cli")})
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read())


def running(port: int) -> bool:
    try:
        http(port, "/api/state", timeout=1)
        return True
    except Exception:
        return False


def ensure_backend(port: int, sim: bool = False) -> None:
    if running(port):
        return
    LOGDIR.mkdir(exist_ok=True)
    args = [sys.executable, "-m", "osh_v2_test", "serve", "--port", str(port), "--no-browser"]
    if sim:
        args.append("--sim")
    with open(LOGDIR / "backend.out", "a") as out:
        subprocess.Popen(args, cwd=BASE, stdout=out, stderr=out, start_new_session=True)
    for _ in range(50):
        if running(port):
            return
        time.sleep(0.2)
    sys.exit("Backend startet nicht, siehe logs/backend.out")


def parse_value(v: str):
    if v in ("true", "on", "an"):
        return True
    if v in ("false", "off", "aus"):
        return False
    try:
        return json.loads(v)
    except json.JSONDecodeError:
        return v


def build_request(words: list[str]) -> dict:
    if len(words) == 1 and words[0].lstrip().startswith("{"):
        return json.loads(words[0])
    req: dict = {"cmd": words[0]}
    for w in words[1:]:
        if "=" not in w:
            sys.exit(f"Argument ohne '=': {w}  (Form: cmd key=value …)")
        k, v = w.split("=", 1)
        req[k] = parse_value(v)
    return req


def print_json(obj) -> None:
    print(json.dumps(obj, indent=2, ensure_ascii=False))


def follow_run(port: int, run: int, name: str, after: int) -> int:
    """Follow a test run in the terminal; answer questions interactively if stdin is a TTY."""
    seq = after
    while True:
        try:
            r = http(port, "/api/wait", {"after": seq, "timeout": 30}, timeout=40)
        except urllib.error.URLError:
            continue
        seq = r["seq"]
        for msg in r["msgs"]:
            if msg.get("t") == "steps":
                for row in msg.get("rows", [])[-1:]:
                    print(f"  {row['set']:>8}  {row.get('i')} A  {row.get('p')} W  {row.get('rpm')} rpm")
                if msg.get("st") == "done":
                    return 0
                continue
            if msg.get("run") != run:
                continue
            st = msg.get("st")
            if st == "ask":
                q = msg.get("ask")
                if sys.stdin.isatty():
                    a = input(f"? {q} [j/n] ").strip().lower()
                    http(port, "/api/cmd", {"cmd": "bk.answer", "run": run, "ask": msg.get("ask_id"),
                                            "ok": a in ("j", "y", "ja", "yes", "")})
                else:
                    print(f"? {q}  (antworten: osh-v2-test answer j|n)", flush=True)
            elif st in ("pass", "fail", "skip"):
                mark = {"pass": "✓", "fail": "✗", "skip": "–"}[st]
                print(f"  {mark} {msg.get('name')}: {msg.get('step')}  {msg.get('msg', '')}", flush=True)
            elif st == "done" and msg.get("name") == name:
                v = msg.get("verdict") or ("PASS" if msg.get("pass") else "FAIL")
                print(v)
                return {"PASS": 0, "FAIL": 1}.get(v, 2)


def main() -> None:
    p = argparse.ArgumentParser(prog="osh-v2-test", description="osh-v2-test-firmware: Main PCB V2 testen")
    p.add_argument("--port", type=int, default=DEFAULT_PORT)
    sub = p.add_subparsers(dest="sub")

    s = sub.add_parser("serve", help="Backend starten (Standard ohne Unterbefehl, öffnet den Browser)")
    s.add_argument("--no-browser", action="store_true")
    s.add_argument("--sim", action="store_true", help="simulierte Platine statt USB/BLE")
    s.add_argument("--connect", choices=["usb", "ble"], help="gleich verbinden")

    c = sub.add_parser("cmd", help="Befehl an die Platine: osh-v2-test cmd sw name=mot on=true")
    c.add_argument("words", nargs="+")
    sub.add_parser("state", help="letzter Zustand (Telemetrie, Geräte)")
    sub.add_parser("status", help="Verbindungsstatus")
    cn = sub.add_parser("connect", help="verbinden: usb oder ble [Adresse/Port]")
    cn.add_argument("via", choices=["usb", "ble"])
    cn.add_argument("addr", nargs="?")
    sub.add_parser("disconnect")
    sub.add_parser("scan", help="Bluetooth-Platinen suchen")
    sub.add_parser("tests", help="verfügbare Tests")
    t = sub.add_parser("test", help="einen Test ausführen")
    t.add_argument("name")
    sub.add_parser("check", help="Platinen-Check (alle Tests)")
    a = sub.add_parser("answer", help="offene Prüffrage beantworten")
    a.add_argument("yn", choices=["j", "n", "y", "ja", "nein", "yes", "no"])
    sub.add_parser("abort", help="laufenden Test abbrechen (und Not-Aus)")
    sub.add_parser("report", help="letzten Prüfbericht ausgeben")
    lg = sub.add_parser("log", help="gemeinsames Log")
    lg.add_argument("-n", type=int, default=50)
    sub.add_parser("estop", help="Not-Aus")
    sub.add_parser("mcp", help="MCP-Server über stdio (für Claude)")

    args = p.parse_args()
    port = args.port

    if args.sub in (None, "serve"):
        from aiohttp import web

        from .hub import Hub
        from .server import make_app

        sim = getattr(args, "sim", False)
        hub = Hub(LOGDIR, sim=sim)
        app = make_app(hub)
        if not getattr(args, "no_browser", False):
            webbrowser.open(url(port, "/"))
        connect = getattr(args, "connect", None)
        if connect:
            async def _auto(_app):
                asyncio.ensure_future(hub.connect(connect))
            app.on_startup.append(_auto)
        print(f"osh-v2-test läuft auf {url(port, '/')}" + (" (Simulation)" if sim else ""))
        web.run_app(app, host="127.0.0.1", port=port, print=None)
        return

    if args.sub == "mcp":
        from .mcp import serve_stdio

        serve_stdio(port)
        return

    ensure_backend(port)
    if args.sub == "cmd":
        res = http(port, "/api/cmd", build_request(args.words))
        print_json(res)
        sys.exit(0 if res.get("ok") else 1)
    if args.sub == "state":
        print_json(http(port, "/api/state"))
    elif args.sub == "status":
        print_json(http(port, "/api/cmd", {"cmd": "bk.status"}))
    elif args.sub == "connect":
        print_json(http(port, "/api/cmd", {"cmd": "bk.connect", "via": args.via, "addr": args.addr}, timeout=40))
    elif args.sub == "disconnect":
        print_json(http(port, "/api/cmd", {"cmd": "bk.disconnect"}))
    elif args.sub == "scan":
        print_json(http(port, "/api/cmd", {"cmd": "bk.ble_scan"}, timeout=20))
    elif args.sub == "tests":
        for t_ in http(port, "/api/cmd", {"cmd": "bk.tests"})["data"]:
            print(f"{t_['name']:<16} {t_['label']}  ({t_['needs']})")
    elif args.sub in ("test", "check"):
        req = {"cmd": "bk.check"} if args.sub == "check" else {"cmd": "bk.test", "name": args.name}
        after = http(port, "/api/seq")["seq"]
        res = http(port, "/api/cmd", req)
        if not res.get("ok"):
            sys.exit(res.get("err"))
        sys.exit(follow_run(port, res["data"]["run"], "check" if args.sub == "check" else args.name, after))
    elif args.sub == "answer":
        pend = http(port, "/api/cmd", {"cmd": "bk.pending"}).get("data")
        if not pend:
            sys.exit("keine offene Frage")
        print_json(http(port, "/api/cmd", {"cmd": "bk.answer", "run": pend["run"], "ask": pend["ask"],
                                           "ok": args.yn in ("j", "y", "ja", "yes")}))
    elif args.sub == "abort":
        print_json(http(port, "/api/cmd", {"cmd": "bk.abort"}))
    elif args.sub == "report":
        print(http(port, "/api/cmd", {"cmd": "bk.report"})["data"]["markdown"])
    elif args.sub == "log":
        for e in http(port, f"/api/log?n={args.n}"):
            ts = time.strftime("%H:%M:%S", time.localtime(e.get("ts", 0)))
            if e.get("t") == "cmdlog":
                r = e["res"]
                print(f"{ts} [{e['src']}] {json.dumps(e['req'], ensure_ascii=False)} -> {'ok' if r.get('ok') else r.get('err')}")
            else:
                print(f"{ts} {json.dumps(e, ensure_ascii=False)}")
    elif args.sub == "estop":
        print_json(http(port, "/api/cmd", {"cmd": "estop"}))
