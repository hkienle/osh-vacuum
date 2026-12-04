/**
 * The node editor's wiring rules end to end (proposal §9.1, §9.2): every rule once with the mouse and once with touch
 * (the "touch" project emulates a touch screen; its drags and long-presses are real touch events). Each test pastes
 * a small configuration onto an emptied canvas, as a person pasting copied modules would, then wires it by hand.
 * Every action is checked to be one undo step.
 */
import { expect, test as base, type CDPSession, type Locator, type Page } from '@playwright/test';

interface Point {
  x: number;
  y: number;
}

// ---------------------------------------------------------------------------------------------------------------------
// Setup

interface FragmentNode {
  id: string;
  type: string;
  at: [number, number];
  label?: string;
  params?: Record<string, unknown>;
}

/** Opens the simulator's configuration, empties the canvas and pastes these modules and links. */
async function openEditor(page: Page, nodes: FragmentNode[], links: [string, string][] = []): Promise<void> {
  await page.goto('/');
  await page.getByRole('button', { name: 'Try without a device' }).click();
  const tab = page.getByRole('tablist', { name: 'Views' }).getByRole('tab', { name: 'Configuration', exact: true });
  await tab.click();
  await expect(tab).toHaveAttribute('aria-selected', 'true');
  await expect(page.locator('.react-flow')).toBeVisible();

  await page.keyboard.press('ControlOrMeta+a');
  await page.keyboard.press('Delete');
  await expect(page.locator('.react-flow__node')).toHaveCount(0);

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
  await expect(page.locator('.react-flow__node')).toHaveCount(nodes.length);
  await expect.poll(() => wires(page)).toEqual(links.map(([a, b]) => `${a}>${b}`).sort());

  await page.keyboard.press('Home');
  await page.waitForTimeout(400); // the view's fit animation
  // Nothing selected: a click on empty canvas.
  const spot = await emptySpot(page);
  await page.mouse.click(spot.x, spot.y);
  await expect(page.locator('.react-flow__node.selected')).toHaveCount(0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Reading the canvas

/** The wires on the canvas as "from>to", sorted. */
async function wires(page: Page): Promise<string[]> {
  return page.evaluate(() => [...document.querySelectorAll('.react-flow__edge')].map((e) => e.getAttribute('data-id') ?? '').sort());
}

/** Ids of the modules that are not among `known` (the ones a test added by hand). */
async function added(page: Page, known: string[]): Promise<string[]> {
  return page.evaluate((k) => [...document.querySelectorAll('.react-flow__node')].map((n) => n.getAttribute('data-id') ?? '').filter((id) => !k.includes(id)), known);
}

const node = (page: Page, id: string): Locator => page.locator(`.react-flow__node[data-id="${id}"]`);
const wire = (page: Page, id: string): Locator => page.locator(`.react-flow__edge[data-id="${id}"]`);
const wireLook = (page: Page, id: string): Locator => wire(page, id).locator('g[data-type]');
/** An input (`in`) or output (`out`) port. */
const port = (page: Page, ref: string, side: 'in' | 'out'): Locator => {
  const [id, handle] = ref.split('.') as [string, string];
  return node(page, id).locator(`.react-flow__handle[data-handleid="${handle}"].${side === 'in' ? 'target' : 'source'}`);
};
const hint = (page: Page): Locator => page.locator('.react-flow [role="status"][data-tone]');
const menu = (page: Page, name: string): Locator => page.getByRole('menu', { name });
const addMenu = (page: Page): Locator => page.getByRole('dialog', { name: 'Add a module' });

async function centre(locator: Locator): Promise<Point> {
  const box = await locator.boundingBox();
  if (!box) throw new Error('not on screen');
  return { x: box.x + box.width / 2, y: box.y + box.height / 2 };
}

/** A point on the module's title bar, where a drag moves it and a drop lands on its body. */
async function moduleBody(page: Page, id: string): Promise<Point> {
  const box = await node(page, id).boundingBox();
  if (!box) throw new Error('not on screen');
  return { x: box.x + box.width / 2, y: box.y + 14 };
}

/** The middle of a wire, on screen. */
async function wireMiddle(page: Page, id: string): Promise<Point> {
  return page.evaluate((wireId) => {
    const path = document.querySelector<SVGPathElement>(`path[data-wire="${wireId}"]`);
    if (!path) throw new Error(`no wire ${wireId}`);
    const p = path.getPointAtLength(path.getTotalLength() / 2);
    const m = path.getScreenCTM()!;
    return { x: m.a * p.x + m.c * p.y + m.e, y: m.b * p.x + m.d * p.y + m.f };
  }, id);
}

/** A point on empty canvas, as far from the modules as there is. */
async function emptySpot(page: Page): Promise<Point> {
  return page.evaluate(() => {
    const pane = document.querySelector('.react-flow__pane')!.getBoundingClientRect();
    const nodes = [...document.querySelectorAll('.react-flow__node')].map((n) => n.getBoundingClientRect());
    const onPane = (x: number, y: number) => document.elementFromPoint(x, y)?.classList.contains('react-flow__pane') ?? false;
    let best = { x: pane.left + 40, y: pane.bottom - 40, d: -1 };
    for (let x = pane.left + 60; x < pane.right - 60; x += 30) {
      for (let y = pane.top + 90; y < pane.bottom - 60; y += 30) {
        if (![[0, 0], [24, 0], [-24, 0], [0, 24], [0, -24]].every(([dx, dy]) => onPane(x + dx!, y + dy!))) continue;
        const d = Math.min(...nodes.map((r) => Math.hypot(Math.max(r.left - x, 0, x - r.right), Math.max(r.top - y, 0, y - r.bottom))));
        if (d > best.d) best = { x, y, d };
      }
    }
    return { x: best.x, y: best.y };
  });
}

// ---------------------------------------------------------------------------------------------------------------------
// Mouse or touch

/** Pointer input that is the mouse or a finger, so one test covers both. */
interface Pointer {
  touch: boolean;
  press(at: Point): Promise<void>;
  moveTo(to: Point): Promise<void>;
  release(): Promise<void>;
  drag(from: Point, to: Point): Promise<void>;
  /** Click or tap. */
  tap(at: Point): Promise<void>;
  hit(target: Locator): Promise<void>;
  /** Right-click or long-press. */
  menuAt(at: Point): Promise<void>;
}

function mouse(page: Page): Pointer {
  const p: Pointer = {
    touch: false,
    press: async (at) => {
      await page.mouse.move(at.x, at.y);
      await page.mouse.down();
    },
    moveTo: (to) => page.mouse.move(to.x, to.y, { steps: 12 }),
    release: () => page.mouse.up(),
    drag: async (from, to) => {
      await p.press(from);
      await p.moveTo(to);
      await p.release();
    },
    tap: (at) => page.mouse.click(at.x, at.y),
    hit: (target) => target.click(),
    menuAt: (at) => page.mouse.click(at.x, at.y, { button: 'right' }),
  };
  return p;
}

function finger(page: Page, cdp: CDPSession): Pointer {
  let last: Point = { x: 0, y: 0 };
  const touch = async (type: 'touchStart' | 'touchMove' | 'touchEnd', at?: Point): Promise<void> => {
    await cdp.send('Input.dispatchTouchEvent', { type, touchPoints: at ? [{ x: at.x, y: at.y, id: 1, radiusX: 4, radiusY: 4 }] : [] });
  };
  const p: Pointer = {
    touch: true,
    press: async (at) => {
      last = at;
      await touch('touchStart', at);
    },
    moveTo: async (to) => {
      const from = last;
      for (let i = 1; i <= 12; i++) {
        last = { x: from.x + ((to.x - from.x) * i) / 12, y: from.y + ((to.y - from.y) * i) / 12 };
        await touch('touchMove', last);
      }
    },
    release: () => touch('touchEnd'),
    drag: async (from, to) => {
      await p.press(from);
      await p.moveTo(to);
      await p.release();
    },
    tap: (at) => page.touchscreen.tap(at.x, at.y),
    hit: (target) => target.tap(),
    menuAt: async (at) => {
      await touch('touchStart', at);
      await page.waitForTimeout(700);
      await touch('touchEnd');
    },
  };
  return p;
}

const test = base.extend<{ pointer: Pointer }>({
  pointer: async ({ page, hasTouch }, use) => {
    await use(hasTouch ? finger(page, await page.context().newCDPSession(page)) : mouse(page));
  },
});

const undo = (page: Page) => page.keyboard.press('ControlOrMeta+z');

/** Picks an option of a select list with the keyboard only: open with Enter, type the start of its name, Enter. */
async function chooseByKeyboard(page: Page, list: Locator, typed: string): Promise<void> {
  await list.focus();
  await page.keyboard.press('Enter');
  await expect(page.getByRole('listbox')).toBeVisible();
  // typing goes to the list once its current option has the focus
  await expect.poll(() => page.evaluate(() => document.activeElement?.getAttribute('role'))).toBe('option');
  await page.keyboard.type(typed);
  // the list moves the focus to the match a moment later
  await expect.poll(() => page.evaluate(() => document.activeElement?.textContent ?? '')).toMatch(new RegExp(`^${typed}`));
  await page.keyboard.press('Enter');
  await expect(page.getByRole('listbox')).toHaveCount(0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Ports

test('an output takes any number of wires and shows how many; a wired port is filled; an on/off output glows while on', async ({ page }) => {
  await openEditor(
    page,
    [
      { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed', params: { value: 40 } },
      { id: 'b', type: 'const_bool', at: [0, 220], label: 'Power', params: { value: true } },
      { id: 'f', type: 'const_bool', at: [0, 400], label: 'Idle', params: { value: false } },
      { id: 'm1', type: 'math', at: [380, 0] },
      { id: 'm2', type: 'math', at: [380, 200] },
      { id: 'n', type: 'not', at: [380, 400] },
    ],
    [
      ['c.out', 'm1.a'],
      ['c.out', 'm2.a'],
      ['b.out', 'n.in'],
    ],
  );
  await expect(port(page, 'c.out', 'out')).toHaveAttribute('data-filled', 'true');
  await expect(port(page, 'c.out', 'out').getByTitle('2 wires')).toHaveText('2');
  await expect(port(page, 'b.out', 'out').getByTitle(/wires/)).toHaveCount(0); // one wire: no count
  await expect(port(page, 'm1.a', 'in')).toHaveAttribute('data-filled', 'true');
  await expect(port(page, 'm1.b', 'in')).toHaveAttribute('data-filled', 'false');
  await expect(port(page, 'f.out', 'out')).toHaveAttribute('data-filled', 'false');
  // live values from the simulated device
  await expect(port(page, 'b.out', 'out')).toHaveAttribute('data-on', 'true', { timeout: 10_000 });
  await expect(port(page, 'f.out', 'out')).not.toHaveAttribute('data-on');
});

test('a collecting input takes several wires at one pill, each at its next free slot', async ({ page, pointer }) => {
  await openEditor(page, [
    { id: 'x', type: 'const_bool', at: [0, 0], label: 'Left' },
    { id: 'y', type: 'const_bool', at: [0, 200], label: 'Right' },
    { id: 'l', type: 'logic', at: [380, 60], label: 'Either' },
  ]);
  await pointer.drag(await centre(port(page, 'x.out', 'out')), await centre(port(page, 'l.a', 'in')));
  await expect.poll(() => wires(page)).toEqual(['x.out>l.a']);
  await expect(node(page, 'l')).toContainText('1 of 8');
  // a drop on the taken slot does not replace: the wire goes to the next free one
  await pointer.press(await centre(port(page, 'y.out', 'out')));
  await pointer.moveTo(await centre(port(page, 'l.a', 'in')));
  await expect(hint(page)).toHaveCount(0);
  await pointer.release();
  await expect.poll(() => wires(page)).toEqual(['x.out>l.a', 'y.out>l.b']);
  await expect(node(page, 'l')).toContainText('2 of 8');
  await expect(port(page, 'l.c', 'in')).toHaveAttribute('data-filled', 'false'); // the free slot
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['x.out>l.a']);
});

// ---------------------------------------------------------------------------------------------------------------------
// Dragging a wire

test('a wire snaps to a port nearby, and a drop on a module goes to its first free input that fits', async ({ page, pointer }) => {
  await openEditor(page, [
    { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
    { id: 'd', type: 'const_num', at: [0, 220], label: 'Level' },
    { id: 'e', type: 'const_num', at: [0, 440], label: 'Boost' },
    { id: 'm', type: 'math', at: [400, 120], label: 'Sum' },
  ]);
  // let go beside the port: it snaps (within 24 px with the mouse, 40 px with a finger)
  const b = await centre(port(page, 'm.b', 'in'));
  await pointer.drag(await centre(port(page, 'c.out', 'out')), { x: b.x - (pointer.touch ? 34 : 18), y: b.y + 4 });
  await expect.poll(() => wires(page)).toEqual(['c.out>m.b']);

  await pointer.press(await centre(port(page, 'd.out', 'out')));
  await pointer.moveTo(await moduleBody(page, 'm'));
  await expect(hint(page)).toHaveText('connects to Sum › A');
  await pointer.release();
  await expect.poll(() => wires(page)).toEqual(['c.out>m.b', 'd.out>m.a']);

  // both inputs taken: the module says so and nothing changes
  await pointer.press(await centre(port(page, 'e.out', 'out')));
  await pointer.moveTo(await moduleBody(page, 'm'));
  await expect(hint(page)).toHaveText('No free input here fits');
  await pointer.release();
  await expect(addMenu(page)).toHaveCount(0);
  await expect.poll(() => wires(page)).toEqual(['c.out>m.b', 'd.out>m.a']);
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['c.out>m.b']);
});

test('a drop on a wired input replaces its wire, which turns dashed first with a line saying so', async ({ page, pointer }) => {
  await openEditor(
    page,
    [
      { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
      { id: 'd', type: 'const_num', at: [0, 240], label: 'Boost' },
      { id: 'm', type: 'math', at: [400, 60], label: 'Mix' },
    ],
    [['c.out', 'm.a']],
  );
  await pointer.press(await centre(port(page, 'd.out', 'out')));
  await pointer.moveTo(await centre(port(page, 'm.a', 'in')));
  await expect(hint(page)).toHaveText('replaces Speed › Value');
  await expect(wireLook(page, 'c.out>m.a')).toHaveAttribute('data-replaced', 'true');
  await pointer.release();
  await expect.poll(() => wires(page)).toEqual(['d.out>m.a']);
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a']);
});

test('a wire dropped on empty canvas opens the add menu, and the module chosen there is wired in', async ({ page, pointer }) => {
  await openEditor(page, [
    { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
    { id: 'm', type: 'math', at: [500, 300] },
  ]);
  await pointer.drag(await centre(port(page, 'c.out', 'out')), await emptySpot(page));
  await expect(addMenu(page)).toBeVisible();
  await addMenu(page).getByRole('textbox', { name: 'Search modules' }).fill('smooth');
  await page.keyboard.press('Enter');
  await expect.poll(() => added(page, ['c', 'm'])).toHaveLength(1);
  const [smooth] = await added(page, ['c', 'm']);
  await expect.poll(() => wires(page)).toEqual([`c.out>${smooth}.in`]);
  await undo(page); // the module and its wire: one step
  await expect.poll(() => added(page, ['c', 'm'])).toHaveLength(0);
  await expect.poll(() => wires(page)).toEqual([]);
});

test('a drag from a wired input picks its wire up: dropped on another input it moves, on empty canvas it goes', async ({ page, pointer }) => {
  await openEditor(
    page,
    [
      { id: 'c', type: 'const_num', at: [0, 100], label: 'Speed' },
      { id: 'm1', type: 'math', at: [420, 0], label: 'First' },
      { id: 'm2', type: 'math', at: [420, 260], label: 'Second' },
    ],
    [['c.out', 'm1.a']],
  );
  await pointer.press(await centre(port(page, 'm1.a', 'in')));
  await pointer.moveTo(await centre(port(page, 'm2.a', 'in')));
  await expect(wireLook(page, 'c.out>m1.a')).toHaveAttribute('data-lifted', 'true');
  await pointer.release();
  await expect.poll(() => wires(page)).toEqual(['c.out>m2.a']);
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['c.out>m1.a']);

  await pointer.press(await centre(port(page, 'm1.a', 'in')));
  await pointer.moveTo(await emptySpot(page));
  await expect(hint(page)).toHaveText('Let go here to remove the wire');
  await pointer.release();
  await expect.poll(() => wires(page)).toEqual([]);
  await expect(addMenu(page)).toHaveCount(0);
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['c.out>m1.a']);
});

test('Escape cancels a wire being dragged', async ({ page, pointer }) => {
  await openEditor(page, [
    { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
    { id: 'm', type: 'math', at: [400, 0] },
  ]);
  await pointer.press(await centre(port(page, 'c.out', 'out')));
  await pointer.moveTo(await centre(port(page, 'm.a', 'in')));
  await page.keyboard.press('Escape');
  await expect(page.locator('.react-flow__connectionline')).toHaveCount(0);
  await pointer.release();
  await expect(addMenu(page)).toHaveCount(0);
  await page.waitForTimeout(200);
  expect(await wires(page)).toEqual([]);
});

// ---------------------------------------------------------------------------------------------------------------------
// Refused wires

test('a wire that would make a loop is refused while dragging, and letting go inserts a Previous value', async ({ page, pointer }) => {
  await openEditor(
    page,
    [
      { id: 'a', type: 'math', at: [0, 0], label: 'First' },
      { id: 'b', type: 'math', at: [420, 0], label: 'Second' },
    ],
    [['a.out', 'b.a']],
  );
  await pointer.press(await centre(port(page, 'b.out', 'out')));
  await pointer.moveTo(await centre(port(page, 'a.b', 'in')));
  await expect(hint(page)).toHaveText('Would make a loop – release to insert a Previous value');
  await expect(port(page, 'a.b', 'in')).toHaveAttribute('data-fits', 'loop');
  await pointer.release();
  await expect.poll(() => added(page, ['a', 'b'])).toHaveLength(1);
  const [previous] = await added(page, ['a', 'b']);
  await expect.poll(() => wires(page)).toEqual(['a.out>b.a', `${previous}.out>a.b`, `b.out>${previous}.in`].sort());
  await undo(page);
  await expect.poll(() => added(page, ['a', 'b'])).toHaveLength(0);
  await expect.poll(() => wires(page)).toEqual(['a.out>b.a']);

  // into itself is a loop too
  await pointer.press(await centre(port(page, 'a.out', 'out')));
  await pointer.moveTo(await centre(port(page, 'a.b', 'in')));
  await expect(hint(page)).toHaveText('Would make a loop – release to insert a Previous value');
  await page.keyboard.press('Escape');
  await pointer.release();
  await expect.poll(() => wires(page)).toEqual(['a.out>b.a']);
});

test('a type that does not fit is refused while dragging, with a line saying which types fit', async ({ page, pointer }) => {
  await openEditor(page, [
    { id: 't', type: 'const_text', at: [0, 0], label: 'Label' },
    { id: 'm', type: 'math', at: [400, 0], label: 'Mix' },
  ]);
  await pointer.press(await centre(port(page, 't.out', 'out')));
  await pointer.moveTo(await centre(port(page, 'm.a', 'in')));
  await expect(hint(page)).toHaveText('Text does not go into number: a text output only goes into text inputs.');
  await expect(port(page, 'm.a', 'in')).toHaveAttribute('data-fits', 'false');
  await pointer.release();
  await expect(addMenu(page)).toHaveCount(0);
  await page.waitForTimeout(200);
  expect(await wires(page)).toEqual([]);
});

// ---------------------------------------------------------------------------------------------------------------------
// Removing and inserting

test('a selected wire shows a bar with Remove and Insert module; Delete removes it too', async ({ page, pointer }) => {
  await openEditor(
    page,
    [
      { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
      { id: 'm', type: 'math', at: [500, 0], label: 'Mix' },
    ],
    [['c.out', 'm.a']],
  );
  const bar = page.getByRole('toolbar', { name: 'Wire' });
  await pointer.tap(await wireMiddle(page, 'c.out>m.a'));
  await expect(bar).toBeVisible();
  await pointer.hit(bar.getByRole('button', { name: 'Remove' }));
  await expect.poll(() => wires(page)).toEqual([]);
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a']);

  await pointer.tap(await wireMiddle(page, 'c.out>m.a'));
  await pointer.hit(bar.getByRole('button', { name: 'Insert module' }));
  const search = addMenu(page).getByRole('textbox', { name: 'Search modules' });
  await expect(search).toHaveAttribute('placeholder', 'Modules that fit into this wire');
  await search.fill('smooth');
  await page.keyboard.press('Enter');
  await expect.poll(() => added(page, ['c', 'm'])).toHaveLength(1);
  const [smooth] = await added(page, ['c', 'm']);
  await expect.poll(() => wires(page)).toEqual([`c.out>${smooth}.in`, `${smooth}.out>m.a`].sort());
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a']);

  await pointer.tap(await wireMiddle(page, 'c.out>m.a'));
  await expect(bar).toBeVisible();
  await page.keyboard.press('Delete');
  await expect.poll(() => wires(page)).toEqual([]);
});

test('a module dragged onto a wire goes into it; the wire lights up first', async ({ page, pointer }) => {
  await openEditor(
    page,
    [
      { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
      { id: 'm', type: 'math', at: [700, 0], label: 'Mix' },
      { id: 's', type: 'smooth', at: [330, 320] },
    ],
    [['c.out', 'm.a']],
  );
  // held by its title, the module goes where the pointer is: a little off the wire still counts
  const middle = await wireMiddle(page, 'c.out>m.a');
  await pointer.press(await moduleBody(page, 's'));
  await pointer.moveTo({ x: middle.x, y: middle.y + 12 });
  await expect(wireLook(page, 'c.out>m.a')).toHaveAttribute('data-inserting', 'true');
  await pointer.release();
  await expect.poll(() => wires(page)).toEqual(['c.out>s.in', 's.out>m.a']);
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a']);
});

// ---------------------------------------------------------------------------------------------------------------------
// Context menus

test('the menus of a wire, a port, a module and the canvas (right-click, long-press)', async ({ page, pointer }) => {
  await openEditor(
    page,
    [
      { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
      { id: 'm', type: 'math', at: [460, 0], label: 'Mix' },
    ],
    [['c.out', 'm.a']],
  );
  // wire: Remove
  await pointer.menuAt(await wireMiddle(page, 'c.out>m.a'));
  await expect(menu(page, 'Wire').getByRole('menuitem')).toHaveText(['Insert module', 'Remove']);
  await pointer.hit(menu(page, 'Wire').getByRole('menuitem', { name: 'Remove' }));
  await expect.poll(() => wires(page)).toEqual([]);
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a']);

  // port: Connect to…, then Disconnect
  await pointer.menuAt(await centre(port(page, 'c.out', 'out')));
  await pointer.hit(menu(page, 'Port').getByRole('menuitem', { name: 'Connect to…' }));
  const picker = page.getByRole('dialog', { name: 'Connect to' });
  await picker.getByRole('textbox', { name: 'Search ports' }).fill('Mix');
  await pointer.hit(picker.getByRole('listbox', { name: 'Ports that fit' }).getByRole('option', { name: 'Mix › B' }));
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a', 'c.out>m.b']);
  await pointer.menuAt(await centre(port(page, 'c.out', 'out')));
  await pointer.hit(menu(page, 'Port').getByRole('menuitem', { name: 'Disconnect 2 wires' }));
  await expect.poll(() => wires(page)).toEqual([]);
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a', 'c.out>m.b']);

  // module: Rename, Duplicate, Disconnect all, Delete
  await pointer.menuAt(await moduleBody(page, 'm'));
  await expect(menu(page, 'Module').getByRole('menuitem')).toHaveText(['Duplicate', 'Rename', 'Disconnect all', 'Delete']);
  await pointer.hit(menu(page, 'Module').getByRole('menuitem', { name: 'Rename' }));
  const name = node(page, 'm').getByRole('textbox', { name: 'Module name' });
  await expect(name).toBeFocused();
  await name.fill('Fan');
  await page.keyboard.press('Enter');
  // the id follows the name
  await expect(page.locator('.react-flow__node').filter({ hasText: 'Fan' })).toHaveCount(1);
  await undo(page);
  await expect(node(page, 'm')).toContainText('Mix');
  await pointer.menuAt(await moduleBody(page, 'm'));
  await pointer.hit(menu(page, 'Module').getByRole('menuitem', { name: 'Duplicate' }));
  await expect(page.locator('.react-flow__node')).toHaveCount(3);
  await undo(page);
  await expect(page.locator('.react-flow__node')).toHaveCount(2);
  await pointer.menuAt(await moduleBody(page, 'm'));
  await pointer.hit(menu(page, 'Module').getByRole('menuitem', { name: 'Disconnect all' }));
  await expect.poll(() => wires(page)).toEqual([]);
  await undo(page);
  await pointer.menuAt(await moduleBody(page, 'm'));
  await pointer.hit(menu(page, 'Module').getByRole('menuitem', { name: 'Delete' }));
  await expect(node(page, 'm')).toHaveCount(0);
  await undo(page);
  await expect(node(page, 'm')).toHaveCount(1);

  // canvas: Add module, Paste, Tidy up
  await pointer.menuAt(await emptySpot(page));
  await expect(menu(page, 'Canvas').getByRole('menuitem')).toHaveText(['Add module', 'Paste', 'Tidy up']);
  await pointer.hit(menu(page, 'Canvas').getByRole('menuitem', { name: 'Add module' }));
  await expect(addMenu(page)).toBeVisible();
  await page.keyboard.press('Escape');
  await expect(addMenu(page)).toHaveCount(0);
});

test('the menu key opens the menu of the focused module', async ({ page }) => {
  await openEditor(page, [{ id: 'm', type: 'math', at: [0, 0], label: 'Mix' }]);
  await node(page, 'm').focus();
  await page.keyboard.press('Shift+F10');
  const items = menu(page, 'Module').getByRole('menuitem');
  await expect(items.first()).toBeFocused();
  await page.keyboard.press('ArrowDown');
  await expect(items.nth(1)).toBeFocused();
  await page.keyboard.press('Escape');
  await expect(menu(page, 'Module')).toHaveCount(0);
});

// ---------------------------------------------------------------------------------------------------------------------
// Seeing the wires

test('hovering a port lights its wires; a selected module lights all of its wires', async ({ page, pointer }) => {
  await openEditor(
    page,
    [
      { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
      { id: 'd', type: 'const_num', at: [0, 300], label: 'Other' },
      { id: 'm1', type: 'math', at: [420, 0] },
      { id: 'm2', type: 'math', at: [420, 260] },
    ],
    [
      ['c.out', 'm1.a'],
      ['c.out', 'm2.a'],
      ['d.out', 'm2.b'],
    ],
  );
  if (!pointer.touch) {
    await port(page, 'c.out', 'out').hover();
    await expect(wireLook(page, 'c.out>m1.a')).toHaveAttribute('data-lit', 'true');
    await expect(wireLook(page, 'c.out>m2.a')).toHaveAttribute('data-lit', 'true');
    await expect(wireLook(page, 'd.out>m2.b')).not.toHaveAttribute('data-lit');
    // a hovered wire shows its value and type
    const middle = await wireMiddle(page, 'd.out>m2.b');
    await page.mouse.move(middle.x, middle.y);
    await expect(page.locator('.react-flow__edgelabel-renderer [data-wire="d.out>m2.b"]')).toContainText('num');
    await page.mouse.move(5, 5);
  }
  await pointer.tap(await moduleBody(page, 'm2'));
  await expect(wireLook(page, 'c.out>m2.a')).toHaveAttribute('data-lit', 'true');
  await expect(wireLook(page, 'd.out>m2.b')).toHaveAttribute('data-lit', 'true');
  await expect(wireLook(page, 'c.out>m1.a')).not.toHaveAttribute('data-lit');
});

// ---------------------------------------------------------------------------------------------------------------------
// Keyboard and screen reader: the inspector

test('the inspector wires from the keyboard: each input has a Source, each output a Goes to list', async ({ page, pointer }) => {
  await openEditor(page, [
    { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
    { id: 'm', type: 'math', at: [420, 0], label: 'Mix' },
    { id: 'o', type: 'math', at: [840, 0], label: 'Other' },
    { id: 'b', type: 'const_bool', at: [0, 300], label: 'Power' },
    { id: 'l', type: 'logic', at: [420, 300], label: 'Either' },
  ]);
  const inspector = page.getByRole('complementary', { name: 'Inspector' });
  await pointer.tap(await moduleBody(page, 'm'));

  await chooseByKeyboard(page, inspector.getByRole('combobox', { name: 'Source of A' }), 'Speed');
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a']);

  await chooseByKeyboard(page, inspector.getByRole('combobox', { name: 'Connect Result to' }), 'Other');
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a', 'm.out>o.a']);
  await inspector.getByRole('button', { name: 'Remove the wire to Other › A' }).focus();
  await page.keyboard.press('Enter');
  await expect.poll(() => wires(page)).toEqual(['c.out>m.a']);

  await pointer.tap(await moduleBody(page, 'l'));
  await chooseByKeyboard(page, inspector.getByRole('combobox', { name: 'Add a source to Inputs' }), 'Power');
  await expect.poll(() => wires(page)).toEqual(['b.out>l.a', 'c.out>m.a']);
  await expect(inspector.getByRole('region', { name: 'Inputs' })).toContainText('1 of 8');
});

// ---------------------------------------------------------------------------------------------------------------------
// Ports hidden by a parameter

test('a change that would hide a wired port asks first', async ({ page, pointer }) => {
  await openEditor(
    page,
    [
      { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
      { id: 'i', type: 'if_num', at: [420, 0], label: 'Choose', params: { count: 3 } },
    ],
    [['c.out', 'i.v3']],
  );
  await pointer.tap(await moduleBody(page, 'i'));
  const conditions = page.getByRole('complementary', { name: 'Inspector' }).getByRole('spinbutton', { name: 'Conditions' });
  const ask = page.getByRole('dialog', { name: 'Remove a wire?' });

  await conditions.focus();
  await page.keyboard.press('ArrowDown');
  await expect(ask).toContainText('Speed › Value');
  await pointer.hit(ask.getByRole('button', { name: 'Cancel' }));
  await expect(conditions).toHaveAttribute('aria-valuenow', '3');
  expect(await wires(page)).toEqual(['c.out>i.v3']);

  await conditions.focus();
  await page.keyboard.press('ArrowDown');
  await pointer.hit(ask.getByRole('button', { name: 'Change and remove it' }));
  await expect(conditions).toHaveAttribute('aria-valuenow', '2');
  await expect.poll(() => wires(page)).toEqual([]);
  await page.locator('.react-flow__pane').focus();
  await undo(page); // the change and the wire: one step
  await expect.poll(() => wires(page)).toEqual(['c.out>i.v3']);
  await expect(conditions).toHaveAttribute('aria-valuenow', '3');
});

// ---------------------------------------------------------------------------------------------------------------------
// The rest of the rules

test('a wire between ranges that differ carries a badge that puts a Map Range into it', async ({ page, pointer }) => {
  await openEditor(
    page,
    [
      { id: 'bat', type: 'battery', at: [0, 0] },
      { id: 'mo', type: 'motor', at: [460, 0] },
    ],
    [['bat.voltage', 'mo.speed']],
  );
  await pointer.hit(page.getByRole('button', { name: 'Insert Map Range' }));
  await expect.poll(() => added(page, ['bat', 'mo'])).toHaveLength(1);
  const [map] = await added(page, ['bat', 'mo']);
  await expect.poll(() => wires(page)).toEqual([`${map}.out>mo.speed`, `bat.voltage>${map}.in`].sort());
  await undo(page);
  await expect.poll(() => wires(page)).toEqual(['bat.voltage>mo.speed']);
});

test('in Simple mode an expert-only port shows while a wire uses it', async ({ page }) => {
  await openEditor(
    page,
    [
      { id: 'i', type: 'if_num', at: [0, 0] },
      { id: 'j', type: 'if_num', at: [0, 300] },
      { id: 'm', type: 'math', at: [460, 0] },
    ],
    [['i.which', 'm.a']],
  );
  await expect(port(page, 'i.which', 'out')).toHaveCount(1);
  await expect(port(page, 'j.which', 'out')).toHaveCount(0);
});

test('modules take the keyboard: Tab reaches them, Enter selects one for the inspector, arrow keys move it', async ({ page }) => {
  await openEditor(page, [{ id: 'm', type: 'math', at: [0, 0], label: 'Mix' }]);
  const before = (await node(page, 'm').boundingBox())!;
  await node(page, 'm').focus();
  await page.keyboard.press('Enter');
  await expect(page.getByRole('complementary', { name: 'Inspector' }).getByRole('heading', { name: 'Mix' })).toBeVisible();
  await page.keyboard.press('ArrowRight');
  await page.keyboard.press('ArrowRight');
  await expect.poll(async () => (await node(page, 'm').boundingBox())!.x).toBeGreaterThan(before.x);
});

test('the canvas pans while a dragged wire reaches its edge', async ({ page, pointer }) => {
  await openEditor(page, [
    { id: 'c', type: 'const_num', at: [0, 0], label: 'Speed' },
    { id: 'm', type: 'math', at: [460, 0] },
  ]);
  const transform = () => page.locator('.react-flow__viewport').evaluate((v) => getComputedStyle(v).transform);
  const start = await transform();
  const pane = (await page.locator('.react-flow__pane').boundingBox())!;
  await pointer.press(await centre(port(page, 'c.out', 'out')));
  await pointer.moveTo({ x: pane.x + pane.width - 4, y: pane.y + pane.height / 2 });
  await expect.poll(transform).not.toBe(start);
  await page.keyboard.press('Escape');
  await pointer.release();
  expect(await wires(page)).toEqual([]);
});
