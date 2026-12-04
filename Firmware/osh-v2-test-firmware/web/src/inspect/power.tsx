import { useState } from 'react';
import { setState, useStore } from '../store';
import { cmd } from '../net/bridge';
import { Btn, Chip, Meas, Num, NumField, Readout, Row, Section, Seg, Select, Toggle } from '../ui/basic';
import { Chart } from '../ui/Chart';
import { BUTTONS, PowerToggle, useSwitchDelta } from '../live';
import { Head } from './Head';
import { num } from '../lib/fmt';
import { SW_TIP, tip } from '../lib/tips';

const AVG = [1, 4, 16, 64, 128, 256, 512, 1024];
const LED_TIP: Record<string, string> = {
  D2: 'Weiß, IO38 aktiv low, über 1 kΩ an +3V3',
  D23: 'Hängt direkt an MOT_EN (IO42), keine Software',
  D28: 'Hängt direkt an BRUSH_EN (IO45), keine Software',
};
const INA_REG: Record<string, string> = {
  '0x00': 'CONFIG (ADCRANGE)', '0x01': 'ADC_CONFIG (Mittelung, Wandlungszeit)', '0x02': 'SHUNT_CAL', '0x04': 'VSHUNT',
  '0x05': 'VBUS (3,125 mV/LSB)', '0x06': 'DIETEMP (125 m°C/LSB)', '0x07': 'CURRENT', '0x08': 'POWER', '0x0b': 'DIAG_ALRT (Alarmquelle)',
  '0x0c': 'SOVL (Überstrom)', '0x0e': 'BOVL (Überspannung)', '0x0f': 'BUVL (Unterspannung)', '0x3e': 'MANUFACTURER_ID (0x5449 = TI)',
};
const CT = [50, 84, 150, 280, 540, 1052, 2074, 4120];

