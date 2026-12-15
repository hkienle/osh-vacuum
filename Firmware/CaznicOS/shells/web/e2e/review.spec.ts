/**
 * Checks from the M25 review of the shell, the Dashboard, Settings and the shared components: the header keeps its
 * tabs during a preview and with STOP latched, STOP stays usable while a dialog asks something, the dashboard and the
 * settings read right to a screen reader (both designs, light and dark), and a handful of details that once went
 * wrong (a slider drag, the name dialog, the device name, the Safety cells, Escape on the Device panel).
 */
import { expect, test, type Page } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';

/** Controls, displays, a sensor without a reading and an actuator (so arming asks first); three "Brightness" pins. */
const REVIEW = {
  caznic: 1,
  id: 'review',
  name: 'Workshop vacuum with servo lid and OLED',
  note: 'Review configuration: controls, displays, a sensor and an actuator.',
  nodes: [
    { id: 'trig', type: 'button', params: { button: 'trig' }, ui: { x: 40, y: 60 } },
    { id: 'plus', type: 'button', params: { button: 'plus' }, ui: { x: 40, y: 240 } },
    { id: 'minus', type: 'button', params: { button: 'minus' }, ui: { x: 40, y: 420 } },
    { id: 'speed', type: 'levels', params: { levels: [30, 60, 100] }, ui: { x: 320, y: 300, label: 'Speed' } },
    { id: 'motor', type: 'motor', ui: { x: 620, y: 60 } },
    { id: 'brush', type: 'brush', ui: { x: 620, y: 300 } },
    { id: 'leds', type: 'led_strip', params: { effect: 'bar' }, ui: { x: 620, y: 420 } },
    { id: 'sl', type: 'ctl_slider', ui: { x: 40, y: 700, label: 'Suction' } },
    { id: 'oled', type: 'drv:ssd1306_128x64', ui: { x: 900, y: 60 } },
    { id: 'mx', type: 'is31fl3741', ui: { x: 900, y: 300 } },
    { id: 'sht', type: 'drv:sht40', ui: { x: 900, y: 500 } },
    { id: 'servo', type: 'drv:pca9685_servo', ui: { x: 900, y: 700 } },
  ],
  links: [
    ['plus.click', 'speed.up'],
    ['minus.click', 'speed.down'],
    ['speed.value', 'motor.speed'],
    ['trig.down', 'motor.enable'],
    ['trig.down', 'brush.on'],
    ['speed.value', 'leds.level'],
    ['sl.value', 'servo.servo1'],
  ],
  settings: [
    { node: 'speed', param: 'levels', label: 'Speed levels' },
    { node: 'motor', param: 'max_speed', label: 'Maximum speed' },
    { node: 'leds', param: 'brightness' },
    { node: 'oled', param: 'contrast' },
    { node: 'sl', param: 'value', label: 'Suction' },
    { node: 'mx', param: 'brightness' },
  ],
};

async function start(page: Page, { design = 'classic', mode = 'simple' } = {}): Promise<void> {
  await page.addInitScript(
    ([d, m]) => {
      localStorage.setItem('caznic:ui.design', JSON.stringify(d));
      localStorage.setItem('caznic:ui.mode', JSON.stringify(m));
    },
    [design, mode],
  );
  await page.goto('/');
  await page.getByRole('button', { name: 'Try without a device' }).click();
  await expect(page.getByRole('tab', { name: 'Dashboard', exact: true })).toBeVisible();
}

async function openTab(page: Page, name: string): Promise<void> {
  const tab = page.getByRole('tablist', { name: 'Views' }).getByRole('tab', { name, exact: true });
  await tab.click();
  await expect(tab).toHaveAttribute('aria-selected', 'true');
}

async function openSettings(page: Page, section: string): Promise<void> {
  await openTab(page, 'Settings');
  await page.getByRole('navigation', { name: 'Settings sections' }).getByRole('button', { name: section, exact: true }).click();
}

/** Imports the review configuration: the device previews it (not stored). */
async function importReview(page: Page): Promise<void> {
  await page.getByRole('banner').getByRole('button', { name: /^Configuration:/ }).click();
  const chooser = page.waitForEvent('filechooser');
  await page.getByRole('menuitem', { name: 'Import file…' }).click();
  await (await chooser).setFiles({ name: 'review.json', mimeType: 'application/json', buffer: Buffer.from(JSON.stringify(REVIEW)) });
  await expect(page.getByRole('banner').getByText('Preview', { exact: true })).toBeAttached();
  await expect(page.getByRole('banner').getByRole('button', { name: /^Configuration: Workshop vacuum/ })).toBeVisible();
}

