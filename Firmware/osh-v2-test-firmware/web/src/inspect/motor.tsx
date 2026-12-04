import { useState } from 'react';
import { useStore } from '../store';
import { cmd } from '../net/bridge';
import type { MotMode, XiaomiLevel } from '../proto';
import { attach, jp60Text } from '../attach';
import { Btn, Chip, Num, NumField, Readout, Row, Section, Seg, Select, Slider, TextField } from '../ui/basic';
import { Chart } from '../ui/Chart';
import { PowerToggle, useSwitchDelta } from '../live';
import { hhmmss } from '../lib/fmt';
import { Head } from './Head';
import { MOT_MODE_TIP, SW_TIP, tip } from '../lib/tips';

const MODES: { v: MotMode; label: string; title: string }[] = [
  { v: 'off', label: 'Aus', title: MOT_MODE_TIP.off },
  { v: 'pwm', label: 'PWM', title: MOT_MODE_TIP.pwm },
  { v: 'servo', label: 'Servo-ESC', title: MOT_MODE_TIP.servo },
  { v: 'uart', label: 'UART', title: MOT_MODE_TIP.uart },
  { v: 'xiaomi', label: 'Xiaomi', title: MOT_MODE_TIP.xiaomi },
];
const LEVEL_TIP: Record<XiaomiLevel, string> = {
  off: 'off\nMotor steht', eco: 'eco\nkleinste Stufe', mid: 'mid\nmittlere Stufe', boost: 'boost\nhöchste Stufe, höchster Strom',
};
const FMT_TIP: Record<string, string> = { '8N1': '8N1\n8 Datenbits, keine Parität, 1 Stopbit', '8E1': '8E1\ngerade Parität (Xiaomi-ESC)', '8O1': '8O1\nungerade Parität' };
const BAUD = [1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200];
const LEVELS: XiaomiLevel[] = ['off', 'eco', 'mid', 'boost'];

/** Sollwert tile: main value with fixed width (no reflow while dragging), detail below. */
function setpointMain(m: Parameters<typeof setpointText>[0]) {
  switch (m?.mode) {
    case 'pwm': return <Num size="xl" v={m.duty} d={0} unit="%" w={3} />;
    case 'servo': return <Num size="xl" v={m.us} d={0} unit="µs" w={4} />;
    case 'uart': return <Num size="xl" v={m.baud} d={0} unit="Bd" w={6} />;
    case 'xiaomi': return <span className="readout-txt">{m.level}</span>;
    default: return <span className="readout-txt">{m ? 'aus' : '–'}</span>;
  }
}
function setpointSub(m: Parameters<typeof setpointText>[0]) {
  switch (m?.mode) {
    case 'pwm': return `${m.freq} Hz`;
    case 'servo': return `${m.hz} Hz`;
    case 'uart': return m.fmt;
    default: return '\u00a0';
  }
}

export function setpointText(m: { mode: MotMode; duty: number; freq: number; us: number; hz: number; baud: number; fmt: string; level: string } | undefined) {
  if (!m) return '–';
  switch (m.mode) {
    case 'off': return 'aus';
    case 'pwm': return `${m.duty} % · ${m.freq} Hz`;
    case 'servo': return `${m.us} µs · ${m.hz} Hz`;
    case 'uart': return `${m.baud} ${m.fmt}`;
    case 'xiaomi': return m.level;
  }
}

