/**
 * One parameter as a Field with the right control for its type (PLAN §9.4). Used by the editor's inspector, inline
 * on nodes, and by the Settings tab, so a parameter looks and behaves the same everywhere.
 */
import { useCallback, useLayoutEffect, useRef, useState, type ReactNode } from 'react';
import type { ParamDesc, ParamValue } from '../../protocol/messages';
import { ColorField, Field, ListField, NumberField, Segmented, Select, Slider, TextField, Toggle } from '../components';
import { paramIssue } from '../../model/validate';
import { formatAddr, parseAddr } from '../../model/catalog';
import { useThrottled } from '../components/throttled';
import s from './params.module.css';

export interface ParamFieldProps {
  param: ParamDesc;
  value: ParamValue | undefined;
  onChange(value: ParamValue): void;
  /** Overrides the descriptor's name (Settings pins may carry their own label). */
  label?: string | undefined;
  /** Label above the control (narrow inspector). */
  stacked?: boolean;
  /** Adds a slider next to numbers with a range (Settings tab). */
  slider?: boolean;
  /** Called while a slider is dragged, a few times a second with the latest value; `onChange` still ends the drag. */
  onLive?: ((value: number) => void) | undefined;
  pin?: { pinned: boolean; onToggle(): void } | undefined;
  disabled?: boolean;
  /** Addresses offered for `addr` parameters (from the driver descriptor). */
  addresses?: readonly string[] | undefined;
  /** A muted line under the control (where the value comes from). */
  note?: ReactNode;
  /** Small buttons after the control ("Reset"). */
  actions?: ReactNode;
}

export function ParamField({ param, value, onChange, label, stacked, slider, onLive, pin, disabled, addresses, note, actions }: ParamFieldProps) {
  const issue = value === undefined ? null : paramIssue(param, value);
  const shown = label ?? param.name;
  return (
    <Field label={shown} info={param.info} error={issue} stacked={stacked} pin={pin} note={note}>
      <ParamControl param={param} label={shown} value={value} onChange={onChange} slider={slider} onLive={onLive} disabled={disabled} addresses={addresses} invalid={Boolean(issue)} />
      {actions}
    </Field>
  );
}

interface ControlProps {
  param: ParamDesc;
  value: ParamValue | undefined;
  onChange(value: ParamValue): void;
  /** The accessible name: the label shown next to the control (default: the parameter's name). */
  label?: string | undefined;
  slider?: boolean | undefined;
  onLive?: ((value: number) => void) | undefined;
  disabled?: boolean | undefined;
  invalid?: boolean;
  addresses?: readonly string[] | undefined;
  size?: 'm' | 's';
}

/** The bare control for a parameter type, without label (also used inline on nodes). */
export function ParamControl({ param, value, onChange, label: shown, slider, onLive, disabled, invalid, addresses, size = 'm' }: ControlProps) {
  const label = shown ?? param.name;
  switch (param.type) {
    case 'num':
      return <NumberControl param={param} value={typeof value === 'number' ? value : undefined} onChange={onChange} label={label} slider={slider} onLive={onLive} disabled={disabled} invalid={invalid} size={size} />;
    case 'bool':
      return <Toggle on={value === true} onChange={onChange} disabled={disabled} aria-label={label} />;
    case 'enum': {
      const options = (param.options ?? []).map((o) => ({ value: String(o.v), label: o.label }));
      // Option values may be numbers on the wire; give back the original type.
      const pick = (v: string) => onChange(param.options?.find((o) => String(o.v) === v)?.v ?? v);
      return (
        <EnumControl
          key={options.map((o) => o.label).join('\n')}
          options={options}
          value={value === undefined ? undefined : String(value)}
          onChange={pick}
          disabled={disabled}
          size={size}
          label={label}
        />
      );
    }
    case 'color':
      return <ColorField value={typeof value === 'string' ? value : '#000000'} onChange={onChange} disabled={disabled} size={size} />;
    case 'num_list':
      return <ListField value={Array.isArray(value) ? value : []} onChange={onChange} min={param.min} max={param.max} unit={param.unit} disabled={disabled} />;
    case 'addr':
      return <AddrControl value={value} onChange={onChange} addresses={addresses} disabled={disabled} size={size} />;
    case 'expr':
    case 'text':
      return (
        <TextField
          value={typeof value === 'string' ? value : ''}
          onChange={onChange}
          maxLength={param.max_len}
          disabled={disabled}
          invalid={invalid}
          size={size}
          className={param.type === 'expr' ? s.expr : undefined}
          aria-label={label}
        />
      );
  }
}

