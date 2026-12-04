# Elektronik V2 – Erklärung für Testfirmware und Inbetriebnahme

Stand 29.11.2026. Grundlage: Netzliste aus `Main PCB/OSH_Vacuum_V2.kicad_sch` und `HMI PCB/Abbrech_V2.kicad_sch`
(kicad-cli, Stand `hardware-v2` 1de3e7a), Bauteilbeschreibungen im Schaltplan, Funktionsbeschreibung der Entwicklung.
Die bestellte Charge trägt im Siebdruck `COMMIT 04D906B`; Schaltplan und Kupfer sind identisch mit dem aktuellen Stand
(geändert hat sich danach nur der Siebdruck unten an den XT60, siehe Abschnitt 8).

**Wichtig vorab – was es auf der V2 *nicht* gibt** (anders als manche Annahme):

| Gibt es nicht | Stattdessen |
|---|---|
| Akkuspannungs-Teiler am ADC | Akkuspannung misst der **INA237** (I²C) am VBUS-Pin |
| Verpolschutz (FET) | XT60 ist mechanisch codiert; verpolt leitet die TVS D11 und die Sicherung F10 löst aus |
| Selbsthaltung / Hart-AN-AUS | Der 5-V-Wandler läuft **immer**, sobald ein Akku steckt. Aus = Deep Sleep, Wecken über die Taster |
| CAN-Transceiver | entfallen (F-09). TWAI wäre nur über einen externen Transceiver am EXP-Header möglich |
| Fuel-Gauge / BMS-Kommunikation | keine; der T-Pin des Akkus ist nicht angeschlossen |
| Onboard-WS2812-LEDs | entfallen (F-26); nur der LED-Ausgang J60 |
| USB-UART-Brücke | natives USB des ESP32-S3 (USB-Serial-JTAG / CDC) |
| Low-Side-Treiber / DC-Motor am Motor-XT60 | entfallen (F-25); Motorausgang nur für eine ESC |

---

## 1. ESP32-S3-Pinbelegung (U1 = ESP32-S3-WROOM-1-**N16R8**, 16 MB Flash, 8 MB Octal-PSRAM)

