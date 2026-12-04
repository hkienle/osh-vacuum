/**
 * A small catalog in the device's descriptor format (PLAN §4.5), enough for model and command tests. The real catalog
 * comes from the firmware; these entries follow its node table for button, levels, motor, brush, led_strip,
 * map_range and previous.
 */
import type { ConfigDoc, NodeTypeDescriptor } from '../protocol/messages';
import { CatalogIndex } from '../model/catalog';

const port = (id: string, type: 'num' | 'bool' | 'color' | 'text', extra: Record<string, unknown> = {}) => ({ id, name: id, type, ...extra });

export const FIXTURE_DESCRIPTORS: NodeTypeDescriptor[] = [
  {
    type: 'button', rev: 1, name: 'Button', category: 'input', summary: 'A hardware button', source: 'native',
    inputs: [],
    outputs: [port('down', 'bool'), port('pressed', 'bool', { pulse: true }), port('released', 'bool', { pulse: true }), port('click', 'bool', { pulse: true })],
    params: [
      { id: 'button', name: 'Button', type: 'enum', default: 'trig', options: [{ v: 'trig', label: 'TRIG' }, { v: 'plus', label: 'PLUS' }, { v: 'minus', label: 'MINUS' }] },
      { id: 'long_ms', name: 'Long press', type: 'num', default: 600, min: 200, max: 3000, unit: 'ms', expert: true },
    ],
    resources: ['btn:{button}'],
  },
  {
    type: 'levels', rev: 1, name: 'Levels', category: 'logic', summary: 'Steps through a list of values', source: 'native',
    inputs: [port('up', 'bool'), port('down', 'bool')],
    outputs: [port('value', 'num'), port('index', 'num')],
    params: [{ id: 'levels', name: 'Levels', type: 'num_list', default: [30, 60, 100], min: 0, max: 100, setting: true }],
    resources: [],
  },
  {
    type: 'motor', rev: 1, name: 'Motor', category: 'output', summary: 'The vacuum motor', source: 'native',
    inputs: [port('speed', 'num', { unit: '%', range: [0, 100], default: 0 }), port('enable', 'bool', { default: true })],
    outputs: [port('rpm', 'num'), port('running', 'bool'), port('level', 'num')],
    params: [
      { id: 'protocol', name: 'Protocol', type: 'enum', default: 'pwm', options: [{ v: 'pwm', label: 'PWM' }, { v: 'servo', label: 'Servo' }], rebuild: true },
      { id: 'max_speed', name: 'Maximum speed', type: 'num', default: 100, min: 0, max: 100, unit: '%', setting: true, live: true },
      { id: 'freq_hz', name: 'PWM frequency', type: 'num', default: 1000, min: 50, max: 20000, unit: 'Hz', show_if: { param: 'protocol', is: 'pwm' } },
    ],
    resources: ['motor'],
  },
  {
    type: 'brush', rev: 1, name: 'Brush', category: 'output', summary: 'Brush on/off', source: 'native',
    inputs: [port('on', 'bool', { default: false })], outputs: [], params: [], resources: ['brush'],
  },
  {
    type: 'led_strip', rev: 1, name: 'LED strip', category: 'output', summary: 'Addressable LEDs', source: 'native',
    inputs: [port('level', 'num', { default: 100 }), port('color', 'color', { param: 'color' })],
    outputs: [],
    params: [
      { id: 'first', name: 'First LED', type: 'num', default: 0, min: 0, max: 255 },
      { id: 'count', name: 'Number of LEDs', type: 'num', default: 10, min: 1, max: 256, rebuild: true, hardware: true },
      { id: 'color', name: 'Color', type: 'color', default: '#FF5A00' },
    ],
    resources: ['led:{first}+{count}'],
  },
  {
    type: 'map_range', rev: 1, name: 'Map range', category: 'math', summary: 'Rescales a number', source: 'native',
    inputs: [port('in', 'num')], outputs: [port('out', 'num')],
    params: [
      { id: 'in_min', name: 'In min', type: 'num', default: 0 },
      { id: 'in_max', name: 'In max', type: 'num', default: 100 },
      { id: 'out_min', name: 'Out min', type: 'num', default: 0 },
      { id: 'out_max', name: 'Out max', type: 'num', default: 100 },
      { id: 'clamp', name: 'Limit to the range', type: 'bool', default: true },
      {
        id: 'curve', name: 'Curve', type: 'enum', default: 'linear',
        options: [{ v: 'linear', label: 'Linear' }, { v: 'ease', label: 'Ease' }, { v: 'exponential', label: 'Exponential' }],
      },
    ],
    resources: [],
  },
  {
    type: 'previous', rev: 1, name: 'Previous value', category: 'time', summary: 'Value of the last tick', source: 'native',
    inputs: [port('in', 'num')], outputs: [port('out', 'num')], params: [], resources: [],
  },
] as NodeTypeDescriptor[];

export const fixtureCatalog = () => new CatalogIndex(FIXTURE_DESCRIPTORS);

/** The firmware's default configuration (PLAN §4.8), trimmed to the fixture's parameters. */
export function defaultConfig(): ConfigDoc {
  return {
    caznic: 1, id: 'default', name: 'Default',
    nodes: [
      { id: 'trig', type: 'button', params: { button: 'trig' }, ui: { x: 40, y: 60 } },
      { id: 'plus', type: 'button', params: { button: 'plus' }, ui: { x: 40, y: 240 } },
      { id: 'minus', type: 'button', params: { button: 'minus' }, ui: { x: 40, y: 420 } },
      { id: 'speed', type: 'levels', ui: { x: 320, y: 300, label: 'Speed' } },
      { id: 'motor', type: 'motor', ui: { x: 620, y: 60 } },
      { id: 'brush', type: 'brush', ui: { x: 620, y: 300 } },
      { id: 'leds', type: 'led_strip', ui: { x: 620, y: 420 } },
    ],
    links: [
      ['plus.click', 'speed.up'], ['minus.click', 'speed.down'],
      ['speed.value', 'motor.speed'], ['trig.down', 'motor.enable'],
      ['trig.down', 'brush.on'], ['speed.value', 'leds.level'],
    ],
    settings: [
      { node: 'speed', param: 'levels', label: 'Speed levels' },
      { node: 'motor', param: 'max_speed', label: 'Maximum speed' },
    ],
  };
}
