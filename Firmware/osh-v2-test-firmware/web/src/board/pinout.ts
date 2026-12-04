// Connector pinouts of the Main PCB V2 (Hardware/v2/ELEKTRONIK_V2_ERKLAERUNG.md §5, PLAN.md §1).
// One typed source for the connector modal, the inspector pin tags and the board tooltips.

export type ConnType = 'ph' | 'sh' | 'xt60' | 'term' | 'hdr2x7' | 'hdr1x3' | 'usbc';
export type PinKind = 'gnd' | 'pwr' | 'sig';

/** Live value sources a pin can show (resolved in ConnectorModal). */
export type LiveKey =
  | 'vbat' | 'motsw' | 'brushsw' | 'vmot' | 'tx' | 'rx' | 'tacho' | 'ntc' | 'din' | '5vext' | '3v3ext'
  | 'sda' | 'scl' | 'btn:trig' | 'btn:plus' | 'btn:minus' | 'usb' | 'vmot_in';

export interface Pin {
  n: string;
  net: string;
  fn: string;
  /** Direction and level, e.g. "Eingang, invertiert, 0…36 V". */
  dir: string;
  kind: PinKind;
  live?: LiveKey;
}

export interface Conn {
  ref: string;
  name: string;
  part: string;
  type: ConnType;
  pins: Pin[];
}

const G = (n: string, fn = 'Masse'): Pin => ({ n, net: 'GND', fn, dir: '–', kind: 'gnd' });

const qwiic = (ref: string, name: string): Conn => ({
  ref, name, part: 'SH 1,0 mm 4-pol. (Qwiic / STEMMA QT)', type: 'sh',
  pins: [
    G('1'),
    { n: '2', net: '3V3_EXT', fn: 'Versorgung Qwiic', dir: 'Ausgang 3,3 V, 0,25–0,31 A gesamt, schaltbar IO1', kind: 'pwr', live: '3v3ext' },
    { n: '3', net: 'I2C_SDA', fn: 'SDA · IO8', dir: 'bidirektional, 3,3 V, 2,2 kΩ Pull-up an 3V3_EXT, 22 Ω', kind: 'sig', live: 'sda' },
    { n: '4', net: 'I2C_SCL', fn: 'SCL · IO9', dir: 'Ausgang, 3,3 V, 2,2 kΩ Pull-up an 3V3_EXT, 22 Ω', kind: 'sig', live: 'scl' },
  ],
});

const btn = (ref: string, name: string, io: string, live: LiveKey): Conn => ({
  ref, name, part: 'JST PH 2,0 mm 2-pol.', type: 'ph',
  pins: [
    { n: '1', net: `BTN_${name}`, fn: `Taster ${name} · ${io}`, dir: 'Eingang, aktiv low, 10 kΩ Pull-up +3V3, 1 kΩ / 100 nF', kind: 'sig', live },
    G('2'),
  ],
});

