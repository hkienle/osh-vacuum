# osh-v2-test-firmware – Plan

Ziel: Ein Prüfwerkzeug für die Main PCB V2 und alles, was daran hängt (HMI-Platinen, Motor/ESC, Bürste, NTC,
Qwiic-Breakouts). Jede Funktion einzeln schalten und ablesen, jede Komponente mit PASS/FAIL prüfen, dazu ein
Sauger-Ablauf. Keine Entwicklungsplattform: keine frei belegbaren Pins, keine Skriptsprache, nur was zum Testen nötig ist.

Grundlage: Netzliste aus `Hardware/v2/Main PCB/OSH_Vacuum_V2.kicad_sch` (kicad-cli), Stand `31ACDF0`, abgeglichen mit
[ELEKTRONIK_V2_ERKLAERUNG.md](../../Hardware/v2/ELEKTRONIK_V2_ERKLAERUNG.md) (Session „Final Checkup“). Beide stimmen überein.

---

## 1. Hardware-Kurzreferenz (aus der Netzliste)

### ESP32-S3-WROOM-1-N16R8 – Pinbelegung

| GPIO | Netz | Funktion | Richtung / Pegel | Beschaltung |
|---|---|---|---|---|
| IO0 | BOOT | Boot-Taster SW2 | In, aktiv low | 10k Pull-up |
| EN | ESP_EN | Reset SW1 | – | 10k / 1µ |
| IO1 | EN_3V3_EXT | Schaltet 3V3_EXT (AP2553 U16) | Out, aktiv high | 100k Pull-down |
| IO2 | EXP_IO2 | J40 Pin 13 | frei | – |
| IO3 | EN_5V_EXT | Schaltet 5V_EXT (AP2553 U17) | Out, aktiv high | 100k Pull-down (Strapping, unkritisch) |
| IO4 | NTC_ADC | NTC an J53 (ADC1_CH3) | Analog | 10k Pull-up **an 3V3_EXT**, 1k Serie, 100n |
| IO8 | I2C_SDA | I2C-Bus (INA237, 4× Qwiic, J40.10) | OD | 2k2 Pull-up **an 3V3_EXT** |
| IO9 | I2C_SCL | dito (J40.9) | OD | 2k2 Pull-up **an 3V3_EXT** |
| IO10–13 | EXP_SPI_CS/MOSI/SCK/MISO | J40 Pin 5–8 | frei | – |
| IO14 | BTN_TRIG | SW50 + J50 | In, aktiv low | 10k Pull-up, 1k + 100n RC |
| IO15 | BTN_PLUS | SW51 + J51 | In, aktiv low | dito |
| IO16 | TACHO | J61 Pin 4 über NPN Q61 | In, **invertiert** | 10k Pull-up an +3V3; am Stecker 10k Pull-up an V_MOT (über D63), 47k/47k, C610 DNP |
| IO17 | MOT_TX_PWM | J61 Pin 2 über SN74LVC1T45 (3V3→V_MOT) | Out, nicht invertiert | 100k Pull-down, 10k Serie |
| IO18 | MOT_RX | J61 Pin 3 über NPN Q60 | In, **invertiert**, verträgt 0…36 V | 10k Pull-up an +3V3; am Stecker 10k Pull-up an V_MOT (über D61) |
| IO19/20 | USB D−/D+ | USB-C nativ (USB-Serial/JTAG) | – | 22R, ESD |
| IO21 | BTN_MINUS | SW52 + J52 | In, aktiv low | wie IO14 |
| IO38 | – | Status-LED D2 (weiß) | Out, **aktiv low** | 1k an +3V3 |
| IO39 | PWR_FLT_N | Sammel-Fehler: INA237 Alert + 3× AP2553 FAULT | In, aktiv low, OD | 47k Pull-up |
| IO41 | WS2812_DIN | J60 Pin 2 über SN74LVC1T45 (3V3→5V_EXT) | Out | 100k Pull-down, 220R |
| IO42 | MOT_EN | LM74502 EN (Akku→Motor-XT60 J20) **und** AP2553 U62 (V_MOT) + LED D23 | Out, aktiv high | 10k Pull-down |
| IO45 | BRUSH_EN | 2N7002 Q25 → P-FET AOD409 Q24 → J22 + LED D28 | Out, aktiv high | 10k Pull-down. **Strapping-Pin (VDD_SPI), muss beim Reset low sein** → erst nach dem Boot als Ausgang setzen |
| TXD0/RXD0 | TXD0/RXD0 | J40 Pin 11/12 | UART0 frei (Konsole läuft über USB-CDC) | – |
| IO5–7, 40, 46–48 | – | nicht verbunden | – | – |
| IO35–37 | – | intern Octal-PSRAM, nicht verwenden | – | – |