| GPIO | Modul-Pin | Netz | Funktion | Richtung | Pegel / Beschaltung |
|---|---|---|---|---|---|
| EN | 3 | ESP_EN | Reset | – | 10 kΩ Pull-up (R1), 1 µF (C3), Taster RESET (SW1) |
| IO0 | 27 | BOOT | Strapping, Taster BOOT | in | 10 kΩ Pull-up (R2), SW2 nach GND. **Low beim Reset = Download-Modus** |
| IO1 | 39 | EN_3V3_EXT | Freigabe Schiene 3V3_EXT (U16) | out | **aktiv high**, 100 kΩ Pull-down (R170) → Default AUS |
| IO2 | 38 | EXP_IO2 | frei am EXP-Header J40 Pin 13 (ADC1_CH1) | – | keine Beschaltung |
| IO3 | 15 | EN_5V_EXT | Freigabe Schiene 5V_EXT (U17) | out | **aktiv high**, 100 kΩ Pull-down (R172) → Default AUS. (IO3 ist JTAG-Strap, nur relevant bei gesetzter eFuse) |
| IO4 | 4 | NTC_ADC | NTC-Messung (ADC1_CH3) | ADC | 1 kΩ Serie (R57), 100 nF am Pin (C53); Teiler siehe 3.3 |
| IO5, IO6, IO7 | 5–7 | – | unbeschaltet | – | – |
| IO8 | 12 | I2C_SDA | I²C SDA (Qwiic, INA237, J40 Pin 10) | I/O | 2,2 kΩ Pull-up (R660) an **3V3_EXT** |
| IO9 | 17 | I2C_SCL | I²C SCL (Qwiic, INA237, J40 Pin 9) | out | 2,2 kΩ Pull-up (R661) an **3V3_EXT** |
| IO10 | 18 | EXP_SPI_CS | SPI CS am J40 Pin 5 | – | keine Beschaltung |
| IO11 | 19 | EXP_SPI_MOSI | SPI MOSI am J40 Pin 7 | – | keine Beschaltung |
| IO12 | 20 | EXP_SPI_SCK | SPI SCK am J40 Pin 6 | – | keine Beschaltung |
| IO13 | 21 | EXP_SPI_MISO | SPI MISO am J40 Pin 8 | – | keine Beschaltung |
| IO14 | 22 | BTN_TRIG | Taster TRIG (SW50 + J50) | in | **aktiv low**; 10 kΩ Pull-up an +3V3 (R50), 1 kΩ Serie (R53), 100 nF (C50). RTC-GPIO (ext1-Wecken) |
| IO15 | 8 | BTN_PLUS | Taster PLUS (SW51 + J51) | in | wie TRIG (R51, R54, C51) |
| IO16 | 9 | TACHO | Tacho der Turbine (J61 Pin 4) | in | **invertiert** (NPN-Stufe Q61), 10 kΩ Pull-up an +3V3 (R615) |
| IO17 | 10 | MOT_TX_PWM | PWM/UART-TX zur ESC (J61 Pin 2) | out | **nicht invertiert**, über Pegelwandler U63 auf V_MOT, 10 kΩ Serie (R606); 100 kΩ Pull-down (R605) |
| IO18 | 11 | MOT_RX | UART-RX von der ESC (J61 Pin 3) | in | **invertiert** (NPN-Stufe Q60), 10 kΩ Pull-up an +3V3 (R611) |
| IO19 / IO20 | 13 / 14 | USB_D− / USB_D+ | natives USB (USB-Serial-JTAG/CDC) | – | je 22 Ω (R6/R5), ESD U2 |
| IO21 | 23 | BTN_MINUS | Taster MINUS (SW52 + J52) | in | wie TRIG (R52, R55, C52) |
| IO35–IO37 | 28–30 | – | **gehören dem Octal-PSRAM**, nicht benutzen | – | unbeschaltet |
| IO38 | 31 | (Net-U1-IO38) | Status-LED STAT (D2, weiß) | out | **aktiv low**: Anode an +3V3, Kathode über 1 kΩ (R10) an IO38 |
| IO39 | 32 | PWR_FLT_N | Sammel-Fehlerleitung (Open-Drain, Wired-OR) | in | **aktiv low**, 47 kΩ Pull-up an +3V3 (R176). Quellen: INA237 ALERT, FAULT von U16, U17, U62 |
| IO40 | 33 | – | unbeschaltet | – | – |
| IO41 | 34 | WS2812_DIN | Daten LED-Ausgang J60 | out | über Pegelwandler U60 auf 5V_EXT, 220 Ω Serie (R601); 100 kΩ Pull-down (R600) |
| IO42 | 35 | MOT_EN | Freigabe Motorschalter (U20/Q20) **und** V_MOT-Schalter (U62) | out | **aktiv high**, 10 kΩ Pull-down (R17); Status-LED MAIN (D23) über 1 kΩ (R22) direkt an diesem Netz |
| IO45 | 26 | BRUSH_EN | Bürstenausgang (Q25 → Q24) | out | **aktiv high**, 10 kΩ Pull-down (R15); Status-LED SEC. (D28) über 1 kΩ (R30). **Strapping-Pin (VDD_SPI)** |
| IO46 | 16 | – | unbeschaltet (Strapping, interner Pull-down) | – | – |
| IO47, IO48 | 24, 25 | – | unbeschaltet | – | – |
| TXD0 | 37 | TXD0 | UART0 TX am J40 Pin 11 | out | ROM-Bootlog erscheint hier |
| RXD0 | 36 | RXD0 | UART0 RX am J40 Pin 12 | in | – |

### Strapping und Booten
- **IO0**: 10 kΩ Pull-up → normaler Start. BOOT halten und RESET drücken → Download-Modus. Flashen über USB-C geht auch
  ohne Akku (5V_SYS kommt dann über D15 aus VBUS).
- **IO45**: muss beim Reset **low** sein (VDD_SPI 3,3 V). R15 10 kΩ zieht ihn nach GND – nichts anderes treibt ihn.
  In der Firmware BRUSH_EN erst nach dem Start als Ausgang setzen.
- **IO46**: offen, interner Pull-down → in Ordnung.
- **IO3**: 100 kΩ nach GND; nur relevant, falls die JTAG-Quellen-eFuse gesetzt wird (Standard: nicht).
- **Alle Leistungsfreigaben haben Pull-downs** (MOT_EN, BRUSH_EN, EN_3V3_EXT, EN_5V_EXT) → während Reset/Boot ist alles aus.
- Temperatur: Modul bis 65 °C Umgebung, mit PSRAM-ECC in der Firmware bis 85 °C (Firmware-Regel aus der Entwicklung).