export function BatPage() {
  const b = useStore((s) => s.tel?.bat);
  const ina = useStore((s) => s.tel?.temp.ina);
  const inaOk = useStore((s) => s.tel?.i2c.ina);
  const safety = useStore((s) => s.tel?.safety);
  const [cfg, setCfg] = useState({ adcrange: 1, avg: 16, ct_us: 1052 });
  const [regs, setRegs] = useState<Record<string, string | number> | null>(null);
  const [alert, setAlert] = useState<{ pass: boolean; low_seen?: boolean; released?: boolean } | null>(null);
  const inaCfg = (p: Partial<typeof cfg>) => {
    const n = { ...cfg, ...p };
    setCfg(n);
    return cmd('ina.cfg', n);
  };
  return (
    <>
      <Head comp="bat" title="Akku" refs={['J10', 'U13', 'R100']} chips={<>
        {inaOk === false && <Chip lvl="bad" title={'INA237 nicht erreichbar\n0x45 antwortet nicht\nPull-ups hängen an 3V3_EXT: Schiene an?'}>INA fehlt</Chip>}
        {b?.src === 'usb' ? <Chip title={'Nur USB\nINA237 misst < 2 V an VBUS\nMotor und Bürste ohne Leistung'}>nur USB</Chip> : <Chip lvl="ok" title={`Akku ${b?.cells}S\nZellzahl aus Einstellung (bat.cfg)\nZelle: ${num(b?.cell, 2)} V`}>Akku {b?.cells}S</Chip>}
      </>} />
      <div className="ibody">
        <div className="readouts">
          <Readout l="Spannung" tip={tip('Akkuspannung', 'INA237 Register VBUS (0x05) an VBAT_OUT', 'Auflösung: 3,125 mV', `Min / Max: ${num(b?.vmin, 2)} / ${num(b?.vmax, 2)} V`, 'Testpunkte: TP23, TP26 (VBAT_OUT)')}><Num size="xl" v={b?.v} d={2} unit="V" w={5} /></Readout>
          <Readout l="Strom" tip={tip('Strom Motorpfad', 'Shunt R100 1 mΩ High-Side, INA237 VSHUNT', `Auflösung: ${cfg.adcrange ? '1,25 mA (±41 A)' : '5 mA (±164 A)'}`, 'Nur Motor + Bürste, nicht die Elektronik', `I max: ${num(b?.imax, 2)} A`)}><Num size="xl" v={b?.i} d={3} unit="A" w={6} /></Readout>
          <Readout l="Leistung" tip={tip('Leistung Motorpfad', 'P = U × I (INA237)', `Energie: ${num(b?.wh, 2)} Wh`)}><Num size="xl" v={b?.p} d={1} unit="W" w={5} /></Readout>
          <Readout l="Zelle" tip={tip('Zellspannung', `Akkuspannung / ${b?.cells ?? '?'} Zellen`, 'Li-Ion: 3,0 V leer · 4,2 V voll', 'Zellzahl unter Einstellungen')}><Num size="xl" v={b?.cell} d={2} unit="V" w={4} /></Readout>
          <Readout l="Ladung" tip={tip('Ladestand (grob)', 'Aus der Zellspannung (Ruhekennlinie)', 'Unter Last zu niedrig')}><Num size="xl" v={b?.soc} d={0} unit="%" w={3} /></Readout>
        </div>
        <div className="cols">
          <Section title="Messung" right={<Btn sm kind="ghost" onClick={() => cmd('ina.reset')} title={'Zähler 0 · ina.reset\nSetzt Ah, Wh, U min/max und I max zurück'}>Zähler 0</Btn>}>
            <Meas l="Ladung entnommen" title={'Ladung entnommen\nIntegral des Shuntstroms seit Start / Zähler 0\nNur Motorpfad'}><Num v={b?.ah} d={3} unit="Ah" w={6} /></Meas>
            <Meas l="Energie" title={'Energie\nIntegral der Leistung seit Start / Zähler 0'}><Num v={b?.wh} d={2} unit="Wh" w={6} /></Meas>
            <Meas l="U min / max" title={'U min / max\nKleinste und größte Akkuspannung seit Zähler 0\nZeigt Einbruch unter Last'}><Num v={b?.vmin} d={2} w={5} /><span className="slash">/</span><Num v={b?.vmax} d={2} unit="V" w={5} /></Meas>
            <Meas l="I max" title={'I max\nGrößter Strom seit Zähler 0'}><Num v={b?.imax} d={2} unit="A" w={5} /></Meas>
            <Meas l="INA237" title={'INA237 Chiptemperatur\nRegister DIETEMP (0x06)'}><Num v={ina} d={1} unit="°C" w={5} /></Meas>
            <div className="btnrow">
              <Btn sm title={'Register · ina.regs\nLiest alle INA237-Register roh\nCONFIG, ADC_CONFIG, SHUNT_CAL, VSHUNT, VBUS, DIETEMP, DIAG_ALRT …'} onClick={async () => {
                const r = await cmd<Record<string, string>>('ina.regs');
                if (r.ok && r.data) setRegs(r.data);
              }}>Register</Btn>
              <Btn sm onClick={async () => {
                const r = await cmd<{ pass: boolean; low_seen?: boolean; released?: boolean }>('ina.alerttest', {}, { timeout: 15000 });
                if (r.ok && r.data) setAlert(r.data);
              }} title={tip('Alarm-Test · ina.alerttest', 'Setzt die Unterspannungsschwelle kurz über VBUS', 'Erwartet: PWR_FLT_N (IO39) geht low und wieder frei', 'Ohne Last, dauert bis 15 s')}>Alarm-Test</Btn>
              {alert && <Chip lvl={alert.pass ? 'ok' : 'bad'} title={tip(`Alarm-Test ${alert.pass ? 'PASS' : 'FAIL'}`, `Low gesehen: ${alert.low_seen ? 'ja' : 'nein'}`, `Wieder frei: ${alert.released ? 'ja' : 'nein'}`)}>Alarm {alert.pass ? 'PASS' : 'FAIL'}</Chip>}
            </div>
          </Section>
          <Section title="Einstellungen">
            <Row l="Zellen" title={'Zellzahl · bat.cfg cells\nFür Zellspannung und Ladestand\nWird in der Platine gespeichert'}><Seg value={b?.cells} onChange={(c) => void cmd('bat.cfg', { cells: c })} options={[3, 4, 5, 6, 7].map((c) => ({ v: c, label: `${c}S`, title: `${c}S · ${num(c * 3.0, 1)}–${num(c * 4.2, 1)} V` }))} /></Row>
            <Row l="Überstrom" title={tip('Überstromschutz · safety ocp', 'INA237-Alarm (SOVL) → PWR_FLT_N → MOT/BRUSH aus', 'Abschaltung per Firmware, kein Hardwarepfad')}>
              <NumField title={'Grenze · safety ocp_a\nStrom, ab dem der INA237 Alarm gibt'} value={safety?.ocp_a} min={0.5} max={40} step={0.5} unit="A" w={4} onCommit={(v) => void cmd('safety', { name: 'ocp', on: safety?.ocp ?? true, ocp_a: v })} />
              <Toggle title={`Überstromschutz ${safety?.ocp ? 'an' : 'aus'}\nKlick: ${safety?.ocp ? 'aus' : 'an'}`} on={safety?.ocp ?? false} onChange={(on) => void cmd('safety', { name: 'ocp', on })} />
            </Row>
            <Row l="Link-Schutz" title={tip('Link-Schutz · safety link', '3 s ohne Anfrage auf dem Transport, der eingeschaltet hat', '→ MOT, BRUSH, Motorsignal aus', 'Das Backend sendet jede Sekunde einen Heartbeat')}><Toggle title={`Link-Schutz ${safety?.link ? 'an' : 'aus'}\nKlick: ${safety?.link ? 'aus' : 'an'}`} on={safety?.link ?? false} onChange={(on) => void cmd('safety', { name: 'link', on })} /></Row>
            <Row l="ADCRANGE" title={tip('Shunt-Messbereich · ina.cfg adcrange', 'Bei 1 mΩ: Strombereich = mV-Wert in A')}><Seg value={cfg.adcrange} onChange={(v) => void inaCfg({ adcrange: v })} options={[{ v: 0, label: '±164 mV', title: 'ADCRANGE 0\n±163,84 mV → ±164 A\nLSB 5 µV = 5 mA' }, { v: 1, label: '±41 mV', title: 'ADCRANGE 1 (empfohlen)\n±40,96 mV → ±41 A\nLSB 1,25 µV = 1,25 mA' }]} /></Row>
            <Row l="Mittelung / Wandlung" title={tip('INA237 ADC_CONFIG · ina.cfg', 'Messzeit ≈ Mittelung × Wandlungszeit (je Kanal)', 'Mehr = ruhiger, aber träger')}>
              <Select title={'Mittelung · ina.cfg avg\nAnzahl gemittelter Wandlungen'} value={cfg.avg} onChange={(v) => void inaCfg({ avg: v })} options={AVG.map((a) => ({ v: a, label: `${a}×` }))} />
              <Select title={'Wandlungszeit · ina.cfg ct_us\nje Messung für VBUS und VSHUNT'} value={cfg.ct_us} onChange={(v) => void inaCfg({ ct_us: v })} options={CT.map((a) => ({ v: a, label: `${a} µs` }))} />
            </Row>
          </Section>
        </div>
        {regs && (
          <Section title="INA237-Register" right={<button className="btn btn-sm btn-ghost" data-tip="Registeranzeige schließen" onClick={() => setRegs(null)}>Schließen</button>}>
            <div className="regs">{Object.entries(regs).map(([k, v]) => <span key={k} data-tip={INA_REG[k.toLowerCase()] ? `${k} · ${INA_REG[k.toLowerCase()]}\nWert: ${String(v)}` : undefined}><i>{k}</i>{String(v)}</span>)}</div>
          </Section>
        )}
        <Section title="Verlauf">
          <div className="charts c3">
            <Chart src="tel" series={[{ field: 'v', label: 'Spannung' }]} unit="V" digits={2} />
            <Chart src="tel" series={[{ field: 'i', label: 'Strom' }]} unit="A" digits={2} />
            <Chart src="tel" series={[{ field: 'p', label: 'Leistung' }]} unit="W" digits={1} />
          </div>
        </Section>
      </div>
    </>
  );
}

