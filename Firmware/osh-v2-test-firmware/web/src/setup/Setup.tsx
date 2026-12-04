// Extensions: what is attached to the board, whether it answers, what it does, and what is wrong.
import { useEffect, useMemo, useState, type ReactNode } from 'react';
import { useStore, setState } from '../store';
import { cmd, devToWire, normalizeDevList, refreshTests, runScan } from '../net/bridge';
import type { DevEntry, DevState, DevType, ScanResult } from '../proto';
import { INA_ADDR } from '../proto';
import { GROUPS, PASSIVE, PRODUCTS, afUrl, devTestCandidates, hex2 } from '../catalog';
import { conflictReason } from '../lib/conflicts';
import { attach, STRIP_N, type Attach } from '../attach';
import { Btn, Chip, NumField, Num, Seg, Select, type Lvl } from '../ui/basic';
import { AddrMap } from '../ui/AddrMap';
import { IconClose, IconPlus, IconScan, IconChevron } from '../ui/icons';
import { TestButton } from '../ui/TestButton';
import { DEV_ST, MAIN_VALUES } from '../devices/meta';
import { AskDock } from '../shell/AskDock';
import { openComp } from '../nav';
import { setSwitch } from '../live';
import { NTC_ST } from '../inspect/temps';
import { num, hhmmss } from '../lib/fmt';
import { DEV_ST_TIP, devTypeTip, refTip, tip } from '../lib/tips';
import { Glyph, IconExt } from './glyphs';

// ---------- draft model: the selected devices ----------

interface Row { key: string; id: string; type: string; addr: number; mux: number | null; name: string }

let rowSeq = 1;
const newKey = () => `r${rowSeq++}`;

/** Device types of the current render (for name normalisation in sameDev). */
let TYPES: DevType[] = [];
/** '' for an automatic name (empty, the type id or the readable type name), else the own name. */
const ownName = (name: string, type: string) => (!name || name === type || name === (TYPES.find((t) => t.type === type)?.name ?? type) ? '' : name.trim());
const sameDev = (a: Pick<Row, 'type' | 'addr' | 'mux' | 'name'>, b: Pick<DevEntry, 'type' | 'addr' | 'mux' | 'name'>) =>
  a.type === b.type && a.addr === b.addr && a.mux === b.mux && ownName(a.name, a.type) === ownName(b.name, b.type);

// a name equal to the type id means "no own name": show the readable type name instead
const draftFrom = (devs: DevEntry[]): Row[] => devs.map((d) => ({ key: newKey(), id: d.id, type: d.type, addr: d.addr, mux: d.mux, name: d.name === d.type ? '' : d.name }));

/** Short id from the type, unique in the selection (firmware: max 23 chars). */
function makeId(type: string, taken: Set<string>): string {
  const base = type.replace(/[^a-z0-9_]+/gi, '').toLowerCase().slice(0, 18) || 'dev';
  if (!taken.has(base)) return base;
  for (let i = 2; ; i++) if (!taken.has(`${base}_${i}`)) return `${base}_${i}`;
}

function withIds(rows: Row[], types: DevType[]): DevEntry[] {
  const taken = new Set(rows.map((r) => r.id).filter(Boolean));
  return rows.map((r) => {
    const id = r.id || makeId(r.type, taken);
    taken.add(id);
    const tname = types.find((t) => t.type === r.type)?.name ?? r.type;
    return { id, type: r.type, addr: r.addr, mux: r.mux, name: r.name.trim() || tname };
  });
}

const typeName = (types: DevType[], type: string) => types.find((t) => t.type === type)?.name ?? type;
const slots = (rows: Row[], types: DevType[]) => rows.map((r) => ({ ...r, id: r.key, name: r.name || typeName(types, r.type) }));
const addrsOf = (t: DevType | undefined, fallback: number) => (t?.addrs.length ? t.addrs : t ? [t.addr] : [fallback]);
const chName = (mux: number | null) => (mux === null ? 'Hauptbus' : `Kanal K${mux}`);

// ---------- status of one row ----------

type Fix = { label: string; tip: string; apply: Partial<Row> };
interface Status { lvl: Lvl; label: string; tip: string; issue?: string; fixes?: Fix[]; live: boolean }