---

## 2. Stromversorgung

```
Akku XT60 J10 ─ F10 25 A ─ VBAT_PROT ─┬─ D11 TVS SMCJ33A, C100/C101 100 µF 63 V, C140/C141 4,7 µF 100 V
 (9–30 V, 3S–7S)                      ├─ U10 LMR36520 (EN fest an VBAT_PROT) ─ 5V_BUCK 5,12 V ─ D14 SS34 ─┐
                                      └─ R100 1 mΩ (INA237) ─ VBAT_OUT ─┬─ U20/Q20 ─ VBAT_SW ─ J20 Motor-XT60 (ESC)
                                                                       └─ Q24 (P-FET) ─ VBAT_SW2 ─ J22 Bürste
USB-C VBUS ─ D15 SS34 ────────────────────────────────────────────────────────────────────────────┤
                                                                                       5V_SYS (≈ 4,6–4,8 V)
                         ┌──────────────────────────────────────────────────────────────────────────┤
                         ├─ U11 LDL1117S33R ─ +3V3 (immer an: ESP, INA237-VS, Taster-Pull-ups, LED STAT)
                         │        └─ U16 AP2553 (EN IO1, 0,25–0,31 A) ─ 3V3_EXT (Qwiic, I²C-Pull-ups, NTC-Teiler, J40 Pin 3)
                         └─ U17 AP2553 (EN IO3, 1,16–1,34 A) ─ 5V_EXT (LED J60 Pin 3, U60, J40 Pin 1)
JP60 Pin 1 = 3V3_EXT / Pin 2 = VMOT_IN / Pin 3 = 5V_EXT ─ U62 AP2553 (EN MOT_EN, 0,25–0,31 A) ─ V_MOT (J61 Pin 5, U63, Pull-ups RX/TACHO)
```

| Schiene | Quelle | Schaltbar? | Strom / Grenze | Testpunkt |
|---|---|---|---|---|
| VBAT_PROT | Akku nach F10 (25 A NANO2) | nein | – | TP10 |
| 5V_BUCK | U10 LMR36520, 5,12 V (R143 1 MΩ / R144 243 kΩ) | nein (läuft immer mit Akku) | 2 A | TP11 |
| 5V_SYS | Dioden-ODER D14 (Akku) / D15 (USB) | nein | – | TP12, TP17 |
| +3V3 | U11 LDL1117S33R aus 5V_SYS | nein | 1,2 A | TP13, TP32 |
| 3V3_EXT | U16 aus +3V3 | **IO1 high** | 0,25–0,31 A | TP15 |
| 5V_EXT | U17 aus 5V_SYS | **IO3 high** | 1,16–1,34 A | TP16 |
| V_MOT | U62 aus JP60-Wahl (3V3_EXT oder 5V_EXT) | **IO42 (MOT_EN) high** + gewählte Quellschiene an + Jumperkappe | 0,25–0,31 A | TP60 |
| VBAT_OUT | nach Shunt R100 | nein | – | TP23, TP26 |
| VBAT_SW (MOT+) | Q20 HYG025N06 über LM74502 | **IO42 high** (Sanftanlauf ≈ 150–300 ms) | 15 A Dauer | TP20, TP25 |
| VBAT_SW2 (BRUSH+) | Q24 AOD409 | **IO45 high** | – | TP24 |

- **Kein Hart-Aus / keine Selbsthaltung:** U10 EN hängt fest an VBAT_PROT. Mit Akku laufen 5V_SYS und +3V3 immer.
  Strom sparen = Deep Sleep mit ext1-Wecken (ANY_LOW) auf IO14/IO15/IO21; die Pull-ups liegen an +3V3 (immer an),
  interne RTC-Pulls sind nicht nötig. Vor dem Schlafen MOT_EN, BRUSH_EN, EN_3V3_EXT, EN_5V_EXT low; INA237 in Shutdown.
