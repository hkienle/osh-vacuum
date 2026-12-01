let lastGetSettingsAt = 0;
const GET_SETTINGS_DEDUPE_MS = 800;

export function requestSettings(sendMessage: (message: object) => void): void {
  const now = Date.now();
  if (now - lastGetSettingsAt < GET_SETTINGS_DEDUPE_MS) {
    return;
  }
  lastGetSettingsAt = now;
  sendMessage({ command: 'get_settings' });
}

/** @internal Test helper — clears burst dedupe between hook mounts (e.g. React StrictMode). */
export function resetSettingsRequestDedupeForTests(): void {
  lastGetSettingsAt = 0;
}

export function setSetting(
  sendMessage: (message: object) => void,
  key: string,
  value: number
): void {
  sendMessage({ command: 'set_setting', key, value });
}

export function setSettings(
  sendMessage: (message: object) => void,
  values: Record<string, number>
): void {
  sendMessage({ command: 'set_settings', values });
}
