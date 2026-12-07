/**
 * Client-side validation of a configuration (PLAN §4.6), the fast mirror of the device's rules.
 *
 * It runs after every edit so the editor can mark problems instantly. The device validates again on `graph.load` and
 * is authoritative; rule ids are shared so both lists read the same. Rules the app cannot check without the firmware
 * core (expression compilation) are left to the device.
 */
import type { ConfigDoc, ConfigNode, ParamDesc, ParamValue, Problem } from '../protocol/messages';
import { CatalogIndex, formatAddr, moduleCurrentMa, parseAddr } from './catalog';
import { CONFIG_FORMAT, NODE_ID_PATTERN, RESERVED_NODE_ID, nodeOf, sameValue } from './graph';
import { parsePortRef, typesCompatible, type PortRef } from './ports';
import { breaksLoops } from './wiring';

/** The firmware's limits (include/caznic/limits.h) when the device has not reported its own (`hello.limits`). */
export const LIMITS = { nodes: 64, links: 160, driverNodes: 8, ledPixels: 256, docBytes: 32 * 1024, codeNodes: 6, codePackages: 4 };
type Limits = typeof LIMITS;

/** The limits a device reports in `hello.limits`, over the defaults. */
function limitsOf(device: Record<string, number> | undefined): Limits {
  const pick = (key: string, fallback: number) => (typeof device?.[key] === 'number' ? device[key] : fallback);
  return {
    nodes: pick('nodes', LIMITS.nodes),
    links: pick('links', LIMITS.links),
    driverNodes: pick('driver_nodes', LIMITS.driverNodes),
    ledPixels: pick('pixels', LIMITS.ledPixels),
    docBytes: pick('config_bytes', LIMITS.docBytes),
    codeNodes: pick('code_nodes', LIMITS.codeNodes),
    codePackages: pick('code_packages', LIMITS.codePackages),
  };
}
const INA237_ADDR = 0x45;
const RAIL_3V3_BUDGET_MA = 250;

/** A problem as the checks report it; severity defaults to "error". */
interface Found {
  rule: string;
  msg: string;
  severity?: Problem['severity'];
  node?: string;
  port?: string;
  param?: string;
}
type Push = (p: Found) => void;

/**
 * Validates a configuration against the catalog and the device's limits (`hello.limits`; the firmware's defaults
 * without). Errors block the preview; warnings do not.
 */
export function validateConfig(doc: ConfigDoc, catalog: CatalogIndex, deviceLimits?: Record<string, number>): Problem[] {
  const problems: Problem[] = [];
  const push: Push = (p) => problems.push({ ...p, severity: p.severity ?? 'error' });
  const limits = limitsOf(deviceLimits);
  checkFormat(doc, limits, push);
  checkLimits(doc, catalog, limits, push);
  checkCode(doc, catalog, limits, push);
  checkNodes(doc, catalog, push);
  checkLinks(doc, catalog, push);
  checkCycles(doc, catalog, push);
  checkResources(doc, catalog, limits, push);
  checkSettings(doc, catalog, push);
  addWarnings(doc, catalog, push);
  return problems;
}

/**
 * The app's problems and the device's, each once. The app checks what the device checks, in words for people (module
 * titles, not ids): a device problem the app found too (same rule, node, port and parameter) is left out, so the same
 * warning does not show twice in two wordings.
 */
export function mergeProblems(local: readonly Problem[], device: readonly Problem[]): Problem[] {
  const where = (p: Problem) => `${p.rule}|${p.node ?? ''}|${p.port ?? ''}|${p.param ?? ''}`;
  const known = new Set(local.map(where));
  const seen = new Set<string>();
  return [...local, ...device.filter((p) => !known.has(where(p)))].filter((p) => {
    const key = `${where(p)}|${p.msg}`;
    if (seen.has(key)) return false;
    seen.add(key);
    return true;
  });
}

export function hasErrors(problems: readonly Problem[]): boolean {
  return problems.some((p) => p.severity === 'error');
}

// ---------------------------------------------------------------------------------------------------------------------

/** A module's title for people, or its id when the document has no such module. */
function titleOf(doc: ConfigDoc, catalog: CatalogIndex, id: string): string {
  const node = doc.nodes.find((n) => n.id === id);
  return node ? catalog.title(node) : id;
}