- **Akku-Eingangsbereich:** 3S–7S, 9–30 V (Siebdruck). TVS D11 klemmt bei ≤ 53,3 V.
- **USB allein:** 5V_SYS ≈ VBUS − 0,4 V. ESP, I²C, LEDs (5V_EXT aus USB, Helligkeit begrenzen!) laufen; Motor und Bürste
  haben keine Leistung, der INA237 misst ≈ 0 V Akku. Keine Rückspeisung USB ↔ Akku.
- **USB-Erkennung:** keine VBUS-Leitung zum ESP. Firmware erkennt „nur USB“ daran, dass der INA237 ≈ 0 V misst.
- **Fehlerleitung PWR_FLT_N (IO39, aktiv low):** Wired-OR aus INA237-ALERT und den FAULT-Ausgängen von U16, U17, U62
  (Überstrom/Übertemperatur der Lastschalter). Welche Quelle ausgelöst hat: INA237 `DIAG_ALRT` lesen, sonst
  die drei Schienen einzeln an-/abschalten.

---

## 3. Messungen

### 3.1 Akkuspannung
- **Über den INA237 (U13), Register VBUS (0x05).** Der VBUS-Pin hängt an **VBAT_OUT** (nach Sicherung und Shunt;
  Spannungsfall bei 15 A ≈ 15 mV Shunt + Sicherung).
- LSB 3,125 mV, Bereich 0–85 V. `V_bat = raw × 3,125 mV` (raw unsigned, 16 Bit).
- Kein ADC-Teiler, kein ADC-Kanal für die Akkuspannung.

### 3.2 Strommessung
- **Shunt R100 = 1 mΩ, 1 %, 2512, High-Side** zwischen VBAT_PROT und VBAT_OUT. Gemessen wird **nur der Strom zu Motor
  und Bürste** (Q20 und Q24 hängen an VBAT_OUT). Die Elektronik (U10) hängt *vor* dem Shunt und wird nicht mitgemessen.
- **IC: TI INA237AIDGSR**, 16-Bit-ΔΣ-ADC, kein externer Verstärker, keine Offset-Schaltung. Filter: 10 Ω (R110/R111) +
  100 nF (C110) differenziell.
- **I²C-Adresse 0x45** (A1 = VS, A0 = VS, beide an +3V3).
- Empfehlung `CONFIG.ADCRANGE = 1` (±40,96 mV Shuntbereich, LSB **1,25 µV**):
  `I [A] = VSHUNT_raw (int16) × 1,25 µV / 1 mΩ = VSHUNT_raw × 1,25 mA` → Bereich ±40,96 A.
  Mit `ADCRANGE = 0`: LSB 5 µV → `raw × 5 mA`, Bereich ±163,84 A (gröber).
- Alternativ über `SHUNT_CAL` und Register CURRENT (0x07)/POWER (0x08):
  `CURRENT_LSB = I_max / 2^15` (z. B. 40 A / 32768 ≈ 1,22 mA, gerundet 1,25 mA),
  `SHUNT_CAL = 819,2·10⁶ × CURRENT_LSB × R_SHUNT`, bei ADCRANGE = 1 **× 4**.
  Mit 1,25 mA und 1 mΩ: 1024 × 4 = **4096**. `I = CURRENT_raw × CURRENT_LSB`, `P = 0,2 × CURRENT_LSB × POWER_raw`.
- Weitere Register: CONFIG 0x00, ADC_CONFIG 0x01, SHUNT_CAL 0x02, VSHUNT 0x04, VBUS 0x05, DIETEMP 0x06
  (Bits 15:4, 125 m°C/LSB), DIAG_ALRT 0x0B, SOVL 0x0C (Überstromgrenze), BOVL 0x0E, BUVL 0x0F (Unterspannung),
  MANUFACTURER_ID 0x3E (liest 0x5449 = „TI“).
- **ALERT → PWR_FLT_N (IO39).** Gedacht als Überstromschutz des Motorausgangs: SOVL setzen, Interrupt auf IO39 fallend
  → MOT_EN sofort low (Entwicklungsziel: ALERT → Q20 aus ≲ 0,2 ms). Es gibt **keine** Hardware-Verbindung von ALERT
  zum Motorschalter – das muss die Firmware tun.
- **Firmware-Regel:** jeder I²C-Zugriff, auch auf den INA237, braucht **EN_3V3_EXT (IO1) high** – die I²C-Pull-ups hängen an
  3V3_EXT. Der INA237 selbst ist an +3V3 immer versorgt.

