// Tooltip texts for `data-tip` (see ui/Tooltip.tsx). Format: first line = heading, further lines = details,
// "Key: value" (key ≤ 22 chars) = key/value row. Facts: Hardware/v2/ELEKTRONIK_V2_ERKLAERUNG.md, PROTOCOL.md.
import type { DevState, MotMode, SwName } from '../proto';
import { CONNECTORS } from '../board/pinout';
import { hhmmss } from './fmt';
import { hex2 } from '../catalog';
import { MAIN_VALUES } from '../devices/meta';

type Line = string | false | null | undefined | 0;

/** Joins non-empty lines with "\n". */
export const tip = (...lines: Line[]) => lines.filter((l): l is string => typeof l === 'string' && l !== '').join('\n');

// ---------- switches ----------

export const SW_TIP: Record<SwName, string> = {
  '3v3ext': tip(
    '3V3_EXT · Schiene für I2C und NTC',
    'Pin: IO1 (EN_3V3_EXT, aktiv high)',
    'Schalter: U16 AP2553 aus +3V3',
    'Strombegrenzung: 0,25–0,31 A',
    'Speist Qwiic J62–J65, I2C-Pull-ups, NTC-Teiler, J40.3',
    'Ohne 3V3_EXT: kein I2C, kein INA237, kein NTC',
    'Testpunkt: TP15 ≈ 3,3 V',
  ),
  '5vext': tip(
    '5V_EXT · Schiene für LED-Leiste',
    'Pin: IO3 (EN_5V_EXT, aktiv high)',
    'Schalter: U17 AP2553 aus 5V_SYS',
    'Strombegrenzung: 1,16–1,34 A',
    'Speist LED-Leiste J60, Pegelwandler U60, J40.1',
    'Testpunkt: TP16 ≈ 5 V',
  ),
  mot: tip(
    'MOT · Motorschalter',
    'Pin: IO42 (MOT_EN, aktiv high)',
    'Schaltet Akku → J20 über Q20 / LM74502',
    'Sanftanlauf: ≈ 150–300 ms',
    'Zugleich V_MOT (U62) für J61 und LED MAIN D23',
    'Testpunkte: TP20 VBAT_SW, TP60 V_MOT',
    'Nur Ein/Aus, nicht pulsen',
  ),
  brush: tip(
    'BRUSH · Bürstenschalter',
    'Pin: IO45 (BRUSH_EN, aktiv high)',
    'Schaltet Akku → J22 über Q24 AOD409 (P-FET)',
    'LED SEC D28 zeigt den Zustand',
    'Testpunkt: TP24 VBAT_SW2',
    'IO45 ist Strapping-Pin (beim Reset low)',
  ),
  stat: tip(
    'STAT · Status-LED D2 (weiß)',
    'Pin: IO38, aktiv low',
    'Befehl: sw name=stat mode=off|on|blink',
  ),
};

export const swClick = (name: SwName, armed: boolean) =>
  armed ? 'Klick: bestätigt das Einschalten'
  : name === 'mot' || name === 'brush' ? 'Klick: ein/aus (mit Akku: zweiter Klick)'
  : 'Klick: ein/aus';

// ---------- test results ----------

export type ResKey = 'pass' | 'fail' | 'incomplete' | 'run' | 'ask' | 'none';

export const RES_TIP: Record<ResKey, string> = {
  pass: 'PASS\nLetzter Lauf: alle Schritte bestanden',
  fail: 'FAIL\nLetzter Lauf: mindestens ein Schritt fehlgeschlagen',
  incomplete: 'Unvollständig\nLetzter Lauf: Schritte übersprungen oder abgebrochen',
  run: 'Test läuft',
  ask: 'Test wartet auf Antwort\nFrage unten beantworten (J / N)',
  none: 'Ungeprüft\nIn dieser Sitzung noch kein Testlauf',
};

