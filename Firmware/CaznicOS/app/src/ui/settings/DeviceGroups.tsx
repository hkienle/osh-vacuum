/**
 * Settings › Safety and Device (proposal §5.3): the device's own settings, the same for every configuration and stored
 * at once. Safety limits are read-only in Simple mode; in Expert mode a limit that protects less than the default
 * asks first.
 */
import { useState } from 'react';
import s from './settings.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { SAFE_LIMITS } from '../../api/commands/device';
import { Button, Field, NumberField, Select, TextField } from '../components';
import { INFO } from '../strings';
import { useExpert, useHasControl, useOnline } from '../hooks';
import type { SectionView, SettingRow } from './types';
import type { SysGetResult } from '../../protocol/messages';

type Change = Parameters<typeof act<'device.set_settings'>>[1];

/** The board takes 3 to 7 cells (its battery input is rated 30 V); the firmware refuses anything else. */
export const CELL_OPTIONS = [
  { value: 'auto', label: 'Auto' },
  ...[3, 4, 5, 6, 7].map((n) => ({ value: String(n), label: `${n}S` })),
];

/** What the firmware takes as a device (and Bluetooth) name: 1 to 24 printable ASCII characters. */
const DEVICE_NAME = /^[\x20-\x7e]{1,24}$/;

export function deviceNameProblem(name: string): string | null {
  if (!name.trim()) return 'A name is needed.';
  return DEVICE_NAME.test(name) ? null : 'Use at most 24 characters: plain letters (no accents), digits, spaces and punctuation.';
}

/** The firmware's defaults (services/storage.c); going past them protects less, and device.set_settings asks first. */
const SAFE = SAFE_LIMITS;

export const BLE_OPTIONS = [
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
  // Firmware before the peak limit has neither setting: its current limit cut at once.
  const peak: SettingRow[] =
    protect.peak_a === undefined || protect.peak_ms === undefined
      ? []
      : [
          {
            key: 'protect.peak_a',
            label: 'Peak limit',
            words: 'motor amps overcurrent peak start inrush short circuit',
            element: (
              <Field label="Peak limit" info={INFO.protectPeak} note={`Default ${SAFE.peak_a} A · not below the current limit`}>
                <NumberField
                  disabled={disabled}
                  value={protect.peak_a}
                  min={Math.max(1, protect.current_a)}
                  max={35}
                  step={0.5}
                  unit="A"
                  onChange={(v) => set({ protect: { peak_a: v } })}
                  aria-label="Peak limit"
                />
              </Field>
            ),
          },
          {
            key: 'protect.peak_ms',
            label: 'Peaks allowed for',
            words: 'motor overcurrent start time delay',
            element: (
              <Field label="Peaks allowed for" info={INFO.protectPeakMs} note={`Default ${SAFE.peak_ms} ms · between the current limit and the peak limit`}>
                <NumberField
                  disabled={disabled}
                  value={protect.peak_ms}
                  min={0}
                  max={2000}
                  step={50}
                  unit="ms"
                  onChange={(v) => set({ protect: { peak_ms: v } })}
                  aria-label="Peaks allowed for"
                />
              </Field>
            ),
          },
        ];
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
            onChange={(v) => set({ protect: { current_a: v } })}
            aria-label="Current limit"
          />
        </Field>
      ),
    },
    ...peak,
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
            onChange={(v) => set({ protect: { cell_min_v: v } })}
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
            onChange={(v) => set({ protect: { ntc_max_c: v } })}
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
  const [nameProblem, setNameProblem] = useState<string | null>(null);
  const rows: SettingRow[] = [];
  if (settings) {
    rows.push(
      {
        key: 'name',
        label: 'Name',
        words: 'device bluetooth name',
        element: (
          <Field label="Name" info={INFO.deviceName} error={nameProblem}>
            <TextField
              className={s.nameField}
              disabled={disabled}
              value={settings.name}
              maxLength={24}
              // A refused name goes back to the stored one; the header and this group show the new one once stored.
              onChange={(v) => act('device.set_settings', { name: v }).then((stored) => stored !== undefined)}
              validate={deviceNameProblem}
              onProblem={setNameProblem}
              aria-label="Device name"
            />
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
              <span className="value">{hello.fw}</span>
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
  const name = settings?.name ?? hello?.name ?? 'This device';
  return { id: 'device', title: 'Device', status, groups: rows.length ? [{ key: 'device', title: name, rows }] : [] };
}

type BleMode = 'always' | 'button' | 'off';
