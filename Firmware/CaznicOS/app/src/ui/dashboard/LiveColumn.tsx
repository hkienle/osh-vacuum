/**
 * The fixed vitals on the left of the dashboard: battery, motor, temperature, state (PLAN §9.5). Always the same four
 * blocks in the same place, so the eye learns where to look.
 */
import type { ReactNode } from 'react';
import s from './dashboard.module.css';
import { useStore } from '../../state/store';
import { useLiveValue } from '../../state/live';
import { Badge, Cells, Meter, Readout, type Tone } from '../components';
import { useExpert } from '../hooks';
import { batteryEstimate } from '../battery';
import { faultLabel } from '../faults';
import { formatNumber } from '../format';
import { MOTOR_ACTIVE } from './board/usage';
import type { SysFrame } from '../../protocol/messages';

export function LiveColumn() {
  return (
    <aside className={s.live} aria-label="Live values">
      <BatteryBlock />
      <MotorBlock />
      <TemperatureBlock />
      <StateBlock />
    </aside>
  );
}

function Block({ title, aside, children }: { title: string; aside?: ReactNode; children: ReactNode }) {
  return (
    <section className={s.block} aria-label={title}>
      <header className={s.blockHead}>
        <h2 className="label">{title}</h2>
        {aside}
      </header>
      {children}
    </section>
  );
}

const num = (value: number | null | undefined, decimals: number): string | null =>
  value === null || value === undefined || !Number.isFinite(value) ? null : formatNumber(value, decimals);

// ---------------------------------------------------------------------------------------------------------------------

function BatteryBlock() {
  const expert = useExpert();
  const bat = useStore((st) => st.device.sys?.bat);
  const cells = useStore((st) => st.device.settings?.protect.cells);
  const cellMin = useStore((st) => st.device.settings?.protect.cell_min_v ?? 3.0);
  const onUsb = !bat || bat.v === null || bat.src === 'usb';
  const estimate = onUsb ? null : batteryEstimate(bat.v!, cells, cellMin);

  if (onUsb || !estimate) {
    return (
      <Block title="Battery">
        <Readout value={null} size="l" />
        <p className={s.note}>No battery. USB powers the logic only; motor and brush stay off.</p>
      </Block>
    );
  }
  const percent = Math.round(estimate.fraction * 100);
  return (
    <Block title="Battery">
      <div className={s.pair}>
        <Readout value={num(bat.v, 1)} unit="V" size="l" />
        <Readout value={String(percent)} unit="%" size="l" />
      </div>
      <Cells count={10} on={Math.ceil(estimate.fraction * 10)} label="Battery charge" />
      {expert && <span className={s.detail}>{`${estimate.cells}S · ${formatNumber(bat.v! / estimate.cells, 2)} V per cell`}</span>}
    </Block>
  );
}

// ---------------------------------------------------------------------------------------------------------------------

const MOTOR_STATE: Record<string, { label: string; tone: Tone }> = {
  off: { label: 'off', tone: 'neutral' },
  starting: { label: 'starting', tone: 'accent' },
  running: { label: 'running', tone: 'accent' },
  stopping: { label: 'stopping', tone: 'neutral' },
  fault: { label: 'fault', tone: 'error' },
};

