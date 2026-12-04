/**
 * Simulator controls (PLAN §7.9), shown only when connected to the simulator: battery and temperature, the motor
 * model, faults, time speed, and fake Qwiic devices that answer from their driver's test vectors.
 */
import { useState } from 'react';
import { z } from 'zod';
import { Plus, X } from 'lucide-react';
import s from './device.module.css';
import { act, type InputOf } from '../../api';
import { useStore } from '../../state/store';
import { formatAddr, parseAddr } from '../../model/catalog';
import { useExpert, useQuery } from '../hooks';
import { Button, EmptyState, Field, IconButton, NumberField, Segmented, Select, Toggle, type SegmentedOption } from '../components';

/** `sim.get` is loosely typed on the wire; read what is there and ignore the rest. */
const SimState = z.looseObject({
  battery_v: z.number().optional(),
  ntc_c: z.number().optional(),
  motor: z.looseObject({ tacho: z.boolean().optional(), inertia_s: z.number().optional() }).optional(),
  fault: z.string().nullish(),
  speed: z.number().optional(),
  devices: z.array(z.looseObject({ driver: z.string(), addr: z.union([z.string(), z.number()]), mux_ch: z.number().nullish() })).default([]),
});
type SimState = z.infer<typeof SimState>;
type SimInput = InputOf<'simulator.set'>;

type Fault = 'none' | 'overcurrent' | 'rail_3v3';

const FAULTS: SegmentedOption<Fault>[] = [
  { value: 'none', label: 'None' },
  { value: 'overcurrent', label: 'Over-current' },
  { value: 'rail_3v3', label: '3.3 V rail' },
];

