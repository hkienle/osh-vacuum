import { describe, expect, it, vi } from 'vitest';
import { sendSetupWizardKeepAwake, sendSleepTimerDisabled } from './setupWizardKeepAwake';

describe('setupWizardKeepAwake', () => {
  it('sends setup_wizard active flag', () => {
    const sendMessage = vi.fn();
    sendSetupWizardKeepAwake(sendMessage, true);
    expect(sendMessage).toHaveBeenCalledWith({ command: 'setup_wizard', active: true });
  });

  it('disables and restores sleep timer as fallback', () => {
    const sendMessage = vi.fn();
    sendSleepTimerDisabled(sendMessage, true);
    expect(sendMessage).toHaveBeenCalledWith({ command: 'set_setting', key: 'sleep_tmr', value: 0 });

    sendMessage.mockClear();
    sendSleepTimerDisabled(sendMessage, false, 2);
    expect(sendMessage).toHaveBeenCalledWith({ command: 'set_setting', key: 'sleep_tmr', value: 2 });
  });
});