/** What each backend test (bk.tests) checks. */
export const TEST_TIP: Record<string, string> = {
  system: tip('System', 'hello: Flash 16 MB, PSRAM ≥ 8 MB', 'Firmware-Version und Reset-Grund'),
  schalter: tip('Schalter', '3V3_EXT, 5V_EXT an, ohne PWR_FLT_N', 'Frage: TP15 ≈ 3,3 V, TP16 ≈ 5 V', 'MOT an: LED D23, TP60 V_MOT', 'BRUSH an: LED D28', 'Mit Akku: Rückfrage vor MOT/BRUSH'),
  akku: tip('Akku / INA237', 'INA237 antwortet auf 0x45', 'Spannung 9–30 V (oder nur USB)', 'Ruhestrom Motorpfad < 0,2 A', 'ina.alerttest: Alarm zieht PWR_FLT_N'),
  taster: tip('Taster', 'TRIG, PLUS, MINUS, BOOT nacheinander drücken', 'Wartet je Taster bis 60 s auf das Event'),
  status_leds: tip('Status-LEDs', 'STAT D2 blinkt 2 Hz', 'Frage: blinkt sie?'),
  led_leiste: tip('LED-Leiste', '5V_EXT an, RGBW-Test mit 20 %', 'Lauflicht: Reihenfolge ab IN', 'Zwei Sichtprüfungen'),
  ntc: tip('NTC', 'Fühler an J53 nicht offen / kein Schluss', 'Temperatur plausibel 0–60 °C'),
  temperaturen: tip('Temperaturen', 'ESP32-Chip 5–85 °C', 'INA237 5–85 °C'),
  i2c: tip('I2C-Bus', 'i2c.scan: SDA und SCL high', 'INA237 auf 0x45 gefunden', 'Listet alle gefundenen Adressen'),
  motorsignal: tip('Motorsignal / Tacho', 'MOT an, Ruhepegel RX/TACHO über V_MOT', 'J61 Pin 3 und 4 gegen Pin 1 brücken', 'Tacho: ≥ 3 Flanken', 'TX: 1 kHz 50 % an Pin 2 nachmessen'),
  j40: tip('Erweiterung J40', 'Braucht Brücken 7–8, 11–12, 5–13', 'exp.loop: SPI, UART0, GPIO'),
  buerste: tip('Bürste', 'Braucht Akku an J10', 'BRUSH 2 s an, Strom +0,05 A?', 'Frage: hat sie gedreht?'),
  motor: tip('Motor', 'Braucht Akku, ESC an J20, Signal J61', '3 s mit 20 % PWM', 'Strom > 0,1 A, Drehzahl vom Tacho', 'Auslaufen, dann MOT aus'),
};

export const testTip = (name: string, label?: string) =>
  TEST_TIP[name] ?? (name.startsWith('dev:') ? tip(label ?? name, 'Gerätetest: dev.test (automatisch)', 'dazu je nach Typ Sicht- oder Bedienprüfung') : label ?? name);

// ---------- components (inspector keys) ----------

export const COMP_TIP: Record<string, string> = {
  bat: tip('Akku / INA237', 'Stecker: J10 XT60, 3S–7S, 9–30 V', 'Messung: INA237 U13, Shunt R100 1 mΩ', 'Sicherung: F10 25 A'),
  sw: 'Schalter\n3V3_EXT, 5V_EXT, MOT, BRUSH, STAT',
  btn: tip('Taster', 'TRIG IO14 · PLUS IO15 · MINUS IO21 · BOOT IO0', 'aktiv low, 10 kΩ Pull-up an +3V3', 'Stecker J50–J52 parallel zu SW50–SW52'),
  led: tip('Status-LEDs', 'D2 STAT: IO38 aktiv low', 'D23 MAIN: folgt MOT_EN', 'D28 SEC: folgt BRUSH_EN'),
  ws: tip('LED-Leiste', 'Stecker: J60 (GND, DIN, 5V_EXT)', 'Daten: IO41 über U60 auf 5 V', 'WS2812B, 800 kHz, GRB'),
  ntc: tip('NTC', 'Stecker: J53, Fühler 10 kΩ', 'Teiler 10 kΩ an 3V3_EXT, ADC IO4'),
  temp: tip('Temperaturen', 'NTC an J53, INA237-Chip, ESP32-S3-Chip'),
  motsig: tip('Motorsignal / Tacho', 'Stecker: J61 (PH 5-pol.)', 'TX/PWM IO17 · RX IO18 · Tacho IO16', 'Pegel V_MOT über JP60 (3,3 / 5 V)'),
  tacho: tip('Tacho', 'J61 Pin 4 → IO16, invertiert', 'Pull-up über V_MOT'),
  mot: tip('Motor', 'Stecker: J20 XT60, nur für ESC', 'Schalter Q20 über LM74502, IO42'),
  brush: tip('Bürste', 'Klemme J22, Q24 AOD409, IO45'),
  i2c: tip('Qwiic / I2C', 'J62–J65, IO8 SDA, IO9 SCL', 'Pull-ups 2,2 kΩ an 3V3_EXT', 'Onboard: INA237 auf 0x45'),
  exp: tip('Erweiterung J40', '2×7 Stiftleiste, ab Werk unbestückt', 'SPI, UART0, I2C, IO2, 5V/3V3_EXT'),
  sys: tip('System', 'ESP32-S3-WROOM-1 N16R8', 'USB-C J1, RESET SW1, BOOT SW2'),
};

