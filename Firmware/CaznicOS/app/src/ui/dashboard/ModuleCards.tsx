/**
 * Right column: one card per module of the working configuration, built from widget hints (PLAN §7.7). Cards are
 * 1 × 1 or 2 × 1 and keep the canvas order, so the dashboard reads like the configuration.
 */
import { useMemo } from 'react';
import { ArrowUpRight } from 'lucide-react';
import s from './dashboard.module.css';
import { useStore } from '../../state/store';
import { act } from '../../api';
import { Badge, Button, EmptyState, IconButton, Tooltip } from '../components';
import { useExpert, useHasControl, useOnline } from '../hooks';
import { ParamField } from '../params/ParamField';
import { deriveSettings } from '../../model/settings';
import { APPLY_FIRST, useApplyFirst } from '../settings/apply-first';
import { deriveCards, type ModuleCard } from './derive';
import { COMPOSITE_COMPONENTS, PORT_WIDGET_COMPONENTS } from './widgets/registry';
import type { ConfigDoc, NodeStatus } from '../../protocol/messages';
import type { CatalogIndex } from '../../model/catalog';

export function ModuleCards() {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const expert = useExpert();
  const cards = useMemo(() => deriveCards(doc, catalog, expert), [doc, catalog, expert]);

  return (
    <aside className={s.modules} aria-label="Modules">
      <SettingsCard />
      <h2 className={`label ${s.columnTitle}`}>Modules</h2>
      {cards.length === 0 ? (
        <EmptyState
          text="No sensors or displays in this configuration."
          action={
            <Button size="s" onClick={() => void act('ui.navigate', { tab: 'configuration' })}>
              Open Configuration
            </Button>
          }
        />
      ) : (
        <div className={s.cardGrid}>
          {cards.map((card) => (
            <Card key={card.node} card={card} />
          ))}
        </div>
      )}
    </aside>
  );
}

/**
 * The configuration's settings as controls (proposal §5.3): a change is a set value, stored on the device at once.
 * Only with firmware that keeps set values; otherwise Settings edits the configuration and lives in its own tab.
 * Grouped by module as in Settings › Use: three modules each have a "Brightness".
 */
function SettingsCard() {
  const doc = useStore((st) => st.graph.doc);
  const catalog = useStore((st) => st.catalog.index);
  const values = useStore((st) => st.device.values);
  const hasValues = useStore((st) => Boolean(st.device.hello?.caps.includes('values')));
  const online = useOnline();
  const control = useHasControl();
  const applyFirst = useApplyFirst();
  const groups = useMemo(
    () =>
      deriveSettings(doc, catalog, values?.values)
        .filter((g) => !hasOwnCard(doc, catalog, g.node))
        .map((g) => ({ ...g, fields: g.fields.filter((f) => f.settable) }))
        .filter((g) => g.fields.length > 0),
    [doc, catalog, values],
  );
  if (!online || !hasValues || groups.length === 0) return null;
  return (
    <section className={s.card} data-size={2} aria-label="Settings">
      <header className={s.cardHead}>
        <h3 className="label">Settings</h3>
        <IconButton
          className={s.cardReveal}
          size="s"
          variant="quiet"
          label="Open Settings"
          icon={<ArrowUpRight size={14} strokeWidth={1.5} />}
          onClick={() => void act('ui.navigate', { tab: 'settings' })}
        />
      </header>
      <div className={s.cardBody}>
        {groups.map((group) => (
          <div key={group.node} className={s.settingsGroup} role="group" aria-label={group.title}>
            <h4 className={`label ${s.settingsGroupTitle}`}>{group.title}</h4>
            {group.fields.map((field) => (
              <ParamField
                key={field.key}
                param={field.param}
                label={field.label}
                value={field.value}
                stacked
                slider
                disabled={!control || applyFirst.has(field.key)}
                note={applyFirst.has(field.key) ? <span className={s.applyFirst}>{APPLY_FIRST}</span> : undefined}
                onChange={(value) => void act('settings.set', { values: { [field.key]: value } })}
                actions={
                  field.set ? (
                    <Button size="s" disabled={!control} onClick={() => void act('settings.reset', { keys: [field.key] })}>
                      Reset
                    </Button>
                  ) : null
                }
              />
            ))}
          </div>
        ))}
      </div>
    </section>
  );
}

/** Dashboard controls (switch, slider, choice) show their setting on a card of their own. */
function hasOwnCard(doc: ConfigDoc, catalog: CatalogIndex, nodeId: string): boolean {
  const type = doc.nodes.find((n) => n.id === nodeId)?.type;
  return Boolean(type && catalog.get(type)?.dashboard?.widget === 'control');
}

function Card({ card }: { card: ModuleCard }) {
  const expert = useExpert();
  const status = useStore((st) => st.device.nodeStatus[card.node]);
  const Composite = card.composite ? COMPOSITE_COMPONENTS[card.composite.widget] : null;
  const unavailable = status?.state === 'missing' || status?.state === 'error';

  return (
    <section className={s.card} data-size={card.size} data-unavailable={unavailable} aria-label={card.title}>
      <header className={s.cardHead}>
        <h3 className="label">{card.title}</h3>
        {card.address && expert && <span className="value muted">{card.address}</span>}
        <NodeBadge status={status} />
        <IconButton
          className={s.cardReveal}
          size="s"
          variant="quiet"
          label="Show in Configuration"
          icon={<ArrowUpRight size={14} strokeWidth={1.5} />}
          onClick={() => void act('ui.select', { nodes: [card.node], reveal: true })}
        />
      </header>
      <div className={s.cardBody} data-columns={card.ports.length > 2 ? 2 : 1}>
        {Composite ? (
          <Composite card={card} />
        ) : (
          card.ports.map((item) => {
            const Widget = PORT_WIDGET_COMPONENTS[item.widget];
            const alone = card.ports.length === 1;
            const caption = !(alone && item.port.name.toLowerCase() === card.title.toLowerCase());
            return <Widget key={item.key} item={item} prominent={alone} caption={caption} />;
          })
        )}
      </div>
    </section>
  );
}

function NodeBadge({ status }: { status: NodeStatus | undefined }) {
  if (status?.state === 'missing') {
    return (
      <Tooltip content="The device does not answer at this address. Check the cable and the address.">
        <span>
          <Badge tone="error">not found</Badge>
        </span>
      </Tooltip>
    );
  }
  if (status?.state === 'error') {
    return (
      <Tooltip content={status.err?.msg ?? 'The module reported an error.'}>
        <span>
          <Badge tone="error">error</Badge>
        </span>
      </Tooltip>
    );
  }
  if (status?.state === 'init') return <Badge>starting</Badge>;
  return null;
}
