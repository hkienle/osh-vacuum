/**
 * The card a connector raises on hover or click (PLAN §9.5 "Dashboard").
 * Simple: what it is for, what the configuration plugs into it, the pins in plain words.
 * Expert: adds reference, part, nets, GPIOs, levels and limits.
 */
import { ArrowRight } from 'lucide-react';
import s from './board.module.css';
import { useStore } from '../../../state/store';
import { act } from '../../../api';
import { Badge, Button } from '../../components';
import { useExpert } from '../../hooks';
import { formatAddr, parseAddr } from '../../../model/catalog';
import { CONNECTORS, ONBOARD_BUTTONS, QWIIC_PORTS, type Connector } from './connectors';
import { PinValue } from './PinValue';
import type { NodeUse } from './usage';
import type { NodeState } from '../../../protocol/messages';

interface Props {
  place: string;
  users: NodeUse[];
  motorNode: string | null;
  pinned: boolean;
}

export function ConnectorCard({ place, users, motorNode, pinned }: Props) {
  const expert = useExpert();
  const connector = connectorFor(place);
  if (!connector) return null;
  const onboard = ONBOARD_BUTTONS[place];
  const label = onboard?.button.toUpperCase();
  // An on-board button shares the card of its connector but is named for itself: "TRIG button on the board".
  const name = label ? `${label} button on the board` : connector.name;
  const purpose = label ? `The ${label} button on the board. A button on ${connector.ref} works in parallel with it.` : connector.purpose;

  return (
    <div className={s.card} role="dialog" aria-label={name} data-pinned={pinned}>
      <header className={s.cardHead}>
        <span className="title">{name}</span>
        {expert && !name.includes(`(${place})`) && <span className={`label ${s.cardRef}`}>{place}</span>}
      </header>
      <p className={s.cardPurpose}>{purpose}</p>
      {expert && <p className={`muted ${s.cardPart}`}>{connector.part}</p>}
      <Users place={place} users={users} />
      {!onboard && <PinTable connector={connector} expert={expert} motorNode={motorNode} />}
    </div>
  );
}

/** The on-board switches share their card with the matching connector. */
function connectorFor(place: string): Connector | undefined {
  const onboard = ONBOARD_BUTTONS[place];
  return CONNECTORS[onboard ? onboard.connector : place];
}

function Users({ place, users }: { place: string; users: NodeUse[] }) {
  const status = useStore((st) => st.device.nodeStatus);
  const expert = useExpert();
  const qwiic = (QWIIC_PORTS as readonly string[]).includes(place);
  const j40 = place === 'J40';
  if (users.length === 0) {
    const none = qwiic ? 'No Qwiic modules in this configuration.' : j40 ? 'No J40 modules in this configuration.' : 'Not used by this configuration.';
    return <p className={`muted ${s.cardUsers}`}>{none}</p>;
  }
  const show = () => void act('ui.select', { nodes: users.map((u) => u.node), reveal: true });
  return (
    <div className={s.cardUsers}>
      <span className="label">{qwiic ? 'On the bus (all four ports)' : 'In this configuration'}</span>
      <ul className={s.userList}>
        {users.map((u) => (
          <li key={u.node}>
            <span>{u.title}</span>
            {qwiic && expert && <span className="value muted">{i2cAddress(u.resources[0] ?? '')}</span>}
            {j40 && expert && <span className="value muted">{u.resources.map(j40Use).join(' · ')}</span>}
            <StateBadge state={status[u.node]?.state} />
          </li>
        ))}
      </ul>
      <Button size="s" variant="quiet" onClick={show}>
        Show in Configuration <ArrowRight size={12} strokeWidth={1.5} />
      </Button>
    </div>
  );
}

function StateBadge({ state }: { state: NodeState | undefined }) {
  if (state === 'missing') return <Badge tone="error">not found</Badge>;
  if (state === 'error') return <Badge tone="error">error</Badge>;
  if (state === 'init') return <Badge>starting</Badge>;
  return null;
}

/** "spi:cs:io10" → "SPI, CS IO10"; "pin:io2" → "IO2"; "uart:j40" → "UART". */
function j40Use(resource: string): string {
  if (resource === 'uart:j40') return 'UART';
  if (resource === 'pin:io2') return 'IO2';
  return resource.startsWith('spi:cs:') ? `SPI, CS ${resource.slice(7).toUpperCase()}` : resource;
}

/** "i2c:none:68" → "0x44" */
function i2cAddress(resource: string): string {
  const addr = resource.split(':')[2];
  return addr === undefined ? '' : formatAddr(parseAddr(Number(addr)));
}

function PinTable({ connector, expert, motorNode }: { connector: Connector; expert: boolean; motorNode: string | null }) {
  return (
    <table className={s.pins}>
      <tbody>
        {connector.pins.map((pin) => (
          <tr key={pin.n} data-kind={pin.kind}>
            <td className={`value ${s.pinNumber}`}>{pin.n}</td>
            <td>
              <span className={s.pinName}>{pin.name}</span>
              <span className={s.pinText}>{expert ? pin.expert : pin.simple}</span>
            </td>
            <td className={s.pinLive}>{pin.live && <PinValue source={pin.live} motorNode={motorNode} />}</td>
          </tr>
        ))}
      </tbody>
    </table>
  );
}
