import { afterEach, describe, expect, it } from 'vitest';
import {
  SETUP_WIZARD_STORAGE_KEY,
  clearSetupCompleted,
  getSetupDeviceKey,
  hasCompletedSetup,
  markSetupCompleted,
} from './setupWizardStorage';

describe('setupWizardStorage', () => {
  afterEach(() => {
    localStorage.removeItem(SETUP_WIZARD_STORAGE_KEY);
  });

  it('tracks completion per device key', () => {
    const key = getSetupDeviceKey('wifi');
    expect(hasCompletedSetup(key)).toBe(false);
    markSetupCompleted(key);
    expect(hasCompletedSetup(key)).toBe(true);
    clearSetupCompleted(key);
    expect(hasCompletedSetup(key)).toBe(false);
  });
});
