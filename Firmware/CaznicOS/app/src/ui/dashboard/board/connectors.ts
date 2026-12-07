/**
 * Connector pinouts of the Main PCB V2 (Hardware/v2/ELEKTRONIK_V2_ERKLAERUNG.md §5), translated from the V2 test suite.
 *
 * Every connector has a one-line purpose for Simple mode; every pin has a `simple` text (what it is for) and an
 * `expert` text (net, GPIO, level, limits). `live` names the value a pin can show while connected (resolved in
 * `liveSources.ts`).
 */

export type PinKind = 'gnd' | 'pwr' | 'sig';

/** Live value sources a pin can show. */
export type LiveKey =
  | 'vbat'
  | 'motor_rail'
  | 'brush_rail'
  | 'rail_3v3'
  | 'rail_5v'
  | 'motor_signal'
  | 'tacho'
  | 'ntc'
  | 'leds'
  | 'usb'
  | 'btn:trig'
  | 'btn:plus'
  | 'btn:minus';

export interface Pin {
  n: string;
  /** Short function name ("Data", "Supply 5 V"). */
  name: string;
  simple: string;
  expert: string;
  kind: PinKind;
  live?: LiveKey;
}

export interface Connector {
  ref: string;
  name: string;
  /** What it is for, one line (Simple mode). */
  purpose: string;
  /** Part and pitch (Expert mode). */
  part: string;
  pins: Pin[];
}

const ground = (n: string, simple = 'Ground'): Pin => ({ n, name: 'GND', simple, expert: 'GND', kind: 'gnd' });

const qwiic = (ref: string, name: string): Connector => ({
  ref,
  name,
  purpose: 'Plug in Qwiic / STEMMA QT sensors and displays. All four ports share one I2C bus.',
  part: 'JST SH 1.0 mm, 4 pins (Qwiic)',
  pins: [
    ground('1'),
    { n: '2', name: '3.3 V', simple: 'Power for the module', expert: '3V3_EXT, switched by IO1, 250–310 mA for all Qwiic ports together', kind: 'pwr', live: 'rail_3v3' },
    { n: '3', name: 'SDA', simple: 'I2C data', expert: 'I2C_SDA · IO8, 3.3 V, 2.2 kΩ pull-up to 3V3_EXT, 22 Ω series', kind: 'sig' },
    { n: '4', name: 'SCL', simple: 'I2C clock', expert: 'I2C_SCL · IO9, 3.3 V, 2.2 kΩ pull-up to 3V3_EXT, 22 Ω series', kind: 'sig' },
  ],
});

const button = (ref: string, name: string, io: string, live: LiveKey): Connector => ({
  ref,
  name: `${name} button connector (${ref})`, // not just "TRIG button": the board has one of its own (SW50)
  purpose: `External ${name} button. Works in parallel with the ${name} button on the board.`,
  part: 'JST PH 2.0 mm, 2 pins',
  pins: [
    { n: '1', name, simple: 'Button contact, closes to ground', expert: `BTN_${name} · ${io}, active low, 10 kΩ pull-up to 3.3 V, 1 kΩ / 100 nF filter`, kind: 'sig', live },
    ground('2'),
  ],
});

