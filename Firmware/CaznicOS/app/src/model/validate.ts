/**
 * Client-side validation of a configuration (PLAN §4.6), the fast mirror of the device's rules.
 *
 * It runs after every edit so the editor can mark problems instantly. The device validates again on `graph.load` and
 * is authoritative; rule ids are shared so both lists read the same. Rules the app cannot check without the firmware
 * core (expression compilation) are left to the device.
 */
import type { ConfigDoc, ParamDesc, ParamValue, Problem } from '../protocol/messages';
import { CatalogIndex, moduleCurrentMa, parseAddr } from './catalog';
import { CONFIG_FORMAT, NODE_ID_PATTERN, RESERVED_NODE_ID, nodeOf, sameValue } from './graph';
import { parsePortRef, typesCompatible } from './ports';
import { breaksLoops } from './wiring';

export const LIMITS = { nodes: 64, links: 160, driverNodes: 8, ledPixels: 256, docBytes: 32 * 1024 };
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

/** Validates a configuration against the catalog. Errors block the preview; warnings do not. */
export function validateConfig(doc: ConfigDoc, catalog: CatalogIndex): Problem[] {
  const problems: Problem[] = [];
  const push: Push = (p) => problems.push({ ...p, severity: p.severity ?? 'error' });
  checkFormat(doc, push);
  checkLimits(doc, catalog, push);
  checkNodes(doc, catalog, push);
  checkLinks(doc, catalog, push);
  checkCycles(doc, catalog, push);
  checkResources(doc, catalog, push);
  checkSettings(doc, catalog, push);
  addWarnings(doc, catalog, push);
  return problems;
}

export function hasErrors(problems: readonly Problem[]): boolean {
  return problems.some((p) => p.severity === 'error');
}

// ---------------------------------------------------------------------------------------------------------------------

function checkFormat(doc: ConfigDoc, push: Push): void {
  if (doc.caznic !== CONFIG_FORMAT) push({ rule: 'format', msg: `Unsupported format version ${doc.caznic}` });
  const size = new TextEncoder().encode(JSON.stringify(doc)).length;
  if (size > LIMITS.docBytes) push({ rule: 'format', msg: `Configuration is ${size} bytes (limit ${LIMITS.docBytes})` });
  const seen = new Set<string>();
  for (const node of doc.nodes) {
    if (!NODE_ID_PATTERN.test(node.id)) push({ rule: 'format', node: node.id, msg: `Invalid id "${node.id}"` });
    if (node.id === RESERVED_NODE_ID) push({ rule: 'format', msg: 'The id "system" is reserved for the board itself' });
    if (seen.has(node.id)) push({ rule: 'format', node: node.id, msg: `Duplicate id "${node.id}"` });
    seen.add(node.id);
  }
}

function checkLimits(doc: ConfigDoc, catalog: CatalogIndex, push: Push): void {
  if (doc.nodes.length > LIMITS.nodes) push({ rule: 'limits', msg: `More than ${LIMITS.nodes} modules` });
  if (doc.links.length > LIMITS.links) push({ rule: 'limits', msg: `More than ${LIMITS.links} links` });
  const drivers = doc.nodes.filter((n) => catalog.get(n.type)?.source === 'driver').length;
  if (drivers > LIMITS.driverNodes) push({ rule: 'limits', msg: `More than ${LIMITS.driverNodes} devices on Qwiic and J40` });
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
      push({ rule: 'port', msg: `Malformed link ${fromText} → ${toText}` });
      continue;
    }
    const fromNode = doc.nodes.find((n) => n.id === from.node);
    const toNode = doc.nodes.find((n) => n.id === to.node);
    const out = fromNode && catalog.output(fromNode.type, from.port);
    const inp = toNode && catalog.input(toNode.type, to.port);
    if (!out) push({ rule: 'port', node: from.node, port: from.port, msg: `No output "${fromText}"` });
    if (!inp) push({ rule: 'port', node: to.node, port: to.port, msg: `No input "${toText}"` });
    if (out && inp && !typesCompatible(out.type, inp.type)) {
      push({ rule: 'type', node: to.node, port: to.port, msg: `${out.type} cannot feed ${inp.type} (${fromText} → ${toText})` });
    }
    fanIn.set(toText, (fanIn.get(toText) ?? 0) + 1);
  }
  for (const [toText, count] of fanIn) {
    if (count > 1) push({ rule: 'fan_in', node: nodeOf(toText), msg: `${toText} has ${count} links (only one allowed)` });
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
      push({ rule: 'cycle', node: node.id, msg: 'Feedback loop without a "Previous value" module' });
      return;
    }
  }
}

