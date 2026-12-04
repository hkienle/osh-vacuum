"""Component tests and the board check. Tests run in the backend so the UI, the CLI and Claude share them."""

from __future__ import annotations

import asyncio
import time
from typing import Awaitable, Callable

from .hub import Hub

TESTS: list[tuple[str, str, str]] = [
    # name, label, needs (any | usb | bat)
    ("system", "System", "any"),
    ("schalter", "Schalter", "any"),
    ("akku", "Akku / INA237", "any"),
    ("taster", "Taster", "any"),
    ("status_leds", "Status-LEDs", "any"),
    ("led_leiste", "LED-Leiste", "any"),
    ("ntc", "NTC", "any"),
    ("temperaturen", "Temperaturen", "any"),
    ("i2c", "I2C-Bus", "any"),
    ("motorsignal", "Motorsignal / Tacho", "any"),
    ("j40", "Erweiterung J40", "any"),
    ("buerste", "Bürste", "bat"),
    ("motor", "Motor", "bat"),
]


# What each test does, what to prepare and the steps it will ask for. Shown before a test starts.
TEST_INFO: dict[str, dict] = {
    "system": {"about": "Liest Chip, Flash, PSRAM und Firmware aus.", "prep": [], "where": ["U1"],
               "steps": ["Flash 16 MB (automatisch)", "PSRAM 8 MB (automatisch)", "Firmware und Reset-Grund (automatisch)"]},
    "schalter": {"about": "Schaltet 3V3_EXT, 5V_EXT, MOT und BRUSH nacheinander und prüft die Fehlerleitung.",
                 "prep": ["Multimeter (DC-Volt)", "Mit Akku: J20 und J22 frei oder ohne Last"],
                 "where": ["TP15", "TP16", "D23", "D28"],
                 "steps": ["3V3_EXT und 5V_EXT an, kein Fehler (automatisch)", "TP15 und TP16 messen (du)",
                           "MOT an, LED MAIN prüfen (du)", "BRUSH an, LED SEC prüfen (du)"]},
    "akku": {"about": "Prüft INA237, Spannung, Ruhestrom und die Alarmleitung zur Firmware.", "prep": [], "where": ["J10", "U13"],
             "steps": ["INA237 auf 0x45 (automatisch)", "Spannung plausibel (automatisch)", "Ruhestrom ≈ 0 A (automatisch)",
                       "Alarm INA237 → PWR_FLT_N (automatisch)"]},
    "taster": {"about": "Wartet, bis jeder Taster einmal gedrückt wurde.", "prep": [], "where": ["SW50", "SW51", "SW52", "SW2"],
               "steps": ["TRIG drücken (du)", "PLUS drücken (du)", "MINUS drücken (du)", "BOOT drücken (du)"]},
    "status_leds": {"about": "Lässt die LED STAT blinken.", "prep": [], "where": ["D2"], "steps": ["STAT blinkt? (du)"]},
    "led_leiste": {"about": "Schaltet 5V_EXT ein und spielt Farben und ein Lauflicht auf der LED-Leiste ab.",
                   "prep": ["LED-Leiste an J60"], "where": ["J60"],
                   "steps": ["Farbfolge rot, grün, blau, weiß (du)", "Lauflicht bis zur letzten LED (du)"]},
    "ntc": {"about": "Liest den NTC an J53 und prüft, ob der Wert plausibel ist.", "prep": ["10-kΩ-NTC an J53"], "where": ["J53"],
            "steps": ["Temperatur 0–60 °C (automatisch)"]},
    "temperaturen": {"about": "Prüft die Chiptemperaturen von ESP32 und INA237.", "prep": [], "where": ["U1", "U13"],
                     "steps": ["ESP32 plausibel (automatisch)", "INA237 plausibel (automatisch)"]},
    "i2c": {"about": "Scannt den I2C-Bus und prüft, ob die Leitungen frei sind.", "prep": [], "where": ["J62", "J63", "J64", "J65"],
            "steps": ["SDA/SCL high (automatisch)", "INA237 auf 0x45 gefunden (automatisch)", "Scan-Liste"]},
    "motorsignal": {"about": "Prüft die drei Leitungen von J61: zwei Eingänge per Brücke nach GND, den Ausgang per Multimeter.",
                    "prep": ["Jumperkappe auf JP60", "Draht oder Pinzette zum Brücken", "Multimeter (DC-Volt)",
                             "Mit Akku: J20 frei"], "where": ["J61", "JP60"],
                    "steps": ["Ruhepegel RX/TACHO (automatisch)", "Pin 3 an Pin 1 (du)", "Pin 4 an Pin 1 (du)",
                              "Pin 4 mehrmals antippen (du)", "Pin 2 messen (du)"]},
    "j40": {"about": "Prüft die Erweiterungsleiste mit drei Drahtbrücken.", "prep": ["2×7-Stiftleiste eingelötet", "3 Jumper"],
            "where": ["J40"], "steps": ["Brücken stecken (du)", "MO→MI, TX→RX, CS→IO2 (automatisch)"]},
    "buerste": {"about": "Lässt den Bürstenmotor 2 s laufen und misst den Strom.", "prep": ["Akku oder Netzteil an J10", "Bürstenmotor an J22"],
                "where": ["J22"], "steps": ["Vorbereitung bestätigen (du)", "Strom steigt (automatisch)", "Bürste lief? (du)"]},
    "motor": {"about": "Lässt den Motor 3 s mit 20 % laufen und misst Strom und Drehzahl.",
              "prep": ["Akku oder Netzteil an J10", "ESC an J20, Signal an J61", "Motor frei"], "where": ["J20", "J61"],
              "steps": ["Vorbereitung bestätigen (du)", "Strom und Drehzahl (automatisch)", "Motor lief? (du)"]},
}
DEVICE_STEPS = {
    "ssd1306_64": ["Testbild prüfen (du)"], "ssd1306_32": ["Testbild prüfen (du)"], "sh1107": ["Testbild prüfen (du)"],
    "is31fl3741": ["Farbverlauf prüfen (du)"], "neoslider": ["Schieber bewegen (du)", "LEDs grün? (du)"],
    "encoder": ["Drehen (du)", "Drücken (du)"], "mpr121": ["Alle 12 Pads berühren (du)"], "veml7700": ["Sensor abdecken (du)"],
    "vl6180x": ["Hand nähern (du)"], "icm20948": ["|a| ≈ 1 g (automatisch)", "Drehen (du)"],
}

