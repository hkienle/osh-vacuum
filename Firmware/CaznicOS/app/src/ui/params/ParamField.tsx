/**
 * One parameter as a Field with the right control for its type (PLAN §9.4). Used by the editor's inspector, inline
 * on nodes, and by the Settings tab, so a parameter looks and behaves the same everywhere.
 */
import type { ReactNode } from 'react';
import type { ParamDesc, ParamValue } from '../../protocol/messages';
import { ColorField, Field, ListField, NumberField, Segmented, Select, Slider, TextField, Toggle } from '../components';
import { paramIssue } from '../../model/validate';
import { formatAddr, parseAddr } from '../../model/catalog';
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
  pin?: { pinned: boolean; onToggle(): void } | undefined;
  disabled?: boolean;
  /** Addresses offered for `addr` parameters (from the driver descriptor). */
  addresses?: readonly string[] | undefined;
  /** A muted line under the control (where the value comes from). */
  note?: ReactNode;
  /** Small buttons after the control ("Reset"). */
  actions?: ReactNode;
}

export function ParamField({ param, value, onChange, label, stacked, slider, pin, disabled, addresses, note, actions }: ParamFieldProps) {
  const issue = value === undefined ? null : paramIssue(param, value);
  return (
    <Field label={label ?? param.name} info={param.info} error={issue} stacked={stacked} pin={pin} note={note}>
      <ParamControl param={param} value={value} onChange={onChange} slider={slider} disabled={disabled} addresses={addresses} invalid={Boolean(issue)} />
      {actions}
    </Field>
  );
}

interface ControlProps {
  param: ParamDesc;
  value: ParamValue | undefined;
  onChange(value: ParamValue): void;
  slider?: boolean | undefined;
  disabled?: boolean | undefined;
  invalid?: boolean;
  addresses?: readonly string[] | undefined;
  size?: 'm' | 's';
}

/** The bare control for a parameter type, without label (also used inline on nodes). */
export function ParamControl({ param, value, onChange, slider, disabled, invalid, addresses, size = 'm' }: ControlProps) {
  const label = param.name;
  switch (param.type) {
    case 'num': {
      const number = typeof value === 'number' ? value : undefined;
      const field = (
        <NumberField value={number} onChange={onChange} min={param.min} max={param.max} step={param.step} unit={param.unit} disabled={disabled} invalid={invalid} size={size} aria-label={label} />
      );
      if (!slider || param.min === undefined || param.max === undefined) return field;
      return (
        <span className={s.sliderRow}>
          <Slider value={number} onChange={onChange} min={param.min} max={param.max} step={param.step} disabled={disabled} aria-label={label} />
          {field}
        </span>
      );
    }
    case 'bool':
      return <Toggle on={value === true} onChange={onChange} disabled={disabled} aria-label={label} />;
    case 'enum': {
      const options = (param.options ?? []).map((o) => ({ value: String(o.v), label: o.label }));
      const current = value === undefined ? undefined : String(value);
      // Option values may be numbers on the wire; give back the original type.
      const pick = (v: string) => onChange(param.options?.find((o) => String(o.v) === v)?.v ?? v);
      return options.length <= 4 && options.every((o) => o.label.length <= 10) ? (
        <Segmented value={current} options={options} onChange={pick} disabled={disabled} size={size} aria-label={label} />
      ) : (
        <Select value={current} options={options} onChange={pick} disabled={disabled} size={size} aria-label={label} />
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