### 3.3 NTC
- **Kein NTC auf der Platine.** Externer Fühler am Stecker **J53** (JST PH 2-pol.: Pin 1 NTC, Pin 2 GND), z. B. an Motor
  oder Abluft.
- Teiler: **R56 = 10 kΩ 1 % an 3V3_EXT** (oben), NTC nach GND (unten), Abgriff über R57 1 kΩ an **IO4 (ADC1_CH3)**,
  C53 100 nF am Pin. Im Schlaf stromlos – **misst nur bei EN_3V3_EXT high**.
- Ausgelegt für einen **10-kΩ-NTC**; B-Wert hängt vom verwendeten Fühler ab (V1-Firmware: Fühler-Datenblatt prüfen,
  üblich B25/85 = 3950 K).
  `R_NTC = 10 kΩ × U_ADC / (3,3 V − U_ADC)`, `T = 1 / (1/298,15 + ln(R_NTC/10 kΩ)/B) − 273,15`.
  Kalibrierte ADC-Werte nutzen (`analogReadMilliVolts`), Dämpfung 11 dB.
- ESD am Stecker über U83.

---

## 4. Motor und Bürste

### 4.1 Saugmotor (Turbine mit eigener ESC)
- **Leistung:** J20 (XT60-Buchse) Pin 2 = MOT+ (VBAT_SW), Pin 1 = GND. Geschaltet von **Q20 HYG025N06LS1C2**
  (High-Side) über **U20 LM74502** mit Ladungspumpe und Sanftanlauf (Rampe ≈ 150–300 ms). Freigabe **IO42 MOT_EN, aktiv
  high**. Nur Ein/Aus – **nicht pulsen/PWMen**. Freilaufdiode D22 (B560C), 100 nF C23 am Ausgang.
- **Geschwindigkeit über J61 MOTOR-SIG** (JST PH 5-pol.):

| J61 Pin | Signal | ESP | Schaltung |
|---|---|---|---|
| 1 | GND (Signal) | – | über 10 Ω (R617) an GND, damit kein Motorstrom durchs Signalkabel |
| 2 | TX / PWM | IO17 | U63 SN74LVC1T45 (A = 3,3 V, B = V_MOT), **10 kΩ Serie** (R606), 100 kΩ Pull-down (R607), TVS D65. **Nicht invertiert.** Nicht akkufest (≤ 3 mA in die Klemmdioden) |
| 3 | RX | IO18 | NPN-Stufe Q60 (47 kΩ Serie, 47 kΩ B–E, D66 gegen negative Spannung), Pull-up 10 kΩ an V_MOT über D61 (für Open-Collector). **Invertiert.** Verträgt 0…+36 V |
| 4 | TACHO | IO16 | wie RX mit Q61, Pull-up R612 über D63. **Invertiert.** C610 (1 nF Filter) ist DNP |
| 5 | V_MOT / V_LOGIC | – | Ausgang 3,3 V oder 5 V (JP60), nur mit MOT_EN; TVS D64 |

- **V_MOT-Wahl (JP60, Stiftleiste 1×3, bestückt):** Kappe **1–2 = 3,3 V**, **2–3 = 5 V**. In der aktuellen Netzliste gibt es
  **keine Lötbrücke JP61 mehr** – V_MOT kommt nur über die Kappe. JLC liefert nur die Stiftleiste; **ohne Jumperkappe ist
  V_MOT offen**: kein TX-Pegel, keine Pull-ups für RX/TACHO. Kappe vor dem Test stecken.
- **V_MOT ist nur da, wenn** MOT_EN high **und** die gewählte Quellschiene an ist (EN_3V3_EXT bzw. EN_5V_EXT) **und** die
  Kappe steckt. Die Firmware-Reihenfolge ist also: EN_3V3_EXT (bzw. EN_5V_EXT) → MOT_EN → PWM/UART.
- **Servo-/Duty-PWM:** V1-Firmware nutzt LEDC mit **1 kHz** (`motor_generic_pwm`). Freigegeben laut Entwicklung: Servo-PWM
  und UART ≤ 115 200 Bd; DShot nicht. Zulässige Last an Pin 2: ≤ 100 pF, ESC-Eingang ≥ 100 kΩ (wegen R606 10 kΩ).