function rowStatus(r: Row, ctx: { reason: string | null; muxOn: boolean; applied?: DevEntry; liveSt?: DevState; all: ReturnType<typeof slots>; t?: DevType; v3: boolean | undefined }): Status {
  const { reason, muxOn, applied, liveSt, all, t } = ctx;
  if (reason) {
    const fixes: Fix[] = [];
    const free = addrsOf(t, r.addr).find((a) => a !== r.addr && !conflictReason({ ...r, id: r.key, addr: a }, all));
    if (free !== undefined) fixes.push({ label: `auf ${hex2(free)}`, tip: `Adresse ${hex2(free)}\nAm Breakout per Lötbrücke umstellen`, apply: { addr: free } });
    if (muxOn && r.type !== 'pca9546') {
      const ch = [0, 1, 2, 3].find((c) => c !== r.mux && !conflictReason({ ...r, id: r.key, mux: c }, all));
      if (ch !== undefined) fixes.push({ label: `auf K${ch}`, tip: `Mux-Kanal K${ch}\nGerät an Kanal ${ch} des PCA9546 stecken`, apply: { mux: ch } });
    }
    const other = reason.split(': ').slice(1).join(': ');
    return {
      lvl: 'bad', label: 'Konflikt', live: false, fixes,
      tip: tip('Adresskonflikt', reason, 'Gleiche Adresse auf demselben Kanal oder am Hauptbus', 'Übernehmen ist gesperrt, bis der Konflikt gelöst ist'),
      issue: r.addr === INA_ADDR ? `${hex2(INA_ADDR)} gehört dem INA237 auf der Platine` : `${hex2(r.addr)} doppelt mit ${other} · nur eines von beiden kann aktiv sein`,
    };
  }
  if (r.mux !== null && !muxOn) {
    return {
      lvl: 'bad', label: 'kein Mux', live: false,
      tip: tip('Mux-Kanal ohne PCA9546', `K${r.mux} gewählt, aber kein Multiplexer eingetragen`),
      issue: `K${r.mux} gewählt, aber kein PCA9546 eingetragen`,
      fixes: [{ label: 'auf Hauptbus', tip: 'Hauptbus\nDirekt an J62–J65', apply: { mux: null } }],
    };
  }
  if (!applied || !sameDev(r, applied)) {
    return { lvl: 'accent', label: applied ? 'geändert' : 'neu', live: false, tip: tip(applied ? 'Geändert' : 'Neu', 'Noch nicht an die Platine gesendet', 'Oben mit Übernehmen aktivieren') };
  }
  const st = liveSt ?? applied.st;
  if (ctx.v3 === false) return { lvl: 'muted', label: 'aus', live: false, tip: tip('3V3_EXT aus', 'Qwiic-Ports ohne Versorgung, keine Pull-ups') };
  const info = st ? DEV_ST[st] : undefined;
  const where = `${hex2(r.addr)}${r.mux !== null ? ` · K${r.mux}` : ''}`;
  const issue = st === 'missing' ? `Keine Antwort auf ${where} · Kabel, Lötbrücke und 3V3_EXT prüfen`
    : st === 'wrong' ? `Auf ${where} antwortet ein anderes Gerät · Typ oder Adresse prüfen`
    : st === 'conflict' ? `Adresse ${where} doppelt belegt`
    : undefined;
  return {
    lvl: info?.lvl ?? 'muted', label: st === 'ok' ? 'antwortet' : info?.label ?? 'unbekannt', live: st === 'ok', issue,
    tip: st ? DEV_ST_TIP[st] : 'Status unbekannt\nNoch keine Rückmeldung der Platine',
  };
}

/** Key live value(s) of a device, compact. */
function LiveVal({ type, v }: { type: string; v: Record<string, unknown> | undefined }) {
  if (!v) return <span className="faint">–</span>;
  const n = (x: unknown) => (typeof x === 'number' ? x : undefined);
  if (type === 'mpr121') {
    const m = n(v.touch) ?? 0;
    const pads = Array.from({ length: 12 }, (_, i) => i).filter((i) => m & (1 << i));
    return <span className="mono">{pads.length ? `Pad ${pads.join(', ')}` : 'frei'}</span>;
  }
  if (type === 'st25dv') return <span className="mono ext-uid">{String(v.uid ?? '–')}</span>;
  if (type === 'pcf8574') return <span className="mono">{n(v.in) !== undefined ? (n(v.in)!).toString(2).padStart(8, '0') : '–'}</span>;
  if (type === 'encoder') return <span className="ext-vals"><Num v={v.pos} d={0} w={3} />{v.btn ? <Chip lvl="accent">Taster</Chip> : null}</span>;
  if (type === 'pca9546') return <span className="mono">K{num(v.ch, 0)}</span>;
  const mv = MAIN_VALUES[type] ?? [];
  if (!mv.length) return <span className="faint">–</span>;
  return (
    <span className="ext-vals">
      {mv.slice(0, type === 'icm20948' ? 1 : 2).map((m) => (
        type === 'icm20948'
          ? <Num key="g" v={Math.hypot(n(v.ax) ?? 0, n(v.ay) ?? 0, n(v.az) ?? 0)} d={2} unit="g" w={4} />
          : <Num key={m.k} v={v[m.k]} d={m.d} unit={m.unit} w={m.d ? 5 : 4} />
      ))}
    </span>
  );
}

// ---------- screen ----------

