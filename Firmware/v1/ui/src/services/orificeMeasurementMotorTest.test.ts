import { describe, expect, it, vi } from 'vitest';
import {
  ORIFICE_MEASUREMENT_MOTOR_SPEED,
  sendOrificeMeasurementMotorStart,
  sendOrificeMeasurementMotorStop,
} from './orificeMeasurementMotorTest';

describe('orificeMeasurementMotorTest', () => {
  it('always starts the motor at 100% speed', () => {
    const sendMessage = vi.fn();
    sendOrificeMeasurementMotorStart(sendMessage);
    expect(sendMessage).toHaveBeenNthCalledWith(1, { speed: ORIFICE_MEASUREMENT_MOTOR_SPEED });
    expect(sendMessage).toHaveBeenNthCalledWith(2, { command: 'motor_start' });
    expect(sendMessage).toHaveBeenNthCalledWith(3, { speed: ORIFICE_MEASUREMENT_MOTOR_SPEED });

    sendOrificeMeasurementMotorStop(sendMessage);
    expect(sendMessage).toHaveBeenLastCalledWith({ command: 'motor_stop' });
  });
});
