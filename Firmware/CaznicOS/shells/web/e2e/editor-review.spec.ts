/**
 * The Configuration tab and the Device panel after the M25 review (U2): new modules land clear of the others, menus
 * stay in the window, titles keep their width beside badges, the inspector says what the module says, Simple mode can
 * fix an address clash and renames without breaking an applied module, the phone editor frames the modules large
 * enough to touch, and the Expert device tools fit a phone. Each test pastes a small configuration onto an emptied
 * canvas, as editor.spec.ts does.
 */
import { fileURLToPath } from 'node:url';
import { expect, test, type Browser, type BrowserContext, type CDPSession, type Locator, type Page } from '@playwright/test';
import AxeBuilder from '@axe-core/playwright';

interface Point {
  x: number;
  y: number;
}

interface FragmentNode {
  id: string;
  type: string;
  at: [number, number];
  label?: string;
  params?: Record<string, unknown>;
}

type Mode = 'simple' | 'expert';

/** Starts in a mode (the app keeps it in localStorage) before the first page load. */
async function useMode(page: Page, mode: Mode): Promise<void> {
  await page.addInitScript((m) => localStorage.setItem('caznic:ui.mode', JSON.stringify(m)), mode);
}

async function connect(page: Page): Promise<void> {
  await page.goto('/');
  await page.getByRole('button', { name: 'Try without a device' }).click();
  await expect(page.getByRole('tab', { name: 'Dashboard', exact: true })).toBeVisible();
}

async function openConfiguration(page: Page): Promise<void> {
  const tab = page.getByRole('tablist', { name: 'Views' }).getByRole('tab', { name: 'Configuration', exact: true });
  await tab.click();
  await expect(tab).toHaveAttribute('aria-selected', 'true');
  await expect(page.locator('.react-flow')).toBeVisible();
}

/** Pastes modules (and links) as a person pasting copied modules would. */
async function paste(page: Page, nodes: FragmentNode[], links: [string, string][] = []): Promise<void> {
  const fragment = {
    caznic_fragment: 1,
    nodes: nodes.map((n) => ({ id: n.id, type: n.type, ...(n.params ? { params: n.params } : {}), ui: { x: n.at[0], y: n.at[1], ...(n.label ? { label: n.label } : {}) } })),
    links,
  };
  await page.evaluate((text) => {
    const data = new DataTransfer();
    data.setData('text/plain', text);
    document.body.dispatchEvent(new ClipboardEvent('paste', { clipboardData: data, bubbles: true, cancelable: true }));
  }, JSON.stringify(fragment));
}

/** Opens the simulator's configuration, empties the canvas, pastes these modules and frames them. */
async function openEditor(page: Page, nodes: FragmentNode[], links: [string, string][] = []): Promise<void> {
  await connect(page);
  await openConfiguration(page);
  await page.keyboard.press('ControlOrMeta+a');
  await page.keyboard.press('Delete');
  await expect(page.locator('.react-flow__node')).toHaveCount(0);
  await paste(page, nodes, links);
  await expect(page.locator('.react-flow__node')).toHaveCount(nodes.length);
  await page.keyboard.press('Home');
  await page.waitForTimeout(400); // the view's fit animation
  await deselect(page);
}

const node = (page: Page, id: string): Locator => page.locator(`.react-flow__node[data-id="${id}"]`);
const port = (page: Page, ref: string, side: 'in' | 'out'): Locator => {
  const [id, handle] = ref.split('.') as [string, string];
  return node(page, id).locator(`.react-flow__handle[data-handleid="${handle}"].${side === 'in' ? 'target' : 'source'}`);
};
const menu = (page: Page, name: string): Locator => page.getByRole('menu', { name });
const inspector = (page: Page): Locator => page.locator('aside[aria-label="Inspector"]');
const problems = (page: Page): Locator => page.locator('footer[aria-label="Problems"]');
const apply = (page: Page): Locator => page.getByRole('button', { name: 'Apply', exact: true });

async function centre(locator: Locator): Promise<Point> {
  const box = await locator.boundingBox();
  if (!box) throw new Error('not on screen');
  return { x: box.x + box.width / 2, y: box.y + box.height / 2 };
}

/** Selects a module with a click on its title bar. */
async function select(page: Page, id: string): Promise<void> {
  const box = await node(page, id).boundingBox();
  if (!box) throw new Error('not on screen');
  await page.mouse.click(box.x + box.width / 2, box.y + 12);
  await expect(node(page, id)).toHaveClass(/selected/);
}