// ---------- temperatures ----------

export const TEMP_TIP = {
  ntc: tip('NTC · externer Fühler an J53', 'Messung: Teiler 10 kΩ an 3V3_EXT, ADC IO4', 'Fühler: 10 kΩ bei 25 °C, B-Wert einstellbar', 'Offen: > 3,0 V am ADC · Schluss: < 0,05 V', 'Nur mit 3V3_EXT an'),
  ina: tip('INA237 · Chiptemperatur U13', 'Register DIETEMP (0x06), 125 m°C/LSB', 'Sitzt neben Shunt R100 im Akkupfad', 'Plausibel im Test: 5–85 °C'),
  chip: tip('ESP32-S3 · interner Sensor U1', 'Chip-Temperatur, nicht Umgebung', 'Modul bis 65 °C Umgebung', 'Plausibel im Test: 5–85 °C'),
};

// ---------- devices ----------

export const DEV_ST_TIP: Record<DevState, string> = {
  ok: 'ok · Gerät antwortet, Werte kommen',
  missing: 'fehlt · keine Antwort auf der Adresse',
  wrong: 'anderes Gerät · Adresse antwortet, Kennung passt nicht',
  conflict: 'Konflikt · Adresse doppelt auf demselben Kanal',
  init: 'init · Gerät wird initialisiert',
  off: 'aus · 3V3_EXT aus oder Gerät inaktiv',
};

interface DevInfo { what: string; vals?: string; act?: string }

const DEV_INFO: Record<string, DevInfo> = {
  ssd1306_64: { what: 'OLED 128×64, SSD1306', act: 'text, test, clear, contrast, invert' },
  ssd1306_32: { what: 'OLED 128×32, SSD1306', act: 'text, test, clear, contrast, invert' },
  sh1107: { what: 'OLED 128×128, SH1107', act: 'text, test, clear, contrast, invert' },
  neoslider: { what: 'Schiebepoti mit 4 NeoPixeln (seesaw)', vals: 'pos 0–1023', act: 'rgb' },
  is31fl3741: { what: 'RGB-Matrix 13×9, IS31FL3741', act: 'test, text, fill, clear, current' },
  sht40: { what: 'Temperatur und Feuchte', vals: 't °C, rh %rF', act: 'heat (1 s Heizpuls)' },
  veml7700: { what: 'Umgebungslicht', vals: 'lux, als, white' },
  mpr121: { what: '12 kapazitive Touch-Pads', vals: 'touch (12-Bit-Maske), filt' },
  vl6180x: { what: 'Abstand (ToF) und Licht', vals: 'mm, st, lux' },
  icm20948: { what: '9-Achsen-IMU', vals: 'a (g), g (°/s), m (µT), t', act: 'range' },
  st25dv: { what: 'NFC-Tag mit EEPROM', vals: 'uid', act: 'memtest' },
  encoder: { what: 'Drehgeber mit Taster und NeoPixel (seesaw)', vals: 'pos, btn', act: 'rgb, zero' },
  pcf8574: { what: '8-Bit-Port-Expander', vals: 'in (Byte)', act: 'write' },
  lps33hw: { what: 'Luftdruck', vals: 'hpa, t' },
  pca9546: { what: 'I2C-Multiplexer, 4 Kanäle', vals: 'ch (aktiver Kanal)' },
};