/** "Speed › Value" for a port reference. */
function portTitle(doc: ConfigDoc, catalog: CatalogIndex, ref: PortRef, port: { name: string } | undefined): string {
  return `${titleOf(doc, catalog, ref.node)} › ${port?.name ?? ref.port}`;
}

function checkFormat(doc: ConfigDoc, limits: Limits, push: Push): void {
  if (doc.caznic !== CONFIG_FORMAT) push({ rule: 'format', msg: `Unsupported format version ${doc.caznic}` });
  const size = new TextEncoder().encode(JSON.stringify(doc)).length;
  if (size > limits.docBytes) push({ rule: 'format', msg: `Configuration is ${size} bytes (limit ${limits.docBytes})` });
  const seen = new Set<string>();
  for (const node of doc.nodes) {
    if (!NODE_ID_PATTERN.test(node.id)) push({ rule: 'format', node: node.id, msg: `Invalid id "${node.id}"` });
    if (node.id === RESERVED_NODE_ID) push({ rule: 'format', msg: 'The id "system" is reserved for the board itself' });
    if (seen.has(node.id)) push({ rule: 'format', node: node.id, msg: `Duplicate id "${node.id}"` });
    seen.add(node.id);
  }
}

function checkLimits(doc: ConfigDoc, catalog: CatalogIndex, limits: Limits, push: Push): void {
  if (doc.nodes.length > limits.nodes) push({ rule: 'limits', msg: `More than ${limits.nodes} modules` });
  if (doc.links.length > limits.links) push({ rule: 'limits', msg: `More than ${limits.links} wires` });
  const drivers = doc.nodes.filter((n) => catalog.get(n.type)?.source === 'driver').length;
  if (drivers > limits.driverNodes) push({ rule: 'limits', msg: `More than ${limits.driverNodes} devices on Qwiic and J40` });
}

/**
 * Custom blocks (graph/validate.c checkCode, M23 contract §2.8): at most `code_nodes` of at most `code_packages`
 * different packages, and a package that runs natively once (its globals are its one instance).
 */
function checkCode(doc: ConfigDoc, catalog: CatalogIndex, limits: Limits, push: Push): void {
  const packages: string[] = [];
  const told = new Set<string>();
  let count = 0;
  for (const node of doc.nodes) {
    const descriptor = catalog.get(node.type);
    const code = descriptor?.driver?.code;
    if (!descriptor || !code) continue;
    count++;
    if (!packages.includes(node.type)) packages.push(node.type);
    else if (code.backend === 'native' && !told.has(node.type)) {
      told.add(node.type);
      push({ rule: 'limits', node: node.id, msg: `${descriptor.name} runs natively and can be used once` });
    }
  }
  if (count > limits.codeNodes) push({ rule: 'limits', msg: `More than ${limits.codeNodes} custom blocks (${count})` });
  if (packages.length > limits.codePackages) {
    push({ rule: 'limits', msg: `More than ${limits.codePackages} different custom blocks (${packages.length})` });
  }
}

function checkNodes(doc: ConfigDoc, catalog: CatalogIndex, push: Push): void {
  for (const node of doc.nodes) {
    const descriptor = catalog.get(node.type);
    if (!descriptor) {
      push({ rule: 'unknown_type', node: node.id, msg: `Unknown module type "${node.type}"` });
      continue;
    }
    for (const [key, value] of Object.entries(node.params ?? {})) {
      const param = descriptor.params.find((p) => p.id === key);
      if (!param) push({ rule: 'param', node: node.id, param: key, msg: `Unknown parameter "${key}"` });
      else {
        const issue = paramIssue(param, value);
        if (issue) push({ rule: 'param', node: node.id, param: key, msg: `${param.name}: ${issue}` });
      }
    }
  }
}