/** A point on empty canvas, low on the left, clear of the toolbars and the overview map. */
async function emptySpot(page: Page): Promise<Point> {
  return page.evaluate(() => {
    const pane = document.querySelector('.react-flow__pane')!.getBoundingClientRect();
    const onPane = (x: number, y: number) => document.elementFromPoint(x, y)?.classList.contains('react-flow__pane') ?? false;
    for (let y = pane.bottom - 70; y > pane.top + 90; y -= 20) for (let x = pane.left + 30; x < pane.right - 220; x += 20) if (onPane(x, y)) return { x, y };
    return { x: pane.left + 30, y: pane.bottom - 70 };
  });
}

/** Nothing selected: a click on empty canvas. */
async function deselect(page: Page): Promise<void> {
  const spot = await emptySpot(page);
  await page.mouse.click(spot.x, spot.y);
  await expect(page.locator('.react-flow__node.selected')).toHaveCount(0);
}

const rightClick = (page: Page, at: Point) => page.mouse.click(at.x, at.y, { button: 'right' });

/** Chooses an option of a select (Radix: a combobox that opens a listbox). */
async function choose(page: Page, scope: Locator, name: string, option: string | RegExp): Promise<void> {
  await scope.getByRole('combobox', { name }).click();
  await page.getByRole('option', { name: option }).click();
  await expect(page.getByRole('listbox')).toHaveCount(0);
}

/** Applies the configuration on the device and waits until it is stored. */
async function applyNow(page: Page): Promise<void> {
  await expect(apply(page)).toBeEnabled();
  await apply(page).click();
  await expect(page.getByRole('banner').getByText('Preview', { exact: true })).toBeHidden();
}