export function devTypeTip(type: string, name: string, addrs: number[], def: number) {
  const i = DEV_INFO[type];
  const hx = (a: number) => '0x' + a.toString(16).toUpperCase().padStart(2, '0');
  return tip(
    name,
    i?.what,
    `Typ: ${type}`,
    `Standardadresse: ${hx(def)}`,
    addrs.length > 1 && `Mögliche: ${addrs.length > 4 ? `${hx(addrs[0])}–${hx(addrs[addrs.length - 1])}` : addrs.map(hx).join(', ')}`,
    i?.vals && `Live: ${i.vals}`,
    i?.act && `Aktionen: ${i.act}`,
  );
}

/** Device row tooltip: type, address, channel, status meaning, main value. */
export function devRowTip(d: { id: string; type: string; addr: number; mux: number | null; name: string; st?: DevState }, t?: { name: string; addrs: number[]; addr: number }) {
  const mv = MAIN_VALUES[d.type];
  return tip(
    d.name,
    t ? devTypeTip(d.type, t.name, t.addrs, t.addr).split('\n').slice(1, 2)[0] : d.type,
    `Typ: ${t?.name ?? d.type}`,
    `Adresse: ${hex2(d.addr)}`,
    `Kanal: ${d.mux === null ? 'Hauptbus' : `K${d.mux} (PCA9546)`}`,
    `ID: ${d.id}`,
    d.st && `Status: ${DEV_ST_TIP[d.st]}`,
    mv?.length ? `Anzeige: ${mv.map((m) => m.label + (m.unit ? ' ' + m.unit : '')).join(', ')}` : undefined,
    'Klick: Bedienung im Inspektor',
  );
}

// ---------- board parts ----------

/** One-line function per board ref (board hover, reference tags). */
export const PART_DESC: Record<string, string> = {
  J10: 'Akkueingang, mechanisch codiert, kein Verpolschutz',
  J20: 'Leistung zur ESC, geschaltet von Q20 (IO42)',
  J22: 'Bürstenmotor, geschaltet von Q24 (IO45)',
  J61: 'Signal zur ESC: PWM/UART, RX, Tacho, V_MOT',
  J53: 'Externer 10-kΩ-NTC, Teiler an 3V3_EXT',
  J60: 'WS2812-Leiste, Daten 5 V über U60',
  J50: 'Externer Taster TRIG, parallel SW50',
  J51: 'Externer Taster PLUS, parallel SW51',
  J52: 'Externer Taster MINUS, parallel SW52',
  J62: 'Qwiic, gemeinsamer I2C-Bus, 3V3_EXT',
  J63: 'Qwiic, gemeinsamer I2C-Bus, 3V3_EXT',
  J64: 'Qwiic, gemeinsamer I2C-Bus, 3V3_EXT',
  J65: 'Qwiic, gemeinsamer I2C-Bus, 3V3_EXT',
  J40: 'SPI, UART0, I2C, IO2; ab Werk unbestückt',
  J1: 'Natives USB (IO19/IO20), 5 V auch ohne Akku',
  U1: 'Mikrocontroller, 16 MB Flash, 8 MB PSRAM',
  U13: 'Strom/Spannung/Temperatur, I2C 0x45, Alarm → IO39',
  R100: 'High-Side-Shunt, misst nur Motor + Bürste',
  F10: 'Löst aus bei Kurzschluss oder verpoltem Akku',
  Q20: 'High-Side-FET Motor, Sanftanlauf ≈ 150–300 ms',
  Q24: 'P-FET Bürste, schaltet langsam ab',
  U10: 'LMR36520, 5,12 V, läuft immer mit Akku',
  L10: 'Speicherdrossel des 5-V-Wandlers',
  C100: 'Pufferelko am Akkueingang',
  C101: 'Pufferelko am Akkueingang',
  D2: 'Weiß, Status, per Software',
  D23: 'Leuchtet, solange MOT_EN high ist',
  D28: 'Leuchtet, solange BRUSH_EN high ist',
  SW50: 'Onboard-Taster, aktiv low',
  SW51: 'Onboard-Taster, aktiv low',
  SW52: 'Onboard-Taster, aktiv low',
  SW2: 'Low beim Reset = Download-Modus',
  SW1: 'Reset des ESP32-S3 (EN)',
  JP60: 'Kappe 1–2 = 3,3 V, 2–3 = 5 V, ohne Kappe kein V_MOT',
};

