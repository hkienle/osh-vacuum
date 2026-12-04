import { describe, expect, it } from 'vitest';
import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import bundled from '../assets/catalog.json';
import { CatalogIndex } from './catalog';
import { armSentence, commandsSentence, configReach, driverReach, joinAnd, joinOr } from './reach';
import { driverHeader, reachText } from '../device/drivers';
import { sha256Hex, writeBundle } from '../device/package';
import type { ConfigNode, NodeTypeDescriptor } from '../protocol/messages';

const catalog = new CatalogIndex(bundled as unknown as NodeTypeDescriptor[]);
const drivers = resolve(process.cwd(), '../drivers');
// A declarative driver is drivers/<id>.json, a bundled code package drivers/<id>/driver.json.
const file = (id: string) =>
  readFileSync(existsSync(resolve(drivers, `${id}.json`)) ? resolve(drivers, `${id}.json`) : resolve(drivers, id, 'driver.json'), 'utf8');
const nodes = (...types: string[]): ConfigNode[] => types.map((type, i) => ({ id: `n${i}`, type, ui: { x: 0, y: 0 } }));

describe('what a driver can do (proposal §2.5)', () => {
  it('reads the actuator block and whether a J40 driver sends bytes', () => {
    expect(driverReach(JSON.parse(file('modbus_relay4')))).toEqual({ moves: 'the relays', commands: true, bus: 'uart' });
    expect(driverReach(JSON.parse(file('pca9685_servo')))).toEqual({ moves: 'the servos', commands: false, bus: 'i2c' });
    expect(driverReach(JSON.parse(file('mhz19')))).toEqual({ commands: true, bus: 'uart' });  // a request is a command
    expect(driverReach(JSON.parse(file('max31855')))).toEqual({ commands: false, bus: 'spi' });  // reads only
    expect(driverReach(JSON.parse(file('sht40')))).toEqual({ commands: false, bus: 'i2c' });
  });

  it('agrees with the firmware, which states both in the catalog', () => {
    for (const d of catalog.moduleTypes.filter((t) => t.type.startsWith('drv:'))) {
      const id = d.driver!.id;
      const reach = driverReach(JSON.parse(file(id)));
      expect({ id, moves: reach.moves, commands: reach.commands }).toEqual({
        id,
        moves: d.driver!.actuator?.moves,
        commands: Boolean(d.driver!.commands),
      });
    }
  });

  it('words the install dialog plainly, never as sandboxed', () => {
    const relays = reachText(driverHeader(file('modbus_relay4')))!;
    expect(relays).toContain('Modbus relay board moves the relays.');
    expect(relays).toContain('can command whatever is attached there');
    expect(relays).not.toMatch(/sandbox/i);
    expect(reachText(driverHeader(file('pca9685_servo')))).not.toContain('J40');
    expect(reachText(driverHeader(file('sht40')))).toBeNull();
  });
});

describe('what arming lets move', () => {
  it('names the motor, the brush and every actuator', () => {
    const reach = configReach(nodes('motor', 'brush', 'drv:modbus_relay4', 'drv:pca9685_servo', 'drv:sht40'), catalog);
    expect(armSentence(reach)).toBe('Arming lets the motor, the brush, the relays and the servos move.');
    expect(commandsSentence(reach)).toBe('');
  });

  it('names J40 modules that send commands whether armed or not, but not displays', () => {
    const reach = configReach(nodes('drv:mhz19', 'drv:ssd1306_spi_128x64'), catalog);
    expect(armSentence(reach)).toBe('Nothing in this configuration moves.');
    expect(commandsSentence(reach)).toBe('MH-Z19 sends commands to its module on J40 whether armed or not.');
  });

  it('joins lists in plain English', () => {
    expect(joinAnd([])).toBe('');
    expect(joinAnd(['a'])).toBe('a');
    expect(joinAnd(['a', 'b'])).toBe('a and b');
    expect(joinAnd(['a', 'b', 'c'])).toBe('a, b and c');
  });
});

// ---------------------------------------------------------------------------------------------------------------------
// Code packages (M23): their code is opaque, so the dialogs say what it can reach, never that it is contained.

