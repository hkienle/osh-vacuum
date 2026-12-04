/** The device's own settings (not part of a configuration): Protection, Power, Device. Stored immediately. */
import s from './settings.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { Field, NumberField, Segmented, Select, TextField } from '../components';
import { INFO } from '../strings';
import { useHasControl } from '../hooks';
import type { ReactNode } from 'react';

type Change = Parameters<typeof act<'device.set_settings'>>[1];

const CELL_OPTIONS = [
  { value: 'auto', label: 'Auto' },
  ...[2, 3, 4, 5, 6, 7, 8].map((n) => ({ value: String(n), label: `${n}S` })),
];

export function DeviceGroups() {
  const settings = useStore((st) => st.device.settings);
  const control = useHasControl();
  if (!settings) return null;
  const set = (change: Change) => void act('device.set_settings', change);
  const disabled = !control;

  return (
    <>
      <p className={s.note}>{control ? 'Stored on the device right away, for every configuration.' : 'Another app controls the device: settings are shown, not changeable.'}</p>
      <Group title="Protection">
        <Field label="Current limit" info={INFO.protectCurrent}>
          <NumberField disabled={disabled} value={settings.protect.current_a} min={1} max={24} step={0.5} unit="A" onChange={(v) => set({ protect: { current_a: v } })} aria-label="Current limit" />
        </Field>
        <Field label="Battery cells" info={INFO.protectCells}>
          <Select
            disabled={disabled}
            value={String(settings.protect.cells)}
            options={CELL_OPTIONS}
            onChange={(v) => set({ protect: { cells: v === 'auto' ? 'auto' : Number(v) } })}
            aria-label="Battery cells"
          />
        </Field>
        <Field label="Stop below" info={INFO.protectCellMin}>
          <NumberField disabled={disabled} value={settings.protect.cell_min_v} min={2.5} max={3.7} step={0.05} unit="V/cell" onChange={(v) => set({ protect: { cell_min_v: v } })} aria-label="Stop below" />
        </Field>
        <Field label="Temperature limit" info={INFO.protectTemp}>
          <NumberField disabled={disabled} value={settings.protect.ntc_max_c} min={40} max={120} step={1} unit="°C" onChange={(v) => set({ protect: { ntc_max_c: v } })} aria-label="Temperature limit" />
        </Field>
      </Group>
      <Group title="Power">
        <Field label="Sleep after" info={INFO.sleepAfter}>
          <NumberField disabled={disabled} value={settings.power.sleep_after_min} min={0} max={240} step={1} unit="min" onChange={(v) => set({ power: { sleep_after_min: v } })} aria-label="Sleep after" />
        </Field>
      </Group>
      <Group title="Device">
        <Field label="Name" info={INFO.deviceName}>
          <TextField disabled={disabled} value={settings.name} maxLength={24} onChange={(v) => set({ name: v })} validate={(v) => (v.trim() ? null : 'A name is needed')} aria-label="Device name" />
        </Field>
        <Field label="Bluetooth" info={INFO.bleMode}>
          <Segmented
            disabled={disabled}
            value={settings.ble.mode as BleMode}
            options={[
              { value: 'always', label: 'Always' },
              { value: 'button', label: 'Button' },
              { value: 'off', label: 'Off' },
            ]}
            onChange={(mode) => set({ ble: { mode } })}
            aria-label="Bluetooth"
          />
        </Field>
      </Group>
    </>
  );
}

type BleMode = 'always' | 'button' | 'off';

function Group({ title, children }: { title: string; children: ReactNode }) {
  return (
    <section className={s.group} aria-label={title}>
      <h2 className={`label ${s.groupTitle}`}>{title}</h2>
      <div className={s.fields}>{children}</div>
    </section>
  );
}
