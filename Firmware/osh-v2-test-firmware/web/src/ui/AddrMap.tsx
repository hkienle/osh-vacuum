import { INA_ADDR } from '../proto';
import { hex2 } from '../catalog';
import { useStore } from '../store';
import { tip } from '../lib/tips';

const ADDRS = Array.from({ length: 0x78 - 0x08 }, (_, i) => i + 0x08);

/** Address strip 0x08–0x77; found addresses raised, expected-but-missing outlined red. */
export function AddrMap({ rows, expected = [] }: { rows: { label: string; found: number[] }[]; expected?: { addr: number; mux: string; name: string }[] }) {
  const types = useStore((st) => st.devTypes);
  const cellTip = (a: number, row: string, found: boolean, exp?: { name: string }) => {
    const users = types.filter((t) => t.addrs.includes(a)).map((t) => t.name);
    const same = expected.filter((e) => e.addr === a && (e.mux === row || e.mux === 'Haupt' || row === 'Haupt'));
    return tip(
      `${hex2(a)} · ${row === 'Haupt' ? 'Hauptbus' : 'Kanal ' + row}`,
      a === INA_ADDR ? 'INA237 U13 (Platine), reserviert' : exp ? `Gewählt: ${exp.name}` : undefined,
      found ? 'Scan: antwortet' : exp ? 'Scan: fehlt' : 'frei',
      same.length > 1 && `Konflikt: ${same.map((e) => e.name).join(', ')}`,
      users.length > 0 && `Typen: ${users.join(', ')}`,
    );
  };
  return (
    <div className="amap">
      {rows.map((r) => (
        <div key={r.label} className="amap-row">
          <span className="amap-l" data-tip={r.label === 'Haupt' ? 'Hauptbus\nDirekt an IO8/IO9, auf allen Kanälen sichtbar' : `Kanal ${r.label}\nHinter dem PCA9546-Multiplexer`}>{r.label}</span>
          <div className="amap-cells">
            {ADDRS.map((a) => {
              const found = r.found.includes(a);
              const exp = expected.find((e) => e.addr === a && e.mux === r.label);
              const cls = found ? (a === INA_ADDR ? 'ina' : 'found') : exp ? 'missing' : '';
              return (
                <span key={a} className={`amap-c ${cls} ${a % 16 === 0 ? 'major' : ''} ${a % 2 ? 'odd' : ''}`} data-tip={cellTip(a, r.label, found, exp)}>
                  {found || exp ? <b>{a.toString(16).toUpperCase().padStart(2, '0')}</b> : null}
                </span>
              );
            })}
          </div>
        </div>
      ))}
      <div className="amap-row amap-axis">
        <span className="amap-l" />
        <div className="amap-cells">
          {ADDRS.map((a) => <span key={a} className="amap-c">{a % 16 === 0 || a === 0x08 ? <i>{hex2(a)}</i> : null}</span>)}
        </div>
      </div>
    </div>
  );
}
