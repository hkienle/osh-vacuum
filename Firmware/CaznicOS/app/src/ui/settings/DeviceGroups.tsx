/**
 * Settings › Safety and Device (proposal §5.3): the device's own settings, the same for every configuration and stored
 * at once. Safety limits are read-only in Simple mode; in Expert mode a limit that protects less than the default
 * asks first.
 */
import s from './settings.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { askUser } from '../../state/confirm';
import { Button, Field, NumberField, Select, TextField } from '../components';
import { INFO } from '../strings';
import { useExpert, useHasControl, useOnline } from '../hooks';
import type { SectionView, SettingRow } from './types';
import type { SysGetResult } from '../../protocol/messages';

type Change = Parameters<typeof act<'device.set_settings'>>[1];

const CELL_OPTIONS = [
  { value: 'auto', label: 'Auto' },
  ...[2, 3, 4, 5, 6, 7, 8].map((n) => ({ value: String(n), label: `${n}S` })),
];

/** The firmware's defaults (services/storage.c); going past them protects less. */
const SAFE = { current_a: 20, cell_min_v: 3.0, ntc_max_c: 80 };

const BLE_OPTIONS = [
  { value: 'always', label: 'Visible always' },
  { value: 'button', label: 'Visible for 2 minutes after PLUS + MINUS' },
  { value: 'off', label: 'Never (USB only)' },
];

function useDeviceState() {
  const settings = useStore((st) => st.device.settings);
  const online = useOnline();
  const control = useHasControl();
  const status = !settings
    ? 'Connect a device to see its settings'
    : !online
      ? 'Last known values · connect to change'
      : control
        ? 'Stored on the device at once, for every configuration'
        : 'Another app controls the device';
  return { settings, disabled: !online || !control, status };
}

const set = (change: Change) => void act('device.set_settings', change);

/** Asks before a limit is set past its default, then stores it. */
async function setLimit(change: Change, what: string, past: boolean): Promise<void> {
  if (past) {
    const ok = await askUser({
      title: `Protect less than the default?`,
      body: `${what} goes past the default the board was designed for. Only do this if the motor, battery and wiring are rated for it.`,
      confirm: 'Change',
      danger: true,
    });
    if (!ok) return;
  }
  set(change);
}

export function useSafetySection(): SectionView {
  const { settings, disabled, status } = useDeviceState();
  const expert = useExpert();
  const fixed = disabled || !expert;
  const rows: SettingRow[] = settings ? safetyRows(settings.protect, fixed) : [];
  return {
    id: 'safety',
    title: 'Safety',
    status,
    lead: !expert ? (
      <div className={s.line}>
        <span className="muted">Change these in Expert mode.</span>
        <Button size="s" onClick={() => void act('ui.set_mode', { mode: 'expert' })}>
          Expert mode
        </Button>
      </div>
    ) : undefined,
    groups: rows.length ? [{ key: 'protect', title: 'Limits', rows }] : [],
  };
}

function safetyRows(protect: SysGetResult['protect'], disabled: boolean): SettingRow[] {
  return [
    {
      key: 'protect.current_a',
      label: 'Current limit',
      words: 'motor amps overcurrent',
      element: (
        <Field label="Current limit" info={INFO.protectCurrent} note={`Default ${SAFE.current_a} A · the board's current sense is built for 24 A`}>
          <NumberField
            disabled={disabled}
            value={protect.current_a}
            min={1}
            max={24}
            step={0.5}
            unit="A"
            onChange={(v) => void setLimit({ protect: { current_a: v } }, `A current limit of ${v} A`, v > SAFE.current_a)}
            aria-label="Current limit"
          />
        </Field>
      ),
    },
    {
      key: 'protect.cells',
      label: 'Battery cells',
      words: 'battery series',
      element: (
        <Field label="Battery cells" info={INFO.protectCells} note="The cut-off below counts per cell">
          <Select
            disabled={disabled}
            value={String(protect.cells)}
            options={CELL_OPTIONS}
            onChange={(v) => set({ protect: { cells: v === 'auto' ? 'auto' : Number(v) } })}
            aria-label="Battery cells"
          />
        </Field>
      ),
    },
    {
      key: 'protect.cell_min_v',
      label: 'Stop below',
      words: 'battery undervoltage cut-off',
      element: (
        <Field label="Stop below" info={INFO.protectCellMin} note={`Default ${SAFE.cell_min_v.toFixed(1)} V per cell · lower drains Li-ion cells too far`}>
          <NumberField
            disabled={disabled}
            value={protect.cell_min_v}
            min={2.5}
            max={3.7}
            step={0.05}
            unit="V/cell"
            onChange={(v) => void setLimit({ protect: { cell_min_v: v } }, `A cut-off of ${v} V per cell`, v < SAFE.cell_min_v)}
            aria-label="Stop below"
          />
        </Field>
      ),
    },
    {
      key: 'protect.ntc_max_c',
      label: 'Temperature limit',
      words: 'temperature ntc overheat',
      element: (
        <Field label="Temperature limit" info={INFO.protectTemp} note={`Default ${SAFE.ntc_max_c} °C`}>
          <NumberField
            disabled={disabled}
            value={protect.ntc_max_c}
            min={40}
            max={120}
            step={1}
            unit="°C"
            onChange={(v) => void setLimit({ protect: { ntc_max_c: v } }, `A temperature limit of ${v} °C`, v > SAFE.ntc_max_c)}
            aria-label="Temperature limit"
          />
        </Field>
      ),
    },
  ];
}