export const CONNECTORS: Record<string, Conn> = {
  J10: {
    ref: 'J10', name: 'Akku', part: 'XT60PW-M (Stecker)', type: 'xt60',
    pins: [G('1', 'Masse Akku'), { n: '2', net: 'VBAT', fn: 'Akku + → F10 25 A', dir: 'Eingang, 3–7S, bis 30 V', kind: 'pwr', live: 'vbat' }],
  },
  J20: {
    ref: 'J20', name: 'Motor', part: 'XT60PW-F (Buchse)', type: 'xt60',
    pins: [G('1', 'Masse Motor'), { n: '2', net: 'VBAT_SW', fn: 'MOT+ · Q20 über LM74502', dir: 'Ausgang, Akkuspannung, nur Ein/Aus (IO42)', kind: 'pwr', live: 'motsw' }],
  },
  J22: {
    ref: 'J22', name: 'Bürste', part: 'DORABO 3,81 mm 2-pol.', type: 'term',
    pins: [{ n: '1', net: 'VBAT_SW2', fn: 'BRUSH+ · Q24 AOD409', dir: 'Ausgang, Akkuspannung, Ein/Aus (IO45)', kind: 'pwr', live: 'brushsw' }, G('2')],
  },
  J61: {
    ref: 'J61', name: 'Motorsignal', part: 'JST PH 2,0 mm 5-pol.', type: 'ph',
    pins: [
      { n: '1', net: 'GND', fn: 'Signalmasse', dir: 'über 10 Ω (R617) an GND', kind: 'gnd' },
      { n: '2', net: 'MOT_TX_PWM', fn: 'TX / PWM · IO17', dir: 'Ausgang, Pegel V_MOT, nicht invertiert, 10 kΩ Serie', kind: 'sig', live: 'tx' },
      { n: '3', net: 'MOT_RX', fn: 'RX · IO18', dir: 'Eingang, invertiert, 0…36 V, Pull-up V_MOT', kind: 'sig', live: 'rx' },
      { n: '4', net: 'TACHO', fn: 'Tacho · IO16', dir: 'Eingang, invertiert, 0…36 V, Pull-up V_MOT', kind: 'sig', live: 'tacho' },
      { n: '5', net: 'V_MOT', fn: 'Logikversorgung ESC', dir: 'Ausgang 3,3 V / 5 V (JP60), nur mit MOT', kind: 'pwr', live: 'vmot' },
    ],
  },
  J53: {
    ref: 'J53', name: 'NTC', part: 'JST PH 2,0 mm 2-pol.', type: 'ph',
    pins: [{ n: '1', net: 'NTC', fn: 'NTC · IO4 (ADC1_CH3)', dir: 'Eingang, Teiler 10 kΩ an 3V3_EXT', kind: 'sig', live: 'ntc' }, G('2')],
  },
  J60: {
    ref: 'J60', name: 'LED-Leiste', part: 'JST PH 2,0 mm 3-pol.', type: 'ph',
    pins: [
      G('1'),
      { n: '2', net: 'WS2812_DIN', fn: 'Daten · IO41', dir: 'Ausgang, 5-V-Pegel (U60), 220 Ω', kind: 'sig', live: 'din' },
      { n: '3', net: '5V_EXT', fn: 'Versorgung LEDs', dir: 'Ausgang 5 V, 1,16–1,34 A, schaltbar IO3', kind: 'pwr', live: '5vext' },
    ],
  },
  J50: btn('J50', 'TRIG', 'IO14', 'btn:trig'),
  J51: btn('J51', 'PLUS', 'IO15', 'btn:plus'),
  J52: btn('J52', 'MINUS', 'IO21', 'btn:minus'),
  J62: qwiic('J62', 'Qwiic 1'),
  J63: qwiic('J63', 'Qwiic 2'),
  J64: qwiic('J64', 'Qwiic 3'),
  J65: qwiic('J65', 'Qwiic 4'),
  J40: {
    ref: 'J40', name: 'Erweiterung', part: 'Stiftleiste 2×7, 2,54 mm, unbestückt', type: 'hdr2x7',
    pins: [
      { n: '1', net: '5V_EXT', fn: 'Versorgung', dir: 'Ausgang 5 V, schaltbar IO3', kind: 'pwr', live: '5vext' },
      G('2'),
      { n: '3', net: '3V3_EXT', fn: 'Versorgung', dir: 'Ausgang 3,3 V, schaltbar IO1', kind: 'pwr', live: '3v3ext' },
      G('4'),
      { n: '5', net: 'SPI_CS', fn: 'CS · IO10', dir: 'GPIO, 3,3 V, unbeschaltet', kind: 'sig' },
      { n: '6', net: 'SPI_SCK', fn: 'SCK · IO12', dir: 'GPIO, 3,3 V, unbeschaltet', kind: 'sig' },
      { n: '7', net: 'SPI_MOSI', fn: 'MOSI · IO11', dir: 'GPIO, 3,3 V, unbeschaltet', kind: 'sig' },
      { n: '8', net: 'SPI_MISO', fn: 'MISO · IO13', dir: 'GPIO, 3,3 V, unbeschaltet', kind: 'sig' },
      { n: '9', net: 'I2C_SCL', fn: 'SCL · IO9', dir: 'I2C, 3,3 V, Pull-up an 3V3_EXT', kind: 'sig', live: 'scl' },
      { n: '10', net: 'I2C_SDA', fn: 'SDA · IO8', dir: 'I2C, 3,3 V, Pull-up an 3V3_EXT', kind: 'sig', live: 'sda' },
      { n: '11', net: 'TXD0', fn: 'UART0 TX', dir: 'Ausgang, 3,3 V, ROM-Bootlog', kind: 'sig' },
      { n: '12', net: 'RXD0', fn: 'UART0 RX', dir: 'Eingang, 3,3 V', kind: 'sig' },
      { n: '13', net: 'EXP_IO2', fn: 'IO2 (ADC1_CH1)', dir: 'GPIO, 3,3 V, unbeschaltet', kind: 'sig' },
      G('14'),
    ],
  },
  JP60: {
    ref: 'JP60', name: 'V_MOT-Quelle', part: 'Stiftleiste 1×3 mit Kappe', type: 'hdr1x3',
    pins: [
      { n: '1', net: '3V3_EXT', fn: 'Kappe 1–2 → V_MOT 3,3 V', dir: 'Quelle', kind: 'pwr', live: '3v3ext' },
      { n: '2', net: 'VMOT_IN', fn: 'Eingang V_MOT-Schalter U62', dir: 'zu U62 (EN = MOT_EN)', kind: 'pwr', live: 'vmot_in' },
      { n: '3', net: '5V_EXT', fn: 'Kappe 2–3 → V_MOT 5 V', dir: 'Quelle', kind: 'pwr', live: '5vext' },
    ],
  },
  J1: {
    ref: 'J1', name: 'USB-C', part: 'HRO TYPE-C-31-M-12', type: 'usbc',
    pins: [
      { n: 'VBUS', net: 'VBUS', fn: '5 V vom Host, TVS D3', dir: 'Eingang 5 V', kind: 'pwr', live: 'usb' },
      { n: 'D−', net: 'USB_D−', fn: 'natives USB · IO19', dir: 'USB 2.0 FS, ESD U2', kind: 'sig' },
      { n: 'D+', net: 'USB_D+', fn: 'natives USB · IO20', dir: 'USB 2.0 FS, ESD U2', kind: 'sig' },
      { n: 'CC', net: 'CC1 / CC2', fn: 'je 5,1 kΩ nach GND', dir: 'Sink-Kennung', kind: 'sig' },
      G('GND'),
    ],
  },
};

export const isConnector = (ref: string) => ref in CONNECTORS;
