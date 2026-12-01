import type { DeviceMessage } from '../types/deviceTransport';

/**
 * Rolling buffer of recent log lines + telemetry samples (with millisecond
 * timestamps) so error toasts can show a collapsible snippet of the last
 * second of context leading up to the event.
 */
export interface LogEntry {
  t: number;
  text: string;
}

const MAX_AGE_MS = 15_000;
const MAX_ENTRIES = 600;

const buffer: LogEntry[] = [];

function prune(now: number): void {
  while (buffer.length > 0 && now - buffer[0].t > MAX_AGE_MS) {
    buffer.shift();
  }
  if (buffer.length > MAX_ENTRIES) {
    buffer.splice(0, buffer.length - MAX_ENTRIES);
  }
}

function pad(n: number, width = 2): string {
  return String(n).padStart(width, '0');
}

function formatTime(t: number): string {
  const d = new Date(t);
  return `${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}.${pad(d.getMilliseconds(), 3)}`;
}

export function recordLogEntry(text: string, t: number = Date.now()): void {
  buffer.push({ t, text });
  prune(t);
}

/** Build a compact one-line telemetry sample from a raw device frame. */
function formatTelemetry(data: DeviceMessage): string | null {
  const parts: string[] = [];
  const voltage = data.voltage ?? data.battery;
  if (typeof voltage === 'number') {
    parts.push(`V=${voltage.toFixed(2)}`);
  }
  if (typeof data.rpm === 'number') {
    parts.push(`RPM=${Math.round(data.rpm)}`);
  }
  const temp = data.temperature ?? data.temp;
  if (typeof temp === 'number') {
    parts.push(`T=${temp.toFixed(1)}°C`);
  }
  if (typeof data.speed === 'number') {
    parts.push(`spd=${data.speed}%`);
  }
  if (typeof data.battery_soc === 'number') {
    parts.push(`soc=${data.battery_soc}%`);
  }
  if (typeof data.motor_active === 'boolean') {
    parts.push(`motor=${data.motor_active ? 'on' : 'off'}`);
  }
  return parts.length > 0 ? parts.join('  ') : null;
}

/** Record a telemetry frame if it carries any live values (ignores acks/schema-only frames). */
export function recordTelemetrySample(data: DeviceMessage, t: number = Date.now()): void {
  const line = formatTelemetry(data);
  if (line) {
    recordLogEntry(line, t);
  }
}

/** Lines from the last `windowMs` before `until`, each prefixed with a HH:MM:SS.mmm timestamp. */
export function snapshotSince(windowMs: number, until: number = Date.now()): string[] {
  const from = until - windowMs;
  return buffer
    .filter((e) => e.t >= from && e.t <= until)
    .map((e) => `${formatTime(e.t)}  ${e.text}`);
}

export function clearLogBuffer(): void {
  buffer.length = 0;
}