const WASM = new Uint8Array([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);

/** A package bundle with this manifest (id, name, bus objects …), its hash filled in. */
async function bundle(manifest: Record<string, unknown>): Promise<string> {
  const full = { driver: 1, version: '1.0.0', period_ms: 20, tests: [{ name: 't' }], ...manifest, code: { abi: 1, wasm_sha256: await sha256Hex(WASM) } };
  return writeBundle({ manifest: JSON.stringify(full), files: { 'src/a.c': '' }, wasm: WASM });
}

describe('what a code package can reach (install dialog)', () => {
  it('code logic only reads its inputs and sets its outputs', async () => {
    const text = reachText(driverHeader(await bundle({ id: 'demo_counter', name: 'Demo counter', bus: 'none', category: 'logic' })));
    expect(text).toBe('Demo counter runs its own code. It only reads its inputs and sets its outputs, within a fixed memory and time limit per step.');
  });

  it('a Qwiic package can command the module at its addresses', async () => {
    const text = reachText(driverHeader(await bundle({ id: 'imu_fusion', name: 'IMU fusion', bus: 'i2c', category: 'sensor', i2c: { addr: ['0x68', '0x69'] } })));
    expect(text).toBe('IMU fusion runs its own code and can command the module at I2C address 0x68 or 0x69 on Qwiic: it decides itself what it sends there.');
  });

  it('a J40 package can command the module on SPI or the UART', async () => {
    const spi = reachText(driverHeader(await bundle({ id: 'adc_code', name: 'ADC', bus: 'spi', category: 'sensor', spi: { hz: 1000000 } })));
    expect(spi).toBe('ADC runs its own code and can command the module on J40 (SPI): it decides itself what it sends there.');
    const uart = reachText(driverHeader(await bundle({ id: 'vesc_code', name: 'VESC', bus: 'uart', category: 'io', uart: { baud: 115200 } })));
    expect(uart).toBe('VESC runs its own code and can command the module on J40 (UART): it decides itself what it sends there.');
  });

  it('an actuator package: what it moves, what its code reaches, and what happens when the code fails', async () => {
    const text = reachText(
      driverHeader(
        await bundle({ id: 'demo_servo', name: 'Demo servo', bus: 'i2c', category: 'actuator', i2c: { addr: ['0x40'] }, actuator: { moves: 'the demo servo', safe: ['FD 10'] } }),
      ),
    )!;
    expect(text.startsWith('Demo servo moves the demo servo. The device sends its safe bytes and holds it on STOP')).toBe(true);
    expect(text).toContain(' Demo servo runs its own code and can command the module at I2C address 0x40 on Qwiic: it decides itself what it sends there. ');
    expect(text.endsWith('If its code fails or runs too long, the device stops its traffic and sends the safe bytes.')).toBe(true);
  });

  it('never calls a package sandboxed', async () => {
    const texts = await Promise.all(
      [
        { id: 'a_logic', name: 'A', bus: 'none' },
        { id: 'b_i2c', name: 'B', bus: 'i2c', i2c: { addr: ['0x10'] } },
        { id: 'c_spi', name: 'C', bus: 'spi', spi: {} },
        { id: 'd_uart', name: 'D', bus: 'uart', uart: { baud: 9600 }, actuator: { moves: 'the pump', safe: ['00'] } },
      ].map(async (m) => reachText(driverHeader(await bundle(m)))),
    );
    for (const text of texts) expect(text).not.toMatch(/sandbox/i);
  });

  it('reads a package manifest like the firmware: every package with a bus commands its module', () => {
    expect(driverReach({ id: 'x', bus: 'i2c', i2c: { addr: ['0x40'] }, code: { abi: 1 } })).toEqual({ commands: true, bus: 'i2c', code: true, addr: ['0x40'] });
    expect(driverReach({ id: 'y', bus: 'none', code: { abi: 1 } })).toEqual({ commands: false, bus: 'none', code: true });
  });

  it('joins addresses with "or"', () => {
    expect(joinOr(['0x40'])).toBe('0x40');
    expect(joinOr(['0x40', '0x41', '0x42'])).toBe('0x40, 0x41 or 0x42');
  });
});

describe('what arming does not hold: code drivers on Qwiic', () => {
  const codeDriver: NodeTypeDescriptor = {
    type: 'drv:imu_fusion', rev: 1, name: 'IMU fusion', category: 'device', summary: 'Fused orientation', source: 'driver',
    driver: { id: 'imu_fusion', version: '1.0.0', kind: 'sensor', i2c: { addr: ['0x68'] }, commands: true, code: { abi: 1, backend: 'wasm', bytes: 4096, sha256: 'ab'.repeat(32), period_ms: 10 } },
    inputs: [], outputs: [], params: [], resources: [],
  };
  const withCode = new CatalogIndex([...(bundled as unknown as NodeTypeDescriptor[]), codeDriver]);

  it('names the bus: Qwiic for a code driver on I2C', () => {
    const reach = configReach(nodes('drv:imu_fusion'), withCode);
    expect(reach.commandsOn).toEqual(['Qwiic']);
    expect(commandsSentence(reach)).toBe('IMU fusion sends commands to its module on Qwiic whether armed or not.');
  });

  it('names both buses when modules on Qwiic and J40 send commands', () => {
    const reach = configReach(nodes('drv:imu_fusion', 'drv:mhz19'), withCode);
    expect(commandsSentence(reach)).toBe('IMU fusion and MH-Z19 send commands to their modules on Qwiic and J40 whether armed or not.');
  });
});
