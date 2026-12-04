/**
 * End-to-end tests (PLAN §10.2): the built web app in Chromium against the real firmware core in the WebAssembly
 * simulator. Locally the installed Chrome is used; CI installs Playwright's Chromium. `PW_PREBUILT=1` serves an
 * existing dist/ instead of building first (CI builds once for the artifact and the tests).
 */
import { defineConfig, devices } from '@playwright/test';

const PORT = 5181;
const serve = `npx vite preview --port ${PORT} --strictPort`;
const desktop = { ...devices['Desktop Chrome'], viewport: { width: 1440, height: 900 }, ...(process.env.CI ? {} : { channel: 'chrome' }) };

export default defineConfig({
  testDir: 'e2e',
  fullyParallel: true,
  forbidOnly: Boolean(process.env.CI),
  retries: process.env.CI ? 1 : 0,
  reporter: process.env.CI ? [['github'], ['html', { open: 'never' }]] : 'list',
  timeout: 45_000,
  expect: { timeout: 8_000 },
  use: {
    baseURL: `http://localhost:${PORT}`,
    trace: 'retain-on-failure',
    viewport: { width: 1440, height: 900 },
  },
  projects: [
    { name: 'chromium', use: desktop },
    // The node editor once more with a touch screen: drags and long-presses as touch events (proposal §9.2).
    { name: 'touch', testMatch: /editor\.spec\.ts/, use: { ...desktop, hasTouch: true } },
  ],
  webServer: {
    command: process.env.PW_PREBUILT ? serve : `npm run build && ${serve}`,
    url: `http://localhost:${PORT}`,
    reuseExistingServer: !process.env.CI,
    timeout: 180_000,
  },
});
