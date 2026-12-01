import { createContext, useContext } from 'react';
import type { ReactNode } from 'react';
import { useDeviceConnectionContext } from './DeviceConnectionContext';
import { useDeviceSettingsState } from '../hooks/useDeviceSettings';

type DeviceSettingsState = ReturnType<typeof useDeviceSettingsState>;

const DeviceSettingsContext = createContext<DeviceSettingsState | undefined>(undefined);

export function DeviceSettingsProvider({ children }: { children: ReactNode }) {
  const { connected } = useDeviceConnectionContext();
  const settings = useDeviceSettingsState({ enabled: connected });

  return <DeviceSettingsContext.Provider value={settings}>{children}</DeviceSettingsContext.Provider>;
}

export function useDeviceSettings(): DeviceSettingsState {
  const context = useContext(DeviceSettingsContext);
  if (context === undefined) {
    throw new Error('useDeviceSettings must be used within a DeviceSettingsProvider');
  }
  return context;
}
