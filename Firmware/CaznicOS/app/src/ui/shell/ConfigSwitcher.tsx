/** The configuration dropdown in the header: switch with one click, plus New, Duplicate, Import, Export, Manage. */
import { useState } from 'react';
import { DropdownMenu } from 'radix-ui';
import { Check, ChevronDown } from 'lucide-react';
import s from './shell.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { askUser } from '../../state/confirm';
import { useOnline, useUnsaved } from '../hooks';
import { NameDialog } from './NameDialog';

export function ConfigSwitcher() {
  const online = useOnline();
  const unsaved = useUnsaved();
  const items = useStore((st) => st.configs.items);
  const active = useStore((st) => st.configs.active);
  const working = useStore((st) => st.graph.doc);
  const [naming, setNaming] = useState<null | 'new' | 'duplicate'>(null);

  const switchTo = async (id: string) => {
    if (id === active && !unsaved) return;
    if (unsaved) {
      const ok = await askUser({
        title: 'Discard unsaved changes?',
        body: `The changes to "${working.name}" are not stored. Switching drops them.`,
        confirm: 'Discard and switch',
        danger: true,
      });
      if (!ok) return;
    }
    await act('configs.activate', { id });
  };

  return (
    <>
      <DropdownMenu.Root>
        <DropdownMenu.Trigger asChild disabled={!online}>
          <button className={s.switcher} aria-label="Configuration">
            <span className={s.switcherName}>{working.name}</span>
            <ChevronDown size={14} strokeWidth={1.5} />
          </button>
        </DropdownMenu.Trigger>
        <DropdownMenu.Portal>
          <DropdownMenu.Content className={s.menu} align="start" sideOffset={6}>
            <DropdownMenu.Label className={`label ${s.menuLabel}`}>On the device</DropdownMenu.Label>
            {items.map((item) => (
              <DropdownMenu.Item key={item.id} className={s.menuItem} onSelect={() => void switchTo(item.id)}>
                <span className={s.check}>{item.id === active && <Check size={14} strokeWidth={2} />}</span>
                <span className={s.menuItemName}>{item.name}</span>
                {item.builtin && <span className="label">built-in</span>}
              </DropdownMenu.Item>
            ))}
            <DropdownMenu.Separator className={s.menuSeparator} />
            <DropdownMenu.Item className={s.menuItem} onSelect={() => setNaming('new')}>
              <span className={s.check} />
              New…
            </DropdownMenu.Item>
            <DropdownMenu.Item className={s.menuItem} onSelect={() => setNaming('duplicate')}>
              <span className={s.check} />
              Duplicate…
            </DropdownMenu.Item>
            <DropdownMenu.Item className={s.menuItem} onSelect={() => void act('configs.import_file', {})}>
              <span className={s.check} />
              Import file…
            </DropdownMenu.Item>
            <DropdownMenu.Item className={s.menuItem} onSelect={() => void act('configs.export_file', {})}>
              <span className={s.check} />
              Export file
            </DropdownMenu.Item>
            <DropdownMenu.Separator className={s.menuSeparator} />
            <DropdownMenu.Item className={s.menuItem} onSelect={() => void act('ui.navigate', { panel: 'configurations' })}>
              <span className={s.check} />
              Manage configurations
            </DropdownMenu.Item>
          </DropdownMenu.Content>
        </DropdownMenu.Portal>
      </DropdownMenu.Root>

      <NameDialog
        open={naming !== null}
        title={naming === 'new' ? 'New configuration' : 'Duplicate configuration'}
        confirm={naming === 'new' ? 'Create' : 'Duplicate'}
        initial={naming === 'duplicate' ? `${working.name} copy` : ''}
        onCancel={() => setNaming(null)}
        onConfirm={(name) => {
          const copy = naming === 'duplicate';
          setNaming(null);
          void act('configs.new', { name, copy });
        }}
      />
    </>
  );
}
