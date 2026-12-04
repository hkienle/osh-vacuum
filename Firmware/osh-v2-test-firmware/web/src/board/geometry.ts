// Generated from Hardware/v2/Main PCB/OSH_Vacuum_V2.kicad_pcb: mm, origin = board top-left, y down.
// x/y = centre of the courtyard, w/h = courtyard size (rotation already applied). Regenerate when the layout changes.

export const BOARD = { w: 68, h: 90 } as const;

/** Board outline (Edge.Cuts) as SVG path data in the same mm frame. */
export const OUTLINE: string[] = [
  "M4.6000 0.0000 A4.6000 4.6000 0.0 0 0 0.0000 4.6000",
  "M1.0000 79.8000 A1.0000 1.0000 0.0 0 0 0.0000 80.8000",
  "M0.0000 61.6000 A1.0000 1.0000 0.0 0 0 1.0000 62.6000",
  "M0.0000 85.4000 A4.6000 4.6000 0.0 0 0 4.6000 90.0000",
  "M8.3000 63.1000 A0.5000 0.5000 0.0 0 0 7.8000 62.6000",
  "M7.8000 79.8000 A0.5000 0.5000 0.0 0 0 8.3000 79.3000",
  "M68.0000 4.6000 A4.6000 4.6000 0.0 0 0 63.4000 0.0000",
  "M63.4000 90.0000 A4.6000 4.6000 0.0 0 0 68.0000 85.4000"
];

export interface Part { ref: string; label: string; kind: string; x: number; y: number; w: number; h: number; rot: number }

