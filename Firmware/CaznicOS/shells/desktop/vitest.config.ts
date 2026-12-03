/** Unit tests of the desktop glue against a stubbed Tauri IPC (the Rust side has its own tests: cargo test). */
import { defineConfig } from 'vitest/config';

export default defineConfig({
  test: {
    environment: 'node',
    include: ['src/**/*.test.ts'],
  },
});