export function BrushPage() {
  const i = useStore((s) => s.tel?.bat.i);
  const pwm = useStore((s) => s.tel?.brush_pwm);
  const delta = useSwitchDelta('brush');
  const [hz, setHz] = useState(20);
  const [duty, setDuty] = useState(30);
  return (
    <>
      <Head comp="brush" title="Bürste" refs={['J22', 'Q24']} chips={pwm ? <Chip lvl="accent" title={'Langsame PWM aktiv\nbrush.pwm auf IO45'}>PWM {pwm.hz} Hz · {pwm.duty} %</Chip> : undefined} />
      <div className="ibody">
        <div className="readouts">
          <Readout l="Strom gesamt" tip={'Strom gesamt\nShunt R100: Motor + Bürste zusammen'}><Num size="xl" v={i} d={2} unit="A" w={5} /></Readout>
          <Readout l="Δ seit Schalten" tip={'Δ seit Schalten\nStromänderung seit dem letzten Schalten (60 s)\n≈ Strom der Bürste'}><Num size="xl" v={delta} d={2} unit="A" w={5} /></Readout>
        </div>
        <div className="cols">
          <Section title="Schalten">
            <Row l="BRUSH" sub="IO45 · D28" title={SW_TIP.brush}><PowerToggle name="brush" /></Row>
          </Section>
          <Section title="Langsame PWM" right={pwm ? <Chip lvl="accent">läuft</Chip> : <Chip>aus</Chip>}>
            <Row l="Frequenz" title={'PWM-Frequenz\nQ24 schaltet langsam ab (47 kΩ): nur niedrige Frequenzen\nWärme von Q24 prüfen'}><NumField title="Frequenz · brush.pwm hz" value={hz} min={5} max={200} unit="Hz" w={4} onCommit={setHz} /></Row>
            <Row l="Duty"><NumField title={'Duty · brush.pwm duty\nAnteil eingeschaltet'} value={duty} min={0} max={100} unit="%" w={4} onCommit={setDuty} /></Row>
            <div className="btnrow">
              <Btn sm kind="primary" title={`Start · brush.pwm hz=${hz} duty=${duty}\nSchaltet BRUSH getaktet`} onClick={() => cmd('brush.pwm', { hz, duty })}>Start</Btn>
              <Btn sm title={'Aus · brush.pwm off\nBeendet die PWM, BRUSH aus'} onClick={() => cmd('brush.pwm', { off: true })}>Aus</Btn>
            </div>
          </Section>
        </div>
        <Section title="Verlauf"><div className="charts"><Chart src="tel" series={[{ field: 'i', label: 'Strom' }]} unit="A" digits={2} height={150} /></div></Section>
      </div>
    </>
  );
}

