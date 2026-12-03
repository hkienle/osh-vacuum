import { Tooltip } from './Tooltip';
import s from './overlay.module.css';

/** The "i" bubble: at most two sentences, from a descriptor's `info` or from ui/strings.ts. */
export function InfoDot({ text, side = 'top' }: { text: string; side?: 'top' | 'right' | 'bottom' | 'left' }) {
  return (
    <Tooltip content={text} side={side}>
      <button type="button" className={s.infoDot} aria-label={text}>
        i
      </button>
    </Tooltip>
  );
}