/** Elements inside `scope` that reach past the window's right edge. */
async function pastRightEdge(scope: Locator): Promise<string[]> {
  return scope.evaluate((root) =>
    [...root.querySelectorAll('*')]
      .filter((el) => el.getBoundingClientRect().width > 0 && el.getBoundingClientRect().right > innerWidth + 1)
      .map((el) => `${el.tagName.toLowerCase()} ${el.getAttribute('aria-label') ?? el.textContent?.slice(0, 30) ?? ''}`),
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Placing and menus

test('modules added one after another land clear of each other and of a tall module', async ({ page }) => {
  await useMode(page, 'expert'); // inline fields make modules taller
  await openEditor(page, [{ id: 'mix', type: 'math', at: [0, 0], label: 'Mix' }]);
  const search = page.getByRole('searchbox', { name: 'Search modules' });
  for (let i = 0; i < 3; i++) {
    await search.fill('oscillator');
    await page.getByRole('button', { name: /Oscillator/ }).first().click();
    await expect(page.locator('.react-flow__node')).toHaveCount(2 + i);
  }
  await page.waitForTimeout(300); // measured sizes
  const boxes = await page.locator('.react-flow__node').evaluateAll((nodes) => nodes.map((n) => n.getBoundingClientRect().toJSON() as DOMRect));
  for (const [i, a] of boxes.entries()) {
    for (const b of boxes.slice(i + 1)) {
      const apart = a.right <= b.left || b.right <= a.left || a.bottom <= b.top || b.bottom <= a.top;
      expect(apart, `modules ${JSON.stringify(a)} and ${JSON.stringify(b)} overlap`).toBe(true);
    }
  }
});

test('"Connect to…" opened at a port near the window edge stays inside the window', async ({ page }) => {
  await page.setViewportSize({ width: 900, height: 800 });
  await openEditor(page, [
    { id: 'mix', type: 'math', at: [0, 0], label: 'Mix' },
    { id: 'speed', type: 'const_num', at: [900, 700], label: 'Speed' },
  ]);
  await rightClick(page, await centre(port(page, 'speed.out', 'out')));
  await menu(page, 'Port').getByRole('menuitem', { name: 'Connect to…' }).click();
  const picker = page.getByRole('dialog', { name: 'Connect to' });
  await expect(picker).toBeVisible();
  const box = (await picker.boundingBox())!;
  expect(box.x).toBeGreaterThanOrEqual(0);
  expect(box.y).toBeGreaterThanOrEqual(0);
  expect(box.x + box.width).toBeLessThanOrEqual(900);
  expect(box.y + box.height).toBeLessThanOrEqual(800);
  // the list of ports is a named listbox that takes the focus and the arrow keys
  const list = picker.getByRole('listbox', { name: 'Ports that fit' });
  await expect(list).toHaveAttribute('tabindex', '0');
  await page.keyboard.press('ArrowDown');
  await expect(picker.getByRole('textbox', { name: 'Search ports' })).toHaveAttribute('aria-activedescendant', /connect-picker-results-\d+/);
});

test('the add menu and the port picker pass the accessibility rules for lists', async ({ page }) => {
  await openEditor(page, [
    { id: 'speed', type: 'const_num', at: [0, 0], label: 'Speed' },
    { id: 'mix', type: 'math', at: [400, 0], label: 'Mix' },
  ]);
  const rules = ['aria-input-field-name', 'scrollable-region-focusable', 'aria-required-children', 'aria-required-parent', 'aria-valid-attr-value', 'nested-interactive'];
  await rightClick(page, await emptySpot(page));
  await menu(page, 'Canvas').getByRole('menuitem', { name: 'Add module' }).click();
  await expect(page.getByRole('dialog', { name: 'Add a module' }).getByRole('listbox', { name: 'Modules' })).toBeVisible();
  const add = await new AxeBuilder({ page }).include('[role="dialog"][aria-label="Add a module"]').withRules(rules).analyze();
  expect(add.violations.map((v) => v.id)).toEqual([]);
  await page.keyboard.press('Escape');

  await rightClick(page, await centre(port(page, 'speed.out', 'out')));
  await menu(page, 'Port').getByRole('menuitem', { name: 'Connect to…' }).click();
  await expect(page.getByRole('listbox', { name: 'Ports that fit' })).toBeVisible();
  const picker = await new AxeBuilder({ page }).include('[role="dialog"][aria-label="Connect to"]').withRules(rules).analyze();
  expect(picker.violations.map((v) => v.id)).toEqual([]);
});

// ---------------------------------------------------------------------------------------------------------------------
// Modules and the inspector

test('a module whose device does not answer: full title, the same state word in the inspector, "--" for on/off outputs', async ({ page }) => {
  await useMode(page, 'expert'); // the id beside the title, too
  await openEditor(page, [{ id: 'pads', type: 'drv:mpr121', at: [0, 0], label: 'Touch pads by the handle' }]);
  const badge = node(page, 'pads').getByText('not found', { exact: true });
  await expect(badge).toBeVisible({ timeout: 10_000 });
  // the title keeps its width: the badges move to a line of their own instead of cutting it
  const title = node(page, 'pads').getByTitle('Double-click to rename');
  const fit = await title.evaluate((el) => ({ width: el.clientWidth, cut: el.scrollWidth > el.clientWidth + 1 }));
  expect(fit.cut).toBe(false);
  expect(fit.width).toBeGreaterThanOrEqual(100);

  await select(page, 'pads');
  await expect(inspector(page).getByText('not found', { exact: true })).toBeVisible();
  await expect(inspector(page).getByText('missing', { exact: true })).toHaveCount(0);
  const pad = inspector(page).getByRole('region', { name: 'Outputs' }).getByRole('listitem').filter({ hasText: 'Pad 0' }).first();
  await expect(pad.locator('.value')).toHaveText('--');
  // Expert facts in words: the I2C address in hex
  await expect(inspector(page)).toContainText('I2C 0x5A');
});

test('Simple mode: an address clash names the modules by title and offers the address to change; Apply works after', async ({ page }) => {
  await useMode(page, 'simple');
  await openEditor(page, [
    { id: 'left', type: 'drv:mpr121', at: [0, 0], label: 'Left pads', params: { addr: '0x5A' } },
    { id: 'right', type: 'drv:mpr121', at: [400, 0], label: 'Right pads', params: { addr: '0x5A' } },
  ]);
  const bar = problems(page);
  await expect(bar.getByText(/already used/)).toBeVisible();
  await expect(bar).toContainText('Right pads');
  await expect(bar.getByText('right', { exact: true })).toHaveCount(0); // no ids in Simple mode

  await select(page, 'right');
  await choose(page, inspector(page), 'I2C address', 'Address 0x5B');
  await expect(bar.getByText(/already used/)).toHaveCount(0);
  await expect(inspector(page).getByRole('combobox', { name: 'I2C address' })).toHaveCount(0); // no clash, no address
  await applyNow(page);
});

test('Simple mode: renaming an applied module keeps its id; a module added since takes the new name as id', async ({ page }) => {
  await useMode(page, 'simple');
  await openEditor(page, [{ id: 'speed', type: 'const_num', at: [0, 0], label: 'Speed' }]);
  await applyNow(page);

  await select(page, 'speed');
  const name = inspector(page).getByRole('textbox', { name: 'Module name' });
  await name.fill('Fan power');
  await name.press('Enter');
  await expect(node(page, 'speed')).toContainText('Fan power');
  await expect(node(page, 'fan_power')).toHaveCount(0);

  await deselect(page);
  await paste(page, [{ id: 'level', type: 'const_num', at: [0, 300], label: 'Level' }]);
  await expect(node(page, 'level')).toHaveCount(1);
  await page.keyboard.press('Home');
  await page.waitForTimeout(400);
  await select(page, 'level');
  await name.fill('Brush level');
  await name.press('Enter');
  await expect(node(page, 'brush_level')).toContainText('Brush level');
  await expect(node(page, 'level')).toHaveCount(0);
});

test('the device menu keeps showing its display choice with one display left', async ({ page }) => {
  await useMode(page, 'simple');
  await openEditor(page, [
    { id: 'top', type: 'drv:ssd1306_128x64', at: [0, 0], label: 'Top screen', params: { addr: '0x3C' } },
    { id: 'side', type: 'drv:ssd1306_128x64', at: [400, 0], label: 'Side screen', params: { addr: '0x3D' } },
  ]);
  const deviceMenu = inspector(page).getByRole('region', { name: 'Device menu' });
  await choose(page, deviceMenu, 'Menu display', 'Side screen');
  await select(page, 'top');
  await page.keyboard.press('Delete');
  await expect(node(page, 'top')).toHaveCount(0);
  await deselect(page);
  await expect(deviceMenu.getByRole('combobox', { name: 'Menu display' })).toHaveText(/Side screen/);
});

// The OLED brightness stays the controller's raw 0–255 (stored configurations keep their values), so it has no unit.
test('servo angles carry their unit, display brightness its raw range', async ({ page }) => {
  await useMode(page, 'simple');
  await openEditor(page, [
    { id: 'servos', type: 'drv:pca9685_servo', at: [0, 0], label: 'Servos' },
    { id: 'screen', type: 'drv:ssd1306_128x64', at: [400, 0], label: 'Screen' },
  ]);
  await expect(node(page, 'servos')).toContainText('90°');
  await select(page, 'screen');
  const brightness = inspector(page).getByRole('region', { name: 'Parameters' });
  await expect(brightness).toContainText('Brightness');
  await expect(brightness.getByRole('spinbutton', { name: 'Brightness' })).toHaveAttribute('aria-valuenow', '207');
});

// ---------------------------------------------------------------------------------------------------------------------
// Phone

async function phone(browser: Browser, mode: Mode): Promise<{ context: BrowserContext; page: Page; cdp: CDPSession }> {
  const context = await browser.newContext({ viewport: { width: 390, height: 844 }, hasTouch: true, isMobile: true, deviceScaleFactor: 1, baseURL: 'http://localhost:5181' });
  const page = await context.newPage();
  await useMode(page, mode);
  return { context, page, cdp: await context.newCDPSession(page) };
}

const touchAt = (cdp: CDPSession, type: 'touchStart' | 'touchMove' | 'touchEnd', at?: Point) =>
  cdp.send('Input.dispatchTouchEvent', { type, touchPoints: at ? [{ x: at.x, y: at.y, id: 1, radiusX: 4, radiusY: 4 }] : [] });

/** Ports a finger can reach: on screen, below the toolbars, and the port itself under its centre. */
async function touchablePorts(page: Page, side: 'source' | 'target'): Promise<(Point & { id: string })[]> {
  return page.evaluate((cls) => {
    const pane = document.querySelector('.react-flow')!.getBoundingClientRect();
    return [...document.querySelectorAll<HTMLElement>(`.react-flow__handle.${cls}`)]
      .map((h) => {
        const r = h.getBoundingClientRect();
        const x = r.left + r.width / 2;
        const y = r.top + r.height / 2;
        return { id: `${h.dataset.nodeid}.${h.dataset.handleid}`, x, y, own: document.elementFromPoint(x, y) === h };
      })
      .filter((h) => h.own && h.y > pane.top + 80 && h.y < Math.min(pane.bottom, innerHeight) - 40 && h.x > 24 && h.x < innerWidth - 24);
  }, side);
}

test('on a phone the editor frames the modules large enough to touch, without the overview map', async ({ browser }) => {
  const { context, page, cdp } = await phone(browser, 'expert');
  await connect(page);
  await openConfiguration(page);
  await expect(page.locator('.react-flow__node').first()).toBeVisible();
  await page.waitForTimeout(500);
  const zoom = await page.locator('.react-flow__viewport').evaluate((el) => new DOMMatrixReadOnly(getComputedStyle(el).transform).a);
  expect(zoom).toBeGreaterThanOrEqual(0.6 - 0.01);
  await expect(page.locator('.react-flow__minimap')).toHaveCount(0);

  // a long press on a port opens its menu
  const [target] = await touchablePorts(page, 'source');
  expect(target, 'a port on screen').toBeDefined();
  await touchAt(cdp, 'touchStart', target);
  await page.waitForTimeout(700);
  await touchAt(cdp, 'touchEnd');
  await expect(menu(page, 'Port')).toBeVisible();
  await page.keyboard.press('Escape');
  await expect(menu(page, 'Port')).toHaveCount(0);

  // a wire dragged over a module: the hint sits across the top instead of squeezed beside the finger
  await page.keyboard.press('ControlOrMeta+a');
  await page.keyboard.press('Delete');
  await paste(page, [
    { id: 'speed', type: 'const_num', at: [0, 0], label: 'Speed' },
    { id: 'mix', type: 'math', at: [0, 260], label: 'Mix' },
  ]);
  await expect(page.locator('.react-flow__node')).toHaveCount(2);
  await page.keyboard.press('Home');
  await page.waitForTimeout(400);
  const from = await centre(port(page, 'speed.out', 'out'));
  const over = await centre(node(page, 'mix'));
  await touchAt(cdp, 'touchStart', from);
  for (let i = 1; i <= 12; i++) await touchAt(cdp, 'touchMove', { x: from.x + ((over.x - from.x) * i) / 12, y: from.y + ((over.y - from.y) * i) / 12 });
  const hint = page.locator('.react-flow [role="status"][data-tone]');
  await expect(hint).toContainText('connects to Mix');
  await expect(hint).toHaveAttribute('data-pinned', 'true');
  expect((await hint.boundingBox())!.width).toBeGreaterThanOrEqual(300);
  await touchAt(cdp, 'touchEnd');
  await expect.poll(() => page.locator('.react-flow__edge').count()).toBe(1);
  await context.close();
});

test('on a phone the Expert bus tools and a failed driver test fit the window', async ({ browser }) => {
  const { context, page } = await phone(browser, 'expert');
  await connect(page);
  await page.getByRole('banner').getByRole('button', { name: /^Caznic-/ }).click();
  await page.getByRole('tab', { name: 'Bus' }).click();
  // the innermost section: the Device panel's own content is a section too (display: contents)
  const transfer = page.locator('section', { has: page.getByRole('heading', { name: 'Raw transfer' }) }).last();
  await expect(transfer.getByRole('button', { name: 'Send' })).toBeVisible();
  expect(await pastRightEdge(transfer)).toEqual([]);

  // a driver file tested where no part answers: the error in words, wrapped, the raw error behind Details
  await page.getByRole('tab', { name: 'Drivers' }).click();
  const chooser = page.waitForEvent('filechooser');
  await page.getByRole('button', { name: 'Load driver or package' }).click();
  await (await chooser).setFiles(fileURLToPath(new URL('../../../drivers/mpr121.json', import.meta.url)));
  const draft = page.getByRole('region', { name: 'Driver file' });
  await expect(draft.getByText("Format and the file's own test vectors. Needs no hardware.")).toBeVisible();
  await draft.getByRole('button', { name: 'Test on device' }).click();
  await expect(draft.getByText('init failed')).toBeVisible({ timeout: 15_000 });
  await expect(draft.getByText(/\(nack\)|nack/).first()).toBeVisible();
  await expect(draft.getByText('Details', { exact: true })).toBeVisible();
  expect(await pastRightEdge(draft)).toEqual([]);
  await context.close();
});
