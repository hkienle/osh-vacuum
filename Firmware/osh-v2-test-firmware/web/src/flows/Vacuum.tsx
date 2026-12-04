import { useState } from 'react';
import { useStore } from '../store';
import { cmd } from '../net/bridge';
import type { VacCfg } from '../proto';
import { attach } from '../attach';
import { Btn, Chip, Num, NumField, Readout, Row, Section, Seg, Select, Toggle } from '../ui/basic';
import { IconClose, IconPlus } from '../ui/icons';
import { tip } from '../lib/tips';

const DEF_STAGES: Record<VacCfg['out'], (number | string)[]> = { pwm: [30, 55, 80], servo: [1200, 1500, 1800], xiaomi: ['eco', 'mid', 'boost'] };
const PHASE: Record<string, { label: string; lvl: 'muted' | 'warn' | 'ok' | 'accent' }> = {
  idle: { label: 'bereit', lvl: 'muted' }, arming: { label: 'wartet auf TRIG', lvl: 'accent' }, run: { label: 'läuft', lvl: 'ok' }, stopping: { label: 'stoppt', lvl: 'warn' },
};

function initialCfg(board: Record<string, unknown> | null): VacCfg {
  const a = attach.get();
  const fromBoard = board?.vac as Partial<VacCfg> | undefined;
  return { trig: 'toggle', out: a.motType, stages: DEF_STAGES[a.motType], brush: a.brush, uv: 19.8, ot: 60, ws: true, ...fromBoard };
}

