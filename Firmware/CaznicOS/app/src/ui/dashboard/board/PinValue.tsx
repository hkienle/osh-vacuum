/** The live value a connector pin shows in its card ("24.1 V", "on", "pressed"). */
import { useStore } from '../../../state/store';
import { useLivePixels, useLiveValue } from '../../../state/live';
import { formatNumber } from '../../format';
import type { LiveKey } from './connectors';

export function PinValue({ source, motorNode }: { source: LiveKey; motorNode: string | null }) {
  const text = usePinText(source, motorNode);
  if (text === null) return null;
  return <span className="value">{text}</span>;
}

function usePinText(source: LiveKey, motorNode: string | null): string | null {
  const sys = useStore((st) => st.device.sys);
  const usb = useStore((st) => st.connection.kind === 'usb');
  const button = source.startsWith('btn:') ? source.slice(4) : null;
  const pressed = useLiveValue(button ? `@btn:${button}` : null);
  const motorKey = motorNode && (source === 'motor_signal' || source === 'tacho') ? `${motorNode}.${source === 'tacho' ? 'rpm' : 'level'}` : null;
  const motor = useLiveValue(motorKey);
  const pixels = useLivePixels();

  if (button) return pressed ? 'pressed' : 'released';
  const onOff = (on: boolean | undefined) => (on === undefined ? null : on ? 'on' : 'off');
  switch (source) {
    case 'vbat':
      return sys?.bat?.v != null && sys.bat.src !== 'usb' ? `${formatNumber(sys.bat.v, 1)} V` : 'no battery';
    case 'motor_rail':
      return onOff(sys?.rails.mot);
    case 'brush_rail':
      return onOff(sys?.rails.brush);
    case 'rail_3v3':
      return onOff(sys?.rails['3v3']);
    case 'rail_5v':
      return onOff(sys?.rails['5v']);
    case 'motor_signal':
      return typeof motor === 'number' ? `${formatNumber(motor, 0)} %` : null;
    case 'tacho':
      return typeof motor === 'number' ? `${formatNumber(motor, 0)} rpm` : motorKey ? 'no signal' : null;
    case 'ntc': {
      const t = sys?.temp?.ntc;
      return t == null ? 'open' : `${formatNumber(t, 1)} °C`;
    }
    case 'leds': {
      const lit = pixels.filter((p) => p !== '#000000').length;
      return pixels.length ? `${lit} of ${pixels.length} lit` : null;
    }
    case 'usb':
      return usb ? 'connected' : null;
    default:
      return null;
  }
}
