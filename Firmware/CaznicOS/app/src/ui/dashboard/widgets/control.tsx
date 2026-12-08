/**
 * `control`: the dashboard controls (proposal §4.2). Switch, slider and choice show their setting and change it as a
 * set value, stored on the device at once like in Settings (offline, before a device was seen: in the working
 * configuration). The button holds its block's Press input while it is pressed.
 */
import { useEffect, useMemo, useRef, useState, type KeyboardEvent } from 'react';
import s from './widgets.module.css';
import { act } from '../../../api';
import { useStore } from '../../../state/store';
import { useLiveValue } from '../../../state/live';
import { deriveSettings } from '../../../model/settings';
import { ParamField } from '../../params/ParamField';
import { useHasControl, useOnline } from '../../hooks';
import { APPLY_FIRST, useApplyFirst } from '../../settings/apply-first';
import type { CompositeProps } from './registry';

export function ControlWidget({ card }: CompositeProps) {
  const hold = useStore((st) => Boolean(st.catalog.index.input(card.type, 'press')));
  return hold ? <HoldButton card={card} /> : <SettingControl card={card} />;
}

function SettingControl({ card }: CompositeProps) {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const values = useStore((st) => st.device.values);
  const hasValues = useStore((st) => Boolean(st.device.hello?.caps.includes('values')));
  const online = useOnline();
  const control = useHasControl();
  const applyFirst = useApplyFirst();
  const field = useMemo(
    () => deriveSettings(doc, catalog, values?.values).flatMap((g) => g.fields).find((f) => f.node === card.node && f.settable),
    [doc, catalog, values, card.node],
  );
  if (!field) return <p className={s.hint}>Pin its value in Settings to change it here.</p>;
  const offline = !(online && hasValues) && Boolean(values);
  const waits = online && hasValues && applyFirst.has(field.key);
  return (
    <ParamField
      param={field.param}
      label={field.label}
      value={field.value}
      stacked
      slider
      disabled={offline || (online && !control) || waits}
      note={offline ? 'Connect to change it' : waits ? <span className={s.applyFirst}>{APPLY_FIRST}</span> : undefined}
      onChange={(value) => void act('settings.set', { values: { [field.key]: value } })}
      onLive={online && hasValues ? (value) => void act('settings.drag', { values: { [field.key]: value } }) : undefined}
    />
  );
}

function HoldButton({ card }: CompositeProps) {
  const online = useOnline();
  const control = useHasControl();
  const down = useLiveValue(`${card.node}.down`) === true;
  const [holding, setHolding] = useState(false);
  const held = useRef(false);
  const enabled = online && control;

  const press = () => {
    if (!enabled || held.current) return;
    held.current = true;
    setHolding(true);
    void act('live.control_down', { node: card.node });
  };
  const release = () => {
    if (!held.current) return;
    held.current = false;
    setHolding(false);
    void act('live.control_up', { node: card.node });
  };

  // A hold must never outlive the button: let go when the view changes or the window hides.
  useEffect(() => {
    const letGo = () => {
      if (!held.current) return;
      held.current = false;
      setHolding(false);
      void act('live.control_up', { node: card.node });
    };
    const onVisibility = () => {
      if (document.hidden) letGo();
    };
    document.addEventListener('visibilitychange', onVisibility);
    window.addEventListener('blur', letGo);
    return () => {
      document.removeEventListener('visibilitychange', onVisibility);
      window.removeEventListener('blur', letGo);
      letGo();
    };
  }, [card.node]);

  const onKeyDown = (e: KeyboardEvent) => {
    if ((e.key === ' ' || e.key === 'Enter') && !e.repeat) {
      e.preventDefault();
      press();
    }
  };
  const onKeyUp = (e: KeyboardEvent) => {
    if (e.key === ' ' || e.key === 'Enter') release();
  };

  return (
    <button
      type="button"
      className={s.holdButton}
      data-lit={down || holding}
      aria-pressed={down || holding}
      disabled={!enabled}
      title={!online ? 'Connect a device to press it' : !control ? 'Another app has control of the device' : 'Hold to press'}
      onPointerDown={(e) => {
        e.currentTarget.setPointerCapture(e.pointerId);
        press();
      }}
      onPointerUp={release}
      onPointerCancel={release}
      onLostPointerCapture={release}
      onKeyDown={onKeyDown}
      onKeyUp={onKeyUp}
      onBlur={release}
    >
      {card.title}
    </button>
  );
}