export function Setup() {
  const types = useStore((s) => s.devTypes);
  TYPES = types;
  const devList = useStore((s) => s.devList);
  const scan = useStore((s) => s.scan);
  const devLive = useStore((s) => s.dev);
  const v3 = useStore((s) => s.tel?.sw['3v3ext']);
  const [rows, setRows] = useState<Row[]>(() => draftFrom(devList));
  const [err, setErr] = useState<string | null>(null);
  const [touched, setTouched] = useState(false);
  const [catOpen, setCatOpen] = useState(false);

  // Follow the board while there are no local edits (another client may change the selection).
  useEffect(() => {
    if (!touched) setRows(draftFrom(devList));
  }, [devList, touched]);

  const change = (fn: (rs: Row[]) => Row[]) => {
    setTouched(true);
    setErr(null);
    setRows(fn);
  };
  const edit = (key: string, p: Partial<Row>) => change((rs) => rs.map((r) => (r.key === key ? { ...r, ...p } : r)));
  const add = (type: string, addr: number, mux: number | null) => change((rs) => [...rs, { key: newKey(), id: '', type, addr, mux, name: '' }]);
  const remove = (key: string) => change((rs) => rs.filter((r) => r.key !== key));

  const muxOn = rows.some((r) => r.type === 'pca9546');
  const all = useMemo(() => slots(rows, types), [rows, types]);
  const reasons = useMemo(() => {
    const out: Record<string, string | null> = {};
    for (const r of all) out[r.key] = conflictReason(r, all);
    return out;
  }, [all]);

  const wanted = withIds(rows, types);
  const dirty = wanted.length !== devList.length || wanted.some((w, i) => !devList[i] || !sameDev(w, devList[i]) || w.id !== devList[i].id);
  const blocked = rows.some((r) => reasons[r.key] || (r.mux !== null && !muxOn));

  const status: Record<string, Status> = {};
  for (const r of rows) {
    const applied = r.id ? devList.find((d) => d.id === r.id) : undefined;
    status[r.key] = rowStatus(r, { reason: reasons[r.key], muxOn, applied, liveSt: applied ? devLive[applied.id]?.st : undefined, all, t: types.find((x) => x.type === r.type), v3 });
  }
  const count = (f: (s: Status) => boolean) => rows.filter((r) => f(status[r.key])).length;
  const nOk = count((s) => s.live);
  const nBad = count((s) => s.lvl === 'bad' || s.lvl === 'warn');
  const nNew = count((s) => s.lvl === 'accent');

  const apply = async () => {
    setErr(null);
    const res = await cmd<unknown>('dev.set', { devices: wanted.map(devToWire) }, { quiet: true, timeout: 15000 });
    if (!res.ok) {
      setErr(res.err ?? 'Fehler');
      return;
    }
    const list = normalizeDevList(res.data);
    setState({ devList: list.length || wanted.length === 0 ? list : wanted });
    setTouched(false);
    void refreshTests();
  };

  const reset = () => {
    setErr(null);
    setTouched(false);
    setRows(draftFrom(devList));
  };

  /** First address of the type that does not conflict (main bus first, then mux channels), or null + reason. */
  const freeAddr = (t: DevType): { addr: number | null; mux: number | null; reason: string | null } => {
    let reason: string | null = null;
    const chans: (number | null)[] = muxOn && t.type !== 'pca9546' ? [null, 0, 1, 2, 3] : [null];
    for (const m of chans) {
      for (const a of addrsOf(t, t.addr)) {
        const r = conflictReason({ id: '_new', type: t.type, addr: a, mux: m, name: t.name }, all);
        if (!r) return { addr: a, mux: m, reason: null };
        reason = reason ?? r;
      }
    }
    return { addr: null, mux: null, reason };
  };

  const lanes: { mux: number | null; rows: Row[] }[] = muxOn
    ? [null, 0, 1, 2, 3].map((m) => ({ mux: m, rows: rows.filter((r) => r.mux === m) }))
    : [{ mux: null, rows }];
  const muxName = rows.find((r) => r.type === 'pca9546');

  return (
    <div className="view-setup">
      <div className="work">
        <div className="work-scroll ext">
          <header className="ext-head">
            <h2>Extensions</h2>
            <div className="ext-sum">
              <span data-tip={'Antworten\nGerät meldet sich auf seiner Adresse, Werte kommen'}><i className="ext-pip ok" /><b className="mono">{nOk}</b> von <b className="mono">{rows.length}</b> antworten</span>
              {nBad > 0 && <span className="txt-bad" data-tip={'Probleme\nKonflikt, fehlt oder anderes Gerät\nDetails direkt am Gerät'}><i className="ext-pip bad" /><b className="mono">{nBad}</b> {nBad === 1 ? 'Problem' : 'Probleme'}</span>}
              {nNew > 0 && <span className="txt-accent" data-tip={'Nicht übernommen\nNeu oder geändert, noch nicht auf der Platine'}><i className="ext-pip accent" /><b className="mono">{nNew}</b> nicht übernommen</span>}
            </div>
            <span className="grow" />
            <Btn sm icon={<IconPlus s={12} />} onClick={() => setCatOpen(true)} title={'Modul hinzufügen\nAus dem Katalog der Adafruit-Breakouts'}>Modul hinzufügen</Btn>
            {touched && <button type="button" className="btn btn-sm btn-ghost" data-tip={'Verwerfen\nZurück zur Auswahl der Platine'} onClick={reset}>Verwerfen</button>}
            <Btn sm kind={dirty ? 'primary' : undefined} disabled={!dirty || blocked} onClick={apply}
              title={blocked ? 'Übernehmen gesperrt\nErst die Konflikte lösen' : !dirty ? 'Übernommen\nAuswahl entspricht der Platine' : tip('Übernehmen · dev.set', 'Ersetzt die Geräteauswahl der Platine', 'Prüft Konflikte, speichert im Flash', 'Gerätetests werden neu geladen')}>Übernehmen</Btn>
          </header>
          {err && <div className="err" role="alert">{err}</div>}

          <div className="ext-main">
              <section className="ext-sec">
                <div className="ext-sec-h">
                  <h3>Qwiic</h3>
                  <span className="ext-refs" data-tip={refTip('J62')}>
                    {['J62', 'J63', 'J64', 'J65'].map((j) => <span key={j} className="reftag">{j}</span>)}
                  </span>
                  <span className="grow" />
                  {v3 === false && (
                    <span className="ext-warn" data-tip={'3V3_EXT ist aus\nQwiic-Geräte und I2C-Pull-ups ohne Versorgung'}>
                      3V3_EXT aus
                      <Btn sm title={'3V3_EXT einschalten · sw 3v3ext\nVersorgt Qwiic J62–J65, NTC, Pull-ups'} onClick={() => setSwitch('3v3ext', true)}>einschalten</Btn>
                    </span>
                  )}
                </div>

                {rows.length === 0 && <div className="ext-empty">Noch keine Module. <button type="button" className="linkbtn" onClick={() => setCatOpen(true)}>Modul hinzufügen</button> oder den Bus scannen.</div>}

                {lanes.map((ln) => (
                  <div key={String(ln.mux)} className="ext-lane">
                    {muxOn && (
                      <div className="ext-lane-h" data-tip={ln.mux === null ? 'Hauptbus\nDirekt an J62–J65, auf allen Kanälen sichtbar' : tip(`Kanal K${ln.mux}`, `Hinter ${muxName?.name || 'PCA9546'} (${muxName ? hex2(muxName.addr) : ''})`, 'Gleiche Adressen auf verschiedenen Kanälen sind erlaubt')}>
                        <span className="ext-lane-l mono">{ln.mux === null ? 'Haupt' : `K${ln.mux}`}</span>
                        <span>{ln.mux === null ? 'Hauptbus' : `Mux-Kanal ${ln.mux}`}</span>
                        {ln.rows.length === 0 && <span className="faint">leer</span>}
                      </div>
                    )}
                    {ln.rows.map((r) => (
                      <ExtRow key={r.key} r={r} t={types.find((x) => x.type === r.type)} st={status[r.key]} muxOn={muxOn}
                        applied={r.id ? devList.find((d) => d.id === r.id) : undefined} v={r.id ? devLive[r.id]?.v : undefined}
                        scan={scan} onEdit={(p) => edit(r.key, p)} onRemove={() => remove(r.key)} />
                    ))}
                  </div>
                ))}

                <BusScan scan={scan} rows={rows} types={types} onTake={add} />
              </section>

              <Ports />
          </div>
          {catOpen && <Catalog types={types} rows={rows} freeAddr={freeAddr} onAdd={add} onClose={() => setCatOpen(false)} />}
        </div>
        <AskDock />
      </div>
    </div>
  );
}