- **Xiaomi-G-UART-ESC (V1-Firmware):** `Serial2`, 9600 Bd 8E1, TX = IO17, RX = IO18 – passt zur V2-Pinbelegung.
  **Neu bei V2: RX ist durch die Transistorstufe invertiert, TX nicht.** In Arduino invertiert `Serial2.begin(…, invert=true)`
  beide Richtungen; nur RX invertieren mit ESP-IDF:
  ```cpp
  Serial2.begin(9600, SERIAL_8E1, 18 /*RX*/, 17 /*TX*/);
  uart_set_line_inverse(UART_NUM_2, UART_SIGNAL_RXD_INV);
  ```
- **TACHO:** Flanken zählen (PCNT oder Interrupt); invertiert, braucht bei Open-Collector-Tacho V_MOT als Pull-up.
- **Regeln aus der Entwicklung (LM74502):** Q20 erst abschalten, wenn der Motor steht (TACHO = 0); ESC-Bremse aus.
  Not-Aus bei Überstrom ist unkritisch.

### 4.2 Bürstenmotor
- J22 (DORABO 3,81 mm, 2-pol.): Pin 1 = BRUSH+ (VBAT_SW2), Pin 2 = GND.
- **Q24 AOD409** (P-FET, High-Side), angesteuert über **Q25 2N7002** von **IO45 BRUSH_EN, aktiv high**. Gate-Klemme D26
  (12 V), R28 47 kΩ G–S (Default aus), R29 10 kΩ Gate-Serie. Freilauf D27 (B560C).
- Ausgelegt als **Ein/Aus**. Wegen 47 kΩ Pull-up schaltet Q24 langsam ab → PWM nur sehr niederfrequent und Wärme prüfen.
- Status-LED SEC. (D28) zeigt BRUSH_EN.

### 4.3 Sonstige geschaltete Ausgänge
Nur die vier Lastschalter: U16 (3V3_EXT, IO1), U17 (5V_EXT, IO3), U62 (V_MOT, IO42), dazu Q20 (IO42) und Q24 (IO45).
Keine weiteren MOSFET-Ausgänge.

---

## 5. Steckverbinder

| Stecker | Typ | Pinout |
|---|---|---|
| J1 USB-C | HRO TYPE-C-31-M-12 | natives USB (IO19/IO20), CC1/CC2 je 5,1 kΩ nach GND (Sink), ESD U2, VBUS-TVS D3 |
| J10 Akku | XT60PW-M (Stecker) | Pin 1 = GND, Pin 2 = + (zu F10) |
| J20 Motor | XT60PW-F (Buchse) | Pin 1 = GND, Pin 2 = MOT+ (VBAT_SW) |
| J22 Bürste | DORABO 3,81 mm 2-pol. | 1 BRUSH+, 2 GND |
| J61 MOTOR-SIG | JST PH 2,0 5-pol. SMD | 1 GND (10 Ω), 2 TX/PWM, 3 RX, 4 TACHO, 5 V_MOT |
| J53 NTC | JST PH 2,0 2-pol. SMD | 1 NTC, 2 GND |
| J60 LED | JST PH 2,0 3-pol. SMD | 1 GND, 2 DIN (5-V-Pegel), 3 5V_EXT |
| J50 / J51 / J52 Taster | JST PH 2,0 2-pol. SMD | 1 BTN (TRIG / PLUS / MINUS), 2 GND – parallel zu SW50/SW51/SW52 |
| J62–J65 Qwiic QT1–QT4 | SH 1,0 4-pol. (Qwiic/STEMMA QT) | 1 GND, 2 3V3_EXT, 3 SDA, 4 SCL; je 22 Ω in SDA/SCL und ESD (U81, U85, U82, U84) |
| J40 EXP | 2×7, 2,54 mm, **ab Werk unbestückt** | 1 5V_EXT · 2 GND · 3 3V3_EXT · 4 GND · 5 SPI_CS (IO10) · 6 SPI_SCK (IO12) · 7 SPI_MOSI (IO11) · 8 SPI_MISO (IO13) · 9 SCL (IO9) · 10 SDA (IO8) · 11 TXD0 · 12 RXD0 · 13 IO2 · 14 GND |
| JP60 | Stiftleiste 1×3, bestückt | 1 3V3_EXT · 2 VMOT_IN · 3 5V_EXT (Kappe 1–2 = 3,3 V, 2–3 = 5 V) |

