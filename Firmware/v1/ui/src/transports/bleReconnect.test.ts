import { describe, expect, it } from 'vitest';
import {
  isBleManualReconnectError,
  isGattDisconnectedError,
  isRetryableGattSetupError,
} from './bleReconnect';

describe('isBleManualReconnectError', () => {
  it('detects GATT disconnected errors', () => {
    expect(
      isBleManualReconnectError(
        'GATT Server is disconnected. Cannot retrieve services. (Re)connect first with `device.gatt.connect`.',
      ),
    ).toBe(true);
  });

  it('allows generic retryable errors', () => {
    expect(isBleManualReconnectError('Connection timed out')).toBe(false);
  });
});

describe('isGattDisconnectedError', () => {
  it('detects Error objects from GATT disconnects', () => {
    expect(
      isGattDisconnectedError(
        new Error(
          'GATT Server is disconnected. Cannot retrieve services. (Re)connect first with `device.gatt.connect`.',
        ),
      ),
    ).toBe(true);
  });
});

describe('isRetryableGattSetupError', () => {
  it('treats null server errors as retryable', () => {
    expect(isRetryableGattSetupError(new TypeError("Cannot read properties of null (reading 'getPrimaryService')"))).toBe(
      true,
    );
  });

  it('treats setup disconnect errors as retryable', () => {
    expect(isRetryableGattSetupError(new Error('GATT disconnected during connection setup'))).toBe(true);
  });

  it('treats discovery timeouts as retryable', () => {
    expect(isRetryableGattSetupError(new Error('BLE service discovery timed out'))).toBe(true);
  });
});