/** Serious and critical axe findings in both designs, light and dark, one line each. */
async function seriousProblems(page: Page): Promise<string[]> {
  const found: string[] = [];
  for (const design of ['classic', 'modern']) {
    await page.evaluate((d) => void (document.documentElement.dataset.design = d), design);
    for (const colorScheme of ['light', 'dark'] as const) {
      await page.emulateMedia({ colorScheme, reducedMotion: 'reduce' });
      const { violations } = await new AxeBuilder({ page }).analyze();
      for (const v of violations) {
        if (v.impact === 'serious' || v.impact === 'critical') found.push(`${design} ${colorScheme} ${v.id}: ${v.nodes.map((n) => n.target.join(' ')).join(', ')}`);
      }
    }
  }
  await page.evaluate(() => void (document.documentElement.dataset.design = 'classic'));
  return found;
}

/** How much of each header tab is visible (in the tab row and the window), 0..1. */
async function tabsShown(page: Page): Promise<Record<string, number>> {
  return page.getByRole('tablist', { name: 'Views' }).evaluate((nav) => {
    const row = nav.getBoundingClientRect();
    const shown: Record<string, number> = {};
    for (const tab of nav.querySelectorAll('[role=tab]')) {
      const r = tab.getBoundingClientRect();
      const visible = Math.max(0, Math.min(r.right, row.right, innerWidth) - Math.max(r.left, row.left, 0));
      shown[tab.textContent?.trim() ?? '?'] = Math.round((visible / r.width) * 100) / 100;
    }
    return shown;
  });
}

for (const design of ['classic', 'modern']) {
  test(`the header keeps all tabs in view with a preview and STOP latched (${design})`, async ({ page }) => {
    await start(page, { design });
    await importReview(page);
    await openTab(page, 'Settings');
    await page.getByRole('button', { name: 'STOP', exact: true }).click();
    await expect(page.getByRole('button', { name: 'STOPPED · RESET' })).toBeVisible();
    for (const width of [1440, 1280, 1279, 1240, 1201, 1100, 1001, 1000, 900, 800, 700, 390, 320]) {
      await page.setViewportSize({ width, height: 800 });
      await expect.poll(() => tabsShown(page), `${width} px`).toEqual({ Dashboard: 1, Configuration: 1, Settings: 1 });
      expect(await page.evaluate(() => document.documentElement.scrollWidth), `${width} px`).toBeLessThanOrEqual(width);
      await expect(page.getByRole('button', { name: 'STOPPED · RESET' })).toBeInViewport({ ratio: 1 });
      // below 1280 px Revert and Apply are icons; they keep their names (and the icon is drawn, not squeezed)
      const apply = page.getByRole('banner').getByRole('button', { name: 'Apply', exact: true });
      await expect(apply).toBeInViewport({ ratio: 1 });
      if (width < 1280) expect((await apply.locator('svg').boundingBox())?.width, `${width} px`).toBeGreaterThanOrEqual(12);
    }
  });
}

test('a preview of a configuration with actuators has no serious accessibility problems', async ({ page }) => {
  await start(page);
  await importReview(page);
  await openTab(page, 'Dashboard');
  // a level without a reading is a picture that says so, never a meter without a value
  await expect(page.getByRole('img', { name: 'Temperature: no reading' })).toBeVisible();
  for (const meter of await page.getByRole('meter').all()) await expect(meter).toHaveAttribute('aria-valuenow', /\d/);
  expect(await seriousProblems(page)).toEqual([]);
  await openTab(page, 'Settings');
  expect(await seriousProblems(page)).toEqual([]);
  await openTab(page, 'Dashboard');
  await page.getByRole('switch', { name: 'Outputs armed' }).click();
  await expect(page.getByRole('dialog', { name: 'Arm the outputs?' })).toBeVisible();
  expect(await seriousProblems(page)).toEqual([]);
});

test('STOP works with the mouse while a dialog asks something, and the dialog keeps the page quiet', async ({ page }) => {
  await start(page);
  await importReview(page);
  await openTab(page, 'Dashboard');
  await page.getByRole('switch', { name: 'Outputs armed' }).click();
  const dialog = page.getByRole('dialog', { name: 'Arm the outputs?' });
  await expect(dialog).toBeVisible();
  // the page behind is out of reach (scrim and inert), STOP is not: the click lands on it, not on the scrim
  expect(await page.getByRole('tablist', { name: 'Views' }).evaluate((tabs) => tabs.closest('[inert]') !== null)).toBe(true);
  await page.getByRole('button', { name: 'STOP', exact: true }).click();
  await expect(page.getByRole('button', { name: 'STOPPED · RESET' })).toBeVisible();
});