export const PARTS: Part[] = [
  {"ref": "C100", "label": "", "kind": "cap", "x": 24.5, "y": 71.2, "w": 10.8, "h": 12.5, "rot": -90.0},
  {"ref": "C101", "label": "", "kind": "cap", "x": 35.75, "y": 71.2, "w": 10.8, "h": 12.5, "rot": -90.0},
  {"ref": "D2", "label": "STAT", "kind": "led1", "x": 33.6, "y": 9.1, "w": 2.96, "h": 1.46, "rot": 0.0},
  {"ref": "D23", "label": "MAIN", "kind": "led1", "x": 28.6, "y": 9.1, "w": 2.96, "h": 1.46, "rot": 0.0},
  {"ref": "D28", "label": "SEC", "kind": "led1", "x": 23.6, "y": 9.1, "w": 2.96, "h": 1.46, "rot": 0.0},
  {"ref": "F10", "label": "Sicherung", "kind": "fuse", "x": 59.0, "y": 60.6, "w": 13.1, "h": 4.0, "rot": 180.0},
  {"ref": "J1", "label": "USB-C", "kind": "usb", "x": 15.2, "y": 4.31, "w": 10.64, "h": 9.42, "rot": 180.0},
  {"ref": "J10", "label": "Akku", "kind": "bat", "x": 58.55, "y": 71.2, "w": 19.4, "h": 16.5, "rot": -90.0},
  {"ref": "J20", "label": "Motor", "kind": "motor", "x": 9.35, "y": 71.2, "w": 18.4, "h": 16.5, "rot": 90.0},
  {"ref": "J22", "label": "Bürste", "kind": "brush", "x": 5.1, "y": 39.74, "w": 10.2, "h": 9.62, "rot": -90.0},
  {"ref": "J40", "label": "EXP", "kind": "exp", "x": 34.02, "y": 85.28, "w": 18.8, "h": 6.09, "rot": 90.0},
  {"ref": "J50", "label": "TRIG", "kind": "btn", "x": 62.9, "y": 33.0, "w": 10.2, "h": 9.2, "rot": 90.0},
  {"ref": "J51", "label": "PLUS", "kind": "btn", "x": 62.9, "y": 42.65, "w": 10.2, "h": 9.2, "rot": 90.0},
  {"ref": "J52", "label": "MINUS", "kind": "btn", "x": 62.9, "y": 52.3, "w": 10.2, "h": 9.2, "rot": 90.0},
  {"ref": "J53", "label": "NTC", "kind": "ntc", "x": 5.1, "y": 28.25, "w": 10.2, "h": 9.2, "rot": -90.0},
  {"ref": "J60", "label": "LED", "kind": "led", "x": 62.9, "y": 22.4, "w": 10.2, "h": 11.2, "rot": 90.0},
  {"ref": "J61", "label": "Motorsignal", "kind": "motsig", "x": 5.1, "y": 54.55, "w": 10.2, "h": 15.2, "rot": -90.0},
  {"ref": "J62", "label": "Qwiic 1", "kind": "qwiic", "x": 18.75, "y": 85.1, "w": 7.35, "h": 6.5, "rot": 0.0},
  {"ref": "J63", "label": "Qwiic 2", "kind": "qwiic", "x": 64.75, "y": 12.75, "w": 6.5, "h": 7.35, "rot": 90.0},
  {"ref": "J64", "label": "Qwiic 3", "kind": "qwiic", "x": 49.25, "y": 85.1, "w": 7.35, "h": 6.5, "rot": 0.0},
  {"ref": "J65", "label": "Qwiic 4", "kind": "qwiic", "x": 3.25, "y": 12.75, "w": 6.5, "h": 7.35, "rot": -90.0},
  {"ref": "JP60", "label": "JP60", "kind": "jp60", "x": 14.0, "y": 51.24, "w": 3.54, "h": 8.62, "rot": 0.0},
  {"ref": "L10", "label": "", "kind": "ind", "x": 49.8, "y": 38.25, "w": 6.98, "h": 8.76, "rot": -90.0},
  {"ref": "MH1", "label": "", "kind": "mh", "x": 4.6, "y": 4.6, "w": 6.4, "h": 6.4, "rot": 0.0},
  {"ref": "MH2", "label": "", "kind": "mh", "x": 63.4, "y": 4.6, "w": 6.4, "h": 6.4, "rot": 0.0},
  {"ref": "MH3", "label": "", "kind": "mh", "x": 63.4, "y": 85.4, "w": 6.4, "h": 6.4, "rot": 0.0},
  {"ref": "MH4", "label": "", "kind": "mh", "x": 4.6, "y": 85.4, "w": 6.4, "h": 6.4, "rot": 0.0},
  {"ref": "Q20", "label": "Motor-FET", "kind": "fet", "x": 38.5, "y": 60.6, "w": 7.16, "h": 5.66, "rot": 0.0},
  {"ref": "Q24", "label": "Bürsten-FET", "kind": "fet", "x": 19.2, "y": 36.45, "w": 11.1, "h": 7.0, "rot": 180.0},
  {"ref": "R100", "label": "Shunt", "kind": "shunt", "x": 47.75, "y": 60.6, "w": 7.66, "h": 3.86, "rot": 180.0},
  {"ref": "SW1", "label": "RESET", "kind": "sw", "x": 45.05, "y": 30.6, "w": 6.0, "h": 3.5, "rot": 180.0},
  {"ref": "SW2", "label": "BOOT", "kind": "sw", "x": 52.65, "y": 30.6, "w": 6.0, "h": 3.5, "rot": 180.0},
  {"ref": "SW50", "label": "TRIG", "kind": "sw", "x": 30.0, "y": 14.6, "w": 6.0, "h": 3.5, "rot": 0.0},
  {"ref": "SW51", "label": "PLUS", "kind": "sw", "x": 21.5, "y": 14.6, "w": 6.0, "h": 3.5, "rot": 0.0},
  {"ref": "SW52", "label": "MINUS", "kind": "sw", "x": 13.0, "y": 14.6, "w": 6.0, "h": 3.5, "rot": 0.0},
  {"ref": "TP10", "label": "VBAT_PROT", "kind": "tp", "x": 35.6, "y": 50.0, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP11", "label": "5V_BUCK", "kind": "tp", "x": 47.1, "y": 45.0, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP12", "label": "5V_SYS", "kind": "tp", "x": 39.6, "y": 43.76, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP13", "label": "+3V3", "kind": "tp", "x": 60.0, "y": 47.5, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP14", "label": "GND", "kind": "tp", "x": 41.0, "y": 50.0, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP15", "label": "3V3_EXT", "kind": "tp", "x": 46.6, "y": 79.65, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP16", "label": "5V_EXT", "kind": "tp", "x": 44.0, "y": 79.65, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP17", "label": "5V_SYS", "kind": "tp", "x": 35.2, "y": 45.75, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP18", "label": "PWR_FLT_N", "kind": "tp", "x": 43.7, "y": 50.0, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP19", "label": "GND", "kind": "tp", "x": 32.6, "y": 47.3, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP20", "label": "VBAT_SW", "kind": "tp", "x": 24.8, "y": 50.0, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP21", "label": "MOT_GATE", "kind": "tp", "x": 32.44, "y": 53.7, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP22", "label": "MOT_VCAP", "kind": "tp", "x": 27.5, "y": 50.0, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP23", "label": "VBAT_OUT", "kind": "tp", "x": 39.2, "y": 60.8, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP24", "label": "VBAT_SW2", "kind": "tp", "x": 19.4, "y": 50.0, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP25", "label": "VBAT_SW", "kind": "tp", "x": 29.3, "y": 56.3, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP26", "label": "VBAT_OUT", "kind": "tp", "x": 38.0, "y": 56.9, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP27", "label": "MOT_GATE", "kind": "tp", "x": 40.5, "y": 50.6, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP28", "label": "MOT_EN", "kind": "tp", "x": 33.5, "y": 55.8, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP29", "label": "GND", "kind": "tp", "x": 40.3, "y": 52.1, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP30", "label": "GND", "kind": "tp", "x": 25.9, "y": 51.7, "w": 1.6, "h": 1.6, "rot": 180.0},
  {"ref": "TP31", "label": "GND", "kind": "tp", "x": 34.8, "y": 54.8, "w": 1.6, "h": 1.6, "rot": 180.0},
  {"ref": "TP32", "label": "+3V3", "kind": "tp", "x": 30.7, "y": 18.9, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP33", "label": "GND", "kind": "tp", "x": 32.7, "y": 19.3, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP34", "label": "PWR_FLT_N", "kind": "tp", "x": 43.8, "y": 50.84, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "TP35", "label": "GND", "kind": "tp", "x": 43.5, "y": 45.0, "w": 1.6, "h": 1.6, "rot": 180.0},
  {"ref": "TP36", "label": "GND", "kind": "tp", "x": 60.0, "y": 45.3, "w": 1.6, "h": 1.6, "rot": 180.0},
  {"ref": "TP60", "label": "V_MOT", "kind": "tp", "x": 22.1, "y": 50.0, "w": 1.6, "h": 1.6, "rot": 0.0},
  {"ref": "U1", "label": "ESP32-S3", "kind": "mcu", "x": 45.95, "y": 13.1, "w": 18.0, "h": 25.5, "rot": 0.0},
  {"ref": "U10", "label": "Buck 5 V", "kind": "ic", "x": 41.4, "y": 38.25, "w": 7.4, "h": 5.4, "rot": 0.0},
  {"ref": "U13", "label": "INA237", "kind": "ic", "x": 46.5, "y": 54.25, "w": 6.2, "h": 3.5, "rot": 0.0},
];

/**
 * Photo-real top view rendered by KiCad (`kicad-cli pcb render --side top --quality high`), cropped exactly to the
 * board outline: the image spans x 0..68 mm and y 0..90 mm, so it can be placed as an SVG <image> with
 * x=0 y=0 width=68 height=90 and the PARTS coordinates line up 1:1.
 * Regenerate: see web/DESIGN.md ("Platinenbild").
 */
export const RENDER = { src: 'board-top.webp', w: 68, h: 90, px: [1604, 2123] } as const;
