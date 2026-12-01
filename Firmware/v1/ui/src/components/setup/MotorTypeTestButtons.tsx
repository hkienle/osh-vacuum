import { useCallback, useEffect, useRef, useState } from 'react';
import { Button } from '@/components/ui/button';
import { InfoBox } from '@/components/ui/info-box';
import {
  MOTOR_TYPE_GENERIC_PWM,
  MOTOR_TYPE_XIAOMI_G,
  sendSetupMotorTestStart,
  sendSetupMotorTestStop,
  SETUP_MOTOR_TEST_DRIVER_SETTLE_MS,
  SETUP_MOTOR_TEST_DURATION_MS,
} from '@/services/setupWizardMotorTest';

interface MotorTypeTestButtonsProps {
  active: boolean;
  onSelectType: (motorType: number) => void;
  sendMessage: (message: object) => void;
}

export function MotorTypeTestButtons({ active, onSelectType, sendMessage }: MotorTypeTestButtonsProps) {
  const [testingType, setTestingType] = useState<number | null>(null);
  const testingTypeRef = useRef<number | null>(null);
  const settleTimerRef = useRef<number | null>(null);
  const stopTimerRef = useRef<number | null>(null);

  const clearTimers = useCallback(() => {
    if (settleTimerRef.current !== null) {
      window.clearTimeout(settleTimerRef.current);
      settleTimerRef.current = null;
    }
    if (stopTimerRef.current !== null) {
      window.clearTimeout(stopTimerRef.current);
      stopTimerRef.current = null;
    }
  }, []);

  const stopTest = useCallback(() => {
    clearTimers();
    if (testingTypeRef.current === null) {
      return;
    }
    sendSetupMotorTestStop(sendMessage);
    testingTypeRef.current = null;
    setTestingType(null);
  }, [clearTimers, sendMessage]);

  const runTest = useCallback(
    (motorType: number) => {
      stopTest();
      onSelectType(motorType);
      testingTypeRef.current = motorType;
      setTestingType(motorType);
      settleTimerRef.current = window.setTimeout(() => {
        settleTimerRef.current = null;
        sendSetupMotorTestStart(sendMessage, motorType);
        stopTimerRef.current = window.setTimeout(() => {
          stopTimerRef.current = null;
          stopTest();
        }, SETUP_MOTOR_TEST_DURATION_MS);
      }, SETUP_MOTOR_TEST_DRIVER_SETTLE_MS);
    },
    [onSelectType, sendMessage, stopTest],
  );

  useEffect(() => {
    if (!active) {
      stopTest();
    }
  }, [active, stopTest]);

  useEffect(() => () => stopTest(), [stopTest]);

  const busy = testingType !== null;

  return (
    <div className="space-y-3">
      <div className="grid grid-cols-1 gap-2 sm:grid-cols-2">
        <Button
          type="button"
          variant="outline"
          disabled={busy}
          onClick={() => runTest(MOTOR_TYPE_GENERIC_PWM)}
        >
          {testingType === MOTOR_TYPE_GENERIC_PWM ? 'Testing PWM…' : 'Test Generic (PWM)'}
        </Button>
        <Button
          type="button"
          variant="outline"
          disabled={busy}
          onClick={() => runTest(MOTOR_TYPE_XIAOMI_G)}
        >
          {testingType === MOTOR_TYPE_XIAOMI_G ? 'Testing Xiaomi G…' : 'Test Xiaomi G'}
        </Button>
      </div>
      <InfoBox>
        Each test selects that driver, spins the motor briefly at low speed, then stops. Keep the
        vacuum clear and confirm you hear or feel the correct motor respond.
      </InfoBox>
    </div>
  );
}
