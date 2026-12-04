// localStorage with try/catch; values are UI-only preferences.

const PREFIX = 'osh-v2-test.';

export function load<T>(key: string, fallback: T): T {
  try {
    const raw = localStorage.getItem(PREFIX + key);
    return raw === null ? fallback : { ...fallbackObj(fallback), ...JSON.parse(raw) } as T;
  } catch {
    return fallback;
  }
}

function fallbackObj<T>(f: T) {
  return typeof f === 'object' && f !== null && !Array.isArray(f) ? f : {};
}

export function loadRaw<T>(key: string, fallback: T): T {
  try {
    const raw = localStorage.getItem(PREFIX + key);
    return raw === null ? fallback : (JSON.parse(raw) as T);
  } catch {
    return fallback;
  }
}

export function save(key: string, value: unknown) {
  try {
    localStorage.setItem(PREFIX + key, JSON.stringify(value));
  } catch {
    /* storage unavailable */
  }
}