/** Expected value per test point net. */
export const TP_EXPECT: Record<string, string> = {
  VBAT_PROT: 'Akkuspannung nach F10',
  '5V_BUCK': '≈ 5,12 V (nur mit Akku)',
  '5V_SYS': '≈ 4,6–4,8 V',
  '+3V3': '3,3 V, immer an',
  GND: 'Masse',
  '3V3_EXT': '3,3 V bei IO1 high',
  '5V_EXT': '5 V bei IO3 high',
  PWR_FLT_N: 'high = kein Fehler',
  VBAT_SW: 'Akkuspannung bei MOT an',
  MOT_GATE: 'Gate Q20 (Ladungspumpe)',
  MOT_VCAP: 'Ladungspumpe LM74502',
  VBAT_OUT: 'Akku nach Shunt',
  VBAT_SW2: 'Akkuspannung bei BRUSH an',
  MOT_EN: '3,3 V bei MOT an',
  V_MOT: '3,3 / 5 V bei MOT an (JP60)',
};

/** Compact connector summary: part and pins "1 GND · 2 VBAT". */
export function connPins(ref: string): string | undefined {
  const c = CONNECTORS[ref];
  if (!c) return undefined;
  return c.pins.map((p) => `${p.n} ${p.net}`).join(' · ');
}

/** Tooltip for a reference tag like "J61" or "U13". */
export function refTip(ref: string): string {
  const c = CONNECTORS[ref];
  return tip(
    c ? `${ref} · ${c.name}` : ref,
    c?.part,
    PART_DESC[ref],
    c && c.pins.length <= 5 && connPins(ref),
    c && 'Doppelklick auf der Platine: Pinbelegung',
  );
}

// ---------- motor signal ----------

export const MOT_MODE_TIP: Record<MotMode, string> = {
  off: 'Aus\nmotsig.mode off · Pin 2 low',
  pwm: 'PWM\nmotsig.mode pwm · IO17 → J61.2\nFrequenz 50–20000 Hz, Duty 0–100 %\nPegel V_MOT, nicht invertiert',
  servo: 'Servo-ESC\nmotsig.mode servo · Puls 500–2500 µs\nWiederholrate 50–400 Hz',
  uart: 'UART roh\nmotsig.mode uart · TX IO17, RX IO18\nRX invertiert (NPN-Stufe), TX nicht\n1200–115200 Bd',
  xiaomi: 'Xiaomi-ESC\nmotsig.mode xiaomi · UART 9600 8E1\nStufen off / eco / mid / boost',
};

// ---------- misc ----------

export const LOG_SRC_TIP: Record<string, string> = {
  ui: 'ui · Befehl aus dieser Web-Oberfläche (oder einem anderen Browser)',
  cli: 'cli · Befehl von der Kommandozeile (osh-v2-test)',
  mcp: 'mcp · Befehl von Claude über MCP',
  test: 'test · Testablauf im Backend',
  bk: 'bk · Backend selbst (Verbindung, Heartbeat)',
  evt: 'evt · Ereignis der Platine (Taster, Fehler, UART …)',
  fw: 'fw · Log-Zeile der Firmware',
};

export const since = (ts: number | undefined) => (ts ? `Letzte Änderung: ${hhmmss(ts)}` : undefined);