test('STOP is reachable from a dialog with the keyboard', async ({ page }) => {
  await start(page);
  await importReview(page);
  await openTab(page, 'Dashboard');
  await page.getByRole('switch', { name: 'Outputs armed' }).click();
  await expect(page.getByRole('dialog', { name: 'Arm the outputs?' })).toBeVisible();
  const onStop = () => page.evaluate(() => document.activeElement?.hasAttribute('data-stop') ?? false);
  for (let i = 0; i < 6 && !(await onStop()); i++) await page.keyboard.press('Shift+Tab');
  expect(await onStop()).toBe(true);
  await page.keyboard.press('Enter');
  await expect(page.getByRole('button', { name: 'STOPPED · RESET' })).toBeVisible();
  // and Tab from STOP goes back into the dialog
  await page.keyboard.press('Tab');
  expect(await page.evaluate(() => Boolean(document.activeElement?.closest('[role=dialog]')))).toBe(true);
});

test('a dialog opened from the Device panel lies over the panel, under STOP', async ({ page }) => {
  await start(page);
  await page.getByRole('banner').getByRole('button', { name: /^Caznic-/ }).click();
  await page.getByRole('button', { name: 'Duplicate' }).first().click();
  await expect(page.getByRole('textbox', { name: 'Name' })).toBeFocused();
  // Polled: on a slow runner the dialog's scrim may still be on its way in when the name field takes the focus.
  await expect
    .poll(() =>
      page.evaluate(() => {
        const drawer = [...document.querySelectorAll('[role=dialog]')].find((d) => d.textContent?.includes('Configurations'));
        const r = drawer!.getBoundingClientRect();
        const corner = document.elementFromPoint(r.right - 8, r.bottom - 8);
        const stop = document.querySelector('[data-stop]')!.getBoundingClientRect();
        return { corner: corner?.hasAttribute('data-scrim') ?? false, stop: document.elementFromPoint(stop.x + stop.width / 2, stop.y + stop.height / 2)?.closest('[data-stop]') !== null };
      }),
    )
    .toEqual({ corner: true, stop: true });
});

test('Escape closes the Device panel after a fault, with reduced motion', async ({ page }) => {
  await page.emulateMedia({ reducedMotion: 'reduce' }); // a 0 ms tooltip animation kept a closed tooltip taking Escape
  await start(page);
  await page.getByRole('banner').getByRole('button', { name: /^Caznic-/ }).click();
  await page.getByRole('tab', { name: 'Simulator' }).click();
  await expect(page.getByRole('banner')).toHaveCount(1); // the panel's header is its own, not a second banner
  await page.getByRole('radiogroup', { name: 'Fault' }).getByRole('radio', { name: 'Over-current' }).click();
  await page.keyboard.press('Escape');
  await expect(page.getByRole('tab', { name: 'Simulator' })).toHaveCount(0);
});

test('the name dialog keeps what is typed the moment it opens', async ({ page }) => {
  await start(page);
  await page.getByRole('banner').getByRole('button', { name: /^Configuration:/ }).click();
  await page.getByRole('menuitem', { name: 'New…' }).click();
  await page.keyboard.type('Garage vacuum');
  await expect(page.getByRole('textbox', { name: 'Name' })).toHaveValue('Garage vacuum');
});

test('a slider drag sends throttled set values, not one per move', async ({ page }) => {
  await page.addInitScript(() => {
    const w = window as unknown as { sentValues: number };
    w.sentValues = 0;
    const post = Worker.prototype.postMessage;
    Worker.prototype.postMessage = function (this: Worker, message: unknown, ...rest: unknown[]) {
      const bytes = (message as { type?: string; bytes?: Uint8Array } | null)?.bytes;
      if (bytes && new TextDecoder().decode(bytes).includes('values.set')) w.sentValues++;
      return post.call(this, message, ...(rest as [StructuredSerializeOptions]));
    } as typeof Worker.prototype.postMessage;
  });
  await start(page);
  await openSettings(page, 'Use');
  const slider = page.getByRole('slider', { name: 'Maximum speed' });
  const box = (await slider.boundingBox())!;
  await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
  await page.mouse.down();
  for (let i = 1; i <= 15; i++) await page.mouse.move(box.x - i * 12, box.y + box.height / 2);
  await page.mouse.up();
  await expect(slider).not.toHaveAttribute('aria-valuenow', '100');
  await page.waitForTimeout(500);
  // While dragging the slider passes values on about 15 times a second (settings.drag), the release sends the last one.
  const sent = await page.evaluate(() => (window as unknown as { sentValues: number }).sentValues);
  expect(sent).toBeGreaterThanOrEqual(1);
  expect(sent).toBeLessThan(15);
});

