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
  const onboard = place in ONBOARD_BUTTONS;

  return (
    <div className={s.card} role="dialog" aria-label={connector.name} data-pinned={pinned}>
      <header className={s.cardHead}>
        <span className="title">{onboard ? `${connector.name} (on the board)` : connector.name}</span>
        {expert && <span className={`label ${s.cardRef}`}>{place}</span>}
      </header>
      <p className={s.cardPurpose}>{connector.purpose}</p>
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
  if (users.length === 0) {
    return <p className={`muted ${s.cardUsers}`}>{qwiic ? 'No Qwiic modules in this configuration.' : 'Not used by this configuration.'}</p>;
  }
  const show = () => void act('ui.select', { nodes: users.map((u) => u.node), reveal: true });
  return (
    <div className={s.cardUsers}>
      <span className="label">{qwiic ? 'On the bus (all four ports)' : 'In this configuration'}</span>
      <ul className={s.userList}>
        {users.map((u) => (
          <li key={u.node}>
            <span>{u.title}</span>
            {qwiic && expert && <span className="value muted">{i2cAddress(u.resource)}</span>}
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