// ---------- one attached device ----------

function ExtRow({ r, t, st, muxOn, applied, v, scan, onEdit, onRemove }: {
  r: Row; t?: DevType; st: Status; muxOn: boolean; applied?: DevEntry; v?: Record<string, unknown>; scan: ScanResult | null;
  onEdit(p: Partial<Row>): void; onRemove(): void;
}) {
  const p = PRODUCTS[r.type];
  const addrs = addrsOf(t, r.addr);
  const tname = t?.name ?? r.type;
  const inScan = scan ? (r.mux === null ? scan.root.includes(r.addr) || Object.values(scan.mux ?? {}).some((l) => l.includes(r.addr)) : (scan.mux?.[String(r.mux)] ?? []).includes(r.addr) || scan.root.includes(r.addr)) : undefined;
  const canOpen = !!applied && st.lvl !== 'accent';
  return (
    <div className={`ext-row lvl-${st.lvl} ${muxOn ? 'mux' : ''}`}>
      <span className="ext-ico" data-tip={t ? devTypeTip(t.type, t.name, t.addrs, t.addr) : r.type}><Glyph k={r.type} s={16} /></span>
      <div className="ext-id">
        <input className="ext-name" value={r.name} maxLength={31} placeholder={tname} spellCheck={false}
          data-tip={tip('Name', 'Frei wählbar, leer = Typname', r.id && `ID: ${r.id}`)} onChange={(e) => onEdit({ name: e.target.value })} />
        <span className="ext-what">
          {p?.what ?? tname}
          {p && <a className="ext-af" href={afUrl(p.af)} target="_blank" rel="noopener noreferrer" data-tip={tip(`Adafruit ${p.af}`, p.title, p.alt?.map((x) => `Variante: ${x.af} · ${x.title}`).join('\n'), 'Klick: Herstellerseite öffnen')}>Adafruit<IconExt s={9} /></a>}
        </span>
      </div>
      <span className="ext-addr">
        {addrs.length > 1 ? (
          <Select value={r.addr} title={tip(`Adresse ${hex2(r.addr)}`, `Mögliche: ${addrs.map(hex2).join(', ')}`, 'Umstellen am Breakout per Lötbrücke', scan && `Scan: ${inScan ? 'antwortet' : 'nicht gefunden'}`)}
            onChange={(addr) => onEdit({ addr })} options={addrs.map((a) => ({ v: a, label: hex2(a), disabled: a === INA_ADDR }))} />
        ) : <span className="mono" data-tip={tip(`Adresse ${hex2(r.addr)}`, 'Feste Adresse')}>{hex2(r.addr)}</span>}
        {muxOn && r.type !== 'pca9546' && (
          <Select value={r.mux ?? -1} title={'PCA9546-Kanal\nHaupt: direkt am Bus\nK0–K3: hinter dem Multiplexer'} onChange={(m) => onEdit({ mux: m < 0 ? null : m })}
            options={[{ v: -1, label: 'Haupt' }, ...[0, 1, 2, 3].map((c) => ({ v: c, label: `K${c}` }))]} />
        )}
      </span>
      <span className="ext-live" data-tip={st.live ? tip('Live-Wert', 'Aus der Gerätetelemetrie') : undefined}>
        {st.live ? <LiveVal type={r.type} v={v} /> : null}
      </span>
      <span className={`ext-st st-${st.lvl}`} data-tip={st.tip}><i />{st.label}</span>
      <span className="ext-act">
        {canOpen && <span className="ext-test"><TestButton candidates={devTestCandidates(applied!.id)} devId={applied!.id} /></span>}
        {canOpen && <button type="button" className="btn btn-sm btn-ghost" data-tip={tip('Live-Ansicht', 'Werte und Bedienung im Inspektor', 'Wechselt zur Platine')}
          onClick={() => applied && openComp('dev:' + applied.id)}>Live<IconChevron s={11} dir="right" /></button>}
        <button type="button" className="icon-btn sm" data-tip={'Entfernen\nErst mit Übernehmen wirksam'} onClick={onRemove}><IconClose s={12} /></button>
      </span>
      {st.issue && (
        <div className={`ext-issue txt-${st.lvl === 'bad' ? 'bad' : 'warn'}`}>
          <span>{st.issue}</span>
          {st.fixes?.map((f) => <button key={f.label} type="button" className="ext-fix" data-tip={f.tip} onClick={() => onEdit(f.apply)}>{f.label}</button>)}
        </div>
      )}
    </div>
  );
}

