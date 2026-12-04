/**
 * AI access (desktop only, PLAN §8.5): the MCP address and one row per known client with Copy and, where the client
 * has an official way to add a server, Connect. Each row says what the client already has; the list is read again
 * after Connect and whenever the window comes back to the front (a client confirms in its own window).
 * This block is the only visible difference between the web and the desktop app.
 */
import { useCallback, useEffect, useState } from 'react';
import s from './connect.module.css';
import { Badge, Button, InfoDot } from '../components';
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

  return (
    <section className={s.mcp} aria-label="AI access">
      <div className={s.row}>
        <span className="label">AI access (MCP)</span>
        <InfoDot text={INFO.mcp} />
        <Badge tone={status.running ? 'ok' : 'error'} dot>
          {status.running ? (status.clients ? `${status.clients} connected` : 'Running') : 'Stopped'}
        </Badge>
      </div>
      <div className={s.row}>
        <span className={s.mcpUrl}>{url || '…'}</span>
        <Button mono disabled={!url} onClick={() => void copyText(url, 'Address')}>
          Copy
        </Button>
      </div>
      <div className={s.clients}>
        {clients.map((client) => (
          <div key={client.id} className={s.client}>
            <span className={s.clientName}>
              {client.name}
              {client.state && <Badge tone={STATE[client.state].tone}>{STATE[client.state].label}</Badge>}
            </span>
            <span className={s.clientActions}>
              {client.install && (
                <Button
                  size="s"
                  mono
                  variant={client.state === 'connected' ? 'default' : 'primary'}
                  disabled={busy !== null}
                  onClick={() => void install(client)}
                >
                  {busy === client.id ? 'Connecting…' : client.state ? STATE[client.state].action : 'Connect'}
                </Button>
              )}
              <Button size="s" mono onClick={() => void copyText(client.snippet, `${client.name} setup`)}>
                Copy
              </Button>
            </span>
            {client.note && <span className={`muted ${s.clientNote}`}>{client.note}</span>}
          </div>
        ))}
      </div>
    </section>
  );
}