export function MotsigPage() {
  const m = useStore((s) => s.tel?.motsig);
  const t = useStore((s) => s.tel?.tacho);
  const uart = useStore((s) => s.uart);
  const jp60 = attach.use((a) => a.jp60);
  const [tx, setTx] = useState('');
  const [lv, setLv] = useState<{ rx_pin_low: boolean; tacho_pin_low: boolean; tacho_edges: number } | null>(null);
  const readLevels = async () => {
    const r = await cmd<{ rx_pin_low: boolean; tacho_pin_low: boolean; tacho_edges: number }>('motsig.levels', {});
    if (r.ok && r.data) setLv(r.data);
  };
  const sendTx = () => {
    const hex = tx.replace(/\s+/g, '');
    return /^[0-9a-fA-F]+$/.test(hex) && hex.length % 2 === 0 ? cmd('motsig.tx', { hex: hex.toUpperCase() }) : cmd('motsig.tx', { txt: tx });
  };
  const serial = m?.mode === 'uart' || m?.mode === 'xiaomi';
  return (
    <>
      <Head comp="motsig" title="Motorsignal" refs={['J61', 'JP60']} chips={<Chip lvl={jp60 === 'none' ? 'warn' : 'muted'} title={tip('V_MOT-Quelle · JP60', 'Kappe 1–2 = 3,3 V, 2–3 = 5 V', 'Ohne Kappe: kein TX-Pegel, keine Pull-ups für RX/Tacho', 'Eingestellt unter Extensions (nicht messbar)')}>{jp60Text(jp60)}</Chip>} />
      <div className="ibody">
        <div className="readouts">
          <Readout l="Drehzahl" tip={tip('Drehzahl', `rpm = Tacho-Hz × 60 / ${t?.ppr ?? '?'} Pulse pro Umdrehung`, 'Quelle: J61 Pin 4 → IO16')}><Num size="xl" v={t?.rpm} d={0} unit="rpm" w={6} /></Readout>
          <Readout l="Tacho" tip={tip('Tacho-Frequenz', 'Flanken an IO16 (invertiert, NPN Q61)', 'Pull-up über V_MOT: braucht MOT an und JP60-Kappe')}><Num size="xl" v={t?.hz} d={1} unit="Hz" w={6} /></Readout>
          <Readout l="Sollwert" tip={m ? MOT_MODE_TIP[m.mode] : undefined} sub={setpointSub(m)}>{setpointMain(m)}</Readout>
          <Readout l="TX · RX · Fehler" tip={tip('UART-Zähler', `TX: ${m?.tx ?? '–'} gesendete Bytes (IO17)`, `RX: ${m?.rx ?? '–'} empfangene Bytes (IO18)`, `Fehler: ${m?.err ?? '–'} (Parität, Rahmen, Prüfsumme)`)}>
            <span className="trio"><Num size="lg" v={m?.tx} d={0} w={2} /><Num size="lg" v={m?.rx} d={0} w={2} /><Num size="lg" v={m?.err} d={0} w={2} lvl={m?.err ? 'bad' : undefined} /></span>
          </Readout>
        </div>
        <Section title="Signal">
          <Row l="Modus" title={'Signalart an J61 Pin 2 · motsig.mode\nPegel V_MOT (3,3 / 5 V über JP60)\nV_MOT nur bei MOT an'}><Seg value={m?.mode} onChange={(mode) => void cmd('motsig.mode', { mode })} options={MODES} /></Row>
          {m?.mode === 'pwm' && <>
            <Row l="Duty"><Slider title={'Duty · motsig.pwm duty\nAnteil high an Pin 2'} value={m.duty} min={0} max={100} unit="%" w={3} onCommit={(duty) => void cmd('motsig.pwm', { duty })} /></Row>
            <Row l="Frequenz"><NumField title={'PWM-Frequenz · motsig.pwm freq\nV1-Firmware: 1 kHz'} value={m.freq} min={50} max={20000} step={50} unit="Hz" w={6} onCommit={(freq) => void cmd('motsig.pwm', { freq })} /></Row>
          </>}
          {m?.mode === 'servo' && <>
            <Row l="Puls"><Slider title={'Pulsbreite · motsig.servo us\n1000 µs ≈ Stopp, 2000 µs ≈ Vollgas (ESC-abhängig)'} value={m.us} min={500} max={2500} step={10} unit="µs" w={4} onCommit={(us) => void cmd('motsig.servo', { us })} /></Row>
            <Row l="Rate"><NumField title={'Wiederholrate · motsig.servo hz\nStandard-Servo: 50 Hz'} value={m.hz} min={50} max={400} unit="Hz" w={4} onCommit={(hz) => void cmd('motsig.servo', { hz })} /></Row>
          </>}
          {serial && m && <>
            <Row l="Baud / Format">
              <Select title={'Baudrate · motsig.uart baud\nFreigegeben bis 115200 Bd\nXiaomi-ESC: 9600'} value={m.baud} onChange={(baud) => void cmd('motsig.uart', { baud })} options={BAUD.map((b) => ({ v: b, label: String(b) }))} />
              <Seg value={m.fmt} onChange={(fmt) => void cmd('motsig.uart', { fmt })} options={['8N1', '8E1', '8O1'].map((f) => ({ v: f, label: f, title: FMT_TIP[f] }))} />
            </Row>
          </>}
          {m?.mode === 'xiaomi' && <Row l="Stufe"><Seg value={m.level} onChange={(level) => void cmd('motsig.xiaomi', { level })} options={LEVELS.map((l) => ({ v: l, label: l, title: `${LEVEL_TIP[l]}\nmotsig.xiaomi level=${l}` }))} /></Row>}
          {m?.mode === 'uart' && (
            <Row l="Senden" title={'Senden · motsig.tx\nNur Hexziffern (gerade Anzahl): Bytes, sonst Text'}>
              <TextField title={'Hex (AA55…) oder Text\nEnter sendet'} mono w={22} value={tx} placeholder="AA55…" onChange={setTx} onEnter={() => void sendTx()} />
              <Btn sm title={'TX · motsig.tx\nSendet einmal über IO17 → J61 Pin 2'} onClick={sendTx}>TX</Btn>
            </Row>
          )}
          <Row l="Pulse pro Umdrehung" sub="Tacho IO16"><NumField title={'Pulse pro Umdrehung · tacho.cfg ppr\nTacho-Pulse je Motorumdrehung (Datenblatt ESC/Motor)'} value={t?.ppr} min={1} max={64} w={3} onCommit={(ppr) => void cmd('tacho.cfg', { ppr })} /></Row>
          <Row l="MOT" sub="J20 + V_MOT" title={SW_TIP.mot}><PowerToggle name="mot" /></Row>
        </Section>
        <div className="cols">
          <Section title="Frames" right={<span className="mono faint" data-tip={'UART-Frames\nGebündelt nach 20 ms Pause\nNeueste oben, max. 40 angezeigt'}>{uart.length}</span>}>
            <div className="frames">
              {uart.length === 0 && <span className="faint">keine Frames</span>}
              {[...uart].reverse().slice(0, 40).map((f, i) => (
                <div key={i}>
                  <span className="faint">{hhmmss(f.ts)}</span>
                  <span className={`dir dir-${f.dir}`} data-tip={f.dir === 'rx' ? 'RX · empfangen über IO18 (J61 Pin 3)' : 'TX · gesendet über IO17 (J61 Pin 2)'}>{f.dir.toUpperCase()}</span>
                  <span>{f.hex}</span>
                  {f.dec && <span className="faint">{Object.entries(f.dec).map(([k, v]) => `${k}=${v}`).join(' ')}</span>}
                </div>
              ))}
            </div>
          </Section>
          <Section title="Eingänge J61">
            <Row l="Pegel" sub="Pin 3 / 4 gegen Pin 1">
              <Btn sm title={tip('Pegel lesen · motsig.levels', 'Liest IO18 (RX) und IO16 (Tacho) einmal', 'low = Stecker-Pin liegt an GND', 'Braucht V_MOT als Pull-up (MOT an, Kappe JP60)')} onClick={readLevels}>Lesen</Btn>
            </Row>
            {lv && (
              <div className="btnrow">
                <Chip lvl={lv.rx_pin_low ? 'warn' : 'ok'} title={'RX · J61 Pin 3\nIO18, invertiert (NPN Q60)\nhigh = Ruhepegel, low = gegen GND gezogen'}>RX {lv.rx_pin_low ? 'low' : 'high'}</Chip>
                <Chip lvl={lv.tacho_pin_low ? 'warn' : 'ok'} title={'TACHO · J61 Pin 4\nIO16, invertiert (NPN Q61)\nhigh = Ruhepegel, low = gegen GND gezogen'}>TACHO {lv.tacho_pin_low ? 'low' : 'high'}</Chip>
                <span className="faint" data-tip={'Tacho-Flanken\nZähler seit Start der Firmware'}>Flanken <span className="mono">{lv.tacho_edges}</span></span>
              </div>
            )}
            <Row l="Testsignal" sub="1 kHz 50 % an Pin 2">
              <Btn sm onClick={() => cmd('motsig.testsig', { force: false })} title={tip('Testsignal · motsig.testsig', 'PWM 1 kHz, 50 % an J61 Pin 2', 'Multimeter Pin 2 gegen Pin 1: ≈ halbe V_MOT (1,6 / 2,5 V)', 'Mit Akku abgelehnt (ESC könnte anlaufen)')}>Start</Btn>
            </Row>
          </Section>
        </div>
        <Section title="Verlauf">
          <div className="charts">
            <Chart src="tel" series={[{ field: 'rpm', label: 'Drehzahl' }]} unit="rpm" digits={0} />
            <Chart src="tel" series={[{ field: 'i', label: 'Strom' }]} unit="A" digits={2} />
          </div>
        </Section>
      </div>
    </>
  );
}