### Versorgung

- J10 XT60 (Pin 1 GND, Pin 2 +) → F10 25 A → `VBAT_PROT` (TVS SMCJ33A) → Shunt R100 1 mΩ → `VBAT_OUT`.
  **Kein Verpolschutz**: verpolt leitet die TVS, die Sicherung löst aus. Erster Anschluss am Labornetzteil mit Strombegrenzung.
- **Kein Ein/Aus-Latch**: LMR36520 EN hängt an VIN, Platine läuft, sobald Akku dran ist.
- LMR36520 → `5V_BUCK` → SS34 → `5V_SYS` ← SS34 ← USB-VBUS (Dioden-ODER) → LDL1117 → `+3V3` (ESP, INA237, Taster-Pull-ups).
- Schaltbar per AP2553 (strombegrenzt, FAULT → PWR_FLT_N): `3V3_EXT` **0,25–0,31 A** (Qwiic, I2C-Pull-ups, NTC, J40.3),
  `5V_EXT` **1,16–1,34 A** (WS2812 J60, J40.1, JP60-Option), `V_MOT` **0,25–0,31 A** (J61 Pin 5 + Pull-ups RX/TACHO, Quelle per
  JP60: Kappe 1–2 = 3,3 V, 2–3 = 5 V; Enable = MOT_EN).
- Motor-Hauptschalter: LM74502 + N-FET HYG025N06 (Soft-Start ≈ 150–300 ms) → J20 `VBAT_SW`. Enable = MOT_EN. **Nur Ein/Aus, nie pulsen.**
- Akkubereich 3S–7S (9–30 V). Strom spart nur Deep Sleep mit ext1-Wecken über die Taster (IO14/15/21).
- Bürste: P-FET AOD409 → J22 `VBAT_SW2`, Freilauf B560C.

### Messung

- **INA237** (I2C **0x45**, A0=A1=VS): Shunt 1 mΩ high-side, Vbus = `VBAT_OUT`, Die-Temperatur, Alert an PWR_FLT_N.
  Einzige Akkuspannungs- und Strommessung (kein ADC-Teiler). Misst **nur Motor + Bürste**, nicht die Elektronik.
  ADCRANGE=1 → 1,25 mA/LSB, ±40,96 A; SHUNT_CAL = 4096 bei CURRENT_LSB 1,25 mA. Nur-USB-Betrieb erkennbar an Vbus ≈ 0 V.
- NTC an J53 gegen GND, 10k Pull-up an 3V3_EXT. Typ/B-Wert in der Firmware einstellbar (Default 10k / B3950).
- ESP32-S3 interner Temperatursensor.
- Nicht messbar: 5V_SYS, USB-VBUS, V_MOT, JP60-Stellung (nur über Testpunkte TP11–TP16, TP60 mit Multimeter).

### Steckverbinder

| Stecker | Pin 1 | 2 | 3 | 4 | 5 |
|---|---|---|---|---|---|
| J61 Motorsignal (PH5) | GND (10R) | MOT_TX/PWM out | MOT_RX in | TACHO in | V_MOT |
| J60 LED (PH3) | GND | Data (5V) | 5V_EXT | | |
| J50–52 Taster (PH2) | Switch | GND | | | |
| J53 NTC (PH2) | NTC | GND | | | |
| J62–65 Qwiic (SH4) | GND | 3V3_EXT | SDA | SCL | |
| J40 EXP 2×7 | 1 5V_EXT, 2 GND, 3 3V3_EXT, 4 GND, 5 CS/IO10, 6 SCK/IO12, 7 MOSI/IO11, 8 MISO/IO13, 9 SCL, 10 SDA, 11 TXD0, 12 RXD0, 13 IO2, 14 GND | | | | |

Kein CAN-Transceiver bestückt (trotz Blattname „Bedienung_CAN_EXP“).

### Fallen für die Firmware

1. **I2C funktioniert nur mit `EN_3V3_EXT` = high**, auch für den Onboard-INA237, weil die Pull-ups an 3V3_EXT hängen.
   Ohne 3V3_EXT ist keine Akkumessung möglich.
2. **NTC nur mit 3V3_EXT gültig.**
3. MOT_RX und TACHO sind durch die NPN-Stufen **invertiert** → UART-RX mit `invert RX`, PCNT/Interrupt auf fallende Flanke.
   MOT_TX ist **nicht** invertiert.