function MotorBlock() {
  const motorNode = useStore((st) => st.graph.doc.nodes.find((n) => n.type === 'motor')?.id ?? null);
  const state = useStore((st) => st.device.sys?.motor ?? 'off');
  const bat = useStore((st) => st.device.sys?.bat);
  const rpm = useLiveValue(motorNode && `${motorNode}.rpm`);
  const level = useLiveValue(motorNode && `${motorNode}.level`);

  if (!motorNode) {
    return (
      <Block title="Motor">
        <p className={s.note}>Not in this configuration.</p>
      </Block>
    );
  }
  const badge = MOTOR_STATE[state] ?? { label: state, tone: 'neutral' as const };
  const running = MOTOR_ACTIVE.has(state);
  // The power monitor measures motor and brush together; on USB power there is nothing to measure.
  const current = bat?.src === 'usb' ? null : bat?.i;
  const power = current != null && bat?.v != null ? current * bat.v : null;
  const levelValue = typeof level === 'number' ? level : null;
  return (
    <Block title="Motor" aside={<Badge tone={badge.tone}>{badge.label}</Badge>}>
      <Readout value={num(typeof rpm === 'number' ? rpm : null, 0)} unit="rpm" size="l" />
      <div className={s.levelRow}>
        <Meter fraction={levelValue === null ? 0 : levelValue / 100} tone={running ? 'accent' : undefined} label="Motor level" />
        <span className="value">{levelValue === null ? '--' : `${formatNumber(levelValue, 0)} %`}</span>
      </div>
      <span className={s.detail}>
        {`${num(current, 1) ?? '--'} A · ${num(power, 0) ?? '--'} W`}
      </span>
    </Block>
  );
}

// ---------------------------------------------------------------------------------------------------------------------

function TemperatureBlock() {
  const expert = useExpert();
  const temp = useStore((st) => st.device.sys?.temp);
  const limit = useStore((st) => st.device.settings?.protect.ntc_max_c);
  const probe = temp?.ntc ?? null;
  const board = temp?.chip ?? null;
  const main = probe ?? board;
  const fraction = probe !== null && limit ? probe / limit : null;
  return (
    <Block title="Temperature">
      <div className={s.pair}>
        <Readout value={num(main, 0)} unit="°C" size="l" />
        <span className={s.detail}>{probe !== null ? 'probe' : 'board'}</span>
      </div>
      {fraction !== null && <Meter fraction={fraction} tone={fraction > 0.9 ? 'error' : fraction > 0.75 ? 'warn' : undefined} label="Temperature against the limit" />}
      {expert && (
        <span className={s.detail}>
          {[
            probe !== null && board !== null ? `board ${formatNumber(board, 0)} °C` : null,
            temp?.ina != null ? `power stage ${formatNumber(temp.ina, 0)} °C` : null,
            limit ? `limit ${limit} °C` : null,
          ]
            .filter(Boolean)
            .join(' · ')}
        </span>
      )}
    </Block>
  );
}

// ---------------------------------------------------------------------------------------------------------------------

/** One word for what the device does right now, from the most to the least urgent. */
export function deviceState(sys: SysFrame | null): { label: string; tone: Tone } {
  if (!sys) return { label: '--', tone: 'neutral' };
  if (sys.safety.stopped) return { label: 'stopped', tone: 'solid-error' };
  if (sys.safety.faults.length) return { label: 'fault', tone: 'error' };
  if (sys.preview && !sys.safety.armed) return { label: 'preview · outputs off', tone: 'warn' };
  if (MOTOR_ACTIVE.has(sys.motor)) return { label: 'running', tone: 'accent' };
  return { label: 'ready', tone: 'ok' };
}

function StateBlock() {
  const expert = useExpert();
  const sys = useStore((st) => st.device.sys);
  const state = deviceState(sys);
  return (
    <Block title="State">
      <span className={s.stateWord} data-tone={state.tone}>
        {state.label}
      </span>
      {sys?.safety.stopped && <p className={s.note}>Motor and brush are blocked. Release with STOPPED · RESET in the header.</p>}
      {sys?.safety.faults.map((code) => (
        <p key={code} className={s.fault}>
          <span>{faultLabel(code).name}</span>
          <span className="muted">{faultLabel(code).clears}</span>
        </p>
      ))}
      {expert && sys && (
        <span className={s.detail}>
          {[
            sys.tick_us != null ? `loop ${sys.tick_us} µs` : null,
            sys.tick_max_us != null ? `max ${sys.tick_max_us} µs` : null,
            sys.i2c_err != null ? `I2C errors ${sys.i2c_err}` : null,
          ]
            .filter(Boolean)
            .join(' · ')}
        </span>
      )}
    </Block>
  );
}
