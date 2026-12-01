import type { SetupWizardSettingKey } from '@/hooks/setupWizardStorage';

export interface SetupWizardStep {
  id: string;
  title: string;
  description: string;
  /** When set, this step edits a device setting. */
  settingKey?: SetupWizardSettingKey;
}

export const SETUP_WIZARD_STEPS: SetupWizardStep[] = [
  {
    id: 'welcome',
    title: 'Hardware setup',
    description:
      'Let’s match the app to your vacuum — motor driver, button directions, LED bar, and battery pack. You can change these later in Settings.',
  },
  {
    id: 'motor',
    title: 'Motor type',
    description:
      'Which motor driver is installed? Try each test button below — the motor should spin briefly at low speed when the correct driver is selected.',
    settingKey: 'mtr_type',
  },
  {
    id: 'buttons',
    title: 'Speed buttons',
    description:
      'Press the physical UP and DOWN buttons on the vacuum. The LED bar and speed readout below show your current speed setting. If UP increases speed, choose Normal; if it decreases, choose Swapped.',
    settingKey: 'btn_rev',
  },
  {
    id: 'leds',
    title: 'LED bar direction',
    description:
      'Which way should the LED bar fill when speed or battery level rises? Switch options and watch the physical bar on the vacuum.',
    settingKey: 'led_rev',
  },
  {
    id: 'battery',
    title: 'Battery pack',
    description:
      'How many cells are in series? This is used for state-of-charge and low-voltage protection (e.g. 5 for a 5S Li-ion pack).',
    settingKey: 'bat_cells',
  },
  {
    id: 'done',
    title: 'Save configuration',
    description: 'These settings are stored on the vacuum. Review your choices, then save.',
  },
];
