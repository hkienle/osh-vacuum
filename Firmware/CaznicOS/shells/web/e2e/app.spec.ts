/**
 * The web app end to end against the simulated device (the real firmware core in WebAssembly, in a Web Worker):
 * connecting, the dashboard's virtual trigger running the motor, a Qwiic module from "On the bus", a configuration
 * surviving a reload, the phone layout, and an accessibility check of the main screens.
 */
import { expect, test, type Page } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';

async function connectSimulator(page: Page): Promise<void> {
  await page.goto('/');
  await page.getByRole('button', { name: 'Try without a device' }).click();
  await expect(page.getByRole('tab', { name: 'Dashboard', exact: true })).toBeVisible();
}

async function openTab(page: Page, name: string): Promise<void> {
  const tab = page.getByRole('tablist', { name: 'Views' }).getByRole('tab', { name, exact: true });
  await tab.click();
  await expect(tab).toHaveAttribute('aria-selected', 'true');
}

test('connects to the simulator and shows the device', async ({ page }) => {
  await connectSimulator(page);
  await expect(page.getByRole('tab', { name: 'Dashboard', exact: true })).toHaveAttribute('aria-selected', 'true');
  await expect(page.getByRole('banner').getByRole('button', { name: /^Caznic-/ })).toBeVisible();
  await expect(page.getByRole('region', { name: 'State' })).toContainText('ready');
});

test('the virtual trigger runs the simulated motor', async ({ page }) => {
  await connectSimulator(page);
  const state = page.getByRole('region', { name: 'State' });
  await page.getByRole('button', { name: 'TRIG', exact: true }).hover();
  await page.mouse.down();
  await expect(state).toContainText('running', { timeout: 10_000 });
  await page.mouse.up();
  await expect(state).toContainText('ready', { timeout: 10_000 });
});

test('a Qwiic module found on the bus joins the configuration and shows live values', async ({ page }) => {
  await connectSimulator(page);
  // plug a simulated SHT40 in through the Device panel's simulator tab
  await page.getByRole('banner').getByRole('button', { name: /^Caznic-/ }).click();
  await page.getByRole('tab', { name: 'Simulator' }).click();
  await page.getByRole('combobox', { name: 'Part' }).click();
  await page.getByRole('option', { name: /SHT40/ }).click();
  await page.getByRole('button', { name: 'Attach' }).click();
  await page.keyboard.press('Escape');
  await openTab(page, 'Configuration');
  const bus = page.getByRole('region', { name: 'On the bus' });
  await bus.getByRole('button', { name: 'Scan the Qwiic bus' }).click();
  await bus.getByRole('button', { name: /SHT40/ }).click();
  await expect(page.getByText(/°C/).first()).toBeVisible({ timeout: 10_000 });
});

test('an applied configuration survives a reload', async ({ page }) => {
  await connectSimulator(page);
  await openTab(page, 'Configuration');
  await page.getByRole('searchbox', { name: 'Search modules' }).fill('oscillator');
  await page.getByRole('button', { name: /Oscillator/ }).first().click();
  const apply = page.getByRole('button', { name: 'Apply', exact: true });
  const preview = page.getByRole('banner').getByText('Preview', { exact: true });
  await expect(preview).toBeVisible();
  await apply.click();
  await expect(preview).toBeHidden(); // stored on the (simulated) device
  await page.reload();
  await page.getByRole('button', { name: 'Try without a device' }).click();
  await openTab(page, 'Configuration');
  await expect(page.locator('.react-flow__node').filter({ hasText: /Oscillator/ })).toHaveCount(1);
});

for (const width of [375, 320]) {
  test(`the main screens fit a ${width} px phone: no sideways scrolling, STOP in view, header parts apart`, async ({ page }) => {
    await page.setViewportSize({ width, height: 760 });
    await connectSimulator(page);
    // the battery reading takes its room in the header once the first telemetry is in
    await expect(page.getByRole('main')).toContainText('%');
    for (const name of ['Dashboard', 'Configuration', 'Settings']) {
      await openTab(page, name);
      expect(await page.evaluate(() => document.documentElement.scrollWidth), name).toBeLessThanOrEqual(width);
      await expect(page.getByRole('button', { name: 'STOP', exact: true })).toBeInViewport({ ratio: 1 });
      // Revert and Apply end before the device group starts (they overlapped it at 320 px once)
      const apply = await page.getByRole('banner').getByRole('button', { name: 'Apply' }).boundingBox();
      const device = await page.getByRole('banner').locator('[class*="deviceGroup"]').boundingBox();
      expect(apply && device && apply.x + apply.width <= device.x, name).toBe(true);
    }
  });
}

test('the main screens have no serious accessibility problems, light and dark', async ({ page }) => {
  // rule id and the offending elements only, so a failure reads in one line per problem
  const serious = async (): Promise<string[]> => {
    const found: string[] = [];
    for (const colorScheme of ['light', 'dark'] as const) {
      await page.emulateMedia({ colorScheme, reducedMotion: 'reduce' }); // no colour transitions mid-measurement
      const { violations } = await new AxeBuilder({ page }).analyze();
      for (const v of violations) {
        if (v.impact === 'serious' || v.impact === 'critical') found.push(`${colorScheme} ${v.id}: ${v.nodes.map((n) => n.target.join(' ')).join(', ')}`);
      }
    }
    return found;
  };
  await page.goto('/');
  expect(await serious()).toEqual([]);
  await connectSimulator(page);
  expect(await serious()).toEqual([]);
  await openTab(page, 'Configuration');
  expect(await serious()).toEqual([]);
  await openTab(page, 'Settings');
  expect(await serious()).toEqual([]);
});