export const CONNECTORS: Record<string, Connector> = {
  J10: {
    ref: 'J10',
    name: 'Battery',
    purpose: 'Battery input, 3 to 7 cells (up to 30 V).',
    part: 'XT60PW-M (male)',
    pins: [
      ground('1', 'Battery minus'),
      { n: '2', name: 'VBAT', simple: 'Battery plus', expert: 'VBAT → fuse F10 25 A, 3–7S, max. 30 V', kind: 'pwr', live: 'vbat' },
    ],
  },
  J20: {
    ref: 'J20',
    name: 'Motor power',
    purpose: 'Power for the motor controller (ESC). Switched on only while the motor runs.',
    part: 'XT60PW-F (female)',
    pins: [
      ground('1', 'Motor minus'),
      { n: '2', name: 'MOT+', simple: 'Battery voltage to the motor controller', expert: 'VBAT_SW via Q20 / LM74502, on/off only (IO42), soft start 300 ms', kind: 'pwr', live: 'motor_rail' },
    ],
  },
  J22: {
    ref: 'J22',
    name: 'Brush',
    purpose: 'Brush motor, switched on or off.',
    part: 'DORABO 3.81 mm screw terminal, 2 pins',
    pins: [
      { n: '1', name: 'BRUSH+', simple: 'Battery voltage to the brush', expert: 'VBAT_SW2 via Q24 AOD409, on/off only (IO45)', kind: 'pwr', live: 'brush_rail' },
      ground('2'),
    ],
  },
  J61: {
    ref: 'J61',
    name: 'Motor signal',
    purpose: 'Speed signal and tacho for the motor controller. The signal level is set with jumper JP60.',
    part: 'JST PH 2.0 mm, 5 pins',
    pins: [
      { n: '1', name: 'GND', simple: 'Signal ground', expert: 'GND via 10 Ω (R617)', kind: 'gnd' },
      { n: '2', name: 'PWM / TX', simple: 'Speed signal to the controller', expert: 'MOT_TX_PWM · IO17, output at V_MOT level, not inverted, 10 kΩ series', kind: 'sig', live: 'motor_signal' },
      { n: '3', name: 'RX', simple: 'Data from the controller (serial ESCs)', expert: 'MOT_RX · IO18, input, inverted, 0–36 V tolerant, pull-up to V_MOT', kind: 'sig' },
      { n: '4', name: 'Tacho', simple: 'Speed pulses from the controller', expert: 'TACHO · IO16, input, inverted, 0–36 V tolerant, pull-up to V_MOT', kind: 'sig', live: 'tacho' },
      { n: '5', name: 'V_MOT', simple: 'Logic supply for the controller', expert: 'V_MOT, 3.3 V or 5 V (JP60), on only while the motor is enabled (U62)', kind: 'pwr', live: 'motor_rail' },
    ],
  },
  J53: {
    ref: 'J53',
    name: 'Temperature probe',
    purpose: 'NTC thermistor (10 kΩ) for motor temperature protection.',
    part: 'JST PH 2.0 mm, 2 pins',
    pins: [
      { n: '1', name: 'NTC', simple: 'Thermistor', expert: 'NTC · IO4 (ADC1_CH3), divider with 10 kΩ to 3V3_EXT', kind: 'sig', live: 'ntc' },
      ground('2'),
    ],
  },
  J60: {
    ref: 'J60',
    name: 'LED strip',
    purpose: 'Addressable LED strip (WS2812 / SK6812), 5 V.',
    part: 'JST PH 2.0 mm, 3 pins',
    pins: [
      ground('1'),
      { n: '2', name: 'Data', simple: 'LED data', expert: 'WS2812_DIN · IO41, shifted to 5 V (U60), 220 Ω series', kind: 'sig', live: 'leds' },
      { n: '3', name: '5 V', simple: 'Power for the LEDs', expert: '5V_EXT, switched by IO3, 1.16–1.34 A limit; the firmware caps the strip at 1.0 A', kind: 'pwr', live: 'rail_5v' },
    ],
  },
  J50: button('J50', 'TRIG', 'IO14', 'btn:trig'),
  J51: button('J51', 'PLUS', 'IO15', 'btn:plus'),
  J52: button('J52', 'MINUS', 'IO21', 'btn:minus'),
  J62: qwiic('J62', 'Qwiic 1'),
  J63: qwiic('J63', 'Qwiic 2'),
  J64: qwiic('J64', 'Qwiic 3'),
  J65: qwiic('J65', 'Qwiic 4'),
  J40: {
    ref: 'J40',
    name: 'Expansion',
    purpose:
      'Header for modules on SPI or a serial port (UART), such as a colour display, a thermocouple or a CO₂ sensor. Not fitted: solder a 2×7 header on first.',
    part: 'Pin header 2×7, 2.54 mm, not fitted',
    pins: [
      { n: '1', name: '5 V', simple: 'Supply 5 V', expert: '5V_EXT, switched by IO3', kind: 'pwr', live: 'rail_5v' },
      ground('2'),
      { n: '3', name: '3.3 V', simple: 'Supply 3.3 V', expert: '3V3_EXT, switched by IO1', kind: 'pwr', live: 'rail_3v3' },
      ground('4'),
      { n: '5', name: 'CS', simple: 'SPI chip select', expert: 'SPI_CS · IO10, 3.3 V', kind: 'sig' },
      { n: '6', name: 'SCK', simple: 'SPI clock', expert: 'SPI_SCK · IO12, 3.3 V, up to 20 MHz', kind: 'sig' },
      { n: '7', name: 'MOSI', simple: 'SPI data out', expert: 'SPI_MOSI · IO11, 3.3 V', kind: 'sig' },
      { n: '8', name: 'MISO', simple: 'SPI data in', expert: 'SPI_MISO · IO13, 3.3 V', kind: 'sig' },
      { n: '9', name: 'SCL', simple: 'I2C clock', expert: 'I2C_SCL · IO9, same bus as the Qwiic ports', kind: 'sig' },
      { n: '10', name: 'SDA', simple: 'I2C data', expert: 'I2C_SDA · IO8, same bus as the Qwiic ports', kind: 'sig' },
      { n: '11', name: 'TX0', simple: "Serial out, to the module's RX", expert: 'TXD0: debug console, or UART1 TX while a J40 UART module runs; ROM boot text at every reset', kind: 'sig' },
      { n: '12', name: 'RX0', simple: "Serial in, from the module's TX", expert: 'RXD0: debug console, or UART1 RX while a J40 UART module runs; 3.3 V only', kind: 'sig' },
      { n: '13', name: 'IO2', simple: 'Second chip select, display D/C or RS-485 direction', expert: 'EXP_IO2 · IO2 (ADC1_CH1), 3.3 V; floats at reset (pull-down on RS-485 DE)', kind: 'sig' },
      ground('14'),
    ],
  },
  JP60: {
    ref: 'JP60',
    name: 'Signal level jumper',
    purpose: 'Selects 3.3 V or 5 V for the motor signal. Set "Logic level" on the Motor node to match.',
    part: 'Pin header 1×3 with jumper',
    pins: [
      { n: '1', name: '3.3 V', simple: 'Jumper on 1–2: 3.3 V signal', expert: '3V3_EXT → V_MOT switch U62', kind: 'pwr' },
      { n: '2', name: 'V_MOT in', simple: 'Common pin', expert: 'VMOT_IN, input of U62 (EN = MOT_EN)', kind: 'pwr' },
      { n: '3', name: '5 V', simple: 'Jumper on 2–3: 5 V signal', expert: '5V_EXT → V_MOT switch U62', kind: 'pwr' },
    ],
  },
  J1: {
    ref: 'J1',
    name: 'USB-C',
    purpose: 'Connect to a computer to configure and update. USB alone does not power the motor.',
    part: 'HRO TYPE-C-31-M-12',
    pins: [
      { n: 'VBUS', name: 'VBUS', simple: '5 V from the computer', expert: 'VBUS, TVS D3; powers logic only', kind: 'pwr', live: 'usb' },
      { n: 'D−', name: 'D−', simple: 'USB data', expert: 'Native USB · IO19, USB 2.0 full speed, ESD U2', kind: 'sig' },
      { n: 'D+', name: 'D+', simple: 'USB data', expert: 'Native USB · IO20, USB 2.0 full speed, ESD U2', kind: 'sig' },
      { n: 'CC', name: 'CC1 / CC2', simple: 'Identifies the board as a device', expert: '5.1 kΩ to GND each (sink)', kind: 'sig' },
      ground('GND'),
    ],
  },
};

/** The on-board buttons are the same inputs as J50–J52. */
export const ONBOARD_BUTTONS: Record<string, { button: 'trig' | 'plus' | 'minus'; connector: string }> = {
  SW50: { button: 'trig', connector: 'J50' },
  SW51: { button: 'plus', connector: 'J51' },
  SW52: { button: 'minus', connector: 'J52' },
};

export const QWIIC_PORTS = ['J62', 'J63', 'J64', 'J65'] as const;

export const isConnector = (ref: string): boolean => ref in CONNECTORS;