/** Why a parameter value is not acceptable, or null when it is. */
export function paramIssue(param: ParamDesc, value: ParamValue): string | null {
  switch (param.type) {
    case 'num':
      if (typeof value !== 'number' || !Number.isFinite(value)) return 'must be a number';
      if (param.min !== undefined && value < param.min) return `must be ≥ ${param.min}`;
      if (param.max !== undefined && value > param.max) return `must be ≤ ${param.max}`;
      return null;
    case 'bool':
      return typeof value === 'boolean' ? null : 'must be on or off';
    case 'enum':
      return param.options?.some((o) => o.v === value) ? null : 'unknown option';
    case 'color':
      return typeof value === 'string' && /^#[0-9a-fA-F]{6}$/.test(value) ? null : 'must be a colour like #FF5A00';
    case 'text':
    case 'expr':
      if (typeof value !== 'string') return 'must be text';
      return value.length > (param.max_len ?? (param.type === 'text' ? 32 : 96)) ? 'too long' : null;
    case 'num_list':
      if (!Array.isArray(value) || value.length < 1 || value.length > 8) return 'must have 1 to 8 numbers';
      return value.every((v) => Number.isFinite(v)) ? null : 'must contain numbers only';
    case 'addr':
      return Number.isNaN(parseAddr(value)) ? 'must be an I2C address' : null;
  }
}

function checkLinks(doc: ConfigDoc, catalog: CatalogIndex, push: Push): void {
  const fanIn = new Map<string, number>();
  for (const [fromText, toText] of doc.links) {
    const from = parsePortRef(fromText);
    const to = parsePortRef(toText);
    if (!from || !to) {
      push({ rule: 'port', msg: `Malformed wire ${fromText} → ${toText}` });
      continue;
    }
    const fromNode = doc.nodes.find((n) => n.id === from.node);
    const toNode = doc.nodes.find((n) => n.id === to.node);
    const out = fromNode && catalog.output(fromNode.type, from.port);
    const inp = toNode && catalog.input(toNode.type, to.port);
    if (!out) push({ rule: 'port', node: from.node, port: from.port, msg: `No output "${fromText}"` });
    if (!inp) push({ rule: 'port', node: to.node, port: to.port, msg: `No input "${toText}"` });
    if (out && inp && !typesCompatible(out.type, inp.type)) {
      push({
        rule: 'type',
        node: to.node,
        port: to.port,
        msg: `${portTitle(doc, catalog, from, out)} (${out.type}) cannot feed ${portTitle(doc, catalog, to, inp)} (${inp.type})`,
      });
    }
    fanIn.set(toText, (fanIn.get(toText) ?? 0) + 1);
  }
  for (const [toText, count] of fanIn) {
    const to = parsePortRef(toText);
    if (count <= 1 || !to) continue;
    const node = doc.nodes.find((n) => n.id === to.node);
    const name = portTitle(doc, catalog, to, node && catalog.input(node.type, to.port));
    push({ rule: 'fan_in', node: nodeOf(toText), port: to.port, msg: `${name} has ${count} wires (only one allowed)` });
  }
}

/** A cycle is allowed only through a unit delay (Previous value, Remember: `breaks_loops`). */
function checkCycles(doc: ConfigDoc, catalog: CatalogIndex, push: Push): void {
  const delay = new Set(doc.nodes.filter((n) => breaksLoops(catalog, n.type)).map((n) => n.id));
  const edges = new Map<string, string[]>();
  for (const [from, to] of doc.links) {
    const a = nodeOf(from);
    if (delay.has(a)) continue; // a previous node starts a new tick: it breaks the cycle
    (edges.get(a) ?? edges.set(a, []).get(a)!).push(nodeOf(to));
  }
  const state = new Map<string, 'open' | 'done'>();
  const visit = (id: string): boolean => {
    if (state.get(id) === 'open') return true;
    if (state.get(id) === 'done') return false;
    state.set(id, 'open');
    const cyclic = (edges.get(id) ?? []).some(visit);
    state.set(id, 'done');
    return cyclic;
  };
  for (const node of doc.nodes) {
    if (visit(node.id)) {
      push({ rule: 'cycle', node: node.id, msg: 'Feedback loop without a "Previous value" or "Remember" module' });
      return;
    }
  }
}

/** An I2C claim "i2c:<channel>:<addr>": channel -1 (or none) is the main segment, seen on every channel. */
interface I2cClaim {
  ch: number;
  addr: number;
  node: string;
}

