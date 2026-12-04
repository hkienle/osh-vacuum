/**
 * Configurations on the device (PLAN §9.5): which one runs, switch with one click, rename, duplicate, export, delete;
 * new and import at the top. Deleting asks in the command, so an AI's request is confirmed the same way.
 */
import { useState } from 'react';
import { Copy, Download, Pencil, Plus, Trash, Upload } from 'lucide-react';
import s from './device.module.css';
import { act } from '../../api';
import { useStore } from '../../state/store';
import type { ConfigListItem } from '../../protocol/messages';
import { useExpert, useOnline, useUnsaved } from '../hooks';
import { Badge, Button, IconButton } from '../components';
import { formatBytes } from '../format';
import { switchConfiguration } from '../config-actions';
import { NameDialog } from '../shell/NameDialog';

const ICON = { size: 14, strokeWidth: 1.5 };

type Naming = { kind: 'new' } | { kind: 'rename' | 'duplicate'; item: ConfigListItem };

/** New and imported configurations are working graphs: show them in the editor. */
const showEditor = () => act('ui.navigate', { tab: 'configuration', panel: null });

async function createConfiguration(name: string): Promise<void> {
  if (await act('configs.new', { name })) await showEditor();
}

async function importFile(): Promise<void> {
  const result = await act('configs.import_file', {});
  if (result?.opened) await showEditor();
}

export function ConfigurationsTab() {
  const items = useStore((st) => st.configs.items);
  const truncated = useStore((st) => st.configs.truncated);
  const online = useOnline();
  const [naming, setNaming] = useState<Naming | null>(null);

  return (
    <>
      <section className={s.section}>
        <div className={s.sectionHead}>
          <h3 className="label">On the device</h3>
          <div className={s.actions}>
            <Button size="s" onClick={() => setNaming({ kind: 'new' })}>
              <Plus {...ICON} /> New
            </Button>
            <Button size="s" onClick={() => void importFile()}>
              <Upload {...ICON} /> Import file
            </Button>
          </div>
        </div>
        <p className={s.note}>{online ? 'New and imported configurations open in the editor; Apply stores them here.' : 'Connect a device to see its configurations.'}</p>
        <ul className={s.list}>
          {items.map((item) => (
            <ConfigRow key={item.id} item={item} onName={(kind) => setNaming({ kind, item })} />
          ))}
        </ul>
        {truncated && <p className={s.note}>The device holds more configurations than it could list. Delete some to see the rest.</p>}
      </section>
      <ConfigNameDialog naming={naming} onClose={() => setNaming(null)} />
    </>
  );
}

function ConfigRow({ item, onName }: { item: ConfigListItem; onName(kind: 'rename' | 'duplicate'): void }) {
  const active = useStore((st) => st.configs.active === item.id);
  const editing = useStore((st) => st.graph.doc.id === item.id);
  const unsaved = useUnsaved();
  const expert = useExpert();
  const protectedReason = active ? 'The running configuration cannot be deleted.' : item.id === 'default' || item.builtin ? 'Built-in configurations cannot be deleted.' : null;

  return (
    <li className={s.row}>
      <div className={s.rowMain}>
        <div className={s.rowTitle}>
          <span className={s.rowName}>{item.name}</span>
          {active && <Badge tone="accent" dot>running</Badge>}
          {editing && unsaved && <Badge tone="warn">unsaved changes</Badge>}
        </div>
        {item.note && <span className={s.rowDetail}>{item.note}</span>}
        {expert && (
          <span className={`${s.rowDetail} ${s.mono}`}>
            {item.id}
            {item.size !== undefined ? ` · ${formatBytes(item.size)}` : ''}
          </span>
        )}
      </div>
      <div className={s.rowActions}>
        {!active && (
          <Button size="s" onClick={() => void switchConfiguration(item.id)}>
            Run
          </Button>
        )}
        <IconButton label="Rename" icon={<Pencil {...ICON} />} onClick={() => onName('rename')} />
        <IconButton label="Duplicate" icon={<Copy {...ICON} />} onClick={() => onName('duplicate')} />
        <IconButton label="Export file" icon={<Download {...ICON} />} onClick={() => void act('configs.export_file', { id: item.id })} />
        <IconButton
          label={protectedReason ?? 'Delete'}
          icon={<Trash {...ICON} />}
          disabled={Boolean(protectedReason)}
          onClick={() => void act('configs.delete', { id: item.id })}
        />
      </div>
    </li>
  );
}

function ConfigNameDialog({ naming, onClose }: { naming: Naming | null; onClose(): void }) {
  const text = {
    new: { title: 'New configuration', confirm: 'Create', initial: '' },
    rename: { title: 'Rename configuration', confirm: 'Rename', initial: naming?.kind === 'rename' ? naming.item.name : '' },
    duplicate: { title: 'Duplicate configuration', confirm: 'Duplicate', initial: naming?.kind === 'duplicate' ? `${naming.item.name} copy` : '' },
  }[naming?.kind ?? 'new'];

  const confirm = (name: string) => {
    onClose();
    if (!naming) return;
    if (naming.kind === 'new') void createConfiguration(name);
    else if (naming.kind === 'rename') void act('configs.rename', { id: naming.item.id, name });
    else void act('configs.duplicate', { id: naming.item.id, name });
  };

  return <NameDialog open={naming !== null} title={text.title} confirm={text.confirm} initial={text.initial} onCancel={onClose} onConfirm={confirm} />;
}
