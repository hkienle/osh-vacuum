/**
 * AI access (desktop only, PLAN §8.5): the MCP address and one row per known client. Clients with an official way to
 * add a server come first, each with one action (Connect, Update or Reconnect) and a copy button; the others follow
 * with their setup to copy and where it goes. Each row says what the client already has; the list is read again
 * after Connect and whenever the window comes back to the front (a client confirms in its own window).
 * This block is the only visible difference between the web and the desktop app.
 */
import { useCallback, useEffect, useState } from 'react';
import { Copy } from 'lucide-react';
import s from './connect.module.css';
import { Badge, Button, IconButton, InfoDot } from '../components';
import { useStore } from '../../state/store';
import { usePlatform } from '../platform-context';
import { toast } from '../../state/toast';
import { INFO } from '../strings';
import { copyText } from '../copy';
import type { McpClientSetup } from '../../platform';

type ClientState = NonNullable<McpClientSetup['state']>;

const STATE: Record<ClientState, { label: string; tone: 'ok' | 'warn'; action: string }> = {
  connected: { label: 'Connected', tone: 'ok', action: 'Reconnect' },
  outdated: { label: 'Needs update', tone: 'warn', action: 'Update' },
  foreign: { label: 'Name in use', tone: 'warn', action: 'Connect' },
};

export function McpPanel() {
  const mcp = usePlatform().mcp!;
  const status = useStore((st) => st.mcp);
  const [url, setUrl] = useState<string>('');
  const [clients, setClients] = useState<McpClientSetup[]>([]);
  const [busy, setBusy] = useState<string | null>(null);

  const load = useCallback(() => void mcp.clients().then(setClients, () => undefined), [mcp]);

  useEffect(() => {
    void mcp.url().then(setUrl);
    load();
    window.addEventListener('focus', load);
    return () => window.removeEventListener('focus', load);
  }, [mcp, load]);

  const install = async (client: McpClientSetup) => {
    setBusy(client.id);
    try {
      const result = await mcp.install(client.id);
      toast({ kind: result.ok ? 'success' : 'error', title: result.message });
    } catch (error) {
      toast({ kind: 'error', title: error instanceof Error ? error.message : String(error) });
    } finally {
      setBusy(null);
      load();
    }
  };

  const oneClick = clients.filter((c) => c.install);
  const manual = clients.filter((c) => !c.install);
  const copy = (client: McpClientSetup) => void copyText(client.snippet, `${client.name} setup`);

  return (
    <section className={s.mcp} aria-label="AI access">
      <div className={s.mcpHead}>
        <span className="label">AI access (MCP)</span>
        <InfoDot text={INFO.mcp} />
        <Badge tone={status.running ? 'ok' : 'error'} dot>
          {status.running ? (status.clients ? `${status.clients} connected` : 'Running') : 'Stopped'}
        </Badge>
      </div>

      <div className={s.mcpUrl}>
        <span className={s.mcpUrlText}>{url || '…'}</span>
        <IconButton size="s" label="Copy address" icon={<Copy size={14} />} disabled={!url} onClick={() => void copyText(url, 'Address')} />
      </div>

      {oneClick.length > 0 && (
        <div className={s.clientGroup}>
          <span className={`label ${s.clientGroupTitle}`}>Connect with one click</span>
          <ul className={s.clients}>
            {oneClick.map((client) => (
              <li key={client.id} className={s.client}>
                <span className={s.clientName} data-inline>
                  <span className={s.clientNameText}>{client.name}</span>
                  {client.note && <InfoDot text={client.note} />}
                </span>
                <ClientStatus state={client.state} />
                <span className={s.clientActions}>
                  <Button
                    size="s"
                    variant={client.state === 'connected' ? 'quiet' : 'default'}
                    className={s.clientAction}
                    disabled={busy !== null}
                    onClick={() => void install(client)}
                  >
                    {busy === client.id ? 'Connecting…' : client.state ? STATE[client.state].action : 'Connect'}
                  </Button>
                  <IconButton size="s" label="Copy setup" icon={<Copy size={14} />} onClick={() => copy(client)} />
                </span>
              </li>
            ))}
          </ul>
        </div>
      )}

      {manual.length > 0 && (
        <div className={s.clientGroup}>
          <span className={`label ${s.clientGroupTitle}`}>Add by hand</span>
          <ul className={s.clients}>
            {manual.map((client) => (
              <li key={client.id} className={s.client}>
                <span className={s.clientName}>
                  <span className={s.clientNameText}>{client.name}</span>
                  {client.note && <span className={`muted ${s.clientNote}`}>{client.note}</span>}
                </span>
                <ClientStatus state={client.state} />
                <span className={s.clientActions}>
                  <Button size="s" className={s.clientAction} onClick={() => copy(client)}>
                    <Copy size={13} aria-hidden /> Copy setup
                  </Button>
                </span>
              </li>
            ))}
          </ul>
        </div>
      )}
    </section>
  );
}

function ClientStatus({ state }: { state: McpClientSetup['state'] }) {
  return (
    <span className={s.clientStatus}>
      {state ? (
        <Badge tone={STATE[state].tone} dot>
          {STATE[state].label}
        </Badge>
      ) : (
        <span className="muted">Not added</span>
      )}
    </span>
  );
}
