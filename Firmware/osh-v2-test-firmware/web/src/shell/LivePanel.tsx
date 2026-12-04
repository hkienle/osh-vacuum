import type { ReactNode } from 'react';
import { useStore } from '../store';
import { nav, select } from '../nav';
import { attach } from '../attach';
import { compCandidates, useResult } from '../lib/tests';
import { Dot, Num } from '../ui/basic';
import { BUTTONS } from '../live';
import { setpointText } from '../inspect/motor';
import { NTC_ST } from '../inspect/temps';
import { MAIN_VALUES, DEV_ST } from '../devices/meta';
import { SwitchBar } from './SwitchBar';
import { num } from '../lib/fmt';
import { COMP_TIP, DEV_ST_TIP, MOT_MODE_TIP, RES_TIP, TEMP_TIP, devRowTip, tip } from '../lib/tips';

/**
 * Left column: a compact status board. Switches first (the controls used most), then one block per area with only
 * the number that matters; details live in the inspector. Voltage/current/power are in the header, not repeated here.
 */
export function LivePanel({ switchMarked }: { switchMarked?: boolean }) {
  const t = useStore((s) => s.tel?.temp);
  const m = useStore((s) => s.tel?.motsig);
  const tacho = useStore((s) => s.tel?.tacho);
  const btn = useStore((s) => s.tel?.btn);
  const count = useStore((s) => s.btnCount);
  const i2c = useStore((s) => s.tel?.i2c);
  const devs = useStore((s) => s.devList);
  const devVals = useStore((s) => s.dev);
  const sel = nav.use((v) => v.sel);
  const a = attach.use((v) => v);
  const ntc = NTC_ST[t?.ntc_st ?? 'off'];
  const types = useStore((s) => s.devTypes);
  const fwCount = useStore((s) => s.tel?.btn_n);
  const okDevs = devs.filter((d) => d.st === 'ok').length;
  return (
    <aside className="livep">
      <SwitchBar marked={switchMarked} />
      <div className="livep-scroll">
        <Block title="Motor" comp="motsig" sub={m?.mode && m.mode !== 'off' ? m.mode : 'aus'}>
          <button className={`ltile wide ${sel === 'motsig' ? 'sel' : ''}`} onClick={() => select('motsig')} data-tip={tip(
            'Drehzahl · Tacho J61 Pin 4',
            'Eingang: IO16, invertiert, Pull-up über V_MOT',
            `rpm = Tacho-Hz × 60 / Pulse pro Umdrehung (${tacho?.ppr ?? '?'})`,
            `Tacho: ${num(tacho?.hz, 1)} Hz`,
            `Signal: ${m?.mode ? MOT_MODE_TIP[m.mode].split('\n')[0] : '–'} · ${m?.mode && m.mode !== 'off' ? setpointText(m) : 'aus'}`,
            'Klick: Inspektor Motorsignal',
          )}>
            <span className="ltile-big"><Num v={tacho?.rpm} d={0} unit="rpm" w={6} /></span>
            <span className="ltile-sub mono">{m?.mode && m.mode !== 'off' ? setpointText(m) : 'kein Signal'}</span>
          </button>
        </Block>

        <Block title="Taster" comp="btn">
          <div className="lkeys">
            {BUTTONS.map((x) => (
              <button key={x.name} className={`lkey ${btn?.[x.name] ? 'down' : ''}`} onClick={() => select('btn')} data-tip={tip(
                `Taster ${x.label}`,
                `Pin: ${x.pin}, aktiv low`,
                `Bauteile: ${x.refs.join(' + ')}`,
                x.name === 'boot' ? 'Low beim Reset: Download-Modus' : 'Weckt aus Deep Sleep (ext1)',
                `Zustand: ${btn?.[x.name] ? 'gedrückt' : 'offen'}`,
                `Zähler UI / FW: ${count[x.name] ?? 0} / ${fwCount?.[x.name] ?? '–'}`,
              )}>
                <b>{x.label}</b>
                <span className="lkey-n">{count[x.name] ?? 0}×</span>
              </button>
            ))}
          </div>
        </Block>

        <Block title="Temperaturen" comp="temp">
          <div className="ltiles">
            {a.ntc && (
              <button className={`ltile ${sel === 'ntc' ? 'sel' : ''}`} onClick={() => select('ntc')} data-tip={tip(TEMP_TIP.ntc, t?.ntc_r != null && `Widerstand: ${num(t.ntc_r / 1000, 2)} kΩ`, `Status: ${ntc.label}`)}>
                <span className="ltile-l">NTC</span>
                {t?.ntc_st === 'ok'
                  ? <span className="ltile-v"><Num v={t?.ntc} d={1} unit="°C" w={4} /></span>
                  : <span className={`ltile-v txt-${ntc.lvl === 'muted' ? 'muted' : ntc.lvl}`}>{ntc.label}</span>}
              </button>
            )}
            <button className={`ltile ${sel === 'temp' ? 'sel' : ''}`} onClick={() => select('temp')} data-tip={TEMP_TIP.ina}>
              <span className="ltile-l">INA237</span>
              <span className="ltile-v"><Num v={t?.ina} d={1} unit="°C" w={4} /></span>
            </button>
            <button className={`ltile ${sel === 'temp' ? 'sel' : ''}`} onClick={() => select('temp')} data-tip={TEMP_TIP.chip}>
              <span className="ltile-l">ESP32</span>
              <span className="ltile-v"><Num v={t?.chip} d={1} unit="°C" w={4} /></span>
            </button>
          </div>
        </Block>

        <Block
          title="Geräte" comp="i2c"
          sub={devs.length ? <span className={okDevs < devs.length ? 'txt-warn' : ''} data-tip={`Geräte ok / gewählt\n${okDevs} von ${devs.length} antworten`}>{okDevs}/{devs.length} ok</span> : undefined}
          extra={i2c?.err ? <span className="txt-bad" data-tip={'I2C-Fehler seit Start\nNACK oder Timeout auf dem Bus\nUrsache oft: Gerät fehlt, Kabel, 3V3_EXT'}>{i2c.err} Fehler</span> : undefined}
        >
          {devs.length === 0 && <button className="ldev empty" data-tip={'Keine I2C-Geräte eingetragen\nKlick: Extensions öffnen'} onClick={() => nav.set({ view: 'setup' })}>keine eingetragen · Extensions</button>}
          {devs.map((d) => {
            const st = d.st ? DEV_ST[d.st] : undefined;
            const mv = MAIN_VALUES[d.type]?.[0];
            const v = devVals[d.id]?.v;
            return (
              <button key={d.id} className={`ldev ${sel === 'dev:' + d.id ? 'sel' : ''}`} onClick={() => select('dev:' + d.id)} data-tip={devRowTip(d, types.find((x) => x.type === d.type))}>
                <Dot st={st?.lvl === 'ok' ? 'ok' : st?.lvl === 'muted' ? 'off' : st?.lvl} title={d.st ? DEV_ST_TIP[d.st] : 'Status unbekannt'} />
                <span className="ldev-n">{d.name || d.type}</span>
                <span className="ldev-v">{d.st === 'ok' && mv && v ? <Num v={v[mv.k]} d={mv.d} unit={mv.unit} w={5} /> : <span className={`txt-${st?.lvl ?? 'muted'}`}>{st?.label ?? '–'}</span>}</span>
              </button>
            );
          })}
        </Block>
      </div>
    </aside>
  );
}

function Block({ title, comp, sub, extra, children }: { title: string; comp: string; sub?: ReactNode; extra?: ReactNode; children: ReactNode }) {
  const res = useResult(compCandidates(comp));
  return (
    <section className="lblk">
      <button className="lblk-h" onClick={() => select(comp)} data-tip={tip(COMP_TIP[comp] ?? title, `Test: ${RES_TIP[res ?? 'none'].split('\n')[0]}`, 'Klick: im Inspektor öffnen')}>
        <h3>{title}</h3>
        {sub && <span className="lblk-sub">{sub}</span>}
        <span className="grow" />
        {extra && <span className="lblk-sub">{extra}</span>}
        <Dot st={res} />
      </button>
      {children}
    </section>
  );
}

