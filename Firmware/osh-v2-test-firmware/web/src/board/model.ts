// What the board overlay knows about each part: inspector key, name, badge side. Positions: geometry.ts, pins: pinout.ts.

/** Where the state badge sits: outside left/right/bottom/top, or inside the part (XT60). */
export type Side = 'l' | 'r' | 'b' | 't' | 'i';

export interface PartInfo {
  /** Inspector key (see inspect/Inspector.tsx); parts without one are hover-only. */
  comp?: string;
  name?: string;
  note?: string;
  /** State badge position. */
  side?: Side;
}

export const PART_INFO: Record<string, PartInfo> = {
  J10: { comp: 'bat', name: 'Akku', note: 'XT60 Stecker', side: 'i' },
  J20: { comp: 'mot', name: 'Motor', note: 'XT60 Buchse', side: 'i' },
  J22: { comp: 'brush', name: 'Bürste', note: 'Klemme 3,81 mm', side: 'l' },
  J61: {
    comp: 'motsig', name: 'Motorsignal', note: 'PH 5-pol.', side: 'l',
  },
  J53: { comp: 'ntc', name: 'NTC', note: 'PH 2-pol.', side: 'l' },
  J60: { comp: 'ws', name: 'LED-Leiste', note: 'PH 3-pol.', side: 'r' },
  J50: { comp: 'btn', name: 'TRIG', note: 'PH 2-pol.', side: 'r' },
  J51: { comp: 'btn', name: 'PLUS', note: 'PH 2-pol.', side: 'r' },
  J52: { comp: 'btn', name: 'MINUS', note: 'PH 2-pol.', side: 'r' },
  J62: { comp: 'i2c', name: 'Qwiic 1', note: 'SH 4-pol.', side: 'b' },
  J63: { comp: 'i2c', name: 'Qwiic 2', note: 'SH 4-pol.', side: 'r' },
  J64: { comp: 'i2c', name: 'Qwiic 3', note: 'SH 4-pol.', side: 'b' },
  J65: { comp: 'i2c', name: 'Qwiic 4', note: 'SH 4-pol.', side: 'l' },
  J40: {
    comp: 'exp', name: 'Erweiterung', note: '2×7, unbestückt', side: 'b',
  },
  J1: { comp: 'sys', name: 'USB-C', note: 'USB-Serial/JTAG', side: 't' },
  U1: { comp: 'sys', name: 'ESP32-S3', note: 'WROOM-1 N16R8' },
  U13: { comp: 'bat', name: 'INA237', note: 'I2C 0x45 · Shunt R100' },
  R100: { comp: 'bat', name: 'Shunt', note: '1 mΩ' },
  F10: { comp: 'bat', name: 'Sicherung', note: '25 A' },
  Q20: { comp: 'mot', name: 'Motor-FET', note: 'MOT_EN · IO42' },
  Q24: { comp: 'brush', name: 'Bürsten-FET', note: 'BRUSH_EN · IO45' },
  U10: { name: 'Buck 5 V', note: 'VBAT → 5V_BUCK' },
  L10: { name: 'Spule', note: 'Buck 5 V' },
  C100: { name: 'Elko', note: '100 µF 63 V · VBAT_PROT' },
  C101: { name: 'Elko', note: '100 µF 63 V · VBAT_PROT' },
  D2: { comp: 'led', name: 'STAT', note: 'weiß · IO38 aktiv low' },
  D23: { comp: 'led', name: 'MAIN', note: 'folgt MOT_EN · IO42' },
  D28: { comp: 'led', name: 'SEC', note: 'folgt BRUSH_EN · IO45' },
  SW50: { comp: 'btn', name: 'TRIG', note: 'IO14 · parallel J50' },
  SW51: { comp: 'btn', name: 'PLUS', note: 'IO15 · parallel J51' },
  SW52: { comp: 'btn', name: 'MINUS', note: 'IO21 · parallel J52' },
  SW2: { comp: 'btn', name: 'BOOT', note: 'IO0' },
  SW1: { comp: 'sys', name: 'RESET', note: 'EN' },
  JP60: { comp: 'motsig', name: 'V_MOT-Quelle', note: 'Jumper' },
};


/** Refs that make up an inspector key on the board (for highlighting). */
export function refsOf(comp: string): string[] {
  if (comp.startsWith('dev:')) comp = 'i2c';
  if (comp === 'tacho') comp = 'motsig';
  if (comp === 'temp') return ['J53', 'U13', 'U1'];
  if (comp === 'sw') return ['Q20', 'Q24'];
  return Object.entries(PART_INFO).filter(([, p]) => p.comp === comp).map(([r]) => r);
}

/** Test name (bk.tests) → inspector key, for marking the component under test. */
export const TEST_COMP: Record<string, string> = {
  system: 'sys', schalter: 'sw', akku: 'bat', taster: 'btn', status_leds: 'led', led_leiste: 'ws', ntc: 'ntc',
  temperaturen: 'temp', i2c: 'i2c', motorsignal: 'motsig', j40: 'exp', buerste: 'brush', motor: 'mot',
};

export const testComp = (name: string | undefined) =>
  !name ? undefined : name.startsWith('dev:') ? 'i2c' : TEST_COMP[name];

const REF_RE = /\b(?:TP|JP|SW|J|D|U|Q|R|F)\d+\b/g;

/** Part refs named in a text (e.g. "Multimeter: TP15 ≈ 3,3 V"), for marking on the board. */
export function refsInText(...texts: (string | undefined | null)[]): string[] {
  const out = new Set<string>();
  for (const t of texts) for (const m of (t ?? '').match(REF_RE) ?? []) out.add(m);
  return [...out];
}
