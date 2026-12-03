/** Unit tests of the browser glue: transports and flasher against stubbed Web Serial, Web Bluetooth and esptool-js. */
import { defineConfig } from 'vitest/config';

export default defineConfig({
  test: {
    environment: 'node',
    include: ['src/**/*.test.ts'],
    unstubGlobals: true,
  },
});