export function Vacuum() {
  const board = useStore((s) => s.boardCfg);
  const [cfg, setCfg] = useState<VacCfg>(() => initialCfg(board));
  const [dirty, setDirty] = useState(false);
  const set = (p: Partial<VacCfg>) => {
    setCfg((c) => ({ ...c, ...p }));
    setDirty(true);
  };
  const vac = useStore((s) => s.tel?.vac);
  const rpm = useStore((s) => s.tel?.tacho.rpm);
  const b = useStore((s) => s.tel?.bat);
  const ntc = useStore((s) => s.tel?.temp.ntc);
  const phase = vac?.phase ?? (vac?.run ? 'run' : vac?.on ? 'arming' : 'idle');
  const ph = PHASE[phase] ?? PHASE.idle;
  const unit = cfg.out === 'pwm' ? '%' : cfg.out === 'servo' ? 'µs' : '';

  const setStage = (i: number, v: number | string) => set({ stages: cfg.stages.map((x, j) => (j === i ? v : x)) });

  return (
    <div className="vac">
      <div className="flow-head">
        <div className="flow-title"><h2>Sauger-Bedienung</h2><Chip lvl={ph.lvl} title={tip(`Phase: ${ph.label}`, 'bereit: Bedienung aus', 'wartet auf TRIG: an, Motor steht', 'läuft: Motor auf Stufe', 'stoppt: Motor läuft aus, dann MOT aus')}>{ph.label}</Chip></div>
      </div>
      <div className="vac-top">
        <button className={`vac-power ${vac?.on ? 'on' : ''}`} onClick={() => void cmd('vac', { on: !vac?.on })} data-tip={tip(`Sauger-Bedienung ${vac?.on ? 'an' : 'aus'} · vac on=${!vac?.on}`, 'An: die Taster steuern den Motor', 'TRIG: Start/Stopp (Halten oder Umschalten)', 'PLUS / MINUS: Stufe', 'NOT-AUS beendet sie sofort')}>
          <span className="vac-ring"><svg viewBox="0 0 24 24" width="30" height="30" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round"><path d="M12 3v8" /><path d="M6.3 6.8a8 8 0 1 0 11.4 0" /></svg></span>
          <b>{vac?.on ? 'An' : 'Aus'}</b>
        </button>
        <div className="vac-stages">
          {cfg.stages.map((s, i) => (
            <span key={i} className={`vac-stage ${vac?.run && vac.stage === i + 1 ? 'cur' : ''}`} data-tip={`Stufe ${i + 1}\nSollwert: ${String(s)}${unit && ' ' + unit}${vac?.run && vac.stage === i + 1 ? '\nAktiv' : ''}`}>
              <b>{i + 1}</b><small>{String(s)}{unit && ` ${unit}`}</small>
            </span>
          ))}
        </div>
        <div className="readouts readouts-tight">
          <Readout l="Drehzahl" tip={'Drehzahl\nTacho J61 Pin 4'}><Num size="lg" v={rpm} d={0} unit="rpm" w={6} /></Readout>
          <Readout l="Strom" tip={'Strom Motorpfad\nShunt R100 (Motor + Bürste)'}><Num size="lg" v={b?.i} d={2} unit="A" w={5} /></Readout>
          <Readout l="Leistung" tip={'Leistung Motorpfad\nU × I'}><Num size="lg" v={b?.p} d={0} unit="W" w={4} /></Readout>
          <Readout l="Akku" tip={`Akkuspannung\nAbschaltung unter ${cfg.uv} V (Unterspannung)`}><Num size="lg" v={b?.v} d={1} unit="V" w={4} /></Readout>
          <Readout l="NTC" tip={`NTC J53\nAbschaltung über ${cfg.ot} °C (NTC-Grenze)`}><Num size="lg" v={ntc} d={1} unit="°C" w={4} /></Readout>
        </div>
      </div>
      <Section title="Konfiguration" right={<Btn sm kind={dirty ? 'primary' : undefined} title={tip('Übernehmen · vac.cfg', dirty ? 'Geänderte Einstellungen an die Platine senden' : 'Keine Änderungen')} onClick={async () => {
        const r = await cmd('vac.cfg', { ...cfg });
        if (r.ok) setDirty(false);
      }}>Übernehmen</Btn>}>
        <div className="cols">
          <div>
            <Row l="TRIG" title={'TRIG-Verhalten · vac.cfg trig'}><Seg value={cfg.trig} onChange={(trig) => set({ trig })} options={[{ v: 'hold', label: 'Halten', title: 'Halten\nMotor läuft, solange TRIG gedrückt ist' }, { v: 'toggle', label: 'Umschalten', title: 'Umschalten\nTRIG startet, nochmal TRIG stoppt' }]} /></Row>
            <Row l="Ausgang" title={'Signal an J61 · vac.cfg out\nWechsel setzt die Stufen auf Standardwerte'}><Seg value={cfg.out} onChange={(out) => set({ out, stages: DEF_STAGES[out] })} options={[{ v: 'pwm', label: 'PWM', title: 'PWM\nStufen in % Duty' }, { v: 'servo', label: 'Servo-ESC', title: 'Servo-ESC\nStufen in µs Pulsbreite' }, { v: 'xiaomi', label: 'Xiaomi', title: 'Xiaomi-UART\nStufen eco / mid / boost' }]} /></Row>
            <Row l="Bürste mit" title={'Bürste mitschalten · vac.cfg brush\nBRUSH (J22) läuft mit dem Motor'}><Toggle on={cfg.brush} onChange={(brush) => set({ brush })} /></Row>
            <Row l="LED-Leiste" sub="Stufe + Akku" title={'LED-Leiste · vac.cfg ws\nZeigt Stufe und Akkustand auf J60'}><Toggle on={cfg.ws} onChange={(ws) => set({ ws })} /></Row>
          </div>
          <div>
            <Row l="Unterspannung"><NumField title={'Unterspannung · vac.cfg uv\nUnter dieser Akkuspannung stoppt der Motor\nz. B. 3,3 V × Zellzahl'} value={cfg.uv} min={5} max={30} step={0.1} unit="V" w={4} onCommit={(uv) => set({ uv })} /></Row>
            <Row l="NTC-Grenze"><NumField title={'NTC-Grenze · vac.cfg ot\nÜber dieser NTC-Temperatur stoppt der Motor'} value={cfg.ot} min={20} max={120} unit="°C" w={4} onCommit={(ot) => set({ ot })} /></Row>
          </div>
        </div>
        <div className="stages-edit">
          <span className="cap" data-tip={'Stufen · vac.cfg stages\nPLUS / MINUS wählt die Stufe, 1–8 Stufen'}>Stufen</span>
          {cfg.stages.map((s, i) => (
            <span key={i} className="stage-ed">
              <i>{i + 1}</i>
              {cfg.out === 'xiaomi'
                ? <Select value={String(s)} onChange={(v) => setStage(i, v)} options={['eco', 'mid', 'boost'].map((x) => ({ v: x, label: x }))} />
                : <NumField title={`Stufe ${i + 1}`} value={Number(s)} min={cfg.out === 'pwm' ? 0 : 500} max={cfg.out === 'pwm' ? 100 : 2500} step={cfg.out === 'pwm' ? 5 : 10} unit={unit} w={4} onCommit={(v) => setStage(i, v)} />}
              <button className="icon-btn sm" data-tip={`Stufe ${i + 1} entfernen`} disabled={cfg.stages.length <= 1} onClick={() => set({ stages: cfg.stages.filter((_, j) => j !== i) })}><IconClose s={11} /></button>
            </span>
          ))}
          <button className="btn btn-sm btn-ghost" data-tip={'Stufe hinzufügen\nKopiert die letzte Stufe, max. 8'} disabled={cfg.stages.length >= 8} onClick={() => set({ stages: [...cfg.stages, cfg.stages[cfg.stages.length - 1] ?? 50] })}><IconPlus s={11} />Stufe</button>
        </div>
      </Section>
    </div>
  );
}
