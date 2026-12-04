"""Hub: owns the link to the board, routes requests, keeps the latest state, fans out to clients."""

from __future__ import annotations

import asyncio
import json
import time
from collections import deque
from pathlib import Path
from typing import Any, Awaitable, Callable

from .links import BleLink, Link, SerialLink, ble_scan, find_usb_ports

Listener = Callable[[dict], Awaitable[None] | None]


class Hub:
    def __init__(self, logdir: Path, sim: bool = False):
        self.logdir = logdir
        self.logdir.mkdir(parents=True, exist_ok=True)
        self.sim = sim
        self.link: Link | None = None
        self.via: str | None = None
        self.addr: str | None = None
        self.want_connected = False
        self.pending: dict[int, asyncio.Future] = {}
        self.next_id = 1
        self.listeners: set[Listener] = set()
        self.tel: dict | None = None
        self.hello: dict | None = None
        self.devices: list[dict] = []
        self.dev_values: dict[str, dict] = {}
        self.log: deque[dict] = deque(maxlen=3000)
        self.events: deque[dict] = deque(maxlen=500)
        self.event_waiters: list[tuple[Callable[[dict], bool], asyncio.Future]] = []
        self.last_error = ""
        self._logfile = open(self.logdir / time.strftime("session-%Y%m%d-%H%M%S.jsonl"), "a", buffering=1)
        self._tasks: list[asyncio.Task] = []
        self._open_lock: asyncio.Lock | None = None
        self._gen = 0  # bumped by connect()/disconnect(); an open that started under an older target is discarded
        self.tests = None  # set by server (TestRunner)
        self.run_msgs: deque[tuple[int, dict]] = deque(maxlen=2000)  # test/steps messages with sequence numbers
        self.run_seq = 0
        self._run_cond: asyncio.Condition | None = None

    # ------------------------------------------------------------------ fan-out
    def subscribe(self, fn: Listener) -> None:
        self.listeners.add(fn)

    def unsubscribe(self, fn: Listener) -> None:
        self.listeners.discard(fn)

    def publish(self, msg: dict) -> None:
        if msg.get("t") in ("test", "steps"):
            self.run_seq += 1
            self.run_msgs.append((self.run_seq, msg))
            asyncio.ensure_future(self._notify_run())
        for fn in list(self.listeners):
            try:
                r = fn(msg)
                if asyncio.iscoroutine(r):
                    asyncio.ensure_future(r)
            except Exception:
                pass

    def _record(self, entry: dict) -> None:
        entry.setdefault("ts", time.time())
        self.log.append(entry)
        try:
            self._logfile.write(json.dumps(entry, ensure_ascii=False) + "\n")
        except Exception:
            pass

    async def _notify_run(self) -> None:
        if self._run_cond is None:
            self._run_cond = asyncio.Condition()
        async with self._run_cond:
            self._run_cond.notify_all()

    async def run_messages(self, after: int, timeout: float) -> tuple[int, list[dict]]:
        """Test/steps messages with sequence > after; waits up to timeout if there are none yet."""
        if self._run_cond is None:
            self._run_cond = asyncio.Condition()
        def pending() -> list[tuple[int, dict]]:
            return [(q, m) for q, m in self.run_msgs if q > after]
        if not pending():
            try:
                async with self._run_cond:
                    await asyncio.wait_for(self._run_cond.wait_for(lambda: bool(pending())), timeout)
            except asyncio.TimeoutError:
                pass
        got = pending()
        return (got[-1][0] if got else after), [m for _, m in got]

    # ------------------------------------------------------------------ status
    def status(self) -> dict:
        st = {
            "link": self.link.kind if self.link else "none",
            "want": self.via if self.want_connected else None,
            "error": self.last_error,
            "clients": len(self.listeners),
            "hello": self.hello,
        }
        if self.link:
            st.update(self.link.info())
            st["link"] = self.link.kind
        return st

    def snapshot(self) -> dict:
        return {
            "status": self.status(),
            "tel": self.tel,
            "devices": self.devices,
            "dev": self.dev_values,
            "events": list(self.events)[-50:],
        }

    def _publish_status(self) -> None:
        self.publish({"t": "bk", **self.status()})

    # ------------------------------------------------------------------ connection
    async def connect(self, via: str, addr: str | None = None) -> dict:
        await self.disconnect(keep_wanted=False)
        self._gen += 1
        self.via, self.addr = via, addr
        self.want_connected = True
        await self._open()
        return self.status()

    async def _open(self) -> None:
        if self._open_lock is None:
            self._open_lock = asyncio.Lock()
        async with self._open_lock:
            if self.link:
                return  # another caller (connect / keepalive) already opened it
            gen = self._gen
            await self._open_locked()
            if gen != self._gen or not self.want_connected:
                # target changed (connect/disconnect) while this open was in flight: drop the stale link
                link, self.link = self.link, None
                if link:
                    await link.close()
                if self.want_connected:
                    await self._open_locked()
                self._publish_status()

    async def _open_locked(self) -> None:
        if self.sim:
            from .sim import SimLink

            link: Link = SimLink(self._on_line, self._on_drop)
        elif self.via == "usb":
            link = SerialLink(self.addr, self._on_line, self._on_drop)
        elif self.via == "ble":
            link = BleLink(self.addr, self._on_line, self._on_drop)
        else:
            raise ValueError("via: usb|ble")
        try:
            await link.open()
        except Exception as e:
            self.last_error = str(e)
            self._publish_status()
            raise
        self.link = link
        self.last_error = ""
        self._publish_status()
        self._record({"t": "link", "msg": f"verbunden über {link.kind} ({link.name})"})
        try:
            self.hello = (await self.request({"cmd": "hello"}, src="bk"))["data"]
            self.devices = (await self.request({"cmd": "dev.list"}, src="bk"))["data"]["devices"]
        except Exception as e:
            self.last_error = f"keine Antwort von der Firmware: {e}"
        self._publish_status()

    async def disconnect(self, keep_wanted: bool = False) -> None:
        if not keep_wanted:
            self.want_connected = False
            self._gen += 1
        link, self.link = self.link, None
        if link:
            await link.close()
            self._record({"t": "link", "msg": "getrennt"})
        # forget board state so tests never act on stale telemetry
        self.tel = None
        self.dev_values = {}
        for fut in self.pending.values():
            if not fut.done():
                fut.set_exception(ConnectionError("Verbindung getrennt"))
        self.pending.clear()
        self._publish_status()

    def _on_drop(self, why: str) -> None:
        self.last_error = why
        self._record({"t": "link", "msg": why})
        asyncio.ensure_future(self.disconnect(keep_wanted=True))

    async def _keepalive(self) -> None:
        """Heartbeat while connected, auto-reconnect while wanted."""
        while True:
            await asyncio.sleep(1.0)
            if self.link:
                try:
                    await self.request({"cmd": "hb"}, src="bk", timeout=2, log=False)
                except Exception:
                    pass
            elif self.want_connected and self.via:
                try:
                    await self._open()
                except Exception:
                    await asyncio.sleep(1.0)

    def start(self) -> None:
        self._tasks.append(asyncio.ensure_future(self._keepalive()))

    async def usb_ports(self) -> list[dict]:
        return find_usb_ports()

    async def ble_scan(self) -> list[dict]:
        if self.sim:
            return [{"name": "OSH-V2-SIM0", "addr": "SIM", "rssi": -48}]
        return await ble_scan()

    # ------------------------------------------------------------------ requests
    async def request(self, req: dict, src: str = "ui", timeout: float = 5.0, log: bool = True) -> dict:
        if not self.link:
            raise ConnectionError("keine Verbindung zur Platine")
        rid = self.next_id
        self.next_id += 1
        out = {k: v for k, v in req.items() if k != "id"}
        out["id"] = rid
        fut = asyncio.get_running_loop().create_future()
        self.pending[rid] = fut
        try:
            await self.link.write(json.dumps(out, separators=(",", ":")))
            res = await asyncio.wait_for(fut, timeout)
        except asyncio.TimeoutError:
            res = {"ok": False, "err": "Zeitüberschreitung"}
        except Exception as e:
            res = {"ok": False, "err": str(e)}
        finally:
            self.pending.pop(rid, None)
        res = dict(res)
        res.pop("id", None)
        if req.get("cmd") == "dev.set" and res.get("ok"):
            self.devices = res.get("data", {}).get("devices", self.devices)
        if req.get("cmd") == "dev.list" and res.get("ok"):
            self.devices = res["data"]["devices"]
        if log:
            entry = {"t": "cmdlog", "src": src, "req": {k: v for k, v in req.items() if k != "id"}, "res": res}
            self._record(dict(entry))
            self.publish({**entry, "ts": time.time()})
        return res

    def _on_line(self, line: str) -> None:
        try:
            msg = json.loads(line)
        except json.JSONDecodeError:
            self._record({"t": "raw", "line": line[:300]})
            return
        if "id" in msg and isinstance(msg.get("id"), int) and "t" not in msg:
            fut = self.pending.get(msg["id"])
            if fut and not fut.done():
                fut.set_result(msg)
            return
        t = msg.get("t")
        if t == "tel":
            self.tel = msg
        elif t == "dev":
            self.dev_values[msg.get("id", "?")] = msg
            for d in self.devices:
                if d.get("id") == msg.get("id"):
                    d["st"] = msg.get("st", d.get("st"))
        elif t in ("evt", "log"):
            msg["ts"] = time.time()
            self.events.append(msg)
            self._record(dict(msg))
            for pred, fut in list(self.event_waiters):
                if not fut.done() and pred(msg):
                    fut.set_result(msg)
        self.publish(msg)

    async def wait_event(self, pred: Callable[[dict], bool], timeout: float) -> dict | None:
        fut = asyncio.get_running_loop().create_future()
        item = (pred, fut)
        self.event_waiters.append(item)
        try:
            return await asyncio.wait_for(fut, timeout)
        except asyncio.TimeoutError:
            return None
        finally:
            if item in self.event_waiters:
                self.event_waiters.remove(item)

    async def wait_tel(self, pred: Callable[[dict], bool], timeout: float) -> dict | None:
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if self.tel and pred(self.tel):
                return self.tel
            await asyncio.sleep(0.1)
        return None

    def recent_log(self, n: int = 200) -> list[dict]:
        return list(self.log)[-n:]

    async def handle(self, req: dict, src: str) -> dict:
        """Entry point for every client request (ws, http, mcp)."""
        cmd = str(req.get("cmd", ""))
        if not cmd.startswith("bk."):
            timeout = 15.0 if cmd in ("motsig.loop", "dev.test", "exp.loop", "i2c.scan", "dev.set") else 5.0
            return await self.request(req, src=src, timeout=timeout)
        try:
            data = await self._bk(cmd, req, src)
            return {"ok": True, "data": data}
        except Exception as e:
            return {"ok": False, "err": str(e)}

    async def _bk(self, cmd: str, req: dict, src: str) -> Any:
        if cmd == "bk.status":
            return self.status()
        if cmd == "bk.state":
            return self.snapshot()
        if cmd == "bk.connect":
            return await self.connect(req.get("via", "usb"), req.get("addr"))
        if cmd == "bk.disconnect":
            await self.disconnect()
            return self.status()
        if cmd == "bk.ble_scan":
            return await self.ble_scan()
        if cmd == "bk.usb_ports":
            return await self.usb_ports()
        if cmd == "bk.log":
            return self.recent_log(int(req.get("n", 200)))
        if self.tests is None:
            raise RuntimeError("tests not available")
        if cmd == "bk.tests":
            return self.tests.list()
        if cmd == "bk.test":
            return self.tests.start(req["name"], src)
        if cmd == "bk.check":
            return self.tests.start("check", src)
        if cmd == "bk.answer":
            return self.tests.answer(req.get("run"), bool(req.get("ok")), req.get("ask"))
        if cmd == "bk.pending":
            return self.tests.pending()
        if cmd == "bk.abort":
            return self.tests.abort()
        if cmd == "bk.result":
            return self.tests.result(req.get("run"))
        if cmd == "bk.report":
            return self.tests.report()
        if cmd == "bk.steps":
            return self.tests.start_steps(req, src)
        raise ValueError(f"unknown backend cmd: {cmd}")
