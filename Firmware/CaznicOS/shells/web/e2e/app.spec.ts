/**
 * The web app end to end against the simulated device (the real firmware core in WebAssembly, in a Web Worker):
 * connecting, the dashboard's virtual trigger running the motor, a Qwiic module from "On the bus", a configuration
 * and unsaved edits surviving a reload, the appearance choice, the phone layout, and an accessibility check of the
 * main screens in both designs.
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

test('unsaved edits survive a reload and wait in the editor until Send', async ({ page }) => {
  await connectSimulator(page);
  await openTab(page, 'Configuration');
  await page.getByRole('searchbox', { name: 'Search modules' }).fill('oscillator');
  await page.getByRole('button', { name: /Oscillator/ }).first().click();
  await expect(page.getByRole('banner').getByText('Preview', { exact: true })).toBeVisible(); // not applied
  await page.reload();
  await page.getByRole('button', { name: 'Try without a device' }).click();
  // back on the tab the person was on, with the edit and a note that it is not on the device yet
  await expect(page.getByRole('tablist', { name: 'Views' }).getByRole('tab', { name: 'Configuration' })).toHaveAttribute('aria-selected', 'true');
  await expect(page.locator('.react-flow__node').filter({ hasText: /Oscillator/ })).toHaveCount(1);
  const problems = page.getByLabel('Problems', { exact: true });
  await expect(problems).toContainText('Not on the device yet');
  await problems.getByRole('button', { name: 'Send' }).click();
  await expect(page.getByRole('banner').getByText('Preview', { exact: true })).toBeVisible();
  await expect(problems).not.toContainText('Not on the device yet');
});

test('the design and theme chosen stay after a reload', async ({ page }) => {
  await connectSimulator(page);
  await page.getByRole('button', { name: 'Appearance' }).click();
  await page.getByRole('radiogroup', { name: 'Design' }).getByRole('radio', { name: 'Modern' }).click();
  await page.getByRole('radiogroup', { name: 'Theme' }).getByRole('radio', { name: 'Dark' }).click();
  const html = page.locator('html');
  await expect(html).toHaveAttribute('data-design', 'modern');
  await expect(html).toHaveAttribute('data-theme', 'dark');
  await page.reload();
  await expect(html).toHaveAttribute('data-design', 'modern'); // already on the Connect screen
  await expect(html).toHaveAttribute('data-theme', 'dark');
});

/** Pairs of words in `scope` whose text boxes run into each other (a text node's box, so a number and its unit count). */
async function crowdedText(page: Page, scope: string): Promise<string[]> {
  return page.locator(scope).evaluate((root) => {
    const boxes: { text: string; rect: DOMRect }[] = [];
    const walker = document.createTreeWalker(root, NodeFilter.SHOW_TEXT);
    for (let node = walker.nextNode(); node; node = walker.nextNode()) {
      const text = node.textContent?.trim();
      if (!text) continue;
      const range = document.createRange();
      range.selectNodeContents(node);
      const rect = range.getBoundingClientRect();
      if (rect.width > 0) boxes.push({ text, rect });
    }
    const hits: string[] = [];
    boxes.forEach((a, i) =>
      boxes.slice(i + 1).forEach((b) => {
        const apart = a.rect.right <= b.rect.left + 1 || b.rect.right <= a.rect.left + 1 || a.rect.bottom <= b.rect.top + 1 || b.rect.bottom <= a.rect.top + 1;
        if (!apart) hits.push(`${a.text} × ${b.text}`);
      }),
    );
    return hits;
  });
}

for (const [width, design] of [[375, 'classic'], [320, 'classic'], [375, 'modern'], [320, 'modern']] as const) {
  test(`the main screens fit a ${width} px phone in the ${design} design: no sideways scrolling, STOP in view, nothing crowded`, async ({ page }) => {
    await page.setViewportSize({ width, height: 760 });
    await page.addInitScript((d) => localStorage.setItem('caznic:ui.design', JSON.stringify(d)), design);
    await connectSimulator(page);
    // the battery reading takes its room in the header once the first telemetry is in
    await expect(page.getByRole('main')).toContainText('%');
    // volts and percent ran into each other at 320 px once, and so did LED and Brush in the controls bar
    expect(await crowdedText(page, '[aria-label="Live values"]')).toEqual([]);
    expect(await crowdedText(page, '[aria-label="Hardware controls"]')).toEqual([]);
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

test('the main screens have no serious accessibility problems, in both designs, light and dark', async ({ page }) => {
  // rule id and the offending elements only, so a failure reads in one line per problem
  const serious = async (): Promise<string[]> => {
    const found: string[] = [];
    for (const design of ['classic', 'modern']) {
      // the token set only (what the Appearance choice switches), without touching the stored choice
      await page.evaluate((d) => void (document.documentElement.dataset.design = d), design);
      for (const colorScheme of ['light', 'dark'] as const) {
        await page.emulateMedia({ colorScheme, reducedMotion: 'reduce' }); // no colour transitions mid-measurement
        const { violations } = await new AxeBuilder({ page }).analyze();
        for (const v of violations) {
          if (v.impact === 'serious' || v.impact === 'critical') found.push(`${design} ${colorScheme} ${v.id}: ${v.nodes.map((n) => n.target.join(' ')).join(', ')}`);
        }
      }
    }
    await page.evaluate(() => void (document.documentElement.dataset.design = 'classic'));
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
