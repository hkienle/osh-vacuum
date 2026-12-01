import { getBleAvailability, supportsWifiTransport } from '@/types/deviceTransport';

export interface OnboardingStep {
  id: string;
  title: string;
  description: string;
  /** Short alt text for the screenshot (screen readers only). */
  screenshotAlt: string;
  /** Path under public/, e.g. /onboarding/welcome.png */
  screenshotSrc?: string;
  /** Optional callout (e.g. Web Bluetooth browser support). */
  notice?: string;
  /** Show self-hosted WiFi notice (GitHub Pages / static HTTPS). */
  showHostedWifiNotice?: boolean;
}

/** Browser-specific Web Bluetooth guidance for the Connect onboarding step. */
export function getBleOnboardingNotice(): string {
  const availability = getBleAvailability();
  if (!availability.ok) {
    return availability.reason;
  }
  if (supportsWifiTransport()) {
    return 'Bluetooth works in Chrome and Edge on desktop and Android. Safari does not support Web Bluetooth — use Wi‑Fi there instead.';
  }
  return 'Bluetooth works in Chrome and Edge on desktop and Android. Safari and Firefox do not support Web Bluetooth.';
}

const BASE_ONBOARDING_STEPS: OnboardingStep[] = [
  {
    id: 'welcome',
    title: 'Welcome',
    description: 'A quick look at caznic connect.',
    screenshotAlt: 'caznic connect home screen, disconnected',
    screenshotSrc: '/onboarding/welcome.png',
  },
  {
    id: 'control',
    title: 'Control & metrics',
    description: 'Set speed, start and stop the motor, watch live data.',
    screenshotAlt: 'Motor speed controls and live metrics',
    screenshotSrc: '/onboarding/control.png',
  },
  {
    id: 'settings',
    title: 'Settings',
    description: 'WebUI preferences and vacuum settings from the device.',
    screenshotAlt: 'Vacuum settings dialog',
    screenshotSrc: '/onboarding/settings.png',
  },
  {
    id: 'test',
    title: 'Test',
    description: 'Battery discharge tests and motor speed ramps.',
    screenshotAlt: 'Test dialog with battery and motor ramp tabs',
    screenshotSrc: '/onboarding/battery.png',
  },
];

export function getOnboardingSteps(): OnboardingStep[] {
  const wifiAvailable = supportsWifiTransport();

  return [
    ...BASE_ONBOARDING_STEPS,
    {
      id: 'connection',
      title: 'Connect',
      description: wifiAvailable
        ? 'WiFi or Bluetooth — pick a transport and connect. Both need the vacuum on the same network (Wi‑Fi) or in Bluetooth range.'
        : 'Pair your vacuum via Bluetooth in Chrome or Edge on this hosted site.',
      showHostedWifiNotice: !wifiAvailable,
      notice: getBleOnboardingNotice(),
      screenshotAlt: wifiAvailable
        ? 'Connection panel, ready to connect via WiFi'
        : 'Connection panel, ready to pair via Bluetooth',
      screenshotSrc: '/onboarding/connection.png',
    },
    {
      id: 'done',
      title: 'Ready to go',
      description: 'Replay this tour anytime under Settings → Caznic Connect Settings.',
      screenshotAlt: wifiAvailable
        ? 'Connection panel, connected via WiFi'
        : 'Connection panel, connected via Bluetooth',
      screenshotSrc: '/onboarding/connection-connected.png',
    },
  ];
}

/** @deprecated Use getOnboardingSteps() for transport-aware copy. */
export const ONBOARDING_STEPS = getOnboardingSteps();