4. MOT_EN schaltet gleichzeitig Akku an J20 **und** V_MOT. Signaltests ohne Motorstrom: nur über USB versorgen (VBAT fehlt → J20 bleibt tot).
   Reihenfolge: Quellschiene (EN_3V3_EXT bzw. EN_5V_EXT) → MOT_EN → PWM/UART. Abschalten: Signal stopp → warten bis TACHO = 0
   (Timeout) → MOT_EN low. Not-Aus darf sofort abschalten.
4a. **JP60 braucht eine Jumperkappe** (JLC liefert nur die Stiftleiste). Ohne Kappe: kein TX-Pegel, keine Pull-ups für RX/TACHO.
4b. 3V3_EXT ist auf ≈ 0,3 A begrenzt, für alle Qwiic-Geräte zusammen. Die IS31FL3741-Matrix kann mehr ziehen → globalen Strom
    im Test niedrig halten, sonst löst U16 aus (PWR_FLT_N).
4c. J40 ist ab Werk unbestückt → für die Loopbacks Stiftleiste einlöten.
5. PWR_FLT_N ist ein Sammelsignal; die Quelle per Ausschluss bestimmen (INA237 DIAG_ALRT lesen, Rails einzeln schalten).
6. Adressen: INA237 0x45 belegt. Konflikte unter den Breakouts: NeoSlider (seesaw 0x30) ↔ IS31FL3741 (0x30);
   2× VEML7700 (beide 0x10) → nur über PCA9546-Mux gleichzeitig; SSD1306 128×64 (0x3D) ↔ SH1107 128×128 (0x3D).

---

## 2. Was das Werkzeug kann

### Komponenten

Jede Komponente hat Live-Anzeige, die nötige Bedienung und einen Test mit PASS/FAIL. Pins haben ihre feste Funktion.

| Komponente | Anzeige | Bedienung | Test |
|---|---|---|---|
| **Akku / INA237** | Spannung, Strom, Leistung, Ah, Wh, Zellspannung, Ladestand (Zellenzahl wählbar), Min/Max, INA-Temperatur, Quelle USB/Akku | Überstromgrenze setzen | INA antwortet (ID 0x5449), Spannung plausibel, Überstrom-Alarm löst PWR_FLT_N aus |
| **Schalter** 3V3_EXT, 5V_EXT, MOT, BRUSH | Zustand, Fault, Strom-Delta | einzeln an/aus (Bürste auch langsame PWM) | Schalten ohne Fault, Strom-Delta mit Last |
| **Taster** TRIG, PLUS, MINUS, BOOT | Zustand, Zähler | – | jeden Taster einmal drücken (Aufforderung in der UI) |
| **Status-LEDs** STAT, MAIN (D23), SEC (D28) | Zustand | STAT an/aus/blinken; MAIN/SEC folgen MOT/BRUSH | Sichtprüfung bestätigen |
| **LED-Leisten** J60 | Pixelreihe in Echtfarbe | Anzahl, Farbe, einzelne Pixel, Lauflicht, Helligkeit | R/G/B/W nacheinander, Sichtprüfung auf Reihenfolge und verdrehte LEDs |
| **NTC** J53 | °C, Widerstand | B-Wert, R25 | Wert plausibel, offen/Kurzschluss erkannt |
| **Temperaturen** | NTC, INA, ESP-Chip | – | plausibel |
| **Motorsignal** J61 | Modus, Sollwert, TX/RX-Frames (Hex + Xiaomi dekodiert), Fehlerzähler | Modus PWM / Servo-ESC / Xiaomi-UART; Duty, Frequenz, µs, Stufe | mit Brücke Pin 2→3 und 2→4: UART-Loopback und Tacho-Zählung stimmen |
| **Tacho** | RPM, Frequenz | Pulse pro Umdrehung | Drehzahl folgt dem Sollwert |
| **Motor** J20 + ESC | Strom, RPM | an/aus über MOT | Sanftanlauf, Strom und RPM je Stufe |
| **Bürste** J22 | Strom | an/aus | Strom plausibel |
| **I2C-Bus** | gefundene Adressen, Fehler | Scan, Takt 100/400 kHz | Bus frei (SDA/SCL high), INA auf 0x45 |
| **Qwiic-Geräte** | je Gerät Live-Werte (siehe unten) | je Gerät passend | Gerät antwortet + Funktionstest |
| **Erweiterung J40** | – | – | nur Loopback-Test mit Jumpern (MOSI↔MISO, TXD0↔RXD0, CS↔IO2), falls Stiftleiste bestückt |
| **System** | Flash/PSRAM, Reset-Grund, Funk-RSSI, FW-Version | Neustart, Deep Sleep mit Tasterwecken | N16R8 erkannt, Aufwachen per Taster |

