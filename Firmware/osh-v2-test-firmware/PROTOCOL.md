# osh-v2-test-firmware – Protokoll

Gilt für Firmware ↔ Backend (USB-CDC oder BLE) und, mit kleinen Ergänzungen, für Backend ↔ Clients (WebSocket).

## Rahmen

- Eine Nachricht = eine JSON-Zeile, UTF-8, abgeschlossen mit `\n`. Maximal 2048 Byte pro Zeile.
- BLE: Nordic-UART-Service. Service `6e400001-b5a3-f393-e0a9-e50e24dcca9e`, RX (write, Host → Platine)
  `6e400002-…`, TX (notify, Platine → Host) `6e400003-…`. Zeilen werden in MTU-große Stücke geteilt und am Empfänger
  wieder an `\n` zusammengesetzt. Gerätename `OSH-V2-XXXX` (letzte 2 Byte der MAC).
- USB: USB-Serial-JTAG (CDC), Baudrate egal. Auf USB kommt nur das Protokoll; ESP-IDF-Logs laufen auf UART0 (J40 Pin 11/12).

## Anfragen und Antworten

```json
{"id": 7, "cmd": "sw", "name": "mot", "on": true}
{"id": 7, "ok": true, "data": {...}, "warn": ["MOT off while tacho 1840 rpm"]}
{"id": 7, "ok": false, "err": "unknown device id"}
```

`id` ist eine Zahl vom Client, die Antwort trägt dieselbe `id`. `id` ist reserviert: Geräte werden in Befehlen mit `dev` adressiert. `warn` nur wenn nötig. Jede Anfrage zählt als Heartbeat
für ihren Transport.

## Nachrichten ohne Anfrage

| `t` | Rate | Inhalt |
|---|---|---|
| `tel` | 10 Hz (USB), 5 Hz (BLE) | Telemetrie, siehe unten |
| `dev` | 5 Hz je gewähltem Gerät | `{"t":"dev","id":"imu","st":"ok","v":{...}}` |
| `evt` | sofort | `{"t":"evt","src":"btn","name":"trig","down":true,"n":3}`, `src`: `btn`, `flt`, `safety`, `uart`, `dev`, `vac` |
| `log` | sofort | `{"t":"log","lvl":"i|w|e","msg":"..."}` |

### Telemetrie `tel`

```json
{"t":"tel","ms":123456,
 "bat":{"v":24.12,"i":1.234,"p":29.8,"ah":0.012,"wh":0.29,"src":"bat","cells":6,"cell":4.02,"soc":78,"vmin":23.9,"vmax":24.3,"imax":5.1},
 "temp":{"ntc":24.8,"ntc_r":10230,"ntc_st":"ok|open|short|off","ina":27.1,"chip":38.5},
 "sw":{"3v3ext":true,"5vext":false,"mot":false,"brush":false,"stat":"off|on|blink"},
 "brush_pwm":null,
 "flt":false,"flt_n":0,
 "btn":{"trig":false,"plus":false,"minus":false,"boot":false},
 "tacho":{"rpm":0,"hz":0.0,"ppr":2},
 "motsig":{"mode":"off|pwm|servo|uart|xiaomi","freq":1000,"duty":0,"us":1000,"hz":50,"baud":9600,"fmt":"8E1","level":"off","rx":0,"tx":0,"err":0},
 "safety":{"ocp":true,"link":true,"ocp_a":20.0},
 "ws":{"n":15,"bright":30},
 "i2c":{"hz":400000,"err":0},
 "vac":{"on":false,"run":false,"stage":0}}
```

Nach dem Start ist 3V3_EXT an (INA237, NTC, Überstromalarm brauchen es), alles andere aus.
Zusätzlich: `btn_n` (Druckzähler je Taster), `usb`/`ble` (Transport verbunden), `i2c.ina` (INA erreichbar), `vac.phase`.

Werte, die gerade nicht messbar sind (z. B. INA ohne 3V3_EXT), sind `null`. `bat.src` ist `usb`, wenn `v < 2 V`.

## Befehle

### System

| `cmd` | Argumente | Antwort `data` |
|---|---|---|
| `hello` | – | `{"fw","board","mac","flash_mb","psram_mb","chip_rev","reset","uptime_ms","name"}` |
| `state` | – | letzte `tel` + `dev.list` + Konfiguration |
| `reset` | – | Neustart nach Antwort |
| `sleep` | `wake: "btn"` | Deep Sleep, Wecken mit TRIG/PLUS/MINUS. Vorher alles aus |
| `estop` | – | MOT, BRUSH, Motorsignal, Bürsten-PWM aus; `vac` aus |
| `hb` | – | Heartbeat, leere Antwort (das Backend sendet ihn jede Sekunde) |

### Schalter und Schutz

