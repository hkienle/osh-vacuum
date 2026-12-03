/**
 * Settings (PLAN §9.5): "how do I tune it?". One column, groups left, fields right. First the parameters the
 * configuration pinned (they preview live and are stored with Apply), then below a rule the device's own groups
 * (Protection, Power, Device), which are stored on the device immediately.
 */
import { useMemo, useState } from 'react';
import s from './settings.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { deriveSettings } from '../../model/settings';
import { ParamField } from '../params/ParamField';
import { Button, EmptyState } from '../components';
import { useUnsaved } from '../hooks';
import { DeviceGroups } from './DeviceGroups';
import { PinListDialog } from './PinListDialog';

export default function SettingsScreen() {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const groups = useMemo(() => deriveSettings(doc, catalog), [doc, catalog]);
  const unsaved = useUnsaved();
  const [editingPins, setEditingPins] = useState(false);

  return (
    <div className={s.screen}>
      <div className={s.column}>
        <div className={s.head}>
          <span className="label">{doc.name}</span>
          <span className={s.status} data-unsaved={unsaved}>
            {unsaved ? 'Not stored · Apply to keep' : 'Everything stored'}
          </span>
        </div>

        {groups.length === 0 ? (
          <EmptyState text="This configuration has no settings." action={<Button onClick={() => setEditingPins(true)}>Choose settings</Button>} />
        ) : (
          groups.map((group) => (
            <section key={group.node} className={s.group} aria-label={group.title}>
              <h2 className={`label ${s.groupTitle}`}>{group.title}</h2>
              <div className={s.fields}>
                {group.fields.map((field) => (
                  <ParamField
                    key={field.param.id}
                    param={field.param}
                    label={field.label}
                    value={field.value}
                    slider
                    onChange={(value) => void act('settings.set', { values: { [`${field.node}.${field.param.id}`]: value } })}
                  />
                ))}
              </div>
            </section>
          ))
        )}

        {groups.length > 0 && (
          <button className={s.editPins} onClick={() => setEditingPins(true)}>
            Edit which settings appear
          </button>
        )}

        <hr className={s.rule} />
        <DeviceGroups />
      </div>
      <PinListDialog open={editingPins} onOpenChange={setEditingPins} />
    </div>
  );
}
