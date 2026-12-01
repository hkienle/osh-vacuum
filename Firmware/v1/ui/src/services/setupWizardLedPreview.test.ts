import { describe, expect, it, vi } from 'vitest';
import { sendLedBarPreview } from './setupWizardLedPreview';

describe('sendLedBarPreview', () => {
  it('sends led_preview with clamped percent', () => {
    const sendMessage = vi.fn();
    sendLedBarPreview(sendMessage, true, 42.7);
    expect(sendMessage).toHaveBeenCalledWith({ command: 'led_preview', active: true, percent: 43 });
  });

  it('can disable preview', () => {
    const sendMessage = vi.fn();
    sendLedBarPreview(sendMessage, false, 0);
    expect(sendMessage).toHaveBeenCalledWith({ command: 'led_preview', active: false, percent: 0 });
  });
});
