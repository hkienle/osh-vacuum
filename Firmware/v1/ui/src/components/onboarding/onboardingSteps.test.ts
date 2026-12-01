import { describe, expect, it } from 'vitest';
import { getBleOnboardingNotice, getOnboardingSteps } from './onboardingSteps';
import { supportsWifiTransport } from '@/types/deviceTransport';

describe('onboardingSteps', () => {
  it('includes Web Bluetooth compatibility notice on the Connect step', () => {
    const connection = getOnboardingSteps().find((step) => step.id === 'connection');
    expect(connection?.notice).toBeTruthy();
    expect(connection?.notice).toMatch(/Web Bluetooth|Bluetooth works in Chrome/i);
  });

  it('flags hosted WiFi notice when WiFi transport is unavailable', () => {
    const connection = getOnboardingSteps().find((step) => step.id === 'connection');
    expect(connection?.showHostedWifiNotice).toBe(!supportsWifiTransport());
  });

  it('getBleOnboardingNotice returns browser-specific guidance', () => {
    expect(getBleOnboardingNotice()).toMatch(/Chrome|Edge|Safari|Web Bluetooth/i);
  });
});
