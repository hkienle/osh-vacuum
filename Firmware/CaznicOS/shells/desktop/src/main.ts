/**
 * The desktop shell (PLAN §8): builds the desktop Platform — native USB and Bluetooth, the native flasher, the MCP
 * host, native file dialogs and stored preferences — mounts the shared app and starts answering MCP calls.
 */
import { mountApp, type Platform } from '@caznic/app';
import { call } from './ipc';
import { nativeProvider } from './native-transport';
import { nativeFlasher } from './flasher';
import { mcpHost, serveMcp } from './mcp-host';
import { buildDriver } from './driver-build';
import { simProvider } from '@caznic/sim';

const platform: Platform = {
  kind: 'desktop',
  version: __APP_VERSION__,
  transports: [nativeProvider('usb'), nativeProvider('ble')],
  flasher: nativeFlasher(),
  mcp: mcpHost(),
  files: {
    // The Rust side shows the dialog and writes or reads the chosen file; cancelling is not an error.
    save: async (name, text) => void (await call<boolean>('file_save', { name, text })),
    open: (accept) => call<string | null>('file_open', { accept }),
  },
  prefs: {
    get: async <T>(key: string) => (await call<T | null>('prefs_get', { key })) ?? undefined,
    set: (key, value) => call('prefs_set', { key, value }),
  },
  openExternal: (url) => void call('open_external', { url }).catch(() => undefined),
  // Code blocks (M23): clang and wasm-ld as WebAssembly, loaded on the first build.
  buildDriver,
};

// "Try without a device": the real firmware core as WebAssembly, its storage kept in the webview's IndexedDB.
await mountApp(document.getElementById('root')!, platform, { extraTransports: [simProvider()] });
await serveMcp();