- **I²C:** ein Bus, IO8 = SDA, IO9 = SCL, fest 3,3 V, keine Pegelwandler. Pull-ups 2 × 2,2 kΩ an **3V3_EXT**. 3V3_EXT ist
  schaltbar (IO1) und auf 0,25–0,31 A begrenzt – gilt für alle vier Qwiic-Buchsen zusammen mit J40 Pin 3 und dem NTC-Teiler.
  400 kHz ist das Entwicklungsziel (am Prototyp zu prüfen).
- **UART:** UART0 nur am EXP-Header (unbestückt). Der Motor-UART läuft auf IO17/IO18 über J61.
- **CAN:** keiner.
- **USB:** nativ (USB-Serial-JTAG). In Arduino „USB CDC On Boot: Enabled“, Flashen ohne BOOT-Taster meist automatisch.
- Montagehinweis aus der Entwicklung: an den PH-Buchsen nur Kontakte SPH-002T-P0.5S, Kabel ≤ 5 cm hinter der Buchse fixieren.

---

## 6. HMI-Platine (Abbrechplatine)

Ein Nutzen mit eigenständigen Teilplatinen, **ohne eigene Logik** – nur LEDs, Kondensatoren und Taster. Alle Stecker
(JST PH SMD liegend und THT stehend, Unterseite) sind **nicht bestückt**; jeder Anschluss hat beide Footprints.

| Teilplatine | Inhalt | Anschluss an die Hauptplatine |
|---|---|---|
| LED-Leiste A, 56 mm | 10 × WS2812B-2020 (V6), je 100 nF, 10 µF am Eingang | J60 (LED): **1 GND · 2 DIN · 3 5 V** (Siebdruck `G D +`), Ein- und Ausgang |
| LED-Leiste B, 56 mm | 5 × WS2812B-5050 (V6), je 100 nF, 10 µF am Eingang | wie A |
| Einzeltaster T1–T4 | je 1 × TS-1187A-C-A-B (2,6 N) | J50/J51/J52: **1 Schalter · 2 GND** (Siebdruck `S G`) |
| Doppeltaster T5/T6 | 2 Taster, getrennte Netze, zwei Stecker | wie Einzeltaster |

- **Daten:** jede Leiste hat `IN` (rechts) und `OUT` (links); Leisten lassen sich verketten (OUT → IN der nächsten). Reihenfolge
  der Pixel: D1 (am IN) zuerst. Standard-WS2812-Timing (800 kHz, GRB).
- **Strom:** 5V_EXT ist auf **1,16–1,34 A** begrenzt. 15 LEDs voll weiß liegen in dieser Größenordnung → im Test Helligkeit
  begrenzen (z. B. ≤ 30 %). LEDs nur mit **EN_5V_EXT (IO3) high** – sonst sind Versorgung und Pegelwandler U60 aus.
- **Taster:** schalten nach GND, Pull-up sitzt auf der Hauptplatine (10 kΩ an +3V3) → aktiv low, parallel zu den Onboard-Tastern.
- Kabel 1:1 (Pin 1 auf Pin 1). Ein verdrehtes LED-Kabel vertauscht 5 V und GND.
- Kein Display auf der HMI-Platine; ein Display käme über Qwiic oder SPI am EXP-Header.

---

## 7. Onboard-I²C-Teilnehmer

| Teilnehmer | Adresse |
|---|---|
| INA237 (U13) | **0x45** |

Sonst nichts auf dem Bus. Gegen die genannten Adafruit-Breakouts gibt es **keinen Konflikt** (SSD1306 0x3C/0x3D, SH1107
0x3C/0x3D, IS31FL3741 0x30, MPR121 0x5A, VL6180X 0x29, ICM-20948 0x69, ST25DV 0x53/0x57, PCA9546 0x70, PCF8574 0x20,
SHT40 0x44, VEML7700 0x10, LPS33HW 0x5D, seesaw 0x30/0x36/0x49). Untereinander kollidieren IS31FL3741 und seesaw
(beide 0x30 möglich) sowie SSD1306/SH1107 (0x3C/0x3D).

