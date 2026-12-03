/** "Edit which settings appear": every parameter of every module with a switch to show it on the Settings tab. */
import { useMemo } from 'react';
import s from './settings.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { allPinCandidates } from '../../model/settings';
import { isPinned } from '../../model/graph';
import { Button, Dialog, Toggle } from '../components';

export function PinListDialog({ open, onOpenChange }: { open: boolean; onOpenChange(open: boolean): void }) {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const expert = useStore((st) => st.ui.mode === 'expert');
  const modules = useMemo(() => allPinCandidates(doc, catalog), [doc, catalog]);

  return (
    <Dialog
      open={open}
      onOpenChange={onOpenChange}
      wide
      title="Settings tab"
      description="Choose the parameters people should tune without opening the configuration."
      actions={<Button variant="primary" onClick={() => onOpenChange(false)}>Done</Button>}
    >
      <div className={s.pinList}>
        {modules.map((module) => (
          <section key={module.node} className={s.pinModule}>
            <h3 className="label">{module.title}</h3>
            {module.params
              .filter((p) => expert || !p.expert || isPinned(doc, module.node, p.id))
              .map((param) => (
                <label key={param.id} className={s.pinRow}>
                  <span>{param.name}</span>
                  <Toggle
                    on={isPinned(doc, module.node, param.id)}
                    onChange={() => void act('graph.toggle_pin', { node: module.node, param: param.id })}
                    aria-label={`Show ${param.name} in Settings`}
                  />
                </label>
              ))}
          </section>
        ))}
      </div>
    </Dialog>
  );
}
