/**
 * Simulator controls (PLAN §7.9), shown only when connected to the simulator: battery and temperature, the motor
 * model, faults, time speed, and fake modules on Qwiic and J40 that answer from their driver's test vectors.
 */
import { useState } from 'react';
import { z } from 'zod';
import { Plus, X } from 'lucide-react';
import s from './device.module.css';
import { act, type InputOf } from '../../api';
import { useStore } from '../../state/store';
import { busLabel, driverBus, formatAddr, parseAddr } from '../../model/catalog';
import { useExpert, useQuery } from '../hooks';
import { Button, EmptyState, Field, IconButton, NumberField, Segmented, Select, Toggle, type SegmentedOption } from '../components';

/** `sim.get` is loosely typed on the wire; read what is there and ignore the rest. */
const SimState = z.looseObject({
  battery_v: z.number().optional(),
  ntc_c: z.number().optional(),
  motor: z.looseObject({ tacho: z.boolean().optional(), inertia_s: z.number().optional() }).optional(),
  fault: z.string().nullish(),
  speed: z.number().optional(),
  devices: z
    .array(
      z.looseObject({
        driver: z.string(),
        /** Qwiic modules: address and channel. J40 modules: bus "spi" with its chip select, or "uart". */
        addr: z.union([z.string(), z.number()]).optional(),
        mux_ch: z.number().nullish(),
        bus: z.enum(['spi', 'uart']).optional(),
        cs: z.enum(['io10', 'io2']).optional(),
      }),
    )
    .default([]),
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
// Fake modules

type SimDevice = SimState['devices'][number];

/** Where a fake module sits, for people ("Qwiic, channel 2", "J40 SPI, CS IO2") and in expert detail. */
function placeOf(d: SimDevice, expert: boolean): string {
  if (d.bus === 'uart') return 'J40 UART';
  if (d.bus === 'spi') return `J40 SPI${expert || d.cs === 'io2' ? `, CS ${(d.cs ?? 'io10').toUpperCase()}` : ''}`;
  const channel = d.mux_ch !== null && d.mux_ch !== undefined ? d.mux_ch : null;
  if (expert) return `${formatAddr(parseAddr(d.addr))}${channel !== null ? ` · mux ${channel}` : ''}`;
  return channel !== null ? `Channel ${channel}` : 'Plugged in directly';
}

function removeInput(d: SimDevice): NonNullable<SimInput['remove_device']> {
  if (d.bus === 'uart') return { uart: true };
  if (d.bus === 'spi') return { cs: d.cs ?? 'io10' };
  return { addr: formatAddr(parseAddr(d.addr)), ...(d.mux_ch !== null && d.mux_ch !== undefined ? { mux_ch: d.mux_ch } : {}) };
}

function Devices({ devices, set }: { devices: SimState['devices']; set(input: SimInput): Promise<void> }) {
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const nameOf = (id: string) => catalog.driver(id)?.name ?? id;
  return (
    <section className={s.section}>
      <h3 className="label">Devices</h3>
      <p className={s.note}>
        {expert
          ? "Fake parts answer from their driver's test vectors (the RGB matrix is a modelled chip). Scan the bus to find Qwiic parts. A part on a channel brings a PCA9546 multiplexer at 0x70 with it. J40 parts sit on the SPI bus or the UART."
          : 'Fake parts answer like the real ones. Scan the bus to find Qwiic parts. A part on a channel comes with a Qwiic hub.'}
      </p>
      {devices.length === 0 ? (
        <EmptyState text="No devices attached." />
      ) : (
        <ul className={s.list}>
          {devices.map((d) => (
            <li key={`${d.bus ?? 'i2c'}/${String(d.addr ?? d.cs ?? '')}/${d.mux_ch ?? '-'}`} className={s.row}>
              <div className={s.rowMain}>
                <span className={s.rowName}>{nameOf(d.driver)}</span>
                <span className={`${s.rowDetail} ${expert ? s.mono : ''}`}>
                  {expert ? `drv:${d.driver} · ` : ''}
                  {placeOf(d, expert)}
                </span>
              </div>
              <div className={s.rowActions}>
                <IconButton label="Detach" icon={<X size={14} strokeWidth={1.5} />} onClick={() => void set({ remove_device: removeInput(d) })} />
              </div>
            </li>
          ))}
        </ul>
      )}
      <AttachDevice onAttach={(device) => set({ add_device: device })} />
    </section>
  );
}

/** Where a fake part is plugged in: the main bus, or a multiplexer channel (the simulator then adds a PCA9546). */
const CHANNELS = [{ value: 'none', label: 'Direct' }, ...[0, 1, 2, 3].map((ch) => ({ value: String(ch), label: `Channel ${ch}` }))];
const CHIP_SELECTS = [
  { value: 'io10', label: 'CS IO10' },
  { value: 'io2', label: 'CS IO2' },
];

/**
 * Simple mode attaches a part at its first address (or its driver's chip select); Expert mode can pick another
 * address or chip select (two equal parts). J40 parts have no channel.
 */
function AttachDevice({ onAttach }: { onAttach(device: NonNullable<SimInput['add_device']>): Promise<void> }) {
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const parts = catalog.moduleTypes.flatMap((d) =>
    d.driver ? [{ value: d.driver.id, label: driverBus(d.driver) === 'i2c' ? d.name : `${d.name} (${busLabel(driverBus(d.driver))})` }] : [],
  );
  const [driver, setDriver] = useState<string | undefined>(undefined);
  const [addr, setAddr] = useState<string | undefined>(undefined);
  const [cs, setCs] = useState<string | undefined>(undefined);
  const [channel, setChannel] = useState('none');
  const info = driver ? catalog.driver(driver)?.driver : undefined;
  const bus = driverBus(info);
  const addresses = (info?.i2c?.addr ?? []).map((a) => formatAddr(parseAddr(a)));
  const chosenAddr = addr && addresses.includes(addr) ? addr : addresses[0];
  const ownCs = info?.spi?.dc ? undefined : (info?.spi?.cs ?? 'io10');  // with D/C on IO2 the chip select is fixed
  const chosenCs = (cs ?? ownCs) as 'io10' | 'io2' | undefined;
  const ready = Boolean(driver) && (bus !== 'i2c' || Boolean(chosenAddr));
  const device = (): NonNullable<SimInput['add_device']> | null => {
    if (!driver) return null;
    if (bus === 'uart') return { driver };
    if (bus === 'spi') return { driver, ...(chosenCs ? { cs: chosenCs } : {}) };
    return chosenAddr ? { driver, addr: chosenAddr, ...(channel === 'none' ? {} : { mux_ch: Number(channel) }) } : null;
  };

  return (
    <div className={s.form} data-cols={expert ? '3' : '2'}>
      <label className={s.formField}>
        <span className="label">Part</span>
        <Select value={driver} options={parts} onChange={setDriver} size="s" placeholder="Choose" aria-label="Part" />
      </label>
      {expert && bus === 'spi' && ownCs && (
        <label className={s.formField}>
          <span className="label">Chip select</span>
          <Select value={chosenCs} options={CHIP_SELECTS} onChange={setCs} size="s" keepCase aria-label="Chip select" />
        </label>
      )}
      {expert && (bus === 'i2c' || !bus) && (
        <label className={s.formField}>
          <span className="label">Address</span>
          <Select
            value={chosenAddr}
            options={addresses.map((a) => ({ value: a, label: a }))}
            onChange={setAddr}
            size="s"
            disabled={!driver}
            keepCase
            aria-label="Address"
          />
        </label>
      )}
      {expert && bus === 'spi' && !ownCs && <span className={s.note}>Display on CS IO10, D/C on IO2</span>}
      <label className={s.formField}>
        <span className="label">Plugged into</span>
        {bus === 'spi' || bus === 'uart' ? (
          <span className={s.note}>{busLabel(bus)}</span>
        ) : (
          <Select value={channel} options={CHANNELS} onChange={setChannel} size="s" aria-label="Plugged into" />
        )}
      </label>
      <Button
        size="s"
        disabled={!ready}
        onClick={() => {
          const d = device();
          if (d) void onAttach(d);
        }}
      >
        <Plus size={14} strokeWidth={1.5} /> Attach
      </Button>
    </div>
  );
}
