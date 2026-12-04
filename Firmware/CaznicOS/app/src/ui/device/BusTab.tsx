/**
 * Bus tools (Expert, PLAN §9.5): scan the Qwiic bus, talk to a free address byte by byte, and clock a stuck bus free.
 * The tools for exploring a new part before writing its driver (§5.9).
 */
import { useState } from 'react';
import s from './device.module.css';
import { act } from '../../api';
import { getState, useStore } from '../../state/store';
import type { I2cScanResult } from '../../protocol/messages';
import { formatAddr, parseAddr } from '../../model/catalog';
import { useHasControl, useOnline } from '../hooks';
import { Button, EmptyState, NumberField, Select, TextField, Toggle } from '../components';
import { formatClock } from '../format';

export function BusTab() {
  return (
    <>
      <Scan />
      <RawTransfer />
      <Recover />
    </>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Scan

function Scan() {
  const bus = useStore((st) => st.device.bus);
  const online = useOnline();
  const [detect, setDetect] = useState(false);
  const [lines, setLines] = useState<{ sda: boolean; scl: boolean } | null>(null);
  const [busy, setBusy] = useState(false);

  const scan = async () => {
    setBusy(true);
    const result = await act('i2c.scan', { detect });
    setBusy(false);
    if (result?.bus) setLines({ sda: result.bus.sda, scl: result.bus.scl });
  };

  return (
    <section className={s.section}>
      <div className={s.sectionHead}>
        <h3 className="label">Scan</h3>
        <div className={s.actions}>
          <label className={s.inlineToggle}>
            <Toggle on={detect} onChange={setDetect} aria-label="Run driver detect" />
            <span className="label">Detect</span>
          </label>
          <Button size="s" disabled={!online || busy} onClick={() => void scan()}>
            {busy ? 'Scanning…' : 'Scan'}
          </Button>
        </div>
      </div>
      <p className={s.note}>
        Detect also runs each matching driver's identification, to tell parts that share an address apart.
        {bus ? ` Last scan ${formatClock(bus.at)}.` : ''}
        {lines ? ` SDA ${lines.sda ? 'high' : 'low'}, SCL ${lines.scl ? 'high' : 'low'}.` : ''}
      </p>
      {bus && (bus.found.length === 0 ? <EmptyState text="Nothing answered on the bus." /> : <ScanTable found={bus.found} />)}
      {bus?.truncated && <p className={s.note}>More devices answered than fit in one answer; the rest are not listed.</p>}
    </section>
  );
}

function ScanTable({ found }: { found: I2cScanResult['found'] }) {
  return (
    <table className={s.table}>
      <thead>
        <tr>
          <th>Address</th>
          <th>Mux</th>
          <th>Used by</th>
          <th>Drivers</th>
        </tr>
      </thead>
      <tbody>
        {found.map((f) => (
          <tr key={`${String(f.addr)}/${f.mux_ch ?? '-'}`}>
            <td>{formatAddr(parseAddr(f.addr))}</td>
            <td>{f.mux_ch ?? '--'}</td>
            <td>{f.used_by ?? '--'}</td>
            <td>{f.matches.join(', ') || '--'}</td>
          </tr>
        ))}
      </tbody>
    </table>
  );
}

// ---------------------------------------------------------------------------------------------------------------------
// Raw transfer

const MUX_OPTIONS = [{ value: 'none', label: 'Direct' }, ...[0, 1, 2, 3].map((ch) => ({ value: String(ch), label: `Mux ${ch}` }))];

interface Transfer {
  at: number;
  request: string;
  response: string;
}

function RawTransfer() {
  const control = useHasControl();
  const [addr, setAddr] = useState(() => freeAddress(getState().device.bus?.found));
  const [write, setWrite] = useState('');
  const [read, setRead] = useState(0);
  const [mux, setMux] = useState('none');
  const [history, setHistory] = useState<Transfer[]>([]);
  const ready = control && addr !== '' && validAddr(addr) === null && (write !== '' || read > 0);

  const send = async () => {
    const input = { addr, ...(write ? { write } : {}), ...(read ? { read } : {}), ...(mux !== 'none' ? { mux_ch: Number(mux) } : {}) };
    const result = await act('i2c.transfer', input);
    if (!result) return;
    const request = `${addr}${mux !== 'none' ? `/${mux}` : ''}${write ? ` w ${write}` : ''}${read ? ` r ${read}` : ''}`;
    const response = `${result.r ? `→ ${result.r}` : '→ ack'}${result.ms !== undefined ? `  ${result.ms} ms` : ''}`;
    setHistory((h) => [...h.slice(-19), { at: Date.now(), request, response }]);
  };

  return (
    <section className={s.section}>
      <h3 className="label">Raw transfer</h3>
      <div className={s.form}>
        <label className={s.formField}>
          <span className="label">Address</span>
          <TextField value={addr} onChange={setAddr} size="s" maxLength={4} placeholder="0x08 … 0x77" validate={validAddr} aria-label="Address" />
        </label>
        <label className={s.formField}>
          <span className="label">Write (hex)</span>
          <TextField value={write} onChange={(v) => setWrite(v.replace(/\s+/g, '').toLowerCase())} size="s" placeholder="e.g. fd" validate={validHex} aria-label="Bytes to write" />
        </label>
        <label className={s.formField}>
          <span className="label">Read</span>
          <NumberField value={read} onChange={setRead} min={0} max={64} step={1} unit="B" size="s" aria-label="Bytes to read" />
        </label>
        <label className={s.formField}>
          <span className="label">Route</span>
          <Select value={mux} options={MUX_OPTIONS} onChange={setMux} size="s" aria-label="Mux channel" />
        </label>
        <Button size="s" disabled={!ready} onClick={() => void send()}>
          Send
        </Button>
      </div>
      <p className={s.note}>Only addresses no running module uses. The power monitor and the mux are protected.</p>
      {history.length > 0 && (
        <pre className={s.result}>
          {history.map((t) => `${formatClock(t.at)}  ${t.request}  ${t.response}`).join('\n')}
        </pre>
      )}
    </section>
  );
}

/** The first address the last scan found that no module uses: the one worth exploring. */
function freeAddress(found: I2cScanResult['found'] | undefined): string {
  const free = found?.find((f) => !f.used_by);
  return free ? formatAddr(parseAddr(free.addr)) : '';
}

function validAddr(value: string): string | null {
  if (value === '') return null;
  return /^0x[0-7][0-9a-f]$/i.test(value) && parseAddr(value) >= 0x08 && parseAddr(value) <= 0x77 ? null : 'Use 0x08 … 0x77';
}

function validHex(value: string): string | null {
  return /^([0-9a-f]{2})*$/i.test(value.replace(/\s+/g, '')) ? null : 'Whole bytes in hex, e.g. 2c06';
}

// ---------------------------------------------------------------------------------------------------------------------
// Recover

function Recover() {
  const control = useHasControl();
  const [lines, setLines] = useState<{ sda: boolean; scl: boolean } | null>(null);
  const free = lines ? lines.sda && lines.scl : true;
  return (
    <section className={s.section}>
      <div className={s.sectionHead}>
        <h3 className="label">Recover</h3>
        <Button size="s" disabled={!control} onClick={() => void act('i2c.recover', {}).then((r) => r && setLines(r))}>
          Recover bus
        </Button>
      </div>
      <p className={free ? s.note : s.error}>{lines ? describeLines(lines) : 'Clocks a stuck bus free, e.g. after a part was unplugged mid-transfer.'}</p>
    </section>
  );
}

function describeLines({ sda, scl }: { sda: boolean; scl: boolean }): string {
  return sda && scl ? 'Bus free: SDA and SCL are high.' : `Still stuck: SDA ${sda ? 'high' : 'low'}, SCL ${scl ? 'high' : 'low'}.`;
}
