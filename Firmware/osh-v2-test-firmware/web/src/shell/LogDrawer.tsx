import { useEffect, useRef, useState } from 'react';
import { useStore, setState, type LogEntry, type LogKind } from '../store';
import { nav } from '../nav';
import { hhmmss } from '../lib/fmt';
import { IconChevron, IconLog } from '../ui/icons';
import { LOG_SRC_TIP, tip } from '../lib/tips';

const FILTERS: { k: LogKind; label: string; tip: string }[] = [
  { k: 'cmd', label: 'Befehle', tip: 'Befehle\nAnfragen und Antworten aller Clients (UI, CLI, MCP, Tests)' },
  { k: 'evt', label: 'Events', tip: 'Events\nTaster, Fehlerleitung, Schutz, UART, Geräte' },
  { k: 'test', label: 'Tests', tip: 'Tests\nSchritte und Ergebnisse der Testläufe' },
  { k: 'fw', label: 'Firmware', tip: 'Firmware\nLog-Zeilen der Platine (i / w / e)' },
];

export function LogDrawer() {
  const open = nav.use((v) => v.logOpen);
  const log = useStore((s) => s.log);
  const [off, setOff] = useState<Set<LogKind>>(new Set());
  const list = useRef<HTMLDivElement>(null);
  const stick = useRef(true);
  const shown = log.filter((e) => !off.has(e.kind));
  const last = log[log.length - 1];

  useEffect(() => {
    const el = list.current;
    if (el && stick.current) el.scrollTop = el.scrollHeight;
  }, [shown.length, open]);

  return (
    <div className={`log ${open ? 'open' : ''}`}>
      <div className="log-bar" onClick={() => nav.set({ logOpen: !open })} data-tip={tip(
        `Log · ${log.length} Einträge`,
        'Gemeinsames Log von Backend und allen Clients',
        'Hält die letzten 600 Einträge',
        `Klick: ${open ? 'zuklappen' : 'aufklappen'}`,
      )}>
        <IconLog />
        <b>Log</b>
        <span className="log-n mono">{log.length}</span>
        <span className="log-last">
          {!open && last && <><span className="mono">{hhmmss(last.ts)}</span><span className={`src src-${last.src}`}>{last.src}</span><span className={`txt-${last.lvl}`}>{last.text}</span>{last.res && <span className="res">→ {last.res}</span>}</>}
        </span>
        {open && (
          <span className="log-tools" onClick={(e) => e.stopPropagation()}>
            {FILTERS.map((f) => (
              <button key={f.k} className={`ftag ${off.has(f.k) ? '' : 'on'}`} data-tip={`${f.tip}\nKlick: ${off.has(f.k) ? 'einblenden' : 'ausblenden'}`} onClick={() => {
                const n = new Set(off);
                if (n.has(f.k)) n.delete(f.k); else n.add(f.k);
                setOff(n);
              }}>{f.label}</button>
            ))}
            <button className="btn btn-sm btn-ghost" data-tip={'Leeren\nNur diese Ansicht; das Backend-Log bleibt'} onClick={() => setState({ log: [] })}>Leeren</button>
          </span>
        )}
        <IconChevron dir={open ? 'down' : 'up'} />
      </div>
      {open && (
        <div className="log-list" ref={list} onScroll={(e) => {
          const el = e.currentTarget;
          stick.current = el.scrollHeight - el.scrollTop - el.clientHeight < 24;
        }}>
          {shown.map((e) => <Row key={e.seq} e={e} />)}
        </div>
      )}
    </div>
  );
}

function Row({ e }: { e: LogEntry }) {
  return (
    <div className={`log-row ${e.lvl}`}>
      <span className="ts">{hhmmss(e.ts)}</span>
      <span className={`src src-${e.src}`} data-tip={LOG_SRC_TIP[e.src]}>{e.src}</span>
      <span className="txt" data-tip={e.detail ? tip(e.text, e.detail) : undefined}>
        <span className={e.kind !== 'cmd' ? `txt-${e.lvl}` : undefined}>{e.text}</span>
        {e.res !== undefined && <span className="res">{'  → '}{e.res}</span>}
        {e.lvl === 'pending' && <span className="res">  …</span>}
      </span>
    </div>
  );
}
