/**
 * The desktop app's webview content: the shared app with the desktop Platform. Served on a fixed port in development
 * (tauri.conf.json `devUrl`), built to dist/ for bundling. No service worker: the files ship inside the app.
 */
import { readFileSync } from 'node:fs';
import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

const rootPackage = JSON.parse(readFileSync(new URL('../../package.json', import.meta.url), 'utf8')) as { version: string };

export default defineConfig({
  base: './',
  define: { __APP_VERSION__: JSON.stringify(rootPackage.version) },
  plugins: [react()],
  // Tauri prints its own output; keep Vite's errors visible above it.
  clearScreen: false,
  server: { port: 5182, strictPort: true },
  // WKWebView on macOS 12+ and WebView2 on Windows both run ES2022.
  // The simulator's worker loads the WebAssembly module on demand, which needs an ES module worker.
  worker: { format: 'es' },
  build: { target: 'es2022', sourcemap: true, chunkSizeWarningLimit: 700 },
});
