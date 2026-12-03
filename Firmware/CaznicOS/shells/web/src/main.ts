/**
 * The web shell (caznic.xyz): builds the browser Platform — Web Serial, Web Bluetooth, esptool-js flashing,
 * downloads and file pickers, localStorage preferences — and mounts the shared app. No MCP here (desktop only).
 */
import { mountApp, type Platform } from '@caznic/app';
import { serialProvider } from './serial-transport';
import { bleProvider } from './ble-transport';
import { webFlasher } from './flasher';
import { simulatorProvider } from './simulator';

const PREFS_PREFIX = 'caznic:';

const platform: Platform = {
  kind: 'web',
  version: __APP_VERSION__,
  transports: [serialProvider(), bleProvider()],
  flasher: webFlasher(),
  mcp: null,
  files: { save: downloadFile, open: pickFile },
  prefs: {
    async get<T>(key: string) {
      try {
        const raw = localStorage.getItem(PREFS_PREFIX + key);
        return raw === null ? undefined : (JSON.parse(raw) as T);
      } catch {
        // A damaged or blocked entry counts as missing; the app must start anyway.
        return undefined;
      }
    },
    async set(key, value) {
      try {
        localStorage.setItem(PREFS_PREFIX + key, JSON.stringify(value));
      } catch {
        // Storage full or blocked: preferences are a convenience, the app works without them.
      }
    },
  },
  openExternal: (url) => void window.open(url, '_blank', 'noopener'),
};

/** Saves text as a file download. */
async function downloadFile(name: string, text: string): Promise<void> {
  const url = URL.createObjectURL(new Blob([text], { type: 'application/json' }));
  const link = Object.assign(document.createElement('a'), { href: url, download: name });
  link.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

/** Lets the user pick a file and returns its text, or null when cancelled. */
function pickFile(accept: string): Promise<string | null> {
  return new Promise((resolve) => {
    const input = Object.assign(document.createElement('input'), { type: 'file', accept });
    input.addEventListener('change', () => {
      const file = input.files?.[0];
      if (file) void file.text().then(resolve);
      else resolve(null);
    });
    input.addEventListener('cancel', () => resolve(null));
    input.click();
  });
}

/** In development, a scripted demo device stands in for the simulator until the WASM core exists (M6). */
async function extraTransports() {
  if (import.meta.env.DEV) return [(await import('./dev-demo')).demoProvider()];
  return simulatorProvider();
}

void extraTransports().then((extra) => mountApp(document.getElementById('root')!, platform, { extraTransports: extra }));
