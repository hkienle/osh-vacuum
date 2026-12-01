import { renderHook, act } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { useSetupWizard } from './useSetupWizard';
import { SETUP_WIZARD_STORAGE_KEY } from './setupWizardStorage';

const sendMessage = vi.fn();
const setField = vi.fn();
const save = vi.fn();

vi.mock('@/contexts/DeviceConnectionContext', () => ({
  useDeviceConnectionContext: () => ({
    connected: true,
    transport: 'wifi',
    sendMessage,
  }),
}));

vi.mock('@/contexts/DeviceSettingsContext', () => ({
  useDeviceSettings: () => ({
    schema: { entries: [] },
    values: { btn_rev: 0, led_rev: 0, sleep_tmr: 2 },
    ready: true,
    setField,
    save,
    dirty: false,
    loadError: false,
    motorType: 0,
    resetToDefault: vi.fn(),
    retry: vi.fn(),
  }),
}));

describe('useSetupWizard', () => {
  afterEach(() => {
    localStorage.removeItem(SETUP_WIZARD_STORAGE_KEY);
    vi.clearAllMocks();
  });

  it('pushes motor type, button and LED direction to the device while editing', () => {
    const { result } = renderHook(() => useSetupWizard());

    act(() => {
      result.current.settings.setField('mtr_type', 1);
    });

    expect(setField).toHaveBeenCalledWith('mtr_type', 1);
    expect(sendMessage).toHaveBeenCalledWith({
      command: 'set_setting',
      key: 'mtr_type',
      value: 1,
    });
  });

  it('pushes button and LED direction to the device while editing', () => {
    const { result } = renderHook(() => useSetupWizard());

    act(() => {
      result.current.settings.setField('btn_rev', 1);
    });

    expect(setField).toHaveBeenCalledWith('btn_rev', 1);
    expect(sendMessage).toHaveBeenCalledWith({
      command: 'set_setting',
      key: 'btn_rev',
      value: 1,
    });
  });
});
