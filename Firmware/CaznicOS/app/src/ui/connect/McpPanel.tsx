/**
 * AI access (desktop only, PLAN §8.5): the MCP address and one row per known client with Copy and, where the client
 * supports it, Install. This block is the only visible difference between the web and the desktop app.
 */
import { useEffect, useState } from 'react';
import s from './connect.module.css';
import { Badge, Button, InfoDot } from '../components';
import { useStore } from '../../state/store';
import { usePlatform } from '../platform-context';
import { toast } from '../../state/toast';
import { INFO } from '../strings';
import { copyText } from '../copy';
import type { McpClientSetup } from '../../platform';

export function McpPanel() {
  const mcp = usePlatform().mcp!;
  const status = useStore((st) => st.mcp);
  const [url, setUrl] = useState<string>('');
  const [clients, setClients] = useState<McpClientSetup[]>([]);

  useEffect(() => {
    void mcp.url().then(setUrl);
    void mcp.clients().then(setClients);
  }, [mcp]);

  const install = async (client: McpClientSetup) => {
    const result = await mcp.install(client.id);
    toast({ kind: result.ok ? 'success' : 'error', title: result.message });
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
            <span className={s.clientName}>{client.name}</span>
            <span className={s.clientActions}>
              {client.install && (
                <Button size="s" mono variant="primary" onClick={() => void install(client)}>
                  Install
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
