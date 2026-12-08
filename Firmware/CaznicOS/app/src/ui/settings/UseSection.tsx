/**
 * Settings › Use (proposal §5.3): the settings the running configuration pinned. A change is a set value, stored on
 * the device at once for this configuration; the configuration itself keeps its defaults.
 */
import { useMemo, useState } from 'react';
import s from './settings.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { formatValue } from '../../api/names';
import { deriveSettings, type SettingField } from '../../model/settings';
import { ParamField } from '../params/ParamField';
import { Button, EmptyState, Select } from '../components';
import { useHasControl, useOnline, useUnsaved } from '../hooks';
import { switchConfiguration } from '../config-actions';
import { PinListDialog } from './PinListDialog';
import { APPLY_FIRST, useApplyFirst } from './apply-first';
import type { SectionView } from './types';

/** How the Use section stores a change: as a set value, in the working graph (older firmware), or not at all. */
type Storage = 'values' | 'graph' | 'offline';

export function useUseSection(): SectionView {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const values = useStore((st) => st.device.values);
  const hasValues = useStore((st) => Boolean(st.device.hello?.caps.includes('values')));
  const configs = useStore((st) => st.configs);
  const preview = useStore((st) => st.graph.preview);
  const online = useOnline();
  const control = useHasControl();
  const unsaved = useUnsaved();
  const [editingPins, setEditingPins] = useState(false);
  const groups = useMemo(() => deriveSettings(doc, catalog, values?.values), [doc, catalog, values]);
  const applyFirst = useApplyFirst();

  const storage: Storage = online && hasValues ? 'values' : values ? 'offline' : 'graph';
  const readOnly = storage === 'offline' || (online && !control);
  // The device keeps set values for its stored active configuration, also while it previews another one.
  const stored = configs.items.find((c) => c.id === configs.active)?.name ?? configs.stored?.name ?? doc.name;
  const anySet = groups.some((g) => g.fields.some((f) => f.set));

  const status =
    storage === 'offline'
      ? 'Last known values · connect to change'
      : online && !control
        ? 'Another app controls the device'
        : storage === 'values'
          ? preview
            ? `Preview · changes are stored for “${stored}”`
            : 'Stored on the device at once'
          : unsaved
            ? 'Not stored · Apply to keep'
            : 'Everything stored';

  /** Pinned only in the unsaved changes: the device takes a set value for it after Apply. */
  const waits = (field: SettingField) => storage === 'values' && applyFirst.has(field.key);

  const note = (field: SettingField) => {
    if (storage === 'graph') return `For “${doc.name}” · stored with Apply`;
    if (!field.settable) {
      return field.param.hardware ? 'A fact of the vacuum: change it in My vacuum' : 'Changes the configuration: edit it in Configuration';
    }
    if (waits(field)) return <span className={s.applyFirst}>{APPLY_FIRST}</span>;
    return field.set ? `Changed for “${stored}” · its default is ${formatValue(field.configured, field.param)}` : `For “${stored}”`;
  };

  return {
    id: 'use',
    title: preview ? `Settings of ${doc.name} · preview` : `Settings of ${stored}`,
    status,
    lead: (
      <>
        {online && configs.items.length > 1 && (
          <div className={s.switcher}>
            <span className="muted">Configuration</span>
            <Select
              size="s"
              value={configs.active ?? undefined}
              options={configs.items.map((c) => ({ value: c.id, label: c.name }))}
              onChange={(id) => void switchConfiguration(id)}
              disabled={!control}
              aria-label="Configuration"
            />
          </div>
        )}
        {groups.length === 0 && (
          <EmptyState text="This configuration has no settings." action={<Button onClick={() => setEditingPins(true)}>Choose settings</Button>} />
        )}
      </>
    ),
    groups: groups.map((group) => ({
      key: group.node,
      title: group.title,
      rows: group.fields.map((field) => ({
        key: field.key,
        label: field.label,
        words: `${field.param.name} ${field.key}`,
        element: (
          <ParamField
            param={field.param}
            label={field.label}
            value={field.value}
            slider
            disabled={readOnly || (storage === 'values' && !field.settable) || waits(field)}
            onChange={(value) => void act('settings.set', { values: { [field.key]: value } })}
            onLive={storage === 'values' ? (value) => void act('settings.drag', { values: { [field.key]: value } }) : undefined}
            note={note(field)}
            actions={
              field.set && storage === 'values' ? (
                <Button size="s" disabled={readOnly} onClick={() => void act('settings.reset', { keys: [field.key] })}>
                  Reset
                </Button>
              ) : null
            }
          />
        ),
      })),
    })),
    footer: (
      <div className={s.actions}>
        {anySet && storage === 'values' && (
          <Button disabled={readOnly} onClick={() => void act('settings.reset', {})}>
            Reset all to defaults
          </Button>
        )}
        {groups.length > 0 && (
          <button className={s.editPins} onClick={() => setEditingPins(true)}>
            Edit which settings appear
          </button>
        )}
        <PinListDialog open={editingPins} onOpenChange={setEditingPins} />
      </div>
    ),
  };
}