DISPLAY_TYPES = {"ssd1306_64", "ssd1306_32", "sh1107"}


class Aborted(Exception):
    pass


class T:
    """Context handed to a test function."""

    def __init__(self, runner: "TestRunner", run: int, name: str):
        self.r = runner
        self.run = run
        self.name = name
        self.steps: list[dict] = []

    @property
    def hub(self) -> Hub:
        return self.r.hub

    def _pub(self, st: str, step: str, msg: str = "", **kw) -> None:
        if self.r.aborted:
            raise Aborted()
        m = {"t": "test", "run": self.run, "name": self.name, "step": step, "st": st, "msg": msg, **kw}
        self.r.hub.publish(m)
        if st in ("pass", "fail", "skip"):
            self.steps.append({"test": self.name, "step": step, "st": st, "msg": msg})

    def running(self, step: str, msg: str = "") -> None:
        self._pub("run", step, msg)

    def ok(self, step: str, msg: str = "") -> None:
        self._pub("pass", step, msg)

    def fail(self, step: str, msg: str = "") -> None:
        self._pub("fail", step, msg)

    def skip(self, step: str, msg: str = "") -> None:
        self._pub("skip", step, msg)

    def check(self, cond: bool | None, step: str, msg_ok: str = "", msg_fail: str = "") -> bool:
        """None = operator skipped the step."""
        if cond is None:
            self.skip(step, "übersprungen")
            return False
        (self.ok if cond else self.fail)(step, msg_ok if cond else msg_fail)
        return bool(cond)

    async def cmd(self, **req) -> dict:
        res = await self.hub.handle(req, "test")
        return res

    async def quiet(self, **req) -> dict:
        """Request without an entry in the shared log (for fast polling)."""
        res = await self.hub.request(req, src="test", log=False)
        if not res.get("ok"):
            raise RuntimeError(f"{req.get('cmd')}: {res.get('err')}")
        return res.get("data") or {}

    async def data(self, **req) -> dict:
        res = await self.cmd(**req)
        if not res.get("ok"):
            raise RuntimeError(f"{req.get('cmd')}: {res.get('err')}")
        return res.get("data") or {}

    def tel(self) -> dict:
        return self.hub.tel or {}

    def open_ask(self, step: str, question: str, wait: str | None = None, *, do: str | None = None,
                 expect: str | None = None, where: list[str] | None = None, kind: str | None = None) -> asyncio.Future:
        """Publish an operator step with its own id; only an answer carrying that id (or none, from the CLI) resolves it.

        kind: "confirm" (look and answer Ja/Nein), "prep" (prepare something, then Weiter / Überspringen),
              "action" (do something on the hardware; the step completes by itself), "measure" (measure, then Ja/Nein).
        do: what to do, expect: what should be seen/measured, where: board refs to highlight (J61, TP15, D23 ...).
        """
        fut = asyncio.get_running_loop().create_future()
        self.r.ask_seq += 1
        self.r.ask_id = self.r.ask_seq
        self.r.ask_fut = fut
        kind = kind or ("action" if wait else "confirm")
        self._pub("ask", step, "", ask=question, wait=wait, ask_id=self.r.ask_id, kind=kind,
                  do=do, expect=expect, where=where or [])
        return fut

    async def ask(self, step: str, question: str, wait: str | None = None,
                  event: Callable[[dict], bool] | None = None, timeout: float = 600, **info) -> bool | None:
        """Ask the operator. With `event`, only the event completes the step (True); any answer means skip (False)."""
        fut = self.open_ask(step, question, wait, **info)
        waiters = [fut]
        ev_task = None
        if event:
            ev_task = asyncio.ensure_future(self.hub.wait_event(event, timeout))
            waiters.append(ev_task)
        done, _ = await asyncio.wait(waiters, timeout=timeout, return_when=asyncio.FIRST_COMPLETED)
        self.r.ask_fut = None
        if ev_task and not ev_task.done():
            ev_task.cancel()
        if self.r.aborted:
            raise Aborted()
        if ev_task in done and ev_task.result() is not None:
            return True
        if fut in done:
            return False if event else fut.result()
        return None

    async def confirm(self, step: str, question: str, timeout: float = 600, **info) -> bool:
        a = await self.ask(step, question, timeout=timeout, **info)
        if a is None:
            self.fail(step, "keine Antwort")
        else:
            self.check(a, step, "bestätigt", "nicht bestätigt")
        return bool(a)

    async def sleep(self, s: float) -> None:
        end = time.monotonic() + s
        while time.monotonic() < end:
            if self.r.aborted:
                raise Aborted()
            await asyncio.sleep(0.05)

    async def ensure_3v3(self) -> None:
        if not self.tel().get("sw", {}).get("3v3ext"):
            await self.data(cmd="sw", name="3v3ext", on=True)
            await self.sleep(0.3)

    def battery(self) -> bool:
        return (self.tel().get("bat") or {}).get("src") == "bat"