test('a setting pinned only in the unsaved changes waits for Apply', async ({ page }) => {
  await start(page);
  await openSettings(page, 'Use');
  await page.getByRole('button', { name: 'Edit which settings appear' }).click();
  await page.getByRole('switch', { name: 'Show Slow-down ramp in Settings' }).click();
  await page.getByRole('button', { name: 'Done' }).click();
  await expect(page.getByText('Apply first: this setting is new in the unsaved changes')).toBeVisible();
  await expect(page.getByRole('spinbutton', { name: 'Slow-down ramp' })).toBeDisabled();
  await page.getByRole('banner').getByRole('button', { name: 'Apply', exact: true }).click();
  await expect(page.getByRole('spinbutton', { name: 'Slow-down ramp' })).toBeEnabled();
});

test('Settings names the previewed configuration and where changes are stored', async ({ page }) => {
  await start(page);
  await importReview(page);
  await openSettings(page, 'Use');
  const use = page.getByRole('region', { name: /^Settings of Workshop vacuum/ });
  await expect(use.getByRole('heading', { level: 2 })).toHaveText(/Workshop vacuum with servo lid and OLED · preview/i);
  await expect(use).toContainText('changes are stored for “Default”');
});

test('the dashboard Settings card keeps its modules apart', async ({ page }) => {
  await start(page);
  await importReview(page);
  await openTab(page, 'Dashboard');
  const card = page.getByRole('region', { name: 'Settings', exact: true });
  for (const module of [/LED strip/i, /OLED/i, /matrix/i]) await expect(card.getByRole('group', { name: module }).getByRole('slider')).toHaveCount(1);
});

test('on a 320 px phone the arm switch is in view', async ({ page }) => {
  await page.setViewportSize({ width: 320, height: 700 });
  await start(page);
  await importReview(page);
  await openTab(page, 'Dashboard');
  await expect(page.getByRole('switch', { name: 'Outputs armed' })).toBeInViewport({ ratio: 1 });
  expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(320);
});

test('Safety offers the cells the board takes', async ({ page }) => {
  await start(page, { mode: 'expert' });
  await openSettings(page, 'Safety');
  await page.getByRole('combobox', { name: 'Battery cells' }).click();
  await expect(page.getByRole('option')).toHaveText(['Auto', '3S', '4S', '5S', '6S', '7S']);
});

test('the device name takes what the device takes, and shows everywhere once stored', async ({ page }) => {
  await start(page);
  await openSettings(page, 'Device');
  const field = page.getByRole('textbox', { name: 'Device name' });
  const stored = await field.inputValue();
  await field.fill('Gerät in der Küche');
  await expect(page.getByText('Use at most 24 characters: plain letters (no accents), digits, spaces and punctuation.')).toBeVisible();
  await field.press('Enter');
  await expect(field).toHaveValue(stored);
  await field.fill('Workshop-Vacuum-Left-01');
  await field.press('Enter');
  await expect(page.getByRole('banner').getByRole('button', { name: /Workshop-Vacuum-Left-01/ })).toBeVisible();
  await expect(page.getByRole('region', { name: 'Workshop-Vacuum-Left-01' })).toBeVisible();
  expect(await field.evaluate((input) => input.scrollWidth <= input.clientWidth)).toBe(true); // all 23 characters show
});

test('the web app offers no Follow AI (it has no AI connection)', async ({ page }) => {
  await start(page);
  await openSettings(page, 'App');
  await expect(page.getByRole('region', { name: 'This app' })).toBeVisible();
  await expect(page.getByText('Follow AI')).toHaveCount(0);
});

test('the board picture tells an on-board button from its connector', async ({ page }) => {
  await start(page);
  await expect(page.getByRole('button', { name: /^TRIG button on the board/ })).toBeVisible();
  await expect(page.getByRole('button', { name: /^TRIG button connector \(J50\)/ })).toBeVisible();
});
