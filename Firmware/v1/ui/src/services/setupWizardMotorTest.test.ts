import { describe, expect, it, vi } from 'vitest';
import {
  MOTOR_TYPE_GENERIC_PWM,
  MOTOR_TYPE_XIAOMI_G,
  sendSetupMotorTestStart,
  sendSetupMotorTestStop,
  setupMotorTestSpeed,
} from './setupWizardMotorTest';

describe('setupWizardMotorTest', () => {
  it('uses low PWM speed for generic motor', () => {
    expect(setupMotorTestSpeed(MOTOR_TYPE_GENERIC_PWM)).toBe(40);
  });

  it('uses Eco speed for Xiaomi G', () => {
    expect(setupMotorTestSpeed(MOTOR_TYPE_XIAOMI_G)).toBe(33);
  });

  it('starts and stops the motor with speed then command order', () => {
    const sendMessage = vi.fn();
    sendSetupMotorTestStart(sendMessage, MOTOR_TYPE_GENERIC_PWM);
    expect(sendMessage).toHaveBeenNthCalledWith(1, { speed: 40 });
    expect(sendMessage).toHaveBeenNthCalledWith(2, { command: 'motor_start' });

    sendSetupMotorTestStop(sendMessage);
    expect(sendMessage).toHaveBeenLastCalledWith({ command: 'motor_stop' });
  });
});