# ---------------------------------------------------------------------- tests
async def t_system(t: T) -> None:
    h = await t.data(cmd="hello")
    t.check(h.get("flash_mb") == 16, "Flash 16 MB", f"{h.get('flash_mb')} MB", f"{h.get('flash_mb')} MB statt 16")
    t.check(h.get("psram_mb", 0) >= 8, "PSRAM 8 MB", f"{h.get('psram_mb')} MB", f"{h.get('psram_mb')} MB statt 8")
    t.ok("Firmware", f"{h.get('fw')} · {h.get('name')} · Reset: {h.get('reset')}")


async def coast_off(t: T) -> None:
    """Non-emergency stop: signal idle, wait until the motor stands (or 3 s without tacho), then MOT off."""
    await t.cmd(cmd="motsig.pwm", duty=0)
    saw = ((t.tel().get("tacho") or {}).get("rpm") or 0) > 50
    t0 = time.monotonic()
    while True:
        rpm = (t.tel().get("tacho") or {}).get("rpm") or 0
        saw = saw or rpm > 50
        el = time.monotonic() - t0
        if el >= 0.5 and ((saw and rpm < 50) or (not saw and el > 3.0) or el > 8.0):
            break
        await asyncio.sleep(0.1)
    await t.cmd(cmd="motsig.mode", mode="off")
    await t.cmd(cmd="sw", name="mot", on=False)


def flt_n(t: T) -> int:
    return int(t.tel().get("flt_n") or 0)


async def t_schalter(t: T) -> None:
    try:
        for name, label in (("3v3ext", "3V3_EXT"), ("5vext", "5V_EXT")):
            n0 = flt_n(t)
            await t.data(cmd="sw", name=name, on=True)
            await t.sleep(0.4)
            tel = t.tel()
            ok = tel["sw"][name] and not tel.get("flt") and flt_n(t) == n0
            t.check(ok, f"{label} an", "kein Fehler", "PWR_FLT_N hat ausgelöst")
        await t.confirm("TP15 / TP16", "Zeigt das Multimeter an beiden Punkten die erwartete Spannung?", kind="measure",
                        do="Multimeter auf DC-Volt. Schwarze Spitze an GND (TP14), rote nacheinander an TP15 und TP16.",
                        expect="TP15 (3V3_EXT) ≈ 3,3 V · TP16 (5V_EXT) ≈ 5,0 V", where=["TP15", "TP16", "TP14"])
        await t.data(cmd="sw", name="5vext", on=False)
        if t.battery() and not await t.ask("MOT vorbereiten", "Ist J20 frei oder hängt nur eine ESC ohne Motorlast dran?", kind="prep",
                                           do="Gleich wird MOT eingeschaltet: Der Akku liegt dann an J20 (Motor-XT60).",
                                           expect="Nichts an J20, oder eine ESC, deren Motor frei drehen darf.", where=["J20"]):
            t.skip("MOT", "übersprungen")
        else:
            n0 = flt_n(t)
            await t.data(cmd="sw", name="mot", on=True)
            await t.sleep(0.5)
            t.check(not t.tel().get("flt") and flt_n(t) == n0, "MOT an", "kein Fehler", "PWR_FLT_N hat ausgelöst")
            await t.confirm("MOT · LED MAIN (D23)", "Leuchtet die LED MAIN?", timeout=60,
                            do="Auf die Platine schauen: LED MAIN (D23) oben links neben SEC und STAT.",
                            expect="MAIN leuchtet weiß. Optional: TP60 (V_MOT) ≈ 3,3 V bzw. 5 V je nach JP60.",
                            where=["D23", "TP60"])
            await t.cmd(cmd="sw", name="mot", on=False)
        if t.battery() and not await t.ask("BRUSH vorbereiten", "Ist die Bürste an J22 frei oder abgesteckt?", kind="prep",
                                           do="Gleich wird BRUSH eingeschaltet: Der Akku liegt dann an J22 (Klemme SEC).",
                                           expect="Bürstenmotor frei drehbar oder nichts angeschlossen.", where=["J22"]):
            t.skip("BRUSH", "übersprungen")
        else:
            await t.data(cmd="sw", name="brush", on=True)
            await t.sleep(0.3)
            await t.confirm("BRUSH · LED SEC (D28)", "Leuchtet die LED SEC?", timeout=60,
                            do="Auf die Platine schauen: LED SEC (D28) oben links.",
                            expect="SEC leuchtet weiß.", where=["D28"])
            await t.cmd(cmd="sw", name="brush", on=False)
    finally:
        await t.cmd(cmd="sw", name="mot", on=False)
        await t.cmd(cmd="sw", name="brush", on=False)


async def t_akku(t: T) -> None:
    await t.ensure_3v3()
    tel = t.tel()
    t.check(bool(tel.get("i2c", {}).get("ina")), "INA237 erreichbar", "0x45 antwortet", "0x45 antwortet nicht")
    bat = tel.get("bat") or {}
    v = bat.get("v")
    if bat.get("src") == "usb":
        t.ok("Spannung", f"{v} V · nur USB")
    else:
        t.check(v is not None and 8.0 < v < 31.0, "Spannung", f"{v} V", f"{v} V außerhalb 9–30 V")
        i = bat.get("i")
        t.check(i is not None and abs(i) < 0.2, "Ruhestrom Motorpfad", f"{i} A", f"{i} A (erwartet ≈ 0)")
    r = await t.data(cmd="ina.alerttest")
    t.check(bool(r.get("pass")), "Alarmleitung INA → PWR_FLT_N",
            "zieht und gibt frei", f"low={r.get('low_seen')} frei={r.get('released')}")


