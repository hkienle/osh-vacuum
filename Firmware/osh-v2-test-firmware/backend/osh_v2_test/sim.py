"""Simulated board for developing the backend/UI without hardware (`osh-v2-test serve --sim`)."""

from __future__ import annotations

import asyncio
import json
import math
import random
import time

from .links import Link

TYPES = [
    ("ssd1306_64", "OLED 1.3\" 128x64", "Displays", [0x3D, 0x3C]),
    ("ssd1306_32", "OLED 0.91\" 128x32", "Displays", [0x3C]),
    ("sh1107", "OLED 1.12\" 128x128", "Displays", [0x3D, 0x3C]),
    ("is31fl3741", "RGB-Matrix 13x9", "LEDs", [0x30, 0x31, 0x32, 0x33]),
    ("neoslider", "NeoSlider", "Eingabe", list(range(0x30, 0x38))),
    ("encoder", "Rotary Encoder", "Eingabe", list(range(0x36, 0x3E))),
    ("mpr121", "MPR121 Touch", "Eingabe", [0x5A, 0x5B, 0x5C, 0x5D]),
    ("sht40", "SHT40 Temp/Feuchte", "Sensoren", [0x44]),
    ("veml7700", "VEML7700 Licht", "Sensoren", [0x10]),
    ("vl6180x", "VL6180X Distanz", "Sensoren", [0x29]),
    ("icm20948", "ICM-20948 IMU", "Sensoren", [0x69, 0x68]),
    ("lps33hw", "LPS33HW Druck", "Sensoren", [0x5D, 0x5C]),
    ("st25dv", "ST25DV16K NFC", "Sensoren", [0x53]),
    ("pcf8574", "PCF8574 GPIO", "Bus", list(range(0x20, 0x28))),
    ("pca9546", "PCA9546 Mux", "Bus", list(range(0x70, 0x78))),
]
PRESENT = {0x45, 0x69, 0x44, 0x3D}