// ---------- scan ----------

interface Found { addr: number; mux: number | null }

function BusScan({ scan, rows, types, onTake }: { scan: ScanResult | null; rows: Row[]; types: DevType[]; onTake(type: string, addr: number, mux: number | null): void }) {
  const [warn, setWarn] = useState<string[] | null>(null);
  const [at, setAt] = useState<number | null>(null);
  const [open, setOpen] = useState(false);
  const found: Found[] = scan
    ? [...scan.root.map((a) => ({ addr: a, mux: null })), ...Object.entries(scan.mux ?? {}).flatMap(([ch, list]) => list.map((a) => ({ addr: a, mux: Number(ch) })))]
    : [];
  // found but not in the list (the INA237 and known rows are shown elsewhere)
  const extra = found.filter((f) => f.addr !== INA_ADDR && !rows.some((r) => r.addr === f.addr && (r.mux === f.mux || r.mux === null)));
  return (
    <div className="ext-scan">
      <div className="ext-scan-h">
        <button type="button" className="ext-tog" onClick={() => setOpen(!open)} data-tip={open ? 'Adressleiste einklappen' : 'Adressleiste zeigen'}>
          <IconChevron s={12} dir={open ? 'down' : 'right'} /><b>Bus-Scan</b>
        </button>
        {scan
          ? <span className="faint" data-tip={'Gefundene Adressen\nHauptbus und Mux-Kanäle zusammen, inkl. INA237'}><span className="mono">{found.length}</span> Adressen{at ? ` · ${hhmmss(at)}` : ''}</span>
          : <span className="faint">noch kein Scan · 3V3_EXT muss an sein</span>}
        {scan?.bus && (!scan.bus.sda || !scan.bus.scl) && <Chip lvl="bad" title={'Bus hängt\nEine Leitung ist low: Gerät hält SDA, Kurzschluss oder 3V3_EXT aus\nAbhilfe: Bus freigeben (Inspektor Qwiic)'}>SDA {scan.bus.sda ? 'high' : 'low'} · SCL {scan.bus.scl ? 'high' : 'low'}</Chip>}
        <span className="grow" />
        <Btn sm kind={scan ? undefined : 'primary'} icon={<IconScan s={12} />} onClick={async () => {
          const r = await runScan();
          setWarn(r.ok && r.warn?.length ? r.warn : null);
          setAt(Date.now());
          setOpen(true);
        }} title={tip('Scan · i2c.scan', 'Fragt 0x08–0x77 ab, mit PCA9546 auch K0–K3', 'Braucht 3V3_EXT (Pull-ups)', 'Unbekannte Funde lassen sich direkt eintragen')}>Scannen</Btn>
      </div>
      {warn && <div className="txt-warn">{warn.join(' · ')}</div>}
      {scan && open && (
        <AddrMap
          rows={[{ label: 'Haupt', found: scan.root }, ...Object.entries(scan.mux ?? {}).map(([ch, a]) => ({ label: `K${ch}`, found: a }))]}
          expected={rows.map((r) => ({ addr: r.addr, mux: r.mux === null ? 'Haupt' : `K${r.mux}`, name: r.name || typeName(types, r.type) }))}
        />
      )}
      {scan && extra.length > 0 && (
        <div className="ext-found">
          <span className="ext-found-l" data-tip={'Gefunden, nicht eingetragen\nAntwortet auf dem Bus, steht aber nicht in der Liste'}>Gefunden, nicht eingetragen</span>
          {extra.map((f) => <FoundChip key={`${f.mux}:${f.addr}`} f={f} rows={rows} types={types} onTake={onTake} />)}
        </div>
      )}
    </div>
  );
}