async def t_taster(t: T) -> None:
    for name, label in (("trig", "TRIG"), ("plus", "PLUS"), ("minus", "MINUS"), ("boot", "BOOT")):
        ref = {"trig": ["SW50", "J50"], "plus": ["SW51", "J51"], "minus": ["SW52", "J52"], "boot": ["SW2"]}[name]
        got = await t.ask(f"Taster {label}", f"Taster {label} drücken", wait="btn", kind="action",
                          do=f"Den Taster {label} auf der Platine einmal drücken"
                             + ("" if name == "boot" else f" (oder den externen Taster an {ref[1]})") + ".",
                          expect="Der Schritt wird automatisch grün, sobald der Druck erkannt ist.", where=ref,
                          event=lambda m, n=name: m.get("src") == "btn" and m.get("name") == n and m.get("down"),
                          timeout=60)
        if got:
            t.ok(f"Taster {label}", "erkannt")
        elif got is False:
            t.skip(f"Taster {label}", "übersprungen")
        else:
            t.fail(f"Taster {label}", "nicht erkannt")


async def t_status_leds(t: T) -> None:
    await t.data(cmd="sw", name="stat", mode="blink", hz=2)
    await t.confirm("STAT (D2)", "Blinkt die LED STAT?", do="Auf die Platine schauen: LED STAT (D2) oben, rechts neben MAIN.",
                    expect="STAT blinkt 2× pro Sekunde.", where=["D2"])
    await t.data(cmd="sw", name="stat", mode="off")


async def t_led_leiste(t: T) -> None:
    await t.data(cmd="sw", name="5vext", on=True)
    await t.sleep(0.2)
    n = (t.tel().get("ws") or {}).get("n", 15)
    await t.data(cmd="ws", mode="test", bright=20)
    await t.confirm("Farben", f"Leuchten alle {n} LEDs nacheinander rot, grün, blau und weiß?",
                    do="LED-Leiste an J60 (LED) anschließen und anschauen. Die Farben wechseln jede Sekunde.",
                    expect=f"Alle {n} LEDs gleichzeitig: rot → grün → blau → weiß, keine dunkle oder falsche LED.", where=["J60"])
    await t.data(cmd="ws", mode="chase")
    await t.confirm("Reihenfolge", "Läuft der weiße Punkt lückenlos bis zur letzten LED?",
                    do="Ein weißer Punkt läuft von LED zu LED.",
                    expect="Er startet am Eingang (IN, Kabelseite) und erreicht jede LED der Reihe nach.", where=["J60"])
    await t.data(cmd="ws", mode="off")


async def t_ntc(t: T) -> None:
    await t.ensure_3v3()
    await t.sleep(0.3)
    tp = t.tel().get("temp") or {}
    st = tp.get("ntc_st")
    if st == "open":
        t.fail("NTC", "offen (kein Fühler an J53?)")
    elif st == "short":
        t.fail("NTC", "Kurzschluss")
    else:
        c = tp.get("ntc")
        t.check(c is not None and 0 < c < 60, "NTC", f"{c} °C · {tp.get('ntc_r')} Ω", f"{c} °C unplausibel")


async def t_temperaturen(t: T) -> None:
    await t.ensure_3v3()
    tp = t.tel().get("temp") or {}
    t.check(tp.get("chip") is not None and 5 < tp["chip"] < 85, "ESP32-Chip", f"{tp.get('chip')} °C", f"{tp.get('chip')} °C")
    t.check(tp.get("ina") is not None and 5 < tp["ina"] < 85, "INA237", f"{tp.get('ina')} °C", f"{tp.get('ina')} °C")


async def t_i2c(t: T) -> None:
    r = await t.data(cmd="i2c.scan")
    bus = r.get("bus", {})
    t.check(bus.get("sda") == 1 and bus.get("scl") == 1, "Leitungen frei", "SDA/SCL high", f"SDA={bus.get('sda')} SCL={bus.get('scl')}")
    found = r.get("root", [])
    t.check(0x45 in found, "INA237 auf 0x45", "gefunden", "fehlt")
    t.ok("Scan", ", ".join(f"0x{a:02X}" for a in found) or "–")