function parseI2cClaim(resource: string, node: string): I2cClaim | null {
  const match = /^i2c:([^:]+):(.+)$/.exec(resource);
  if (!match) return null;
  const addr = parseAddr(match[2]);
  if (Number.isNaN(addr)) return null;  // the address parameter reports itself
  const ch = Number(match[1]);
  return { ch: Number.isInteger(ch) ? ch : -1, addr, node };
}

function checkResources(doc: ConfigDoc, catalog: CatalogIndex, limits: Limits, push: Push): void {
  const owners = new Map<string, string>();
  const i2c: I2cClaim[] = [];
  const ledRanges: { node: string; first: number; last: number }[] = [];
  const mux = doc.i2c?.mux == null ? null : parseAddr(doc.i2c.mux);
  const title = (id: string) => titleOf(doc, catalog, id);
  for (const node of doc.nodes) {
    for (const resource of catalog.resources(node)) {
      const led = /^led:(\d+)\+(\d+)$/.exec(resource);
      if (led) {
        const first = Number(led[1]);
        ledRanges.push({ node: node.id, first, last: first + Number(led[2]) - 1 });
        continue;
      }
      const claim = parseI2cClaim(resource, node.id);
      if (claim) {
        claimI2c(claim, i2c, title, push);
        checkI2cClaim(claim, mux, push);
        continue;
      }
      claimResource(resource, node.id, owners, title, push);
    }
  }
  checkLedRanges(ledRanges, limits, title, push);
}

function claimResource(resource: string, nodeId: string, owners: Map<string, string>, title: (id: string) => string, push: Push): void {
  // IO2 as a chip select is IO2 as a pin (graph/resources.c): both claims share one key.
  const key = resource === 'spi:cs:io2' ? 'pin:io2' : resource;
  const owner = owners.get(key);
  if (owner) push({ rule: 'resource', node: nodeId, msg: `${describeResource(resource)} is already used by "${title(owner)}"` });
  else owners.set(key, nodeId);
}

/** The same address on one channel, or on the main segment and any channel, is one device (graph/resources.c). */
function claimI2c(claim: I2cClaim, claims: I2cClaim[], title: (id: string) => string, push: Push): void {
  const owner = claims.find((c) => c.addr === claim.addr && (c.ch === claim.ch || c.ch < 0 || claim.ch < 0));
  if (owner) push({ rule: 'resource', node: claim.node, msg: `${describeI2c(claim)} is already used by "${title(owner.node)}"` });
  claims.push(claim);
}

function checkI2cClaim(claim: I2cClaim, mux: number | null, push: Push): void {
  if (claim.addr === INA237_ADDR) push({ rule: 'resource', node: claim.node, msg: 'Address 0x45 belongs to the on-board current sensor' });
  if (mux !== null && claim.addr === mux) push({ rule: 'resource', node: claim.node, msg: 'This address is used by the I2C multiplexer' });
  if (claim.ch >= 0 && mux === null) {
    push({ rule: 'i2c_mux', node: claim.node, msg: 'A multiplexer channel is set, but the configuration has no multiplexer' });
  }
}

/** "I2C address 0x44" on the main segment, "I2C address 0x44 on channel 2" behind the multiplexer. */
function describeI2c(claim: I2cClaim): string {
  return claim.ch >= 0 ? `I2C address ${formatAddr(claim.addr)} on channel ${claim.ch}` : `I2C address ${formatAddr(claim.addr)}`;
}

function checkLedRanges(
  ranges: { node: string; first: number; last: number }[],
  limits: Limits,
  title: (id: string) => string,
  push: Push,
): void {
  let total = 0;
  for (const [i, a] of ranges.entries()) {
    total = Math.max(total, a.last + 1);
    for (const b of ranges.slice(i + 1)) {
      if (a.first <= b.last && b.first <= a.last) {
        push({ rule: 'resource', node: b.node, msg: `LED pixels ${b.first}–${b.last} overlap with "${title(a.node)}"` });
      }
    }
  }
  if (total > limits.ledPixels) push({ rule: 'limits', msg: `LED strip longer than ${limits.ledPixels} pixels` });
}