function FoundChip({ f, rows, types, onTake }: { f: Found; rows: Row[]; types: DevType[]; onTake(type: string, addr: number, mux: number | null): void }) {
  const cands = types.filter((t) => t.addrs.includes(f.addr)).sort((a, b) => Number(b.addr === f.addr) - Number(a.addr === f.addr));
  const [pick, setPick] = useState(cands[0]?.type ?? '');
  const muxSelected = rows.some((r) => r.type === 'pca9546');
  const type = cands.length === 1 ? cands[0].type : pick;
  const why = !cands.length ? null : f.mux !== null && !muxSelected ? 'erst PCA9546 eintragen'
    : conflictReason({ id: '', type, addr: f.addr, mux: f.mux, name: '' }, slots(rows, types));
  return (
    <span className={`fchip ${cands.length ? 'new' : ''}`} data-tip={tip(`${hex2(f.addr)} gefunden · ${chName(f.mux)}`, cands.length ? `Mögliche Typen: ${cands.map((c) => c.name).join(', ')}` : 'Kein bekannter Typ auf dieser Adresse', 'Noch nicht eingetragen')}>
      <b className="mono">{hex2(f.addr)}</b>{f.mux !== null && <i>K{f.mux}</i>}
      {!cands.length ? <span className="faint">unbekannt</span> : cands.length === 1 ? <span>{cands[0].name}</span> : (
        <Select<string> value={pick} onChange={setPick} title={'Mehrdeutige Adresse\nMehrere Typen nutzen diese Adresse: richtigen wählen'} options={cands.map((c) => ({ v: c.type, label: c.name }))} />
      )}
      {cands.length > 0 && (why
        ? <span className="faint" data-tip={`Nicht eintragbar\n${why}`}>{why}</span>
        : <button type="button" className="btn btn-sm btn-primary" data-tip={'Eintragen\nDanach oben mit Übernehmen an die Platine senden'} onClick={() => onTake(type, f.addr, f.mux)}><IconPlus s={11} />Eintragen</button>)}
    </span>
  );
}

// ---------- catalog ----------

function Catalog({ types, rows, freeAddr, onAdd, onClose }: { types: DevType[]; rows: Row[]; freeAddr(t: DevType): { addr: number | null; mux: number | null; reason: string | null }; onAdd(type: string, addr: number, mux: number | null): void; onClose(): void }) {
  const [q, setQ] = useState('');
  const ql = q.trim().toLowerCase();
  const hit = (...s: (string | number | undefined)[]) => !ql || s.some((x) => x !== undefined && String(x).toLowerCase().includes(ql));
  let shown = 0;
  useEffect(() => {
    const k = (e: KeyboardEvent) => e.key === 'Escape' && onClose();
    window.addEventListener('keydown', k);
    return () => window.removeEventListener('keydown', k);
  }, [onClose]);
  return (
    <div className="ext-drawer-bg" onClick={(e) => e.target === e.currentTarget && onClose()}>
    <aside className="ext-cat" role="dialog" aria-label="Modul hinzufügen">
      <div className="ext-cat-h">
        <h3>Modul hinzufügen</h3>
        <span className="grow" />
        <button type="button" className="icon-btn sm" onClick={onClose} data-tip={'Schließen · Esc'}><IconClose s={13} /></button>
      </div>
      <input autoFocus className="text ext-search" type="search" value={q} placeholder="Suchen: Name, Funktion, Adresse" onChange={(e) => setQ(e.target.value)}
        data-tip={'Katalog durchsuchen\nName, Funktion, Adafruit-Nummer oder Adresse (z. B. 0x44)'} />
      <div className="ext-cat-list">
        {GROUPS.map((g) => {
          const ts = types.filter((t) => t.group === g.key && hit(t.name, t.type, PRODUCTS[t.type]?.what, PRODUCTS[t.type]?.af, PRODUCTS[t.type]?.alt?.[0]?.af, ...addrsOf(t, t.addr).map(hex2)));
          if (!ts.length) return null;
          shown += ts.length;
          return (
            <div key={g.key} className="cat-g">
              <div className="cat-gh">{g.label}</div>
              {ts.map((t) => {
                const n = rows.filter((r) => r.type === t.type).length;
                const free = freeAddr(t);
                const p = PRODUCTS[t.type];
                const as = addrsOf(t, t.addr);
                return (
                  <div key={t.type} className={`cat-item ${n ? 'used' : ''}`}>
                    <span className="cat-ico"><Glyph k={t.type} s={18} /></span>
                    <span className="cat-txt" data-tip={tip(devTypeTip(t.type, t.name, t.addrs, t.addr), n > 0 && `Eingetragen: ${n}×`, free.addr === null ? `Nicht frei: ${free.reason ?? 'alle Adressen belegt'}` : `Nächste freie: ${hex2(free.addr)} · ${chName(free.mux)}`)}>
                      <span className="cat-n">{t.name}{n > 0 && <span className="cat-c mono"> {n}×</span>}</span>
                      <span className="cat-w">{p?.what ?? ''} · <span className="mono">{as.length > 3 ? `${hex2(as[0])}–${hex2(as[as.length - 1])}` : as.map(hex2).join(' ')}</span></span>
                    </span>
                    {p && <a className="ext-af sm" href={afUrl(p.af)} target="_blank" rel="noopener noreferrer" data-tip={tip(`Adafruit ${p.af}`, p.title, p.alt?.map((x) => `Variante: ${x.af} · ${x.title}`).join('\n'), 'Klick: Herstellerseite öffnen')}>{p.af}<IconExt s={10} /></a>}
                    <button className="icon-btn sm add" disabled={free.addr === null} data-tip={free.addr === null ? `Keine freie Adresse\n${free.reason ?? ''}` : `Hinzufügen auf ${hex2(free.addr)}\n${chName(free.mux)}; erst mit Übernehmen aktiv`}
                      onClick={() => free.addr !== null && onAdd(t.type, free.addr, free.mux)}><IconPlus s={13} /></button>
                  </div>
                );
              })}
            </div>
          );
        })}
        {(() => {
          const ps = PASSIVE.filter((p) => hit(p.name, p.what, p.af, 'passiv'));
          if (!ps.length) return shown === 0 ? <div className="ext-empty">Nichts gefunden</div> : null;
          return (
            <div className="cat-g">
              <div className="cat-gh" data-tip={'Passive Teile\nKein Treiber, keine Adresse, kein Eintrag nötig\nGeräte dahinter erscheinen im Scan'}>Passiv · kein Eintrag nötig</div>
              {ps.map((p) => (
                <div key={p.af} className="cat-item passive">
                  <span className="cat-ico"><Glyph k={p.af === 5625 ? 'hub' : p.af === 5961 ? 'breakout' : 'booster'} s={18} /></span>
                  <span className="cat-txt" data-tip={tip(p.name, p.what, 'Passiv: kein Eintrag, keine Adresse')}>
                    <span className="cat-n">{p.name}</span>
                    <span className="cat-w">{p.what}</span>
                  </span>
                  <a className="ext-af sm" href={afUrl(p.af)} target="_blank" rel="noopener noreferrer" data-tip={tip(`Adafruit ${p.af}`, p.title, 'Klick: Herstellerseite öffnen')}>{p.af}<IconExt s={10} /></a>
                  <span />
                </div>
              ))}
            </div>
          );
        })()}
      </div>
    </aside>
    </div>
  );
}