export function BtnPage() {
  const btn = useStore((s) => s.tel?.btn);
  const fw = useStore((s) => s.tel?.btn_n);
  const count = useStore((s) => s.btnCount);
  return (
    <>
      <Head comp="btn" title="Taster" refs={['J50', 'J51', 'J52', 'SW2']} pins={[['TRIG', 'IO14'], ['PLUS', 'IO15'], ['MINUS', 'IO21'], ['BOOT', 'IO0'], ['', 'aktiv low · 10 kΩ / 1 kΩ / 100 nF']]} />
      <div className="ibody">
        <div className="keys">
          {BUTTONS.map((b) => (
            <div key={b.name} className={`key ${btn?.[b.name] ? 'down' : ''}`} data-tip={tip(`Taster ${b.label}`, `Pin: ${b.pin}, aktiv low`, `Bauteile: ${b.refs.join(' + ')}`, b.name === 'boot' ? 'Strapping: low beim Reset = Download-Modus' : '10 kΩ Pull-up, 1 kΩ / 100 nF Entprellung', `Zustand: ${btn?.[b.name] ? 'gedrückt' : 'offen'}`, 'Großer Zähler: Events in dieser UI')}>
              <span className="key-cap"><b>{b.label}</b><small>{b.refs.join(' · ')}</small></span>
              <span className="key-n"><Num v={count[b.name]} d={0} unit="×" w={3} /></span>
              <span className="key-fw" data-tip={'Zähler der Firmware\nAlle erkannten Flanken seit Start (btn_n)\nAbweichung zur UI: Prellen'}>FW <Num v={fw?.[b.name]} d={0} w={3} /></span>
            </div>
          ))}
        </div>
        <div className="btnrow">
          <button className="btn btn-sm btn-ghost" data-tip={'Zähler 0\nNur die Anzeige dieser UI, nicht die Firmware'} onClick={() => setState({ btnCount: { trig: 0, plus: 0, minus: 0, boot: 0 } })}>Zähler 0</button>
        </div>
      </div>
    </>
  );
}