interface NumberControlProps {
  param: ParamDesc;
  value: number | undefined;
  onChange(value: number): void;
  label: string;
  slider?: boolean | undefined;
  onLive?: ((value: number) => void) | undefined;
  disabled?: boolean | undefined;
  invalid?: boolean | undefined;
  size: 'm' | 's';
}

/** How often a dragged slider passes its value on (`onLive`): about 15 times a second, the latest value last. */
const LIVE_MS = 66;

/** A number, with a slider beside it when asked and the range is known; the number follows a slider drag. */
function NumberControl({ param, value, onChange, label, slider, onLive, disabled, invalid, size }: NumberControlProps) {
  const [dragged, setDragged] = useState<number | null>(null);
  const live = useThrottled(onLive, LIVE_MS);
  const onDrag = useCallback(
    (v: number | null) => {
      setDragged(v);
      live(v);
    },
    [live],
  );
  const field = (
    <NumberField value={dragged ?? value} onChange={onChange} min={param.min} max={param.max} step={param.step} unit={param.unit} disabled={disabled} invalid={invalid} size={size} aria-label={label} />
  );
  if (!slider || param.min === undefined || param.max === undefined) return field;
  return (
    <span className={s.sliderRow}>
      <Slider value={value} onChange={onChange} onDrag={onDrag} min={param.min} max={param.max} step={param.step} disabled={disabled} aria-label={label} />
      {field}
    </span>
  );
}

interface EnumControlProps {
  options: { value: string; label: string }[];
  value: string | undefined;
  onChange(value: string): void;
  disabled?: boolean | undefined;
  size: 'm' | 's';
  label: string;
}

/**
 * A short choice as a segmented control while its options fit on one line in the room there is, otherwise (or with
 * many or long options) a dropdown. Option texts keep their case: they are values, often with units ("±1000 °/s").
 */
function EnumControl({ options, value, onChange, disabled, size, label }: EnumControlProps) {
  const short = options.length <= 4 && options.every((o) => o.label.length <= 10);
  const box = useRef<HTMLSpanElement>(null);
  /** The segmented control's own width, measured while it was shown. */
  const natural = useRef<number | null>(null);
  const [fits, setFits] = useState(true);
  useLayoutEffect(() => {
    const el = box.current;
    if (!short || !el) return;
    const measure = () => {
      const group = el.querySelector<HTMLElement>('[role="radiogroup"]');
      if (group) natural.current = group.scrollWidth;
      if (natural.current !== null) setFits(natural.current <= el.clientWidth + 0.5);
    };
    measure();
    const observer = new ResizeObserver(measure);
    observer.observe(el);
    const group = el.querySelector('[role="radiogroup"]');
    if (group) observer.observe(group); // its width changes once the web fonts are in
    return () => observer.disconnect();
  }, [short]);
  return (
    <span ref={box} className={s.enum} data-enum>
      {short && fits ? (
        <Segmented value={value} options={options} onChange={onChange} disabled={disabled} size={size} keepCase aria-label={label} />
      ) : (
        <Select value={value} options={options} onChange={onChange} disabled={disabled} size={size} keepCase aria-label={label} />
      )}
    </span>
  );
}

/** I2C address: a choice when the driver lists its addresses, otherwise hex text. */
function AddrControl({ value, onChange, addresses, disabled, size }: { value: ParamValue | undefined; onChange(v: ParamValue): void; addresses?: readonly string[] | undefined; disabled?: boolean | undefined; size: 'm' | 's' }) {
  const current = value === undefined ? undefined : formatAddr(parseAddr(value));
  if (addresses && addresses.length > 1) {
    const options = addresses.map((a) => ({ value: formatAddr(parseAddr(a)), label: formatAddr(parseAddr(a)) }));
    return <Segmented value={current} options={options} onChange={onChange} disabled={disabled} size={size} keepCase aria-label="I2C address" />;
  }
  return (
    <TextField
      value={current ?? ''}
      onChange={onChange}
      size={size}
      disabled={disabled}
      maxLength={4}
      validate={(v) => (/^0x[0-7][0-9a-f]$/i.test(v) ? null : 'Use 0x08 … 0x77')}
      aria-label="I2C address"
    />
  );
}