class SimLink(Link):
    kind = "sim"

    def __init__(self, on_line, on_drop):
        self.on_line = on_line
        self.on_drop = on_drop
        self.name = "OSH-V2-SIM0"
        self.task = None
        self.t0 = time.monotonic()
        self.sw = {"3v3ext": True, "5vext": False, "mot": False, "brush": False, "stat": "off"}
        self.btn = {k: False for k in ("trig", "plus", "minus", "boot")}
        self.btn_n = {k: 0 for k in self.btn}
        self.motsig = {"mode": "off", "freq": 1000, "duty": 0, "us": 1000, "hz": 50, "baud": 9600, "fmt": "8E1",
                       "level": "off", "rx": 0, "tx": 0, "err": 0}
        self.devices: list[dict] = []
        self.ws = {"n": 15, "bright": 30, "mode": "off"}
        self.ah = 0.0
        self.vac = {"on": False, "run": False, "phase": "idle", "stage": 0, "stages": 3}

    async def open(self) -> None:
        self.task = asyncio.ensure_future(self._tick())
        asyncio.ensure_future(self._buttons())

    async def close(self) -> None:
        if self.task:
            self.task.cancel()

    def _emit(self, obj: dict) -> None:
        self.on_line(json.dumps(obj))

    def _tel(self) -> dict:
        t = time.monotonic() - self.t0
        load = (self.motsig["duty"] / 100 * 8 if self.sw["mot"] else 0) + (0.8 if self.sw["brush"] else 0)
        v = 24.6 - 0.05 * load + 0.02 * math.sin(t)
        i = load + random.uniform(-0.01, 0.01)
        self.ah += i * 0.1 / 3600
        rpm = self.motsig["duty"] * 300 if self.sw["mot"] and self.motsig["mode"] == "pwm" else 0
        on3 = self.sw["3v3ext"]
        return {
            "t": "tel", "ms": int(t * 1000),
            "bat": {"v": round(v, 3) if on3 else None, "i": round(i, 3) if on3 else None, "p": round(v * i, 2) if on3 else None,
                    "ah": round(self.ah, 4), "wh": round(self.ah * 24.5, 3), "src": "bat" if on3 else "unknown", "cells": getattr(self, "cells", 6),
                    "cell": round(v / 6, 3), "soc": 78, "vmin": 24.1, "vmax": 24.7, "imax": 5.0},
            "temp": {"ntc": round(24 + math.sin(t / 10), 1) if on3 else None, "ntc_r": 10230 if on3 else None,
                     "ntc_st": "ok" if on3 else "off", "ina": 27.5, "chip": 38.0},
            "sw": dict(self.sw), "brush_pwm": None, "flt": False, "flt_n": 0,
            "btn": dict(self.btn), "btn_n": dict(self.btn_n),
            "tacho": {"rpm": rpm, "hz": rpm * 2 / 60, "ppr": 2},
            "motsig": dict(self.motsig),
            "safety": {"ocp": True, "link": True, "ocp_a": 20.0},
            "ws": dict(self.ws), "i2c": {"hz": 400000, "err": 0, "ina": on3},
            "vac": dict(self.vac), "usb": True, "ble": False,
        }

    async def _tick(self) -> None:
        k = 0
        while True:
            await asyncio.sleep(0.1)
            self._emit(self._tel())
            k += 1
            if k % 2 == 0:
                for d in self.devices:
                    self._emit({"t": "dev", "id": d["id"], "st": d["st"], "v": self._devval(d)})

    async def _buttons(self) -> None:
        while True:
            await asyncio.sleep(random.uniform(4, 9))
            b = random.choice(list(self.btn))
            self.btn[b] = True
            self.btn_n[b] += 1
            self._emit({"t": "evt", "src": "btn", "name": b, "down": True, "n": self.btn_n[b]})
            await asyncio.sleep(0.2)
            self.btn[b] = False
            self._emit({"t": "evt", "src": "btn", "name": b, "down": False, "n": self.btn_n[b], "held_ms": 200})

    def _devval(self, d: dict) -> dict:
        t = time.monotonic() - self.t0
        typ = d["type"]
        if typ == "icm20948":
            return {"ax": 0.01, "ay": -0.02, "az": 1.0, "gx": 80 * math.sin(t), "gy": 0.4, "gz": -0.2,
                    "mx": 21.0, "my": -4.0, "mz": 40.0, "t": 29.0}
        if typ == "sht40":
            return {"t": 23.4, "rh": 41.2}
        if typ == "veml7700":
            return {"lux": 300 + 280 * math.sin(t / 3), "als": 1200, "white": 2300}
        if typ == "vl6180x":
            return {"mm": int(100 + 80 * math.sin(t / 2)), "st": 0}
        if typ == "neoslider":
            return {"pos": int(512 + 511 * math.sin(t / 2))}
        if typ == "encoder":
            return {"pos": int(t * 2) % 40, "btn": int(t) % 7 == 0}
        if typ == "mpr121":
            return {"touch": 1 << (int(t) % 12), "filt": [600] * 12}
        if typ == "lps33hw":
            return {"hpa": 1013.2, "t": 22.0}
        if typ == "pcf8574":
            return {"in": 0xFF, "out": 0xFF}
        if typ == "st25dv":
            return {"uid": "E002240000123456"}
        if typ == "pca9546":
            return {"ch": 0, "reg": 1}
        return {}

    async def write(self, line: str) -> None:
        req = json.loads(line)
        await asyncio.sleep(0.005)
        res = {"id": req.get("id"), "ok": True, "data": {}}
        try:
            data = self._handle(req)
            if isinstance(data, tuple):
                data, warn = data
                res["warn"] = warn
            res["data"] = data or {}
        except Exception as e:
            res = {"id": req.get("id"), "ok": False, "err": str(e)}
        self._emit(res)

    def _handle(self, r: dict):
        c = r.get("cmd")
        if c == "hello":
            return {"fw": "0.1.0-sim", "board": "OSH Main PCB V2", "name": self.name, "mac": "AA:BB:CC:00:11:22",
                    "flash_mb": 16, "psram_mb": 8, "chip_rev": 2, "reset": "poweron", "uptime_ms": 1000, "heap": 300000}
        if c == "bat.cfg":
            self.cells = r.get("cells", 6)
            return {}
        if c in ("hb", "estop", "ina.reset", "ina.cfg", "ntc.cfg", "tacho.cfg", "i2c.speed", "reset", "sleep"):
            if c == "estop":
                self.sw["mot"] = self.sw["brush"] = False
                self.motsig["mode"] = "off"
                self.motsig["duty"] = 0
            return {}
        if c == "state":
            return {"tel": self._tel(), "devices": self.devices, "cfg": {}}
        if c == "sw":
            n = r["name"]
            if n == "stat":
                self.sw["stat"] = r.get("mode") or ("on" if r.get("on") else "off")
            else:
                self.sw[n] = bool(r["on"])
            return {}
        if c == "safety":
            return {"ocp": True, "link": True, "ocp_a": r.get("ocp_a", 20.0)}
        if c == "ws":
            for k in ("n", "bright", "mode"):
                if k in r:
                    self.ws[k] = r[k]
            return {}
        if c == "motsig.mode":
            self.motsig["mode"] = r["mode"]
            return {}
        if c == "motsig.pwm":
            if r.get("duty", -1) >= 0:
                self.motsig["duty"] = r["duty"]
            if r.get("freq", -1) > 0:
                self.motsig["freq"] = r["freq"]
            return {}
        if c == "motsig.servo":
            self.motsig["us"] = r.get("us", self.motsig["us"])
            return {}
        if c in ("motsig.uart", "motsig.tx", "motsig.xiaomi", "brush.pwm", "vac.cfg"):
            if c == "motsig.xiaomi":
                self.motsig["level"] = r.get("level", "off")
            return {}
        if c == "motsig.levels":
            self.tacho_edges = getattr(self, "tacho_edges", 0) + random.randint(0, 2)
            t = time.monotonic() - self.t0
            low = self.sw["mot"] and int(t) % 4 == 0
            return {"rx_gpio": int(low), "tacho_gpio": int(low), "rx_pin_low": low, "tacho_pin_low": low,
                    "tacho_edges": self.tacho_edges}
        if c == "motsig.testsig":
            self.motsig.update(mode="pwm", freq=1000, duty=50)
            return {}
        if c == "ina.alerttest":
            return {"pass": True, "low_seen": True, "released": True, "diag": 8}
        if c == "ina.regs":
            return {"0x00": 16, "0x3E": 0x5449}
        if c == "exp.loop":
            return {"spi": True, "uart0": True, "gpio": True, "pass": True}
        if c == "i2c.scan":
            return {"root": sorted(PRESENT), "bus": {"sda": 1, "scl": 1}}
        if c == "i2c.recover":
            return {"sda": 1, "scl": 1}
        if c == "dev.types":
            return {"types": [{"type": t, "name": n, "group": g, "addrs": a} for t, n, g, a in TYPES]}
        if c == "dev.list":
            return {"devices": self.devices}
        if c == "dev.set":
            devs = r["devices"]
            for i, a in enumerate(devs):
                if a.get("addr") == 0x45:
                    raise ValueError(f"{a['id']}: 0x45 is the onboard INA237")
                for b in devs[i + 1:]:
                    ma, mb = a.get("mux", -1), b.get("mux", -1)
                    if a.get("addr") == b.get("addr") and (ma == mb or ma < 0 or mb < 0):
                        raise ValueError(f"conflict 0x{a['addr']:02X}: {a['id']} and {b['id']}")
            self.devices = [dict(d, mux=d.get("mux", -1), st="ok" if d["addr"] in PRESENT else "missing") for d in r["devices"]]
            return {"devices": self.devices}
        if c == "dev.cmd":
            return {}
        if c == "dev.test":
            d = next((x for x in self.devices if x["id"] == r.get("dev")), None)
            if not d:
                raise ValueError("unknown device id")
            ok = d["st"] == "ok"
            return {"pass": ok, "msg": "antwortet" if ok else "Gerät: missing"}
        if c == "vac":
            self.vac["on"] = bool(r.get("on"))
            return {}
        raise ValueError(f"unknown cmd: {c}")
