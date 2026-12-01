import { useCallback, useEffect, useRef, useState } from 'react';
import { useDeviceConnectionContext } from '@/contexts/DeviceConnectionContext';
import { useDeviceSettings } from '@/contexts/DeviceSettingsContext';
import { isFirmwareVersionCompatible, getFirmwareVersionFromMessage } from '@/lib/firmwareCompatibility';
import {
  SETUP_LIVE_PREVIEW_KEYS,
  getSetupDeviceKey,
  hasCompletedSetup,
  markSetupCompleted,
  type SetupLivePreviewKey,
} from '@/hooks/setupWizardStorage';
import { setSetting } from '@/services/settingsBridge';
import { sendSetupWizardKeepAwake, sendSleepTimerDisabled } from '@/services/setupWizardKeepAwake';
import type { SettingsValues } from '@/types/settings';

const OPEN_DELAY_MS = 900;
const KEEP_AWAKE_REFRESH_MS = 20_000;

function snapshotLivePreviewBaseline(values: SettingsValues): Partial<Pick<SettingsValues, SetupLivePreviewKey>> {
  return {
    mtr_type: values.mtr_type,
    btn_rev: values.btn_rev,
    led_rev: values.led_rev,
  };
}

export function useSetupWizard() {
  const { connected, transport, sendMessage, lastMessage } = useDeviceConnectionContext();
  const settings = useDeviceSettings();
  const [open, setOpen] = useState(false);
  const [deviceKey, setDeviceKey] = useState<string | null>(null);
  const openTimerRef = useRef<number | null>(null);
  const baselineRef = useRef<Partial<Pick<SettingsValues, SetupLivePreviewKey>>>({});
  const sleepTimerBaselineRef = useRef<number | undefined>(undefined);
  const wasOpenRef = useRef(false);

  const clearOpenTimer = useCallback(() => {
    if (openTimerRef.current !== null) {
      window.clearTimeout(openTimerRef.current);
      openTimerRef.current = null;
    }
  }, []);

  const revertLivePreview = useCallback(() => {
    const baseline = baselineRef.current;
    for (const key of SETUP_LIVE_PREVIEW_KEYS) {
      const original = baseline[key];
      if (original === undefined) {
        continue;
      }
      if (settings.values[key] !== original) {
        setSetting(sendMessage, key, original);
        settings.setField(key, original);
      }
    }
  }, [sendMessage, settings]);

  const setWizardField = useCallback(
    (key: string, value: number) => {
      settings.setField(key, value);
      if (SETUP_LIVE_PREVIEW_KEYS.includes(key as SetupLivePreviewKey)) {
        setSetting(sendMessage, key, value);
      }
    },
    [sendMessage, settings],
  );

  useEffect(() => {
    if (!connected) {
      clearOpenTimer();
      setOpen(false);
      setDeviceKey(null);
      wasOpenRef.current = false;
      return;
    }

    const key = getSetupDeviceKey(transport);
    setDeviceKey(key);

    if (!settings.ready || hasCompletedSetup(key)) {
      return;
    }

    const firmwareVersion = getFirmwareVersionFromMessage(lastMessage);
    if (!isFirmwareVersionCompatible(firmwareVersion)) {
      return;
    }

    clearOpenTimer();
    openTimerRef.current = window.setTimeout(() => {
      openTimerRef.current = null;
      setOpen(true);
    }, OPEN_DELAY_MS);

    return clearOpenTimer;
  }, [clearOpenTimer, connected, lastMessage, settings.ready, transport]);

  const wizardOpen = open && connected && settings.ready;

  useEffect(() => {
    if (wizardOpen && !wasOpenRef.current) {
      baselineRef.current = snapshotLivePreviewBaseline(settings.values);
    }
    wasOpenRef.current = wizardOpen;
  }, [wizardOpen, settings.values]);

  useEffect(() => {
    if (!wizardOpen) {
      return;
    }

    const sleepMinutes = settings.values.sleep_tmr;
    if (typeof sleepMinutes === 'number') {
      sleepTimerBaselineRef.current = sleepMinutes;
      if (sleepMinutes !== 0) {
        sendSleepTimerDisabled(sendMessage, true);
      }
    }

    sendSetupWizardKeepAwake(sendMessage, true);
    const refreshTimer = window.setInterval(() => {
      sendSetupWizardKeepAwake(sendMessage, true);
    }, KEEP_AWAKE_REFRESH_MS);

    return () => {
      window.clearInterval(refreshTimer);
      sendSetupWizardKeepAwake(sendMessage, false);
      const baseline = sleepTimerBaselineRef.current;
      if (baseline !== undefined && baseline !== 0) {
        sendSleepTimerDisabled(sendMessage, false, baseline);
      }
      sleepTimerBaselineRef.current = undefined;
    };
    // Capture sleep timer once per wizard session; do not re-run when sleep_tmr changes.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [wizardOpen, sendMessage]);

  const complete = useCallback(() => {
    settings.save();
    if (deviceKey) {
      markSetupCompleted(deviceKey);
    }
    setOpen(false);
  }, [deviceKey, settings]);

  const skip = useCallback(() => {
    revertLivePreview();
    if (deviceKey) {
      markSetupCompleted(deviceKey);
    }
    setOpen(false);
  }, [deviceKey, revertLivePreview]);

  const reopen = useCallback(() => {
    if (connected) {
      setOpen(true);
    }
  }, [connected]);

  return {
    open: wizardOpen,
    complete,
    skip,
    reopen,
    settings: {
      ...settings,
      setField: setWizardField,
    },
  };
}