export function SimulatorTab() {
  const [tick, setTick] = useState(0);
  const query = useQuery('simulator.get', {}, tick);
  const parsed = SimState.safeParse(query.data ?? {});
  const state = parsed.success ? parsed.data : null;
  const set = async (input: SimInput) => {
    await act('simulator.set', input);
    setTick((t) => t + 1);
  };

  if (query.error) return <p className={`${s.section} ${s.error}`}>{query.error}</p>;
  if (!state) return null;
  return (
    <>
      <Plant state={state} set={set} />
      <Devices devices={state.devices} set={set} />
    </>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Plant

function Plant({ state, set }: { state: SimState; set(input: SimInput): Promise<void> }) {
  return (
    <section className={s.section}>
      <h3 className="label">Plant</h3>
      <Field label="Battery" info="Open-circuit voltage; it sags under motor load.">
        <NumberField value={state.battery_v} onChange={(v) => void set({ battery_v: v })} min={0} max={40} step={0.1} unit="V" aria-label="Battery voltage" />
      </Field>
      <Field label="Temperature" info="The motor NTC; it also rises with motor power.">
        <NumberField value={state.ntc_c} onChange={(v) => void set({ ntc_c: v })} min={-20} max={150} step={1} unit="°C" aria-label="NTC temperature" />
      </Field>
      <Field label="Motor inertia" info="Time constant from signal to speed.">
        <NumberField value={state.motor?.inertia_s} onChange={(v) => void set({ motor: { inertia_s: v } })} min={0.05} max={10} step={0.05} unit="s" aria-label="Motor inertia" />
      </Field>
      <Field label="Tacho" info="Whether the simulated motor has a speed sensor.">
        <Toggle on={Boolean(state.motor?.tacho)} onChange={(on) => void set({ motor: { tacho: on } })} aria-label="Tacho" />
      </Field>
      <Field label="Fault">
        <Segmented
          value={FAULTS.find((f) => f.value === state.fault)?.value ?? 'none'}
          options={FAULTS}
          onChange={(f) => void set({ fault: f === 'none' ? null : f })}
          size="s"
          aria-label="Fault"
        />
      </Field>
      <Field label="Time speed">
        <NumberField value={state.speed ?? 1} onChange={(v) => void set({ speed: v })} min={0.1} max={10} step={0.1} unit="×" aria-label="Time speed" />
      </Field>
    </section>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Fake Qwiic devices

function Devices({ devices, set }: { devices: SimState['devices']; set(input: SimInput): Promise<void> }) {
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const nameOf = (id: string) => catalog.driver(id)?.name ?? id;
  return (
    <section className={s.section}>
      <h3 className="label">Qwiic devices</h3>
      <p className={s.note}>
        {expert
          ? "Fake parts answer from their driver's test vectors (the RGB matrix is a modelled chip). Scan the bus to find them. A part on a channel brings a PCA9546 multiplexer at 0x70 with it."
          : 'Fake parts answer like the real ones. Scan the bus to find them. A part on a channel comes with a Qwiic hub.'}
      </p>
      {devices.length === 0 ? (
        <EmptyState text="No devices attached." />
      ) : (
        <ul className={s.list}>
          {devices.map((d) => {
            const addr = formatAddr(parseAddr(d.addr));
            const route = d.mux_ch !== null && d.mux_ch !== undefined ? { mux_ch: d.mux_ch } : {};
            return (
              <li key={`${addr}/${d.mux_ch ?? '-'}`} className={s.row}>
                <div className={s.rowMain}>
                  <span className={s.rowName}>{nameOf(d.driver)}</span>
                  {expert ? (
                    <span className={`${s.rowDetail} ${s.mono}`}>
                      drv:{d.driver} · {addr}
                      {d.mux_ch !== null && d.mux_ch !== undefined ? ` · mux ${d.mux_ch}` : ''}
                    </span>
                  ) : (
                    <span className={s.rowDetail}>{d.mux_ch !== null && d.mux_ch !== undefined ? `Channel ${d.mux_ch}` : 'Plugged in directly'}</span>
                  )}
                </div>
                <div className={s.rowActions}>
                  <IconButton label="Detach" icon={<X size={14} strokeWidth={1.5} />} onClick={() => void set({ remove_device: { addr, ...route } })} />
                </div>
              </li>
            );
          })}
        </ul>
      )}
      <AttachDevice onAttach={(device) => set({ add_device: device })} />
    </section>
  );
}

/** Where a fake part is plugged in: the main bus, or a multiplexer channel (the simulator then adds a PCA9546). */
const CHANNELS = [{ value: 'none', label: 'Direct' }, ...[0, 1, 2, 3].map((ch) => ({ value: String(ch), label: `Channel ${ch}` }))];

/** Simple mode attaches a part at its first address; Expert mode can pick another one (two equal parts, one bus). */
function AttachDevice({ onAttach }: { onAttach(device: { driver: string; addr: string; mux_ch?: number }): Promise<void> }) {
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const parts = catalog.qwiicTypes.flatMap((d) => (d.driver ? [{ value: d.driver.id, label: d.name }] : []));
  const [driver, setDriver] = useState<string | undefined>(undefined);
  const [addr, setAddr] = useState<string | undefined>(undefined);
  const [channel, setChannel] = useState('none');
  const addresses = (driver ? catalog.driver(driver)?.driver?.i2c.addr ?? [] : []).map((a) => formatAddr(parseAddr(a)));
  const chosenAddr = addr && addresses.includes(addr) ? addr : addresses[0];

  return (
    <div className={s.form} data-cols={expert ? '3' : '2'}>
      <label className={s.formField}>
        <span className="label">Part</span>
        <Select value={driver} options={parts} onChange={setDriver} size="s" placeholder="Choose" aria-label="Part" />
      </label>
      {expert && (
        <label className={s.formField}>
          <span className="label">Address</span>
          <Select value={chosenAddr} options={addresses.map((a) => ({ value: a, label: a }))} onChange={setAddr} size="s" disabled={!driver} keepCase aria-label="Address" />
        </label>
      )}
      <label className={s.formField}>
        <span className="label">Plugged into</span>
        <Select value={channel} options={CHANNELS} onChange={setChannel} size="s" aria-label="Plugged into" />
      </label>
      <Button
        size="s"
        disabled={!driver || !chosenAddr}
        onClick={() => driver && chosenAddr && void onAttach({ driver, addr: chosenAddr, ...(channel === 'none' ? {} : { mux_ch: Number(channel) }) })}
      >
        <Plus size={14} strokeWidth={1.5} /> Attach
      </Button>
    </div>
  );
}