async def t_motorsignal(t: T) -> None:
    if t.battery() and not await t.ask("Vorbereitung", "Ist an J20 nichts angeschlossen?", kind="prep",
                                       do="Für diesen Test wird MOT eingeschaltet (V_MOT). Mit Akku liegt dann auch J20 unter Spannung.",
                                       expect="J20 frei. Jumperkappe auf JP60 gesteckt.", where=["J20", "JP60"]):
        t.skip("Motorsignal", "übersprungen")
        return
    await t.ensure_3v3()
    try:
        await t.data(cmd="sw", name="mot", on=True)
        await t.sleep(0.3)
        lv = await t.quiet(cmd="motsig.levels")
        idle = not lv.get("rx_pin_low") and not lv.get("tacho_pin_low")
        t.check(idle, "Ruhepegel RX/TACHO", "Pull-ups über V_MOT aktiv",
                "Eingang liegt low: Jumperkappe JP60 fehlt oder V_MOT fehlt")
        for key, pin, label in (("rx_pin_low", 3, "RX (IO18)"), ("tacho_pin_low", 4, "TACHO (IO16)")):
            fut = t.open_ask(label, f"J61 Pin {pin} mit Pin 1 verbinden", wait="level", kind="action",
                             do=f"Mit einem Draht oder einer Pinzette J61 Pin {pin} ({'RX' if pin == 3 else 'TACHO'}) mit Pin 1 (GND) verbinden und halten. "
                                "Pin 1 ist der Pin am Dreieck des Drucks (oben).",
                             expect="Der Schritt wird automatisch grün, sobald der Low-Pegel erkannt ist.", where=["J61"])
            seen = False
            end = time.monotonic() + 60
            while time.monotonic() < end and not fut.done():
                lv = await t.quiet(cmd="motsig.levels")
                if lv.get(key):
                    seen = True
                    break
                await asyncio.sleep(0.1)
            t.r.ask_fut = None
            if seen:
                t.ok(label, "Low am Stecker erkannt")
            elif fut.done():
                t.skip(label, "übersprungen")
            else:
                t.fail(label, "kein Low erkannt")
        e0 = (await t.quiet(cmd="motsig.levels")).get("tacho_edges", 0)
        fut = t.open_ask("Tacho-Zähler", "J61 Pin 4 mehrmals antippen", wait="level", kind="action",
                         do="J61 Pin 4 (TACHO) drei- bis fünfmal kurz mit Pin 1 (GND) verbinden und wieder lösen.",
                         expect="Der Schritt wird grün, sobald 3 Flanken gezählt sind.", where=["J61"])
        edges = 0
        end = time.monotonic() + 60
        while time.monotonic() < end and not fut.done():
            edges = (await t.quiet(cmd="motsig.levels")).get("tacho_edges", 0) - e0
            if edges >= 3:
                break
            await asyncio.sleep(0.1)
        t.r.ask_fut = None
        if edges >= 3:
            t.ok("Tacho-Zähler", f"{edges} Flanken")
        elif fut.done():
            t.skip("Tacho-Zähler", "übersprungen")
        else:
            t.fail("Tacho-Zähler", f"{edges} Flanken")
        await t.data(cmd="motsig.testsig", force=not ((t.tel().get("bat") or {}).get("src") == "usb"))
        await t.confirm("TX (IO17)", "Zeigt das Multimeter etwa die halbe V_MOT?", timeout=120, kind="measure",
                        do="Pin 2 (TX/PWM) gibt jetzt 1 kHz mit 50 % aus. Multimeter DC-Volt: schwarz an J61 Pin 1, rot an Pin 2.",
                        expect="≈ 1,6 V bei JP60 auf 3,3 V · ≈ 2,5 V bei JP60 auf 5 V", where=["J61", "JP60"])
    finally:
        await t.cmd(cmd="motsig.mode", mode="off")
        await t.cmd(cmd="sw", name="mot", on=False)


async def t_j40(t: T) -> None:
    if not await t.ask("Jumper", "Sind die drei Brücken auf J40 gesteckt?", kind="prep",
                       do="J40 braucht eine eingelötete 2×7-Stiftleiste. Drei Jumper stecken: MO–MI (Pin 7–8), TX–RX (Pin 11–12), CS–IO2 (Pin 5–13).",
                       expect="Alle drei Brücken stecken; danach prüft die Firmware automatisch.", where=["J40"]):
        t.skip("J40", "übersprungen")
        return
    r = await t.data(cmd="exp.loop")
    t.check(bool(r.get("spi")), "MOSI → MISO")
    t.check(bool(r.get("uart0")), "TXD0 → RXD0")
    t.check(bool(r.get("gpio")), "CS → IO2")


async def t_buerste(t: T) -> None:
    if not t.battery():
        t.skip("Bürste", "braucht Akku/Netzteil an J10")
        return
    if not await t.ask("Vorbereitung", "Ist der Bürstenmotor an J22 angeschlossen und frei drehbar?", kind="prep",
                       do="Bürstenmotor an J22 (Klemme SEC) anschließen. Es folgen 2 s Lauf.",
                       expect="Bürste frei, nichts im Weg.", where=["J22"]):
        t.skip("Bürste", "übersprungen")
        return
    await t.ensure_3v3()
    i0 = (t.tel().get("bat") or {}).get("i") or 0
    try:
        await t.data(cmd="sw", name="brush", on=True)
        await t.sleep(2.0)
        i1 = (t.tel().get("bat") or {}).get("i") or 0
    finally:
        await t.cmd(cmd="sw", name="brush", on=False)
    t.check(i1 - i0 > 0.05, "Strom", f"+{i1 - i0:.2f} A", f"+{i1 - i0:.2f} A (kein Strom?)")
    await t.confirm("Lauf", "Hat die Bürste 2 s lang gedreht?", expect="Bürste lief an und blieb wieder stehen.", where=["J22"])


async def t_motor(t: T) -> None:
    if not t.battery():
        t.skip("Motor", "braucht Akku/Netzteil an J10")
        return
    if not await t.ask("Vorbereitung", "Sind ESC und Motor angeschlossen und frei?", kind="prep",
                       do="ESC an J20 (MAIN 15A), Signalkabel der ESC an J61, Motor frei drehbar. Es folgen 3 s Lauf mit 20 % PWM.",
                       expect="Motor frei, nichts im Weg. Hand am NOT-AUS.", where=["J20", "J61"]):
        t.skip("Motor", "übersprungen")
        return
    await t.ensure_3v3()
    await t.data(cmd="motsig.mode", mode="pwm")
    await t.data(cmd="sw", name="mot", on=True)
    try:
        await t.sleep(1.0)
        await t.data(cmd="motsig.pwm", duty=20)
        await t.sleep(3.0)
        tel = t.tel()
        i = (tel.get("bat") or {}).get("i") or 0
        rpm = (tel.get("tacho") or {}).get("rpm") or 0
        t.check(i > 0.1, "Strom", f"{i:.2f} A", f"{i:.2f} A")
        if rpm:
            t.ok("Drehzahl", f"{rpm:.0f} rpm")
        else:
            t.skip("Drehzahl", "kein Tacho-Signal")
    finally:
        await coast_off(t)
    await t.confirm("Lauf", "Ist der Motor angelaufen und wieder ausgelaufen?", expect="Motor drehte kurz und ist jetzt aus.", where=["J20"])


