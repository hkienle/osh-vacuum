import { markUserMotorStart, markUserMotorStop } from '@/services/deviceNotifications';

export const ORIFICE_MEASUREMENT_MOTOR_DURATION_MS = 5000;
export const ORIFICE_MEASUREMENT_MOTOR_SETTLE_MS = 350;
export const ORIFICE_MEASUREMENT_MOTOR_SPEED = 100;

export function sendOrificeMeasurementMotorStart(sendMessage: (message: object) => void): void {
  markUserMotorStart();
  // Set full speed before and after start so BLE-delivered commands cannot leave the motor at 0%.
  sendMessage({ speed: ORIFICE_MEASUREMENT_MOTOR_SPEED });
  sendMessage({ command: 'motor_start' });
  sendMessage({ speed: ORIFICE_MEASUREMENT_MOTOR_SPEED });
}

export function sendOrificeMeasurementMotorStop(sendMessage: (message: object) => void): void {
  markUserMotorStop();
  sendMessage({ command: 'motor_stop' });
}
