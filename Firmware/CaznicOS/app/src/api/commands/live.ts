/** Live values: read, watch over time, press virtual buttons, force port values for a while. */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { PortRefText } from './common';
import { live } from '../../state/live';
import { clearOverrides, holdButton, overridePort, pressButton, releaseButton } from '../../device/holds';
import { AppError } from '../../protocol/errors';
import type { PortValue } from '../../protocol/messages';

const ButtonInput = z.string().regex(/^[a-z0-9_]+$/).describe('Hardware button: "trig", "plus" or "minus"');
const NodeId = z.string().regex(/^[a-z][a-z0-9_]{0,15}$/).describe('Module id');
const WATCH_MAX_SAMPLES = 50;
/** The longest a dashboard button stays pressed: a lost release must not hold it for ever. */
const CONTROL_HOLD_MAX_MS = 60_000;

interface WatchStats {
  min: number | null;
  max: number | null;
  mean: number | null;
  last: PortValue;
  samples: PortValue[];
}

/** Samples `ports` at `hz` for `durationMs` and summarises each. */
async function watch(ports: string[], durationMs: number, hz: number): Promise<Record<string, WatchStats>> {
  const samples = new Map<string, PortValue[]>(ports.map((p) => [p, []]));
  const period = 1000 / hz;
  const end = Date.now() + durationMs;
  while (Date.now() < end) {
    for (const port of ports) samples.get(port)!.push(live.get(port) ?? null);
    await new Promise((resolve) => setTimeout(resolve, period));
  }
  return Object.fromEntries(ports.map((port) => [port, summarize(samples.get(port)!)]));
}

function summarize(values: PortValue[]): WatchStats {
  const numbers = values.map((v) => (typeof v === 'boolean' ? Number(v) : v)).filter((v): v is number => typeof v === 'number');
  const step = Math.max(1, Math.ceil(values.length / WATCH_MAX_SAMPLES));
  return {
    min: numbers.length ? Math.min(...numbers) : null,
    max: numbers.length ? Math.max(...numbers) : null,
    mean: numbers.length ? numbers.reduce((a, b) => a + b, 0) / numbers.length : null,
    last: values[values.length - 1] ?? null,
    samples: values.filter((_, i) => i % step === 0),
  };
}

function requireKnownPorts(ports: readonly string[]): void {
  const known = new Set(live.keys);
  const unknown = ports.filter((p) => !known.has(p));
  if (unknown.length) throw new AppError('not_found', `Not in the running graph: ${unknown.join(', ')}`);
}

export const liveCommands = {
  read: defineCommand({
    name: 'live.read',
    title: 'Read live values',
    description: 'Current values of ports of the running graph ("node.port"); all ports when none are given. null = no valid value.',
    input: z.object({ ports: z.array(PortRefText).optional() }),
    needs: 'device',
    readOnly: true,
    run: async (_ctx, input) => {
      if (input.ports) requireKnownPorts(input.ports);
      return { values: live.snapshot(input.ports) };
    },
  }),

  watch: defineCommand({
    name: 'live.watch',
    title: 'Watch live values',
    description: 'Samples ports for a while and returns min, max, mean, last and up to 50 samples per port.',
    input: z.object({
      ports: z.array(PortRefText).min(1).max(16),
      duration_ms: z.number().int().min(100).max(10_000),
      hz: z.number().min(1).max(30).default(10),
    }),
    needs: 'device',
    readOnly: true,
    run: async (_ctx, input) => {
      requireKnownPorts(input.ports);
      return { ports: await watch(input.ports, input.duration_ms, input.hz) };
    },
  }),

  pressButton: defineCommand({
    name: 'live.press_button',
    title: 'Press a hardware button',
    description: 'Presses one of the hardware buttons virtually for the given time (also works while it is physically pressed).',
    input: z.object({ button: ButtonInput, duration_ms: z.number().int().min(20).max(10_000).default(150) }),
    needs: 'control',
    run: async (_ctx, input) => {
      await pressButton(input.button, input.duration_ms);
      return {};
    },
    summarize: (input) => `${input.button} for ${input.duration_ms} ms`,
    describe: (input) => `${input.button} for ${input.duration_ms} ms`,
  }),

  buttonDown: defineCommand({
    name: 'live.button_down',
    title: 'Hold a hardware button',
    description: 'Presses a hardware button virtually until live.button_up.',
    input: z.object({ button: ButtonInput }),
    needs: 'control',
    mcp: false,
    log: 'never',
    readOnly: true,
    run: async (_ctx, input) => {
      await holdButton(input.button);
      return {};
    },
  }),

  buttonUp: defineCommand({
    name: 'live.button_up',
    title: 'Release a hardware button',
    description: 'Releases a virtually held hardware button.',
    input: z.object({ button: ButtonInput }),
    needs: 'none',
    mcp: false,
    log: 'never',
    readOnly: true,
    run: async (_ctx, input) => {
      await releaseButton(input.button);
      return {};
    },
  }),

  controlDown: defineCommand({
    name: 'live.control_down',
    title: 'Hold a dashboard button',
    description: 'Holds a Dashboard button block pressed (its Press input) until live.control_up, at most a minute.',
    input: z.object({ node: NodeId }),
    needs: 'control',
    mcp: false,
    log: 'never',
    readOnly: true,
    run: async (_ctx, input) => {
      await overridePort(`${input.node}.press`, true, CONTROL_HOLD_MAX_MS);
      return {};
    },
  }),

  controlUp: defineCommand({
    name: 'live.control_up',
    title: 'Release a dashboard button',
    description: 'Releases a Dashboard button block held with live.control_down.',
    input: z.object({ node: NodeId }),
    needs: 'none',
    mcp: false,
    log: 'never',
    readOnly: true,
    run: async (_ctx, input) => {
      await clearOverrides(`${input.node}.press`);
      return {};
    },
  }),

  override: defineCommand({
    name: 'live.override',
    title: 'Force a port value',
    description: 'Forces an output port to a value for a limited time (testing without the real input). Cleared automatically.',
    input: z.object({
      port: PortRefText,
      value: z.union([z.number(), z.boolean(), z.string(), z.null()]).describe('null = force "no valid value"'),
      duration_ms: z.number().int().min(100).max(60_000).default(5000),
    }),
    needs: 'control',
    run: async (_ctx, input) => {
      requireKnownPorts([input.port]);
      await overridePort(input.port, input.value, input.duration_ms);
      return {};
    },
    summarize: (input) => `${input.port} = ${JSON.stringify(input.value)} for ${input.duration_ms} ms`,
    describe: (input, _result, names) => `${names.ref(input.port)} = ${names.value(input.port, input.value)} for ${input.duration_ms} ms`,
  }),

  clearOverrides: defineCommand({
    name: 'live.clear_overrides',
    title: 'Clear forced values',
    description: 'Clears one forced port value, or all of them.',
    input: z.object({ port: PortRefText.optional() }),
    needs: 'control',
    run: async (_ctx, input) => {
      await clearOverrides(input.port);
      return {};
    },
    summarize: (input) => input.port ?? 'all',
    describe: (input, _result, names) => (input.port ? names.ref(input.port) : 'all'),
  }),
};
