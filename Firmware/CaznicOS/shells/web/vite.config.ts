/**
 * Static build for caznic.xyz (PLAN §7.10): relative base path, installable as a PWA, works offline after the first
 * visit (the service worker precaches the app, fonts, the WASM simulator and the firmware).
 */
import { readFileSync } from 'node:fs';
import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';
import { VitePWA } from 'vite-plugin-pwa';

const rootPackage = JSON.parse(readFileSync(new URL('../../package.json', import.meta.url), 'utf8')) as { version: string };

export default defineConfig({
  base: './',
  define: { __APP_VERSION__: JSON.stringify(rootPackage.version) },
  plugins: [
    react(),
    VitePWA({
      registerType: 'autoUpdate',
      injectRegister: 'auto',
      manifest: {
        name: 'caznic connect',
        short_name: 'caznic connect',
        description: 'Flash CaznicOS onto your caznic, then configure and monitor it.',
        theme_color: '#ECECE7',
        background_color: '#ECECE7',
        display: 'standalone',
        icons: [{ src: 'favicon.svg', sizes: 'any', type: 'image/svg+xml' }],
      },
      workbox: {
        globPatterns: ['**/*.{js,css,html,svg,webp,woff2,wasm,json,bin}'],
        maximumFileSizeToCacheInBytes: 8 * 1024 * 1024,
      },
    }),
  ],
  // The entry chunk is mostly react-dom and zod (the App API validates every command); the editor, the dashboard and
  // esptool-js load on demand.
  // The simulator's worker loads the WebAssembly module on demand, which needs an ES module worker.
  worker: { format: 'es' },
  build: { target: 'es2022', sourcemap: true, chunkSizeWarningLimit: 700 },
  server: { port: 5180 },
});