### Qwiic-Geräte

Du wählst an, was angeschlossen ist; nur diese Geräte werden angesprochen. Gleiche Adressen schließen sich aus, außer
sie hängen an verschiedenen PCA9546-Kanälen. Ein Bus-Scan zeigt je Gerät „gefunden / fehlt“ und schlägt die Auswahl vor.

| Gerät | Adresse | Anzeige / Bedienung | Test |
|---|---|---|---|
| OLED 1.3" 128×64 SSD1306 | 0x3D (0x3C per Jumper) | Text, Testbild, Kontrast | Testbild, Sichtprüfung |
| OLED 0.91" 128×32 SSD1306 | 0x3C | dito | dito |
| OLED 1.12" 128×128 SH1107 | 0x3D | dito | dito |
| NeoSlider | 0x30 | Schieberwert, 4 NeoPixel | Schieber von Anschlag zu Anschlag |
| RGB-Matrix IS31FL3741 | 0x30 | Muster, Text, Strom (niedrig, 3V3_EXT ≈ 0,3 A) | Muster, Sichtprüfung |
| SHT40 | 0x44 | °C, %rF | plausibel, Seriennummer |
| VEML7700 (gerade / rechtwinklig) | 0x10 | Lux | abdecken → Wert fällt |
| MPR121 | 0x5A | 12 Kanäle | jeden Kanal berühren |
| VL6180X | 0x29 | Distanz | Hand nähern → Wert fällt |
| ICM-20948 | 0x69 | Beschleunigung, Gyro, Magnetfeld | ID, Lage ≈ 1 g |
| ST25DV16K | 0x53/0x57 | UID | Speicher schreiben und zurücklesen |
| Rotary Encoder | 0x36 | Position, Taster, NeoPixel | drehen und drücken |
| PCF8574 | 0x20 | 8 Pins | Muster schreiben, zurücklesen |
| LPS33HW | 0x5D | hPa, °C | plausibel |
| PCA9546 | 0x70 | Kanal | Scan je Kanal |
| Hub, Breakout, Level Booster | passiv | – | Gerät dahinter wird gefunden |

Feste Konflikte: NeoSlider ↔ Matrix (0x30), VEML7700 ↔ VEML7700 (0x10), OLED 1.3" ↔ OLED 1.12" (0x3D). 0x45 ist der INA237.

### Abläufe

| Ablauf | Was passiert |
|---|---|
| **Platinen-Check** | alle Komponenten-Tests der Reihe nach, manuelle Schritte mit Aufforderung, Bericht (Markdown) mit Board-Kennung |
| **Sauger-Bedienung** | TRIG startet den Motor (Halten oder Umschalten), PLUS/MINUS wechseln die Stufe, Bürste optional mit, LED-Leiste zeigt Stufe und Akku, Abschalten bei Unterspannung, NTC-Übertemperatur oder Überstrom, Ausschalten erst bei Tacho = 0 |
| **Stufen-Messung** | jede Stufe kurz anfahren, Strom, Leistung und RPM je Stufe als Tabelle |

### Schalten und Schutz

- Jeder Schalter ist einzeln direkt schaltbar. Verletzt das eine Regel (z. B. MOT aus bei drehendem Motor, I2C ohne
  3V3_EXT), gibt es eine Warnung, aber es wird ausgeführt. Komfortfunktionen wie „I2C-Scan schaltet 3V3_EXT selbst ein“ bleiben.
- Schutz, der immer greift und sich einzeln abschalten lässt: Überstrom-Alarm des INA237 → MOT/BRUSH aus (Interrupt auf IO39),
  Verbindungsverlust → MOT/BRUSH/Motorsignal aus.
- Nach dem Einschalten ist alles aus.
- IO42 schaltet Motor und V_MOT gemeinsam (Hardware). Signal ohne Motorstrom: nur über USB versorgen.

---

## 3. Aufbau

```
Firmware/osh-v2-test-firmware/
  firmware/   ESP-IDF v6 (C), NimBLE, eigene Gerätetreiber; Einrichtung wie AAT_001_01 (EIM, build.sh)
  backend/    osh-v2-test: Python (pyserial, bleak, aiohttp) – Verbindung, API, CLI, MCP
  web/        Vite + React + TS, uPlot; vom Backend ausgeliefert
```