| `cmd` | Argumente | Hinweis |
|---|---|---|
| `sw` | `name`: `3v3ext`,`5vext`,`mot`,`brush`,`stat`; `on`: bool; bei `stat` auch `mode`: `on/off/blink`, `hz` | direkt, liefert `warn` bei Regelverletzung |
| `brush.pwm` | `hz` (5–200), `duty` (0–100) oder `off: true` | langsame PWM auf BRUSH |
| `safety` | `name`: `ocp` / `link`, `on`: bool; `ocp_a`: Grenze in A | `ocp`: INA-Alarm → MOT/BRUSH aus. `link`: 3 s ohne Anfrage auf dem Transport, der MOT/BRUSH/Motorsignal eingeschaltet hat → aus |

### Messung

| `cmd` | Argumente |
|---|---|
| `ina.cfg` | `adcrange` (0/1), `avg` (1,4,16,64,128,256,512,1024), `ct_us` (Wandlungszeit) |
| `ina.reset` | Ah/Wh und Min/Max zurücksetzen |
| `ina.regs` | alle Register roh → `{"0x00":..}` |
| `ina.alerttest` | prüft INA-Alarm → PWR_FLT_N ohne Strom (Unterspannungsschwelle kurz über VBUS) → `{"pass","low_seen","released"}` |
| `bat.cfg` | `cells` (3–7) |
| `ntc.cfg` | `b`, `r25` |

### LEDs

| `cmd` | Argumente |
|---|---|
| `ws` | `n` (Anzahl), `bright` (0–100), `mode`: `off`, `fill` (`rgb` "ff0000"), `px` (`i`, `rgb`), `chase`, `rainbow`, `test` (R, G, B, W je 1 s) |

### Motorsignal J61, Tacho

| `cmd` | Argumente |
|---|---|
| `motsig.mode` | `mode`: `off`, `pwm`, `servo`, `uart`, `xiaomi` |
| `motsig.pwm` | `freq` (50–20000), `duty` (0–100) |
| `motsig.servo` | `us` (500–2500), `hz` (50–400) |
| `motsig.uart` | `baud` (1200–115200), `fmt` (`8N1`,`8E1`,`8O1`) |
| `motsig.tx` | `hex` "AA55..." oder `txt` |
| `motsig.xiaomi` | `level`: `off`,`eco`,`mid`,`boost` |
| `motsig.levels` | – → `{"rx_gpio","tacho_gpio","rx_pin_low","tacho_pin_low","tacho_edges"}`. `*_pin_low` = Stecker-Pin 3/4 liegt low (NPN invertiert). Eine Brücke Pin 2 → 3/4 ergibt elektrisch keinen gültigen Low (10k Serie gegen 10k Pull-up + Basisteiler), daher kein Loopback |
| `motsig.testsig` | `force` (bool) – PWM 1 kHz 50 % auf Pin 2 zum Nachmessen; mit Akku nur mit `force` |
| `tacho.cfg` | `ppr` |

UART-Empfang kommt als `{"t":"evt","src":"uart","dir":"rx","hex":"...","dec":{...}}` (gebündelt nach 20 ms Pause).

### I2C und Geräte

| `cmd` | Argumente | Antwort |
|---|---|---|
| `i2c.scan` | – | `{"root":[16,69],"mux":{"0":[...],"1":[...]},"bus":{"sda":1,"scl":1}}` (Adressen dezimal; `mux` nur, wenn ein PCA9546 gewählt oder auf 0x70 gefunden) |
| `i2c.speed` | `hz` (100000, 400000) | |
| `i2c.recover` | – | `{"sda":1,"scl":1}` |
| `dev.types` | – | Liste der unterstützten Typen mit Default-Adresse, möglichen Adressen, Gruppe, Name |
| `dev.list` | – | `[{"id","type","addr","mux","name","st"}]`, `st`: `ok`, `missing`, `wrong`, `conflict`, `init` |
| `dev.set` | `devices`: Liste `{"id","type","addr","mux","name"}` | ersetzt die Auswahl, prüft Konflikte, speichert im Flash. Bei Konflikt `ok:false` mit `err` |
| `dev.cmd` | `dev` (Geräte-ID), `action`, Argumente | gerätespezifisch, siehe unten |
| `dev.test` | `dev` (Geräte-ID) | automatischer Teil des Gerätetests → `{"pass":bool,"msg":"..."}` |

Konfliktregel: gleiche Adresse und gleicher Mux-Kanal, oder gleiche Adresse und eines der Geräte am Hauptbus
(Hauptbus-Geräte sind auf jedem Kanal sichtbar). 0x45 (INA237) und, wenn ein PCA9546 gewählt ist, dessen Adresse sind reserviert.

#### Gerätetypen