---

## 8. Risiken und Inbetriebnahme

### Bekannte Punkte
1. **Siebdruck unten an beiden XT60 vertauscht** (Charge `COMMIT 04D906B`): Der **obere Pin (eckiges Pad) ist GND**, der
   untere ist +. Kupfer und Stecker sind richtig, nur die Beschriftung „+“/„−“ unten ist falsch. Korrigiert ab 31ACDF0.
2. **JP60 braucht eine Jumperkappe**, sonst kein V_MOT (Abschnitt 4.1).
3. **I²C und NTC funktionieren nur mit EN_3V3_EXT (IO1) high**, LEDs nur mit EN_5V_EXT (IO3) high.
4. **RX und TACHO sind invertiert**, TX/PWM nicht.
5. **IO45 (Bürste) ist Strapping-Pin** – beim Reset muss er low bleiben (R15 sorgt dafür).
6. **ALERT/Überstrom ist Firmware-Sache:** Interrupt auf IO39 → MOT_EN low.
7. **Kein Verpolschutz:** verpolter Akku → D11 leitet, F10 (25 A) löst aus. Am Labornetzteil Polung doppelt prüfen.
8. Motorschalter nicht pulsen; Q20 erst ausschalten, wenn TACHO = 0.

### Reihenfolge erste Inbetriebnahme
1. **Sichtprüfung:** Kurzschluss VBAT_PROT–GND (TP10–TP14) und 5V_SYS/3V3–GND mit dem Multimeter ausschließen.
2. **Nur USB-C (ohne Akku):** TP12 5V_SYS ≈ 4,6–4,8 V, TP13 +3V3 = 3,3 V. Firmware flashen, Log über USB-CDC.
   STAT-LED (IO38 low) testen, Taster (IO14/15/21 lesen low bei Druck).
3. **Labornetzteil statt Akku**, 12–24 V, **Strombegrenzung 100–200 mA**, ohne Motor/Bürste. Erwartet im Leerlauf mit laufendem
   ESP einige 10 mA. Messen: TP10 VBAT_PROT, TP11 5V_BUCK ≈ 5,12 V, TP12 5V_SYS ≈ 4,7 V, TP13 3,3 V. PWR_FLT_N (TP18/TP34) high.
4. **Schienen einzeln:** IO1 high → TP15 3V3_EXT; INA237 auf 0x45 scannen, VBUS ≈ Netzteilspannung. IO3 high → TP16 5V_EXT;
   LED-Leiste anstecken, Helligkeit niedrig. PWR_FLT_N bleibt high.
5. **Jumperkappe JP60 auf 1–2 (3,3 V).** IO42 high ohne Last: D23 (MAIN) leuchtet, TP20 VBAT_SW steigt in ≈ 0,15–0,3 s auf
   Eingangsspannung, TP60 V_MOT = 3,3 V. TX-Signal an J61 Pin 2 messen. Vor dem Abschalten 1 s warten.
6. **Bürste ohne Last:** IO45 high → D28 (SEC.) leuchtet, TP24 = Eingangsspannung.
7. **NTC** an J53 (10 kΩ bei 25 °C ≈ 1,65 V an IO4).
8. **Erst dann mit Last:** Strombegrenzung schrittweise erhöhen, ESC an J20 (Einschaltstrom begrenzt der Sanftanlauf),
   Signal an J61, TACHO zählen, Strom über INA237 mit Netzteilanzeige vergleichen. SOVL im INA237 setzen und den
   Not-Aus über IO39 einmal auslösen.

### Testpunkte
TP10 VBAT_PROT · TP11 5V_BUCK · TP12/TP17 5V_SYS · TP13/TP32 +3V3 · TP15 3V3_EXT · TP16 5V_EXT · TP18/TP34 PWR_FLT_N ·
TP20/TP25 VBAT_SW (MOT+) · TP21/TP27 MOT_GATE · TP22 MOT_VCAP · TP23/TP26 VBAT_OUT · TP24 VBAT_SW2 (BRUSH+) ·
TP28 MOT_EN · TP60 V_MOT · GND: TP14, TP19, TP29, TP30, TP31, TP33, TP35, TP36.
Vorne auf der Platine stehen bei einigen Testpunkten nur Nummern (17, 19, 25–29, 32–34).