// ---------- non-I2C attachments ----------

function Ports() {
  const a = attach.use((v) => v);
  const tel = useStore((s) => s.tel);
  const set = (p: Partial<Attach>) => attach.set(p);
  const cells = tel?.bat.cells;
  const wsN = tel?.ws.n;
  const ntc = NTC_ST[tel?.temp.ntc_st ?? 'off'];

  const setStrip = (strip: Attach['strip']) => {
    const n = strip === 'custom' ? a.stripN : STRIP_N[strip];
    set({ strip, stripN: n });
    void cmd('ws', { n });
  };

  return (
    <section className="ext-sec">
      <div className="ext-sec-h">
        <h3 data-tip={'Weitere Anschlüsse\nNicht erkennbar: nur dem UI bekannt (im Browser gespeichert)\nZellen und LED-Anzahl gehen an die Platine\nKlick auf eine Zeile: einstellen'}>Weitere Anschlüsse</h3>
      </div>
      <div className="ports">
        <Port g="led" l="LED-Leiste" refs={['J60']} what={a.strip === 'custom' ? `${a.stripN} LEDs` : { a: 'Leiste A · 10 LEDs', b: 'Leiste B · 5 LEDs', ab: 'A + B · 15 LEDs' }[a.strip]}
          live={<span data-tip={'Anzahl in der Firmware\nWert aus der Telemetrie (ws.n)'}><Num v={wsN} d={0} w={2} unit="LEDs" lvl={wsN !== undefined && wsN !== a.stripN ? 'warn' : undefined} /></span>}>
          <Seg value={a.strip} onChange={setStrip} options={[
            { v: 'a', label: 'A · 10', title: 'Leiste A\n10 × WS2812B-2020, 56 mm\nsendet ws n=10' }, { v: 'b', label: 'B · 5', title: 'Leiste B\n5 × WS2812B-5050, 56 mm\nsendet ws n=5' }, { v: 'ab', label: 'A+B · 15', title: 'A und B verkettet\nOUT von A → IN von B\nsendet ws n=15' }, { v: 'custom', label: 'eigene', title: 'Eigene Anzahl\n1–300 LEDs' },
          ]} />
          {a.strip === 'custom' && <NumField value={a.stripN} min={1} max={300} w={4} unit="LEDs" onCommit={(n) => { set({ stripN: n }); void cmd('ws', { n }); }} />}
        </Port>
        <Port g="ntc" l="NTC" refs={['J53']} what={a.ntc ? `B ${a.ntcB} K · R25 ${num(a.ntcR25 / 1000, 1)} kΩ` : 'keiner'}
          live={!a.ntc ? <span className="faint">–</span> : tel?.temp.ntc_st === 'ok' ? <Num v={tel.temp.ntc} d={1} unit="°C" w={4} /> : <span className={`txt-${ntc.lvl}`} data-tip={tip('NTC-Zustand', ntc.label)}>{ntc.label}</span>}>
          <Seg value={a.ntc ? 'y' : 'n'} onChange={(v) => set({ ntc: v === 'y' })} options={[{ v: 'n', label: 'keiner', title: 'Kein Fühler\nNTC-Kachel wird ausgeblendet' }, { v: 'y', label: 'NTC', title: 'NTC an J53\n10 kΩ, Teiler an 3V3_EXT' }]} />
          {a.ntc && <>
            <NumField value={a.ntcB} min={1000} max={10000} step={10} w={5} unit="K" title={'B-Wert · ntc.cfg b\nAus dem Datenblatt des Fühlers'} onCommit={(b) => { set({ ntcB: b }); void cmd('ntc.cfg', { b, r25: a.ntcR25 }); }} />
            <NumField value={a.ntcR25} min={100} max={1000000} step={100} w={6} unit="Ω" title={'R25 · ntc.cfg r25\nWiderstand bei 25 °C'} onCommit={(r25) => { set({ ntcR25: r25 }); void cmd('ntc.cfg', { b: a.ntcB, r25 }); }} />
          </>}
        </Port>
        <Port g="bat" l="Akku" refs={['J10']} what={cells ? `${cells}S` : '–'}
          live={tel?.bat.src === 'bat' ? <span data-tip={tip('Akku', `${num(tel.bat.v, 2)} V gesamt`, `${num(tel.bat.cell, 2)} V je Zelle`)}><Num v={tel.bat.cell} d={2} unit="V/Zelle" w={4} /></span> : <span className="faint" data-tip={'Kein Akku\nVersorgung nur über USB'}>nur USB</span>}>
          <Seg value={cells} onChange={(n) => void cmd('bat.cfg', { cells: n })} options={[3, 4, 5, 6, 7].map((n) => ({ v: n, label: `${n}S`, title: `${n}S · bat.cfg cells=${n}\n${n * 3} – ${(n * 4.2).toFixed(1).replace('.', ',')} V` }))} />
        </Port>
        <Port g="motor" l="Motor / ESC" refs={['J20', 'J61']} what={{ pwm: 'PWM-ESC', servo: 'Servo-ESC', xiaomi: 'Xiaomi-UART' }[a.motType]}
          live={<span data-tip={tip('Motorsignal', `Modus: ${tel?.motsig.mode ?? '–'}`, `Tacho: ${num(tel?.tacho.rpm, 0)} rpm`)}>{tel?.motsig.mode && tel.motsig.mode !== 'off' ? <Num v={tel.tacho.rpm} d={0} unit="rpm" w={5} /> : <span className="faint">aus</span>}</span>}>
          <Seg value={a.motType} onChange={(motType) => set({ motType })} options={[{ v: 'pwm', label: 'PWM', title: 'PWM-ESC\nDuty-Sollwert an J61 Pin 2' }, { v: 'servo', label: 'Servo-ESC', title: 'Servo-ESC\nPuls 1000–2000 µs, 50 Hz' }, { v: 'xiaomi', label: 'Xiaomi-UART', title: 'Xiaomi-ESC\nUART 9600 8E1, RX invertiert' }]} />
        </Port>
        <Port g="brush" l="Bürste" refs={['J22']} what={a.brush ? 'Bürstenmotor' : 'keine'}
          live={!a.brush ? <span className="faint">–</span> : <span className={tel?.sw.brush || tel?.brush_pwm ? 'txt-accent' : 'faint'}>{tel?.brush_pwm ? `PWM ${tel.brush_pwm.duty} %` : tel?.sw.brush ? 'an' : 'aus'}</span>}>
          <Seg value={a.brush ? 'y' : 'n'} onChange={(v) => set({ brush: v === 'y' })} options={[{ v: 'y', label: 'ja', title: 'Bürstenmotor an J22' }, { v: 'n', label: 'nein', title: 'Keine Bürste\nJ22 wird als leer angezeigt' }]} />
        </Port>
        <Port g="jumper" l="V_MOT (JP60)" refs={['JP60']} what={{ '3v3': 'Kappe auf 3,3 V', '5v': 'Kappe auf 5 V', none: 'keine Kappe' }[a.jp60]}
          live={a.jp60 === 'none' ? <span className="txt-warn" data-tip={'Ohne Kappe kein V_MOT\nKein TX-Pegel an J61 Pin 2, keine Pull-ups für RX/Tacho'}>kein TX-Pegel</span> : <span className="faint" data-tip={'Nicht messbar\nStellung nur hier eingetragen'}>nicht messbar</span>}>
          <Seg value={a.jp60} onChange={(jp60) => set({ jp60 })} options={[{ v: '3v3', label: '3,3 V', title: 'Kappe 1–2\nV_MOT aus 3V3_EXT' }, { v: '5v', label: '5 V', title: 'Kappe 2–3\nV_MOT aus 5V_EXT (Schiene muss an sein)' }, { v: 'none', label: 'keine Kappe', title: 'Keine Kappe\nV_MOT offen' }]} />
        </Port>
      </div>
    </section>
  );
}