export function MotPage() {
  const rpm = useStore((s) => s.tel?.tacho.rpm);
  const b = useStore((s) => s.tel?.bat);
  const m = useStore((s) => s.tel?.motsig);
  const delta = useSwitchDelta('mot');
  return (
    <>
      <Head comp="mot" title="Motor" refs={['J20', 'Q20']} chips={<Chip lvl={m?.mode && m.mode !== 'off' ? 'accent' : 'muted'} title={tip('Motorsignal J61', m ? MOT_MODE_TIP[m.mode] : undefined, 'Einstellen: Inspektor Motorsignal')}>{m?.mode ?? '–'} · {setpointText(m)}</Chip>} />
      <div className="ibody">
        <div className="readouts">
          <Readout l="Strom" tip={'Strom Motorpfad\nShunt R100 · Motor + Bürste zusammen'}><Num size="xl" v={b?.i} d={2} unit="A" w={5} /></Readout>
          <Readout l="Leistung" tip={'Leistung Motorpfad\nP = U × I (INA237)'}><Num size="xl" v={b?.p} d={1} unit="W" w={5} /></Readout>
          <Readout l="Drehzahl" tip={'Drehzahl\nAus Tacho J61 Pin 4 (IO16)'}><Num size="xl" v={rpm} d={0} unit="rpm" w={6} /></Readout>
          <Readout l="Δ seit Schalten" tip={'Δ seit Schalten\nStromänderung seit dem letzten Schalten (60 s)'}><Num size="xl" v={delta} d={2} unit="A" w={5} /></Readout>
        </div>
        <Section title="Schalten">
          <Row l="MOT" sub="IO42 · LM74502 · D23" title={SW_TIP.mot}><PowerToggle name="mot" /></Row>
        </Section>
        <Section title="Verlauf">
          <div className="charts">
            <Chart src="tel" series={[{ field: 'i', label: 'Strom' }]} unit="A" digits={2} height={150} />
            <Chart src="tel" series={[{ field: 'rpm', label: 'Drehzahl' }]} unit="rpm" digits={0} height={150} />
          </div>
        </Section>
      </div>
    </>
  );
}
