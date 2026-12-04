"""aiohttp server: serves the web UI, WebSocket /ws and HTTP /api for CLI and MCP."""

from __future__ import annotations

import asyncio
import json
from pathlib import Path

from aiohttp import WSMsgType, web

from .hub import Hub
from .tests import TestRunner

WEB_DIST = Path(__file__).resolve().parents[2] / "web" / "dist"


def make_app(hub: Hub) -> web.Application:
    hub.tests = TestRunner(hub)
    app = web.Application()

    async def ws_handler(request: web.Request) -> web.WebSocketResponse:
        ws = web.WebSocketResponse(heartbeat=20, max_msg_size=1 << 20)
        await ws.prepare(request)
        queue: asyncio.Queue[dict] = asyncio.Queue(maxsize=2000)

        def listener(msg: dict) -> None:
            try:
                queue.put_nowait(msg)
            except asyncio.QueueFull:
                pass

        async def sender() -> None:
            while True:
                msg = await queue.get()
                await ws.send_str(json.dumps(msg, ensure_ascii=False))

        hub.subscribe(listener)
        await ws.send_str(json.dumps({"t": "snapshot", **hub.snapshot()}, ensure_ascii=False))
        send_task = asyncio.ensure_future(sender())

        async def serve(req: dict) -> None:
            cid = req.get("id")
            res = dict(await hub.handle(req, "ui"))
            res["id"] = cid
            await ws.send_str(json.dumps(res, ensure_ascii=False))

        try:
            async for m in ws:
                if m.type != WSMsgType.TEXT:
                    continue
                try:
                    req = json.loads(m.data)
                except json.JSONDecodeError:
                    continue
                asyncio.ensure_future(serve(req))
        finally:
            hub.unsubscribe(listener)
            send_task.cancel()
        return ws

    async def api_cmd(request: web.Request) -> web.Response:
        req = await request.json()
        src = request.headers.get("X-Source", "cli")
        res = await hub.handle(req, src)
        return web.json_response(res)

    async def api_state(_request: web.Request) -> web.Response:
        return web.json_response(hub.snapshot())

    async def api_log(request: web.Request) -> web.Response:
        n = int(request.query.get("n", "200"))
        return web.json_response(hub.recent_log(n))

    async def api_wait(request: web.Request) -> web.Response:
        """Test/steps messages after a sequence number (long-poll), used by the CLI and MCP to follow a run."""
        body = await request.json()
        seq, msgs = await hub.run_messages(int(body.get("after", 0)), float(body.get("timeout", 30)))
        return web.json_response({"seq": seq, "msgs": msgs})

    async def api_seq(_request: web.Request) -> web.Response:
        return web.json_response({"seq": hub.run_seq})

    async def index(_request: web.Request) -> web.StreamResponse:
        f = WEB_DIST / "index.html"
        if f.exists():
            return web.FileResponse(f)
        return web.Response(text="Web-Oberfläche nicht gebaut: cd web && npm install && npm run build", status=503)

    app.router.add_get("/ws", ws_handler)
    app.router.add_post("/api/cmd", api_cmd)
    app.router.add_get("/api/state", api_state)
    app.router.add_get("/api/log", api_log)
    app.router.add_post("/api/wait", api_wait)
    app.router.add_get("/api/seq", api_seq)
    async def static_file(request: web.Request) -> web.StreamResponse:
        rel = request.match_info["path"]
        f = (WEB_DIST / rel).resolve()
        if WEB_DIST.resolve() in f.parents and f.is_file():
            return web.FileResponse(f)
        return await index(request)

    app.router.add_get("/", index)
    app.router.add_get("/{path:.+}", static_file)

    async def on_start(_app: web.Application) -> None:
        hub.start()

    async def on_stop(_app: web.Application) -> None:
        await hub.disconnect()

    app.on_startup.append(on_start)
    app.on_cleanup.append(on_stop)
    return app
