"""Transports to the board: USB-CDC (pyserial) and BLE (bleak, Nordic UART service)."""

from __future__ import annotations

import asyncio
import threading
from typing import Callable

import serial
import serial.tools.list_ports

ESPRESSIF_VID = 0x303A
NUS_SERVICE = "6e400001-b5a3-f393-e0a9-e50e24dcca9e"
NUS_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"  # host -> board
NUS_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"  # board -> host

LineCb = Callable[[str], None]
DropCb = Callable[[str], None]


class Link:
    kind = "none"
    name = ""

    async def open(self) -> None: ...
    async def write(self, line: str) -> None: ...
    async def close(self) -> None: ...

    def info(self) -> dict:
        return {"link": self.kind, "name": self.name}


def find_usb_ports() -> list[dict]:
    out = []
    for p in serial.tools.list_ports.comports():
        if p.vid == ESPRESSIF_VID:
            out.append({"port": p.device, "desc": p.description, "serial": p.serial_number})
    return out


class SerialLink(Link):
    kind = "usb"

    def __init__(self, port: str | None, on_line: LineCb, on_drop: DropCb):
        self.port = port
        self.on_line = on_line
        self.on_drop = on_drop
        self.ser: serial.Serial | None = None
        self._thread: threading.Thread | None = None
        self._stop = threading.Event()
        self._loop: asyncio.AbstractEventLoop | None = None

    async def open(self) -> None:
        if not self.port:
            ports = find_usb_ports()
            if not ports:
                raise RuntimeError("keine Platine per USB gefunden (Espressif VID 0x303A)")
            self.port = ports[0]["port"]
        self.name = self.port
        ser = serial.Serial()
        ser.port = self.port
        ser.baudrate = 115200
        ser.timeout = 0.1
        # keep DTR/RTS low so opening the port does not reset the ESP32-S3 (USB-Serial-JTAG)
        ser.dtr = False
        ser.rts = False
        await asyncio.to_thread(ser.open)
        self.ser = ser
        self._loop = asyncio.get_running_loop()
        self._stop.clear()
        self._thread = threading.Thread(target=self._reader, daemon=True)
        self._thread.start()

    def _reader(self) -> None:
        buf = b""
        assert self.ser and self._loop
        try:
            while not self._stop.is_set():
                chunk = self.ser.read(4096)
                if not chunk:
                    continue
                buf += chunk
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    text = line.decode("utf-8", "replace").strip()
                    if text:
                        self._loop.call_soon_threadsafe(self.on_line, text)
        except (serial.SerialException, OSError) as e:
            if not self._stop.is_set():
                self._loop.call_soon_threadsafe(self.on_drop, f"USB getrennt: {e}")

    async def write(self, line: str) -> None:
        if not self.ser:
            raise RuntimeError("nicht verbunden")
        data = (line + "\n").encode()
        await asyncio.to_thread(self.ser.write, data)

    async def close(self) -> None:
        self._stop.set()
        if self.ser:
            try:
                self.ser.close()
            except Exception:
                pass
        self.ser = None


# The BLE scan runs in a child process: on macOS CoreBluetooth aborts the whole process (SIGABRT, no Python
# exception) when the app that started it has no Bluetooth permission. In a child only the scan dies.
_SCAN_CHILD = r"""
import asyncio, json, sys
from bleak import BleakScanner
NUS = sys.argv[2]
async def main():
    found = await BleakScanner.discover(timeout=float(sys.argv[1]), return_adv=True)
    out = []
    for dev, adv in found.values():
        name = adv.local_name or dev.name or ""
        uuids = [u.lower() for u in (adv.service_uuids or [])]
        if name.startswith("OSH-V2") or NUS in uuids:
            out.append({"name": name, "addr": dev.address, "rssi": adv.rssi})
    print(json.dumps(out))
asyncio.run(main())
"""

BLE_DENIED = (
    "Bluetooth nicht erlaubt: macOS hat die Suche beendet. Backend aus einem eigenen Terminal starten "
    "(./osh-v2-test) und beim ersten Mal den Bluetooth-Zugriff für das Terminal erlauben "
    "(Systemeinstellungen › Datenschutz & Sicherheit › Bluetooth)."
)


async def ble_scan(timeout: float = 4.0) -> list[dict]:
    import json
    import sys

    proc = await asyncio.create_subprocess_exec(
        sys.executable, "-c", _SCAN_CHILD, str(timeout), NUS_SERVICE,
        stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE,
    )
    try:
        out, err = await asyncio.wait_for(proc.communicate(), timeout + 15)
    except asyncio.TimeoutError:
        proc.kill()
        raise RuntimeError("Bluetooth-Suche hängt (keine Antwort von CoreBluetooth)")
    if proc.returncode != 0:
        msg = err.decode(errors="replace").strip().splitlines()
        if proc.returncode < 0 or not msg:  # killed by a signal: TCC denied Bluetooth
            raise RuntimeError(BLE_DENIED)
        raise RuntimeError(f"Bluetooth-Suche fehlgeschlagen: {msg[-1]}")
    devs = json.loads(out.decode() or "[]")
    devs.sort(key=lambda d: -(d["rssi"] or -999))
    return devs


class BleLink(Link):
    kind = "ble"

    def __init__(self, addr: str | None, on_line: LineCb, on_drop: DropCb):
        self.addr = addr
        self.on_line = on_line
        self.on_drop = on_drop
        self.client = None
        self._buf = ""
        self.rssi: int | None = None
        self._closing = False

    async def open(self) -> None:
        from bleak import BleakClient

        devs = await ble_scan()  # also proves Bluetooth is allowed before bleak touches it in this process
        if not self.addr:
            if not devs:
                raise RuntimeError("keine Platine per Bluetooth gefunden (OSH-V2-…)")
            self.addr = devs[0]["addr"]
            self.name = devs[0]["name"]
            self.rssi = devs[0]["rssi"]
        self._closing = False
        self.client = BleakClient(self.addr, disconnected_callback=self._disc)
        await self.client.connect()
        if not self.name:
            self.name = self.client.name or self.addr
        await self.client.start_notify(NUS_TX, self._notify)

    def _disc(self, _client) -> None:
        if not self._closing:
            self.on_drop("Bluetooth getrennt")

    def _notify(self, _char, data: bytearray) -> None:
        self._buf += data.decode("utf-8", "replace")
        while "\n" in self._buf:
            line, self._buf = self._buf.split("\n", 1)
            line = line.strip()
            if line:
                self.on_line(line)

    async def write(self, line: str) -> None:
        if not self.client or not self.client.is_connected:
            raise RuntimeError("nicht verbunden")
        data = (line + "\n").encode()
        chunk = max(20, (self.client.mtu_size or 23) - 3)
        for i in range(0, len(data), chunk):
            await self.client.write_gatt_char(NUS_RX, data[i : i + chunk], response=False)

    async def close(self) -> None:
        self._closing = True
        if self.client:
            try:
                await self.client.disconnect()
            except Exception:
                pass
        self.client = None

    def info(self) -> dict:
        return {"link": self.kind, "name": self.name, "addr": self.addr, "rssi": self.rssi}
