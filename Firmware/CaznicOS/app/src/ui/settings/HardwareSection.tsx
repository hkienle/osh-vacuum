/**
 * Settings › My vacuum (proposal §5.3, §5.4): facts about the hardware (motor signal, LED count, battery cells …),
 * the same for every configuration and stored on the device at once. A configuration overrides one only on purpose
 * (Expert, in the editor); such overrides are named under the value.
 */
import { useMemo } from 'react';
import s from './settings.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { formatValue } from '../../api/names';
import { deriveHardware, type HardwareField } from '../../model/settings';
import { ParamField } from '../params/ParamField';
import { Button, Field } from '../components';
import { useExpert, useHasControl, useOnline } from '../hooks';
import type { SectionView, SettingGroupView } from './types';

export function useHardwareSection(): SectionView {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const known = useStore((st) => st.device.hardware !== null);
  const hasValues = useStore((st) => Boolean(st.device.hello?.caps.includes('values')));
  const bus = useStore((st) => st.device.bus);
  const online = useOnline();
  const control = useHasControl();
  const expert = useExpert();
  const groups = useMemo(() => deriveHardware(doc, catalog), [doc, catalog]);

  const editable = online && hasValues && control;
  const status = !online
    ? known
      ? 'Last known values · connect to change'
      : 'Connect a device to see its values'
    : !hasValues
      ? 'This firmware keeps no hardware profile'
      : control
        ? 'Stored on the device at once, for every configuration'
        : 'Another app controls the device';

  const note = (field: HardwareField) => {
    const override = field.overrides[0];
    if (override) {
      const more = field.overrides.length > 1 ? ` and ${field.overrides.length - 1} more` : '';
      return `“${override.title}”${more} in this configuration uses ${formatValue(override.value, field.param)} instead`;
    }
    return field.stored ? 'Every configuration' : 'Default · every configuration';
  };

  const views: SettingGroupView[] = groups.map((group) => ({
    key: group.type,
    title: group.used ? group.title : `${group.title} · not in this configuration`,
    rows: group.fields
      .filter((field) => expert || !field.param.expert)
      .map((field) => ({
        key: field.key,
        label: field.param.name,
        words: `${field.key} hardware`,
        element: (
          <ParamField
            param={field.param}
            value={field.value}
            disabled={!editable}
            onChange={(value) => void act('hardware.set', { values: { [field.key]: value } })}
            note={note(field)}
            actions={
              field.stored && editable ? (
                <Button size="s" onClick={() => void act('hardware.set', { values: { [field.key]: null } })}>
                  Default
                </Button>
              ) : null
            }
          />
        ),
      })),
  }));

  views.push({
    key: 'qwiic',
    title: 'Qwiic modules',
    rows: [
      {
        key: 'qwiic.found',
        label: 'Found on the bus',
        words: 'i2c scan sensors devices',
        element: (
          <Field label="Found on the bus" note="Qwiic modules are added in Configuration">
            <span className={s.line}>
              <span>{bus ? `${bus.found.length} at the last scan` : 'Not scanned yet'}</span>
              <Button size="s" disabled={!online} onClick={() => void act('ui.navigate', { panel: 'bus' })}>
                Show the bus
              </Button>
            </span>
          </Field>
        ),
      },
    ],
  });

  return {
    id: 'hardware',
    title: 'My vacuum',
    status,
    lead: <p className={s.note}>What is built in. Every configuration uses these values, so switching configurations never changes the motor type by accident.</p>,
    groups: views.filter((v) => v.rows.length > 0),
  };
}