export function LedPage() {
  const sw = useStore((s) => s.tel?.sw);
  const [hz, setHz] = useState(2);
  const stat = sw?.stat ?? 'off';
  return (
    <>
      <Head comp="led" title="Status-LEDs" refs={['D2', 'D23', 'D28']} pins={[['D2', 'STAT · IO38'], ['D23', 'MAIN · MOT_EN'], ['D28', 'SEC · BRUSH_EN']]} />
      <div className="ibody">
        <div className="leds">
          <LedBig name="STAT" r="D2" on={stat !== 'off'} blink={stat === 'blink'} />
          <LedBig name="MAIN" r="D23" on={!!sw?.mot} />
          <LedBig name="SEC" r="D28" on={!!sw?.brush} />
        </div>
        <Section title="Bedienung">
          <Row l="STAT" sub="D2 · IO38">
            <Seg value={stat} onChange={(m) => void cmd('sw', { name: 'stat', on: m !== 'off', mode: m, ...(m === 'blink' ? { hz } : {}) })}
              options={[{ v: 'off', label: 'Aus', title: 'Aus\nsw stat mode=off · IO38 high' }, { v: 'on', label: 'An', title: 'An\nsw stat mode=on · IO38 low' }, { v: 'blink', label: 'Blink', title: `Blinken\nsw stat mode=blink hz=${hz}` }]} />
          </Row>
          <Row l="Blinkfrequenz">
            <NumField title={'Blinkfrequenz · sw stat hz'} value={hz} min={0.2} max={20} step={0.5} unit="Hz" w={4} onCommit={(v) => {
              setHz(v);
              if (stat === 'blink') void cmd('sw', { name: 'stat', on: true, mode: 'blink', hz: v });
            }} />
            <Btn sm title={`Blinken\nsw name=stat mode=blink hz=${hz}`} onClick={() => cmd('sw', { name: 'stat', on: true, mode: 'blink', hz })}>Blinken</Btn>
          </Row>
          <Row l="MAIN" sub="D23 folgt MOT"><PowerToggle name="mot" /></Row>
          <Row l="SEC" sub="D28 folgt BRUSH"><PowerToggle name="brush" /></Row>
        </Section>
      </div>
    </>
  );
}

function LedBig({ name, r, on, blink }: { name: string; r: string; on: boolean; blink?: boolean }) {
  return (
    <div className={`ledbig ${on ? 'on' : ''} ${blink ? 'blink' : ''}`} data-tip={tip(`${name} · ${r}`, LED_TIP[r], `Zustand: ${blink ? 'blinkt' : on ? 'an' : 'aus'}`)}>
      <span className="ledbig-l" />
      <b>{name}</b>
      <small>{r}</small>
    </div>
  );
}