def _dev_val(t: T, dev_id: str) -> dict:
    return (t.hub.dev_values.get(dev_id) or {}).get("v") or {}


async def t_device(t: T, dev: dict) -> None:
    dev_id, typ = dev["id"], dev["type"]
    await t.ensure_3v3()
    r = await t.data(cmd="dev.test", dev=dev_id)
    t.check(bool(r.get("pass")), "Automatisch", r.get("msg", ""), r.get("msg", "fehlgeschlagen"))
    if typ in DISPLAY_TYPES:
        await t.confirm("Anzeige", "Zeigt das Display das Testbild?", do="Auf das Display schauen.",
                        expect="Rahmen am Rand, zwei Diagonalen als Kreuz und oben links „OSH V2“.")
    elif typ == "is31fl3741":
        await t.confirm("Anzeige", "Leuchten alle 13 × 9 LEDs im Farbverlauf?", do="Auf die Matrix schauen.",
                        expect="Alle 117 LEDs leuchten, Farben laufen von rot über grün nach blau.")
        await t.cmd(cmd="dev.cmd", dev=dev_id, action="clear")
    elif typ == "neoslider":
        await t.cmd(cmd="dev.cmd", dev=dev_id, action="rgb", rgb="00ff00")
        seen = await _watch_range(t, dev_id, "pos", 800, "Schieber von Anschlag zu Anschlag bewegen")
        t.check(seen, "Schieber", "voller Weg", "Weg zu klein")
        await t.confirm("NeoPixel", "Leuchten die 4 LEDs am Slider grün?", expect="Alle 4 NeoPixel grün.")
        await t.cmd(cmd="dev.cmd", dev=dev_id, action="rgb", rgb="000000")
    elif typ == "encoder":
        seen = await _watch_range(t, dev_id, "pos", 8, "Encoder drehen")
        t.check(seen, "Drehen", "erkannt", "keine Änderung")
        pressed = await _watch(t, dev_id, lambda v: bool(v.get("btn")), "Encoder drücken")
        t.check(pressed, "Taster", "erkannt", "nicht erkannt")
    elif typ == "mpr121":
        mask = 0

        def acc(v: dict) -> bool:
            nonlocal mask
            mask |= int(v.get("touch") or 0)
            return mask == 0xFFF

        ok = await _watch(t, dev_id, acc, "Alle 12 Pads nacheinander berühren", timeout=60)
        t.check(ok, "Pads", "alle 12", f"fehlend: {[k for k in range(12) if not mask >> k & 1]}")
    elif typ == "veml7700":
        start = _dev_val(t, dev_id).get("lux") or 0
        ok = await _watch(t, dev_id, lambda v: (v.get("lux") or 0) < max(0.3 * start, 1), "Sensor abdecken")
        t.check(ok, "Abdecken", f"von {start:.0f} lx gefallen", "Wert fällt nicht")
    elif typ == "vl6180x":
        ok = await _watch(t, dev_id, lambda v: v.get("mm") is not None and v["mm"] < 50, "Hand auf < 5 cm nähern")
        t.check(ok, "Distanz", "< 50 mm erkannt", "keine Annäherung erkannt")
    elif typ == "icm20948":
        ok = await _watch(t, dev_id, lambda v: max(abs(v.get(k) or 0) for k in ("gx", "gy", "gz")) > 60, "IMU drehen")
        t.check(ok, "Gyro", "Drehung erkannt", "keine Drehung erkannt")


WATCH_HINT = {
    "Schieber von Anschlag zu Anschlag bewegen": "Den Schieber einmal ganz nach links und ganz nach rechts schieben.",
    "Encoder drehen": "Den Drehknopf ein paar Rasten drehen.",
    "Encoder drücken": "Den Drehknopf einmal drücken.",
    "Alle 12 Pads nacheinander berühren": "Jedes der 12 Pads (0–11) einmal mit dem Finger berühren.",
    "Sensor abdecken": "Den Lichtsensor mit dem Finger komplett abdecken.",
    "Hand auf < 5 cm nähern": "Die Hand bis auf etwa 3 cm an den Sensor heranführen.",
    "IMU drehen": "Die IMU-Platine in der Hand kurz drehen oder kippen.",
}


async def _watch(t: T, dev_id: str, pred: Callable[[dict], bool], prompt: str, timeout: float = 30) -> bool | None:
    fut_answer = t.open_ask(prompt, prompt, wait="dev", kind="action", do=WATCH_HINT.get(prompt, prompt),
                            expect="Der Schritt wird automatisch grün, sobald der Sensor reagiert.")
    end = time.monotonic() + timeout
    try:
        while time.monotonic() < end:
            if t.r.aborted:
                raise Aborted()
            if fut_answer.done():
                return None  # operator pressed "Überspringen"/Nein
            v = _dev_val(t, dev_id)
            if v and pred(v):
                return True
            await asyncio.sleep(0.1)
        return False
    finally:
        t.r.ask_fut = None