function describeResource(resource: string): string {
  if (resource.startsWith('btn:')) return `Button ${resource.slice(4).toUpperCase()}`;
  const names: Record<string, string> = {
    motor: 'The motor',
    brush: 'The brush',
    statled: 'The status LED',
    'uart:j40': 'The J40 UART',
    'pin:io2': 'J40 pin IO2',
    'spi:cs:io10': 'The J40 chip select IO10',
    'spi:cs:io2': 'J40 pin IO2 (as chip select)',
  };
  return names[resource] ?? `"${resource}"`;
}

function checkSettings(doc: ConfigDoc, catalog: CatalogIndex, push: Push): void {
  for (const pin of doc.settings ?? []) {
    const node = doc.nodes.find((n) => n.id === pin.node);
    if (!node || !catalog.param(node.type, pin.param)) {
      push({ rule: 'setting', node: pin.node, param: pin.param, msg: `Setting ${pin.node}.${pin.param} does not exist` });
    }
  }
}

/** Button outputs that fire while PLUS + MINUS are held to open the device menu (the menu takes the rest of the press). */
const CHORD_PORTS = ['pressed', 'down'];

/**
 * The device menu (as graph/validate.c): its display must be one; PLUS / MINUS "Pressed" and "Down" also fire on its
 * chord, so a step wired to them runs when the menu opens.
 */
function warnMenu(doc: ConfigDoc, catalog: CatalogIndex, push: Push): void {
  const isDisplay = (id: string) => {
    const node = doc.nodes.find((n) => n.id === id);
    return Boolean(node && catalog.get(node.type)?.driver?.display);
  };
  const menu = doc.menu;
  if (menu && menu.display !== undefined && !isDisplay(menu.display)) {
    push({ rule: 'menu_display', severity: 'warning', msg: `The device menu's display "${menu.display}" is no display module of this configuration` });
  }
  if (menu === false || !doc.nodes.some((n) => isDisplay(n.id))) return;
  const told = new Set<string>();
  for (const [from] of doc.links) {
    const ref = parsePortRef(from);
    if (!ref || !CHORD_PORTS.includes(ref.port) || told.has(from)) continue;
    const node: ConfigNode | undefined = doc.nodes.find((n) => n.id === ref.node && n.type === 'button');
    const which = node ? String(node.params?.['button'] ?? 'trig') : '';
    if (!node || (which !== 'plus' && which !== 'minus')) continue;
    told.add(from);
    push({
      rule: 'menu_buttons',
      severity: 'warning',
      node: node.id,
      port: ref.port,
      msg: `PLUS and MINUS held for 2 s open the device menu, and ${portTitle(doc, catalog, ref, catalog.output(node.type, ref.port))} fires then too: use Click`,
    });
  }
}

function addWarnings(doc: ConfigDoc, catalog: CatalogIndex, push: Push): void {
  const motor = doc.nodes.find((n) => n.type === 'motor');
  if (!motor) push({ rule: 'no_motor', severity: 'warning', msg: 'No motor module: the vacuum will not run' });
  else if (!doc.links.some(([, to]) => to === `${motor.id}.enable`)) {
    push({ rule: 'motor_always_on', severity: 'warning', node: motor.id, msg: 'Motor "enable" is not connected' });
  }
  for (const node of doc.nodes) {
    for (const [key, value] of Object.entries(node.params ?? {})) {
      const profile = catalog.hardwareValue(node.type, key);
      if (profile === undefined || sameValue(value, profile)) continue;
      const name = catalog.param(node.type, key)?.name ?? key;
      push({
        rule: 'hardware_override',
        severity: 'warning',
        node: node.id,
        param: key,
        msg: `${name} is set here (${String(value)}), My vacuum has ${String(profile)}: this configuration overrides it`,
      });
    }
  }
  warnMenu(doc, catalog, push);
  const railMa = doc.nodes.reduce((sum, n) => sum + moduleCurrentMa(catalog.get(n.type)?.driver), 0);
  if (railMa > RAIL_3V3_BUDGET_MA) {
    push({ rule: 'rail_budget', severity: 'warning', msg: `Modules on Qwiic and J40 draw about ${railMa} mA (3V3_EXT limit ≈ 250 mA)` });
  }
}
