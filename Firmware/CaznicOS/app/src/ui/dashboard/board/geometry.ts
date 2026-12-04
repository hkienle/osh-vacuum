/**
 * Board geometry of the Main PCB V2 in mm (origin top-left, y down), from the KiCad layout via the V2 test suite.
 * x/y = centre of the part's courtyard, w/h = its size with rotation applied. The photo `board-top.webp` (KiCad render,
 * cropped to the outline) spans exactly 0..68 × 0..90 mm, so these rectangles line up with it 1:1.
 * Only the parts the dashboard shows are listed: connectors, the on-board buttons, status LEDs and the MCU.
 */
export const BOARD = { w: 68, h: 90 } as const;

export type PartKind = 'usb' | 'bat' | 'motor' | 'brush' | 'exp' | 'btn' | 'ntc' | 'led' | 'motsig' | 'qwiic' | 'jp60' | 'sw' | 'led1' | 'mcu';

export interface Part {
  ref: string;
  label: string;
  kind: PartKind;
  x: number;
  y: number;
  w: number;
  h: number;
}

/** Board outline corner arcs (Edge.Cuts) as SVG path data. */
export const OUTLINE: string[] = [
  'M4.6000 0.0000 A4.6000 4.6000 0.0 0 0 0.0000 4.6000',
  'M1.0000 79.8000 A1.0000 1.0000 0.0 0 0 0.0000 80.8000',
  'M0.0000 61.6000 A1.0000 1.0000 0.0 0 0 1.0000 62.6000',
  'M0.0000 85.4000 A4.6000 4.6000 0.0 0 0 4.6000 90.0000',
  'M8.3000 63.1000 A0.5000 0.5000 0.0 0 0 7.8000 62.6000',
  'M7.8000 79.8000 A0.5000 0.5000 0.0 0 0 8.3000 79.3000',
  'M68.0000 4.6000 A4.6000 4.6000 0.0 0 0 63.4000 0.0000',
  'M63.4000 90.0000 A4.6000 4.6000 0.0 0 0 68.0000 85.4000'
];

export const PARTS: Part[] = [
  { ref: 'D2', label: 'STAT', kind: 'led1', x: 33.6, y: 9.1, w: 2.96, h: 1.46 },
  { ref: 'D23', label: 'MAIN', kind: 'led1', x: 28.6, y: 9.1, w: 2.96, h: 1.46 },
  { ref: 'D28', label: 'SEC', kind: 'led1', x: 23.6, y: 9.1, w: 2.96, h: 1.46 },
  { ref: 'J1', label: 'USB-C', kind: 'usb', x: 15.2, y: 4.31, w: 10.64, h: 9.42 },
  { ref: 'J10', label: 'Battery', kind: 'bat', x: 58.55, y: 71.2, w: 19.4, h: 16.5 },
  { ref: 'J20', label: 'Motor', kind: 'motor', x: 9.35, y: 71.2, w: 18.4, h: 16.5 },
  { ref: 'J22', label: 'Brush', kind: 'brush', x: 5.1, y: 39.74, w: 10.2, h: 9.62 },
  { ref: 'J40', label: 'Expansion', kind: 'exp', x: 34.02, y: 85.28, w: 18.8, h: 6.09 },
  { ref: 'J50', label: 'TRIG', kind: 'btn', x: 62.9, y: 33.0, w: 10.2, h: 9.2 },
  { ref: 'J51', label: 'PLUS', kind: 'btn', x: 62.9, y: 42.65, w: 10.2, h: 9.2 },
  { ref: 'J52', label: 'MINUS', kind: 'btn', x: 62.9, y: 52.3, w: 10.2, h: 9.2 },
  { ref: 'J53', label: 'NTC', kind: 'ntc', x: 5.1, y: 28.25, w: 10.2, h: 9.2 },
  { ref: 'J60', label: 'LED', kind: 'led', x: 62.9, y: 22.4, w: 10.2, h: 11.2 },
  { ref: 'J61', label: 'Motor signal', kind: 'motsig', x: 5.1, y: 54.55, w: 10.2, h: 15.2 },
  { ref: 'J62', label: 'Qwiic 1', kind: 'qwiic', x: 18.75, y: 85.1, w: 7.35, h: 6.5 },
  { ref: 'J63', label: 'Qwiic 2', kind: 'qwiic', x: 64.75, y: 12.75, w: 6.5, h: 7.35 },
  { ref: 'J64', label: 'Qwiic 3', kind: 'qwiic', x: 49.25, y: 85.1, w: 7.35, h: 6.5 },
  { ref: 'J65', label: 'Qwiic 4', kind: 'qwiic', x: 3.25, y: 12.75, w: 6.5, h: 7.35 },
  { ref: 'JP60', label: 'JP60', kind: 'jp60', x: 14.0, y: 51.24, w: 3.54, h: 8.62 },
  { ref: 'SW50', label: 'TRIG', kind: 'sw', x: 30.0, y: 14.6, w: 6.0, h: 3.5 },
  { ref: 'SW51', label: 'PLUS', kind: 'sw', x: 21.5, y: 14.6, w: 6.0, h: 3.5 },
  { ref: 'SW52', label: 'MINUS', kind: 'sw', x: 13.0, y: 14.6, w: 6.0, h: 3.5 },
  { ref: 'U1', label: 'ESP32-S3', kind: 'mcu', x: 45.95, y: 13.1, w: 18.0, h: 25.5 },
];

export const partByRef = (ref: string): Part | undefined => PARTS.find((p) => p.ref === ref);
