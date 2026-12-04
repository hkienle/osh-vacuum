/** Helpers shared by the dashboard widgets: typed live reads, range fractions and the port caption. */
import type { PortDesc, PortValue } from '../../../protocol/messages';
import { useLiveValue } from '../../../state/live';
import { formatPortValue } from '../../format';
import type { MeterAria } from '../../components';
import type { PortItem } from '../derive';

export interface PortWidgetProps {
  item: PortItem;
  /** The only port of its card: show it larger. */
  prominent: boolean;
  /** Show the port's name (false when the card title already says it). */
  caption: boolean;
}

/** A live number, or null when invalid or not a number. */
export function useNumber(key: string | undefined): number | null {
  const value = useLiveValue(key ?? null);
  return typeof value === 'number' && Number.isFinite(value) ? value : null;
}

export function useBool(key: string | undefined): boolean | null {
  const value = useLiveValue(key ?? null);
  return typeof value === 'boolean' ? value : typeof value === 'number' ? value !== 0 : null;
}

/** Position of a value in the port's range, 0..1; null without a range or value. */
export function fractionOf(port: PortDesc, value: number | null): number | null {
  if (value === null || !port.range) return null;
  const [min, max] = port.range;
  return max === min ? null : Math.max(0, Math.min(1, (value - min) / (max - min)));
}

/** A port value as text with the port's decimals. */
export function portText(port: PortDesc, value: PortValue | undefined): string | null {
  const text = formatPortValue(value, port.decimals ?? 1);
  return text === '--' ? null : text;
}

/**
 * What a level picture (gauge, tube, track) says to a screen reader: a meter with its range, value and unit when there
 * is a reading in a range, otherwise an image naming the reading ("no reading" while there is none).
 */
export function meterProps(port: PortDesc, value: PortValue | undefined): MeterAria {
  const text = portText(port, value);
  const spoken = text === null ? 'no reading' : port.unit ? `${text} ${port.unit}` : text;
  if (typeof value !== 'number' || !Number.isFinite(value) || text === null || !port.range || port.range[0] === port.range[1]) {
    return { role: 'img', 'aria-label': `${port.name}: ${spoken}` };
  }
  const min = Math.min(...port.range);
  const max = Math.max(...port.range);
  return {
    role: 'meter',
    'aria-label': port.name,
    'aria-valuemin': min,
    'aria-valuemax': max,
    'aria-valuenow': Math.max(min, Math.min(max, value)),
    'aria-valuetext': spoken,
  };
}

/** The port's name above its widget, mono uppercase like every label. */
export function Caption({ port, show }: { port: PortDesc; show: boolean }) {
  return show ? <span className="label">{port.name}</span> : null;
}