| `type` | Name | Adressen | `v` (Live-Werte) | `action` |
|---|---|---|---|---|
| `ssd1306_64` | OLED 1.3" 128×64 | 0x3D, 0x3C | – | `text` {`text`}, `test`, `clear`, `contrast` {`v` 0–255}, `invert` {`on`} |
| `ssd1306_32` | OLED 0.91" 128×32 | 0x3C | – | wie oben |
| `sh1107` | OLED 1.12" 128×128 | 0x3D, 0x3C | – | wie oben |
| `neoslider` | NeoSlider | 0x30–0x3F | `pos` 0–1023 | `rgb` {`rgb`} |
| `is31fl3741` | RGB-Matrix 13×9 | 0x30, 0x31, 0x32, 0x33 | – | `test`, `text` {`text`}, `fill` {`rgb`}, `clear`, `current` {`v` 0–255} |
| `sht40` | SHT40 | 0x44 | `t`, `rh` | `heat` (1 s Heizpuls) |
| `veml7700` | VEML7700 | 0x10 | `lux`, `als`, `white` | – |
| `mpr121` | MPR121 | 0x5A–0x5D | `touch` (Bitmaske 12 Bit), `filt` [12] | – |
| `vl6180x` | VL6180X | 0x29 | `mm`, `st`, `lux` | – |
| `icm20948` | ICM-20948 | 0x69, 0x68 | `ax ay az` (g), `gx gy gz` (°/s), `mx my mz` (µT), `t` | `range` {`g` 2/4/8/16, `dps` 250/500/1000/2000} |
| `st25dv` | ST25DV16K | 0x53 | `uid` | `memtest` |
| `encoder` | Rotary Encoder | 0x36–0x3D | `pos`, `btn` | `rgb` {`rgb`}, `zero` |
| `pcf8574` | PCF8574 | 0x20–0x27 | `in` (Byte) | `write` {`v`} |
| `lps33hw` | LPS33HW | 0x5D, 0x5C | `hpa`, `t` | – |
| `pca9546` | PCA9546 Mux | 0x70–0x77 | `ch` | – |

Passive Teile (Hub, Breakout-Board, Level Booster) haben keinen Typ.

### Abläufe

| `cmd` | Argumente |
|---|---|
| `vac.cfg` | `trig`: `hold`/`toggle`, `out`: `pwm`/`servo`/`xiaomi`, `stages`: Liste der Werte (Duty % bzw. µs bzw. `eco`/`mid`/`boost`), `brush`: bool, `uv`: Abschaltspannung V, `ot`: NTC-Grenze °C, `ws`: bool |
| `vac` | `on`: bool – Sauger-Bedienung aktivieren (Taster steuern dann Motor) |
| `exp.loop` | J40-Loopbacks → `{"spi":bool,"uart0":bool,"gpio":bool}` |

## Backend-Erweiterungen (WebSocket `/ws`, HTTP)

- Client → Backend: dieselben Anfragen. Das Backend vergibt eigene `id` gegenüber der Platine und ordnet Antworten zu.
- Zusätzliche Backend-Befehle (`cmd` beginnt mit `bk.`):
  `bk.status` → `{"link":"usb|ble|none","port","ble_name","rssi","clients"}`,
  `bk.connect` {`via`: `usb`/`ble`, `addr`?}, `bk.disconnect`, `bk.ble_scan` → `[{"name","addr","rssi"}]`,
  `bk.tests` → `[{"name":"akku","label":"Akku / INA237","needs":"bat|usb|any","about":"…","prep":["…"],"steps":["…"],"where":["J10"]}]` (Komponententests; Geräte als `dev:<id>`), `bk.test` {`name`} startet einen Test,
  `bk.answer` {`run`, `ask`, `ok`} beantwortet die offene Frage `ask` (Frage-ID aus der `test`-Nachricht; ohne `ask` die gerade offene), `bk.pending` → offene Frage, `bk.check` startet den Platinen-Check,
  `bk.steps` {`motor`: bool} Stufen-Messung, `bk.report` → letzter Bericht (Markdown).
- Backend → Client zusätzlich: `{"t":"bk","link":...}` bei Verbindungswechsel,
  `{"t":"test","run":..,"name":..,"step":..,"st":"run|ask|pass|fail|skip|done","msg":..,"ask":"Frage","ask_id":n,"wait":"btn|dev|level"|null,"kind":"confirm|prep|action|measure","do":"was tun","expect":"was erwartet","where":["J61","TP15"]}` für laufende Tests; `done` trägt `verdict` = `PASS` | `FAIL` | `INCOMPLETE` (übersprungen oder abgebrochen) und `steps`. Schritte mit `wait` werden nur durch das Hardware-Ereignis bestanden; eine Antwort überspringt sie,
  `{"t":"cmdlog","src":"ui|cli|mcp","req":{...},"res":{...}}` für das gemeinsame Log.
- HTTP: `POST /api/cmd` (Body = Anfrage, Antwort = Antwort), `GET /api/state`, `GET /api/log?n=200`.