```
Platine ──USB oder BLE──> osh-v2-test (Mac) ──┬── Browser (WebSocket)
                                              ├── CLI  (Terminal, Claude)
                                              └── MCP  (Claude)
```

- **Backend `osh-v2-test`** besitzt die Verbindung zur Platine, über USB oder BLE. Start mit `osh-v2-test`, öffnet die
  Oberfläche unter `localhost`. Oberfläche, CLI und MCP sind gleichberechtigt; Claude kann immer bedienen, egal wie
  verbunden ist. Kein eigener KI-Modus. Alle Befehle mit Absender und Zeitstempel im Log.
- **Firmware** nimmt Befehle über USB und BLE an, gleiches Protokoll: JSON-Zeilen (`{"id":3,"cmd":"sw","name":"mot","on":true}`)
  oder kurze Textbefehle (`sw mot on`, `ina`, `i2c scan`, `dev sht40`), Antwort immer JSON. Telemetrie 10 Hz, Events
  (Taster, Fault) sofort.
- **CLI:** `osh-v2-test cmd "i2c scan"`, `osh-v2-test state`, `osh-v2-test check`.
- **MCP:** `board_command`, `board_state`, `board_check`, `board_estop`, eingetragen in `.mcp.json` des Repos.

---

## 4. Oberfläche

- **Start:** zwei Knöpfe **USB** und **Bluetooth** (bei BLE Liste der Platinen mit RSSI). Ist schon verbunden, direkt weiter.
- **Kopfzeile:** Verbindung, Board-Kennung, Akku-Kurzanzeige, Fault, **NOT-AUS**.
- **Tabs:**
  - **Übersicht:** Kacheln für alle angeschlossenen Komponenten mit Live-Werten und Schaltern, PASS/FAIL-Punkt je Kachel.
  - **Komponenten:** eine Seite je Komponente mit voller Bedienung, Live-Kurve und Test-Knopf.
  - **Abläufe:** Platinen-Check, Sauger-Bedienung, Stufen-Messung.
  - **Angeschlossen:** Auswahl der Qwiic-Geräte und Anschlüsse (LED-Leisten, NTC, ESC-Typ, Bürste, JP60-Stellung), Scan-Abgleich.
- **Log** unten ausklappbar.
- **Gestaltung:** dunkles und helles Thema, eine Akzentfarbe, Farbe sonst nur für Zustände; Zahlen mit fester Breite und Einheit;
  kurze Beschriftungen (`IO42 · MOT`), keine Erklärtexte, Details im Tooltip; Werte direkt im Feld ändern.

---

## 5. Inbetriebnahme (morgen)

Ausführlich mit Sollwerten in Abschnitt 8 von [ELEKTRONIK_V2_ERKLAERUNG.md](../../Hardware/v2/ELEKTRONIK_V2_ERKLAERUNG.md).

1. Sichtprüfung, Kurzschlüsse VBAT_PROT/5V_SYS/3V3 gegen GND ausmessen. XT60 bei `04D906B`: **oberer Pin = GND**.
2. **Nur USB:** TP12 ≈ 4,6–4,8 V, TP13 3,3 V. Firmware flashen, `osh-v2-test` starten. System, STAT-LED, Taster.
3. 3V3_EXT: I2C-Scan (INA 0x45), NTC. 5V_EXT: LED-Leisten mit wenig Helligkeit.
4. Jumperkappe JP60 auf 1–2. MOT an (nur USB): D23, V_MOT, Motorsignal-Loopbacks. Qwiic-Geräte einzeln, dann über Hub/Mux.
5. **Labornetzteil 12–24 V, 100–200 mA Limit:** Spannungen, INA-Spannung, Ruhestrom.
6. MOT und BRUSH ohne Last: TP20 (Sanftanlauf, Oszi an TP21), TP24.
7. Last: Bürste, dann ESC + Motor, Tacho, Strom INA vs. Netzteil, Überstrom-Alarm einmal auslösen. Zuletzt Akku.

Bereitlegen: Jumperkappe JP60, ggf. Stiftleiste J40, Brückenkabel für J61, 10k-NTC, Labornetzteil, Oszi.

---

## 6. Umsetzung (Stand)

- Firmware ESP-IDF v6.0.1 in C, baut ohne Warnungen. Noch nicht auf echter Hardware gelaufen.
- Backend mit Simulator getestet (CLI, Tests, MCP).
- Weboberfläche über das Backend; Direktverbindung per Web Bluetooth ist nicht umgesetzt.