const PORT_TIP: Record<string, string> = {
  'LED-Leiste': 'LED-Leiste\nWelche HMI-Leiste an J60 hängt',
  NTC: 'NTC\nFühler an J53 und seine Kennwerte',
  Akku: 'Akku\nZellenzahl für Zellspannung und Ladestand',
  'Motor / ESC': 'Motor / ESC\nLeistung an J20, Signal an J61\nArt der ESC: Vorgabe für Abläufe',
  Bürste: 'Bürste\nOb an J22 ein Bürstenmotor hängt',
  'V_MOT (JP60)': 'V_MOT-Quelle\nStellung der Jumperkappe JP60 (nicht messbar)',
};

function Port({ g, l, refs, what, live, children }: { g: string; l: string; refs: string[]; what: ReactNode; live: ReactNode; children: ReactNode }) {
  const [open, setOpen] = useState(false);
  return (
    <div className={`port ${open ? 'open' : ''}`}>
      <button type="button" className="port-h" aria-expanded={open} onClick={() => setOpen(!open)} data-tip={`${PORT_TIP[l] ?? l}\nKlick: ${open ? 'zuklappen' : 'einstellen'}`}>
        <span className="ext-ico"><Glyph k={g} s={16} /></span>
        <span className="port-id"><b>{l}</b><span className="port-refs">{refs.join(' · ')}</span></span>
        <span className="port-set">{what}</span>
        <span className="ext-live">{live}</span>
        <IconChevron s={11} dir={open ? 'down' : 'right'} />
      </button>
      {open && <div className="port-c">{children}</div>}
    </div>
  );
}
