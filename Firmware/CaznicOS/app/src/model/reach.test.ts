import { describe, expect, it } from 'vitest';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import bundled from '../assets/catalog.json';
import { CatalogIndex } from './catalog';
import { armSentence, commandsSentence, configReach, driverReach, joinAnd } from './reach';
import { driverHeader, reachText } from '../device/drivers';
import type { ConfigNode, NodeTypeDescriptor } from '../protocol/messages';

const catalog = new CatalogIndex(bundled as unknown as NodeTypeDescriptor[]);
const file = (id: string) => readFileSync(resolve(process.cwd(), '../drivers', `${id}.json`), 'utf8');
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