function checkResources(doc: ConfigDoc, catalog: CatalogIndex, push: Push): void {
  const owners = new Map<string, string>();
  const ledRanges: { node: string; first: number; last: number }[] = [];
  const mux = doc.i2c?.mux == null ? null : parseAddr(doc.i2c.mux);
  for (const node of doc.nodes) {
    for (const resource of catalog.resources(node)) {
      const led = /^led:(\d+)\+(\d+)$/.exec(resource);
      if (led) {
        const first = Number(led[1]);
        ledRanges.push({ node: node.id, first, last: first + Number(led[2]) - 1 });
        continue;
      }
      claimResource(resource, node.id, owners, push);
      checkI2cResource(resource, node.id, mux, push);
    }
  }
  checkLedRanges(ledRanges, push);
}

function claimResource(resource: string, nodeId: string, owners: Map<string, string>, push: Push): void {
  // IO2 as a chip select is IO2 as a pin (graph/resources.c): both claims share one key.
  const key = resource === 'spi:cs:io2' ? 'pin:io2' : resource;
  const owner = owners.get(key);
  if (owner) push({ rule: 'resource', node: nodeId, msg: `${describeResource(resource)} is already used by "${owner}"` });
  else owners.set(key, nodeId);
}

function checkI2cResource(resource: string, nodeId: string, mux: number | null, push: Push): void {
  const match = /^i2c:([^:]+):(\d+)$/.exec(resource);
  if (!match) return;
  const channel = match[1];
  const addr = Number(match[2]);
  if (addr === INA237_ADDR) push({ rule: 'resource', node: nodeId, msg: 'Address 0x45 belongs to the on-board current sensor' });
  if (mux !== null && addr === mux) push({ rule: 'resource', node: nodeId, msg: 'Address is used by the I2C multiplexer' });
  if (channel !== 'none' && channel !== '-1' && mux === null) {
    push({ rule: 'i2c_mux', node: nodeId, msg: 'A multiplexer channel is set, but the configuration has no multiplexer' });
  }
}

function checkLedRanges(ranges: { node: string; first: number; last: number }[], push: Push): void {
  let total = 0;
  for (const [i, a] of ranges.entries()) {
    total = Math.max(total, a.last + 1);
    for (const b of ranges.slice(i + 1)) {
      if (a.first <= b.last && b.first <= a.last) {
        push({ rule: 'resource', node: b.node, msg: `LED pixels ${b.first}–${b.last} overlap with "${a.node}"` });
      }
    }
  }
  if (total > LIMITS.ledPixels) push({ rule: 'limits', msg: `LED strip longer than ${LIMITS.ledPixels} pixels` });
}

function describeResource(resource: string): string {
  if (resource.startsWith('btn:')) return `Button ${resource.slice(4).toUpperCase()}`;
  if (resource.startsWith('i2c:')) return `I2C address 0x${Number(resource.split(':')[2]).toString(16).toUpperCase()}`;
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

/** The device menu (as graph/validate.c): its display must be one; PLUS / MINUS "pressed" also fires on its chord. */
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
  for (const [from] of doc.links) {
    const ref = parsePortRef(from);
    const node = ref && ref.port === 'pressed' ? doc.nodes.find((n) => n.id === ref.node && n.type === 'button') : undefined;
    const which = node ? String(node.params?.['button'] ?? 'trig') : '';
    if (node && (which === 'plus' || which === 'minus')) {
      push({
        rule: 'menu_buttons',
        severity: 'warning',
        node: node.id,
        msg: `PLUS and MINUS held for 2 s open the device menu, and "${node.id}.pressed" fires then too: use "click"`,
      });
    }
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
