import {
  isXiaomiGMotor,
  MOTOR_TYPE_XIAOMI_G,
  XIAOMI_G_SPEED_ECO,
} from '@/lib/motorProfiles';
import { markUserMotorStart, markUserMotorStop } from '@/services/deviceNotifications';

export const SETUP_MOTOR_TEST_DURATION_MS = 2500;
export const SETUP_MOTOR_TEST_DRIVER_SETTLE_MS = 350;
export const SETUP_MOTOR_TEST_PWM_SPEED = 40;

export const MOTOR_TYPE_GENERIC_PWM = 0;

export function setupMotorTestSpeed(motorType: number): number {
  return isXiaomiGMotor(motorType) ? XIAOMI_G_SPEED_ECO : SETUP_MOTOR_TEST_PWM_SPEED;
}

export function sendSetupMotorTestStart(
  sendMessage: (message: object) => void,
  motorType: number,
): void {
  markUserMotorStart();
  sendMessage({ speed: setupMotorTestSpeed(motorType) });
  sendMessage({ command: 'motor_start' });
}

export function sendSetupMotorTestStop(sendMessage: (message: object) => void): void {
  markUserMotorStop();
  sendMessage({ command: 'motor_stop' });
}

export { MOTOR_TYPE_XIAOMI_G };
