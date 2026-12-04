/**
 * Bottom bar: the hardware as controls (PLAN §9.5). The three buttons look like the physical ones and can be held
 * (pointer down = held, tagged "virtual"); they light when the real button is pressed. The LED strip is mirrored
 * pixel by pixel. OUTPUTS ARMED appears only during a preview, when motor and brush are held off.
 */
import { useEffect, useMemo, useRef, useState, type KeyboardEvent } from 'react';
import s from './dashboard.module.css';
import { useStore } from '../../state/store';
import { useLivePixels, useLiveValue } from '../../state/live';
import { act } from '../../api';
import { InfoDot, Toggle, Tooltip } from '../components';
import { useHasControl, useOnline } from '../hooks';
import { INFO } from '../strings';
import type { ConfigDoc } from '../../protocol/messages';
import type { CatalogIndex } from '../../model/catalog';
import { armSentence, configReach, type ConfigReach } from '../../model/reach';

type ButtonId = 'trig' | 'plus' | 'minus';
const BUTTONS: { id: ButtonId; label: string; glyph: string }[] = [
  { id: 'trig', label: 'TRIG', glyph: 'TRIG' },
  { id: 'plus', label: 'PLUS', glyph: '+' },
  { id: 'minus', label: 'MINUS', glyph: '−' },
];

export function HardwareControls() {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const used = usedResources(doc, catalog);
  return (
    <footer className={s.controls} aria-label="Hardware controls">
      {/* On a phone the arm switch gets a line of its own above this row, which scrolls sideways. */}
      <div className={s.controlsRow}>
        <span className="label">Controls</span>
        <div className={s.buttons}>
          {BUTTONS.map((b) => (
            <HardwareButton key={b.id} id={b.id} label={b.label} glyph={b.glyph} inConfig={used.has(`btn:${b.id}`)} />
          ))}
        </div>
        <LedMirror inConfig={[...used].some((r) => r.startsWith('led:'))} />
        <BrushLamp inConfig={used.has('brush')} />
      </div>
      <ArmSwitch />
    </footer>
  );
}

/** Resources claimed by the configuration ("btn:trig", "brush", "led:0+10", …). */
function usedResources(doc: ConfigDoc, catalog: CatalogIndex): Set<string> {
  return new Set(doc.nodes.flatMap((node) => catalog.resources(node)));
}

// ---------------------------------------------------------------------------------------------------------------------

function HardwareButton({ id, label, glyph, inConfig }: { id: ButtonId; label: string; glyph: string; inConfig: boolean }) {
  const online = useOnline();
  const control = useHasControl();
  const pressed = useLiveValue(`@btn:${id}`) === true;
  const remote = useLiveValue(`@vbtn:${id}`) === true;
  const [holding, setHolding] = useState(false);
  const held = useRef(false);
  const enabled = online && control && inConfig;

  const down = () => {
    if (!enabled || held.current) return;
    held.current = true;
    setHolding(true);
    void act('live.button_down', { button: id });
  };
  const up = () => {
    if (!held.current) return;
    held.current = false;
    setHolding(false);
    void act('live.button_up', { button: id });
  };

  // A hold must never outlive the button: let go when the view changes (tab switch, Follow AI) or the window hides.
  useEffect(() => {
    const letGo = () => {
      if (!held.current) return;
      held.current = false;
      setHolding(false);
      void act('live.button_up', { button: id });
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
  }, [id]);

  const onKeyDown = (e: KeyboardEvent) => {
    if ((e.key === ' ' || e.key === 'Enter') && !e.repeat) {
      e.preventDefault();
      down();
    }
  };
  const onKeyUp = (e: KeyboardEvent) => {
    if (e.key === ' ' || e.key === 'Enter') up();
  };

  const reason = !inConfig ? `${label} is not used by this configuration.` : !control ? 'Another app has control of the device.' : null;
  return (
    <Tooltip content={reason ?? `Hold to press ${label}.`}>
      <button
        type="button"
        className={s.hwButton}
        data-lit={pressed || holding}
        aria-pressed={pressed || holding}
        aria-label={label}
        disabled={!enabled}
        onPointerDown={(e) => {
          e.currentTarget.setPointerCapture(e.pointerId);
          down();
        }}
        onPointerUp={up}
        onPointerCancel={up}
        onLostPointerCapture={up}
        onKeyDown={onKeyDown}
        onKeyUp={onKeyUp}
        onBlur={up}
      >
        <span className={s.hwCap} />
        <span className={s.hwLabel}>{glyph}</span>
        {(holding || remote) && <span className={s.virtualTag}>virtual</span>}
      </button>
    </Tooltip>
  );
}

// ---------------------------------------------------------------------------------------------------------------------

/** Pixels beyond this many are drawn thinner, so a long strip still fits the bar. */
const MAX_WIDE_PIXELS = 24;

function LedMirror({ inConfig }: { inConfig: boolean }) {
  const pixels = useLivePixels();
  if (!inConfig) {
    return (
      <span className={s.controlGroup} data-off>
        <span className="label">LED</span>
        <span className="muted">not used</span>
      </span>
    );
  }
  return (
    <span className={s.controlGroup}>
      <span className="label">LED</span>
      <span className={s.strip} data-dense={pixels.length > MAX_WIDE_PIXELS} role="img" aria-label={`LED strip, ${pixels.filter((p) => p.slice(1) !== '000000').length} of ${pixels.length} lit`}>
        {pixels.length === 0 ? <span className="muted">--</span> : pixels.map((colour, i) => <Pixel key={i} colour={colour} />)}
      </span>
    </span>
  );
}

function Pixel({ colour }: { colour: string }) {
  const dark = colour.slice(1) === '000000';
  return <span className={s.pixel} data-dark={dark} style={dark ? undefined : { background: colour }} />;
}

function BrushLamp({ inConfig }: { inConfig: boolean }) {
  const on = useStore((st) => Boolean(st.device.sys?.rails.brush));
  return (
    <span className={s.controlGroup} data-off={!inConfig || undefined}>
      <span className="label">Brush</span>
      {inConfig ? <span className={s.lamp} data-on={on} role="img" aria-label={on ? 'Brush on' : 'Brush off'} /> : <span className="muted">not used</span>}
    </span>
  );
}

function ArmSwitch() {
  const preview = useStore((st) => st.graph.preview);
  const armed = useStore((st) => Boolean(st.device.sys?.safety.armed));
  const nodes = useStore((st) => st.graph.doc.nodes);
  const catalog = useStore((st) => st.catalog.index);
  const online = useOnline();
  const info = useMemo(() => armInfo(configReach(nodes, catalog)), [nodes, catalog]);
  if (!preview) return null;
  return (
    <span className={s.controlGroup} data-arm>
      <span className="label">Outputs armed</span>
      <InfoDot text={info} />
      <Toggle on={armed} onChange={(next) => void act('device.arm_outputs', { armed: next })} disabled={!online} aria-label="Outputs armed" />
    </span>
  );
}

/** The arm switch names what it lets move (proposal §2.5); without actuators the plain motor-and-brush text. */
function armInfo(reach: ConfigReach): string {
  const beyond = reach.moves.some((m) => m !== 'the motor' && m !== 'the brush');
  return beyond ? `${armSentence(reach)} ${INFO.outputsArmedLasts}` : INFO.outputsArmed;
}