async def _watch_range(t: T, dev_id: str, key: str, span: float, prompt: str) -> bool | None:
    lo, hi = float("inf"), float("-inf")

    def acc(v: dict) -> bool:
        nonlocal lo, hi
        x = v.get(key)
        if x is None:
            return False
        lo, hi = min(lo, x), max(hi, x)
        return hi - lo >= span

    return await _watch(t, dev_id, acc, prompt)


FUNCS: dict[str, Callable[[T], Awaitable[None]]] = {
    "system": t_system,
    "schalter": t_schalter,
    "akku": t_akku,
    "taster": t_taster,
    "status_leds": t_status_leds,
    "led_leiste": t_led_leiste,
    "ntc": t_ntc,
    "temperaturen": t_temperaturen,
    "i2c": t_i2c,
    "motorsignal": t_motorsignal,
    "j40": t_j40,
    "buerste": t_buerste,
    "motor": t_motor,
}


class TestRunner:
    def __init__(self, hub: Hub):
        self.hub = hub
        self.run_id = 0
        self.task: asyncio.Task | None = None
        self.ask_fut: asyncio.Future | None = None
        self.ask_seq = 0
        self.ask_id = 0
        self.aborted = False
        self.results: dict[str, dict] = {}
        self.runs: dict[int, dict] = {}
        self.last_report = ""

    def list(self) -> list[dict]:
        out = [{"name": n, "label": l, "needs": needs, **TEST_INFO.get(n, {})} for n, l, needs in TESTS]
        for d in self.hub.devices:
            out.append({"name": f"dev:{d['id']}", "label": d.get("name") or d["type"], "needs": "any",
                        "about": f"Prüft {d.get('name') or d['type']} auf 0x{d['addr']:02X}: antwortet es, und reagiert es richtig.",
                        "prep": [f"{d['type']} an eine Qwiic-Buchse"], "where": [],
                        "steps": ["Antwort und Plausibilität (automatisch)"] + DEVICE_STEPS.get(d["type"], [])})
        return out

    def busy(self) -> bool:
        return bool(self.task and not self.task.done())

    def _begin(self) -> int:
        if self.busy():
            raise RuntimeError("es läuft bereits ein Test")
        if not self.hub.link:
            raise ConnectionError("keine Verbindung zur Platine")
        self.run_id += 1
        self.aborted = False
        return self.run_id

    def start(self, name: str, src: str) -> dict:
        run = self._begin()
        self.task = asyncio.ensure_future(self._run(run, name))
        return {"run": run}

    def answer(self, run, ok: bool, ask=None) -> dict:
        if not self.ask_fut or self.ask_fut.done():
            return {"answered": False, "why": "keine offene Frage"}
        if run is not None and int(run) != self.run_id:
            return {"answered": False, "why": "anderer Lauf"}
        if ask is not None and int(ask) != self.ask_id:
            return {"answered": False, "why": "Frage ist nicht mehr offen"}  # stale click / double click
        self.ask_fut.set_result(ok)
        return {"answered": True, "ask": self.ask_id}

    def pending(self) -> dict | None:
        if self.ask_fut and not self.ask_fut.done():
            return {"run": self.run_id, "ask": self.ask_id}
        return None

    def abort(self) -> dict:
        self.aborted = True
        if self.ask_fut and not self.ask_fut.done():
            self.ask_fut.set_result(False)
        return {"aborted": self.busy()}

    def result(self, run) -> dict | None:
        return self.runs.get(int(run)) if run is not None else self.runs.get(self.run_id)

    def report(self) -> dict:
        return {"markdown": self.last_report}

    @staticmethod
    def verdict(steps: list[dict], aborted: bool = False) -> str:
        if any(s["st"] == "fail" for s in steps):
            return "FAIL"
        if aborted or not steps or any(s["st"] == "skip" for s in steps):
            return "INCOMPLETE"
        return "PASS"

    async def _run_one(self, run: int, name: str) -> list[dict]:
        t = T(self, run, name)
        aborted = False
        try:
            if name.startswith("dev:"):
                dev = next((d for d in self.hub.devices if d["id"] == name[4:]), None)
                if not dev:
                    t.fail("Gerät", "nicht in der Auswahl")
                else:
                    await t_device(t, dev)
            elif name in FUNCS:
                await FUNCS[name](t)
            else:
                t.fail("Test", f"unbekannt: {name}")
        except Aborted:
            aborted = True
            t.steps.append({"test": name, "step": "Abbruch", "st": "skip", "msg": "abgebrochen"})
        except Exception as e:
            t.steps.append({"test": name, "step": "Fehler", "st": "fail", "msg": str(e)})
        v = self.verdict(t.steps, aborted)
        self.results[name] = {"pass": v == "PASS", "verdict": v, "steps": t.steps, "ts": time.time()}
        self.hub.publish({"t": "test", "run": run, "name": name, "st": "done", "pass": v == "PASS",
                          "verdict": v, "steps": t.steps})
        if aborted:
            raise Aborted()
        return t.steps

    async def _run(self, run: int, name: str) -> None:
        steps: list[dict] = []
        names = [n for n, _, _ in TESTS] + [f"dev:{d['id']}" for d in self.hub.devices] if name == "check" else [name]
        try:
            for n in names:
                steps += await self._run_one(run, n)
        except Aborted:
            steps += self.results.get(n, {}).get("steps", [])
        finally:
            if self.aborted:
                await self.hub.handle({"cmd": "estop"}, "test")
            v = self.verdict(steps, self.aborted)
            self.runs[run] = {"name": name, "pass": v == "PASS", "verdict": v, "steps": steps}
            if name == "check":
                self.last_report = self._markdown(steps, v)
                self._save_report()
                self.hub.publish({"t": "test", "run": run, "name": "check", "st": "done", "pass": v == "PASS",
                                  "verdict": v, "steps": steps})
            else:
                self.last_report = self._markdown(steps, v)

    def _markdown(self, steps: list[dict], verdict: str) -> str:
        h = self.hub.hello or {}
        lines = [
            "# Prüfbericht Main PCB V2",
            "",
            f"- Datum: {time.strftime('%Y-%m-%d %H:%M')}",
            f"- Platine: {h.get('name', '?')} · MAC {h.get('mac', '?')} · Firmware {h.get('fw', '?')}",
            f"- Verbindung: {self.hub.link.kind if self.hub.link else '-'}",
            "",
        ]
        cur = None
        for s in steps:
            if s["test"] != cur:
                cur = s["test"]
                res = self.results.get(cur, {})
                lines += ["", f"## {cur} – {res.get('verdict', '?')}", "", "| Schritt | Ergebnis | Hinweis |", "|---|---|---|"]
            lines.append(f"| {s['step']} | {s['st'].upper()} | {s['msg']} |")
        fails = sum(1 for s in steps if s["st"] == "fail")
        skips = sum(1 for s in steps if s["st"] == "skip")
        lines += ["", f"**Ergebnis: {verdict}** ({fails} Fehler, {skips} übersprungen)", ""]
        return "\n".join(lines)

    def _save_report(self) -> None:
        d = self.hub.logdir / "reports"
        d.mkdir(parents=True, exist_ok=True)
        (d / time.strftime("pruefbericht-%Y%m%d-%H%M%S.md")).write_text(self.last_report, encoding="utf-8")

    # ------------------------------------------------------------------ steps measurement
    def start_steps(self, req: dict, src: str) -> dict:
        run = self._begin()
        if (self.hub.tel or {}).get("bat", {}).get("src") != "bat":
            raise RuntimeError("Stufen-Messung braucht Akku/Netzteil an J10")
        self.task = asyncio.ensure_future(self._steps(req))
        return {"run": run}

    async def _steps(self, req: dict) -> None:
        out = req.get("out", "pwm")
        stages = req.get("stages") or ([20, 40, 60, 80, 100] if out == "pwm" else [1100, 1300, 1500, 1700, 1900]
                                       if out == "servo" else ["eco", "mid", "boost"])
        settle = float(req.get("settle", 2.0))
        rows: list[dict] = []
        h = self.hub
        error = ""

        async def must(r: dict) -> None:
            res = await h.handle(r, "test")
            if not res.get("ok"):
                raise RuntimeError(f"{r['cmd']}: {res.get('err')}")

        saw = False
        try:
            await must({"cmd": "sw", "name": "3v3ext", "on": True})
            await must({"cmd": "motsig.mode", "mode": out})
            await must({"cmd": "sw", "name": "mot", "on": True})
            await asyncio.sleep(1.5 if out == "servo" else 0.5)
            for s in stages:
                if self.aborted or not h.link:
                    break
                if out == "pwm":
                    await must({"cmd": "motsig.pwm", "duty": s})
                elif out == "servo":
                    await must({"cmd": "motsig.servo", "us": s})
                else:
                    await must({"cmd": "motsig.xiaomi", "level": s})
                await asyncio.sleep(settle)
                acc = {"i": [], "p": [], "v": [], "rpm": []}
                end = time.monotonic() + 1.0
                while time.monotonic() < end:
                    tel = h.tel or {}
                    if not tel.get("sw", {}).get("mot"):
                        raise RuntimeError("MOT wurde abgeschaltet (Schutz?)")
                    b = tel.get("bat") or {}
                    for k in ("i", "p", "v"):
                        if b.get(k) is not None:
                            acc[k].append(b[k])
                    rpm = (tel.get("tacho") or {}).get("rpm") or 0
                    saw = saw or rpm > 50
                    acc["rpm"].append(rpm)
                    await asyncio.sleep(0.1)
                avg = {k: round(sum(v) / len(v), 3) if v else None for k, v in acc.items()}
                label = f"{s} %" if out == "pwm" else f"{s} µs" if out == "servo" else str(s)
                rows.append({"set": label, **avg})
                h.publish({"t": "steps", "st": "run", "rows": rows})
        except Exception as e:
            error = str(e)
        finally:
            if out == "pwm":
                await h.handle({"cmd": "motsig.pwm", "duty": 0}, "test")
            elif out == "servo":
                await h.handle({"cmd": "motsig.servo", "us": 1000}, "test")
            else:
                await h.handle({"cmd": "motsig.xiaomi", "level": "off"}, "test")
            t0 = time.monotonic()
            while True:  # coast down before MOT off
                rpm = ((h.tel or {}).get("tacho") or {}).get("rpm") or 0
                saw = saw or rpm > 50
                el = time.monotonic() - t0
                if el >= 0.5 and ((saw and rpm < 50) or (not saw and el > 3.0) or el > 8.0):
                    break
                await asyncio.sleep(0.1)
            await h.handle({"cmd": "motsig.mode", "mode": "off"}, "test")
            await h.handle({"cmd": "sw", "name": "mot", "on": False}, "test")
            h.publish({"t": "steps", "st": "done", "rows": rows, "error": error, "aborted": self.aborted})
            self.runs[self.run_id] = {"name": "steps", "rows": rows, "error": error}
