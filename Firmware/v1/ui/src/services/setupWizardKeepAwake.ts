/** Tell the vacuum to inhibit standby sleep while the hardware setup wizard is open. */
export function sendSetupWizardKeepAwake(
  sendMessage: (message: object) => void,
  active: boolean,
): void {
  sendMessage({ command: 'setup_wizard', active });
}

/** Fallback for firmware without setup_wizard: sleep_tmr 0 disables standby sleep. */
export function sendSleepTimerDisabled(
  sendMessage: (message: object) => void,
  disabled: boolean,
  previousMinutes?: number,
): void {
  if (disabled) {
    sendMessage({ command: 'set_setting', key: 'sleep_tmr', value: 0 });
    return;
  }
  if (previousMinutes !== undefined) {
    sendMessage({ command: 'set_setting', key: 'sleep_tmr', value: previousMinutes });
  }
}
