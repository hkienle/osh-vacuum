/** M25 review fixes on the device side of the app: the install dialog in Simple mode, the link timeout's hint. */
import { afterEach, describe, expect, it, vi } from 'vitest';
import { existsSync, readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { driverHeader, reachText } from './drivers';
import { DeviceClient } from './client';
import { FakeDevice } from '../test/fake-device';
import { AppError, LINK_TIMEOUT_HINT } from '../protocol/errors';

const drivers = resolve(process.cwd(), '../drivers');
const file = (id: string) =>
  readFileSync(existsSync(resolve(drivers, `${id}.json`)) ? resolve(drivers, `${id}.json`) : resolve(drivers, id, 'driver.json'), 'utf8');

afterEach(() => vi.useRealTimers());

describe('the install dialog (R7-15)', () => {
  it('says what holding does in Simple mode, without safe bytes', () => {
    const simple = reachText(driverHeader(file('modbus_relay4')), false)!;
    expect(simple).toContain('the device puts them back into their safe state and holds them there');
    expect(simple).not.toMatch(/safe bytes|holds it/);
    expect(reachText(driverHeader(file('modbus_relay4')))).toContain('The device sends its safe bytes and holds them');
  });

  it('names no I2C addresses in Simple mode', () => {
    const code = { ...driverHeader(file('modbus_relay4')), moves: undefined, code: true as const, bus: 'i2c' as const, addr: ['0x4A'] };
    expect(reachText(code, false)).toContain('can command any module on the Qwiic connector');
    expect(reachText(code, false)).not.toMatch(/0x/);
    expect(reachText(code)).toContain('I2C address 0x4A');
  });
});

describe('a request the device never answers (finding 12)', () => {
  it('keeps the connection hint, not the module one', async () => {
    vi.useFakeTimers();
    const device = new FakeDevice(() => ({}));
    const client = new DeviceClient(device, { heartbeatMs: 60_000, timeoutMs: 500 });
    client.start();
    device.answering = false;
    const pending = client.request('graph.status').catch((e: AppError) => e);
    await vi.advanceTimersByTimeAsync(600);
    const error = await pending;
    expect(error).toBeInstanceOf(AppError);
    expect((error as AppError).hint).toBe(LINK_TIMEOUT_HINT);
  });
});