export function useDeviceSection(): SectionView {
  const { settings, disabled, status } = useDeviceState();
  const hello = useStore((st) => st.device.hello);
  const configCount = useStore((st) => st.configs.items.length);
  const expert = useExpert();
  const online = useOnline();
  const control = useHasControl();
  const rows: SettingRow[] = [];
  if (settings) {
    rows.push(
      {
        key: 'name',
        label: 'Name',
        words: 'device bluetooth name',
        element: (
          <Field label="Name" info={INFO.deviceName}>
            <TextField disabled={disabled} value={settings.name} maxLength={24} onChange={(v) => set({ name: v })} validate={(v) => (v.trim() ? null : 'A name is needed')} aria-label="Device name" />
          </Field>
        ),
      },
      {
        key: 'ble.mode',
        label: 'Bluetooth',
        words: 'ble wireless visible',
        element: (
          <Field label="Bluetooth" info={INFO.bleMode}>
            <Select disabled={disabled} value={settings.ble.mode} options={BLE_OPTIONS} onChange={(mode) => set({ ble: { mode: mode as BleMode } })} aria-label="Bluetooth" />
          </Field>
        ),
      },
      {
        key: 'power.sleep_after_min',
        label: 'Sleep after',
        words: 'power standby',
        element: (
          <Field label="Sleep after" info={INFO.sleepAfter}>
            <NumberField disabled={disabled} value={settings.power.sleep_after_min} min={0} max={240} step={1} unit="min" onChange={(v) => set({ power: { sleep_after_min: v } })} aria-label="Sleep after" />
          </Field>
        ),
      },
    );
  }
  if (hello) {
    rows.push(
      {
        key: 'firmware',
        label: 'Firmware',
        words: 'version update install',
        element: (
          <Field label="Firmware">
            <span className={s.line}>
              <span className="mono">{hello.fw}</span>
              <Button size="s" disabled={!online} onClick={() => void act('ui.navigate', { panel: 'firmware' })}>
                Update…
              </Button>
            </span>
          </Field>
        ),
      },
      {
        key: 'configurations',
        label: 'Configurations',
        words: 'switch rename duplicate export import delete',
        element: (
          <Field label="Configurations">
            <span className={s.line}>
              <span>{configCount} stored</span>
              <Button size="s" disabled={!online} onClick={() => void act('ui.navigate', { panel: 'configurations' })}>
                Manage…
              </Button>
            </span>
          </Field>
        ),
      },
    );
    if (expert) {
      rows.push({
        key: 'log',
        label: 'Device log',
        words: 'log errors',
        element: (
          <Field label="Device log">
            <Button size="s" onClick={() => void act('ui.navigate', { panel: 'log' })}>
              Open
            </Button>
          </Field>
        ),
      });
    }
    rows.push({
      key: 'factory_reset',
      label: 'Factory reset',
      words: 'erase reset',
      element: (
        <Field label="Factory reset" note="Erases configurations, drivers, set values and My vacuum">
          <Button size="s" variant="danger" disabled={!online || !control} onClick={() => void act('device.factory_reset', {})}>
            Erase…
          </Button>
        </Field>
      ),
    });
  }
  return { id: 'device', title: 'Device', status, groups: rows.length ? [{ key: 'device', title: hello?.name ?? 'This device', rows }] : [] };
}

type BleMode = 'always' | 'button' | 'off';
