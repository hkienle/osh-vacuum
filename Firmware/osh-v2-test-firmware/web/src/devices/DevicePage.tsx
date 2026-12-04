import { useState, type ReactNode } from 'react';
import { useStore } from '../store';
import { cmd } from '../net/bridge';
import type { DevEntry } from '../proto';
import { devTestCandidates, hex2 } from '../catalog';
import { Btn, Chip, ColorField, Lamp, Meas, Num, Readout, Row, Section, Select, Slider, TextField, Toggle } from '../ui/basic';
import { Chart } from '../ui/Chart';
import { TestButton } from '../ui/TestButton';
import { Head } from '../inspect/Head';
import { DEV_ST, DISPLAYS } from './meta';
import { Bits, Bubble, Dial, Pads, SliderBar } from './viz';
import { DEV_ST_TIP, devTypeTip, tip } from '../lib/tips';

const dcmd = (id: string, action: string, args: Record<string, unknown> = {}) => cmd('dev.cmd', { dev: id, action, ...args });

export function DevicePage({ d }: { d: DevEntry }) {
  const types = useStore((s) => s.devTypes);
  const t = types.find((x) => x.type === d.type);
  const st = d.st ? DEV_ST[d.st] : undefined;
  const Body = BODIES[d.type] ?? (DISPLAYS.includes(d.type) ? DisplayBody : undefined);
  return (
    <>
      <Head
        title={d.name}
        back={{ label: 'Qwiic', sel: 'i2c' }}
        sub={<span data-tip={tip(t ? devTypeTip(d.type, t.name, t.addrs, t.addr) : d.type, `Adresse: ${hex2(d.addr)}`, `Kanal: ${d.mux === null ? 'Hauptbus' : `K${d.mux} (PCA9546)`}`, `ID: ${d.id}`)}>{t?.name && t.name !== d.name ? `${t.name} · ` : ''}<span className="mono">{hex2(d.addr)}{d.mux !== null ? ` · K${d.mux}` : ''}</span></span>}
        chips={st && d.st && <Chip lvl={st.lvl} title={DEV_ST_TIP[d.st]}>{st.label}</Chip>}
        pins={null}
        test={<TestButton candidates={devTestCandidates(d.id)} devId={d.id} />}
      />
      <div className="ibody">
        {Body ? <Body d={d} /> : <div className="empty">keine Bedienung</div>}
      </div>
    </>
  );
}

function useV(id: string) {
  return useStore((s) => s.dev[id]?.v) ?? {};
}

const n = (x: unknown) => (typeof x === 'number' ? x : undefined);

type Body = (p: { d: DevEntry }) => ReactNode;

// ---------- displays ----------

function DisplayBody({ d }: { d: DevEntry }) {
  const [text, setText] = useState('OSH V2');
  const [contrast, setContrast] = useState(128);
  const [inv, setInv] = useState(false);
  return (
    <Section title="Anzeige">
      <Row l="Text">
        <TextField title={'Text\nEnter zeigt ihn an'} w={24} value={text} onChange={setText} onEnter={() => void dcmd(d.id, 'text', { text })} />
        <Btn sm title={'Anzeigen · dev.cmd text\nSchreibt den Text auf das Display'} onClick={() => dcmd(d.id, 'text', { text })}>Anzeigen</Btn>
      </Row>
      <Row l="Bild">
        <Btn sm title={'Testbild · dev.cmd test\nRahmen, Kreuz und Text: prüft alle Ecken'} onClick={() => dcmd(d.id, 'test')}>Testbild</Btn>
        <Btn sm kind="ghost" title={'Löschen · dev.cmd clear'} onClick={() => dcmd(d.id, 'clear')}>Löschen</Btn>
      </Row>
      <Row l="Kontrast"><Slider title={'Kontrast · dev.cmd contrast'} value={contrast} min={0} max={255} w={3} onCommit={(v) => { setContrast(v); void dcmd(d.id, 'contrast', { v }); }} /></Row>
      <Row l="Invertiert"><Toggle title={`Invertiert · dev.cmd invert\n${inv ? 'an' : 'aus'}`} on={inv} onChange={(on) => { setInv(on); void dcmd(d.id, 'invert', { on }); }} /></Row>
    </Section>
  );
}

// ---------- per type ----------

function Neoslider({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  const [rgb, setRgb] = useState('00a0ff');
  return (
    <>
      <div className="readouts">
        <Readout l="Position" tip={'Schieberposition\nseesaw-ADC, 0–1023'}><Num size="xl" v={v.pos} d={0} w={4} unit="/ 1023" /></Readout>
      </div>
      <Section title="Schieber"><SliderBar pos={n(v.pos)} /></Section>
      <Section title="Bedienung">
        <Row l="NeoPixel"><ColorField title={`NeoPixel · dev.cmd rgb\nFarbe der 4 LEDs: #${rgb}`} value={rgb} onCommit={(c) => { setRgb(c); void dcmd(d.id, 'rgb', { rgb: c }); }} /></Row>
      </Section>
      <Section title="Verlauf"><div className="charts c1"><Chart src={'dev:' + d.id} series={[{ field: 'pos', label: 'Position' }]} unit="" digits={0} min={0} max={1023} /></div></Section>
    </>
  );
}

function Matrix({ d }: { d: DevEntry }) {
  const [text, setText] = useState('OSH');
  const [rgb, setRgb] = useState('ff4000');
  const [cur, setCur] = useState(20);
  return (
    <Section title="Matrix">
      <Row l="Text">
        <TextField title={'Text\nEnter zeigt ihn an'} w={16} value={text} onChange={setText} onEnter={() => void dcmd(d.id, 'text', { text })} />
        <Btn sm title={'Anzeigen · dev.cmd text'} onClick={() => dcmd(d.id, 'text', { text })}>Anzeigen</Btn>
      </Row>
      <Row l="Füllen">
        <ColorField value={rgb} onCommit={setRgb} />
        <Btn sm title={`Füllen · dev.cmd fill rgb=${rgb}\nAlle 117 LEDs`} onClick={() => dcmd(d.id, 'fill', { rgb })}>Füllen</Btn>
      </Row>
      <Row l="Bild">
        <Btn sm title={'Testmuster · dev.cmd test\nFarbverlauf über alle 13×9 LEDs'} onClick={() => dcmd(d.id, 'test')}>Testmuster</Btn>
        <Btn sm kind="ghost" title={'Löschen · dev.cmd clear'} onClick={() => dcmd(d.id, 'clear')}>Löschen</Btn>
      </Row>
      <Row l="Strom" sub="3V3_EXT ≈ 0,3 A gesamt" title={'Global Current · dev.cmd current\n3V3_EXT ist auf 0,25–0,31 A begrenzt (alle Qwiic zusammen)\nNiedrig halten, sonst löst U16 aus'}>
        <Slider title={'Global Current 0–255'} value={cur} min={0} max={255} w={3} onCommit={(v) => { setCur(v); void dcmd(d.id, 'current', { v }); }} />
      </Row>
    </Section>
  );
}

function Sht40({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  const [heat, setHeat] = useState<string | null>(null);
  return (
    <>
      <div className="readouts">
        <Readout l="Temperatur" tip={'Temperatur SHT40\n±0,2 °C typisch'}><Num size="xl" v={v.t} d={2} unit="°C" w={5} /></Readout>
        <Readout l="Feuchte" tip={'Relative Feuchte SHT40\n±1,8 %rF typisch'}><Num size="xl" v={v.rh} d={1} unit="%rF" w={4} /></Readout>
      </div>
      <Section title="Bedienung">
        <Row l="Heizer" sub="1 s Puls">
          <Btn sm title={'Heizen · dev.cmd heat\n1 s Heizpuls: Temperatur steigt, Feuchte fällt kurz\nPrüft den Sensor'} onClick={async () => {
            const r = await dcmd(d.id, 'heat');
            if (r.ok) setHeat(r.data && typeof r.data === 'object' ? JSON.stringify(r.data) : 'ok');
          }}>Heizen</Btn>
          {heat && <span className="faint mono">{heat}</span>}
        </Row>
      </Section>
      <Section title="Verlauf">
        <div className="charts">
          <Chart src={'dev:' + d.id} series={[{ field: 't', label: 'Temperatur' }]} unit="°C" digits={1} />
          <Chart src={'dev:' + d.id} series={[{ field: 'rh', label: 'Feuchte' }]} unit="%rF" digits={1} />
        </div>
      </Section>
    </>
  );
}

function Veml({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  return (
    <>
      <div className="readouts">
        <Readout l="Licht" tip={'Beleuchtungsstärke\nAus ALS umgerechnet'}><Num size="xl" v={v.lux} d={1} unit="lx" w={6} /></Readout>
        <Readout l="ALS" tip={'ALS-Rohwert\nKanal Umgebungslicht (16 Bit)'}><Num size="xl" v={v.als} d={0} w={6} /></Readout>
        <Readout l="White" tip={'White-Rohwert\nBreitbandkanal (16 Bit)'}><Num size="xl" v={v.white} d={0} w={6} /></Readout>
      </div>
      <Section title="Verlauf"><div className="charts c1"><Chart src={'dev:' + d.id} series={[{ field: 'lux', label: 'Licht' }]} unit="lx" /></div></Section>
    </>
  );
}

function Mpr121({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  return (
    <Section title="Kanäle" right={<span className="mono faint" data-tip={'Touch-Bitmaske\nBit 0 rechts = Pad 0'}>{typeof v.touch === 'number' ? v.touch.toString(2).padStart(12, '0') : '–'}</span>}>
      <Pads mask={n(v.touch)} filt={Array.isArray(v.filt) ? (v.filt as number[]) : undefined} />
    </Section>
  );
}

function Vl6180({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  return (
    <>
      <div className="readouts">
        <Readout l="Distanz" tip={'Distanz (Time of Flight)\nBereich ≈ 0–200 mm'}><Num size="xl" v={v.mm} d={0} unit="mm" w={4} /></Readout>
        <Readout l="Status" tip={'Messstatus VL6180X\n0 = gültig, sonst Fehlercode (z. B. kein Ziel)'}><Num size="xl" v={v.st} d={0} w={2} /></Readout>
        <Readout l="Licht" tip={'Umgebungslicht VL6180X'}><Num size="xl" v={v.lux} d={1} unit="lx" w={6} /></Readout>
      </div>
      <Section title="Verlauf"><div className="charts c1"><Chart src={'dev:' + d.id} series={[{ field: 'mm', label: 'Distanz' }]} unit="mm" digits={0} /></div></Section>
    </>
  );
}

function Icm({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  const [g, setG] = useState(2);
  const [dps, setDps] = useState(250);
  const src = 'dev:' + d.id;
  const vec = (keys: string[], unit: string, dig: number) => (
    <span className="vec">{keys.map((x) => <Num key={x} v={v[x]} d={dig} w={7} unit={x === keys[2] ? unit : undefined} />)}</span>
  );
  return (
    <>
      <div className="imu">
        <Bubble ax={n(v.ax)} ay={n(v.ay)} size={132} />
        <div className="imu-t">
          <div className="vec-h"><span /><span>x</span><span>y</span><span>z</span></div>
          <Meas l="Beschleunigung" title={`Beschleunigung x / y / z\nBereich: ±${g} g\nIn Ruhe: |a| ≈ 1 g`}>{vec(['ax', 'ay', 'az'], 'g', 3)}</Meas>
          <Meas l="Drehrate" title={`Drehrate x / y / z\nBereich: ±${dps} °/s\nIn Ruhe ≈ 0`}>{vec(['gx', 'gy', 'gz'], '°/s', 2)}</Meas>
          <Meas l="Magnetfeld" title={'Magnetfeld x / y / z (AK09916)\nErdfeld ≈ 25–65 µT'}>{vec(['mx', 'my', 'mz'], 'µT', 1)}</Meas>
          <Meas l="Temperatur"><Num v={v.t} d={1} unit="°C" w={5} /></Meas>
        </div>
      </div>
      <Section title="Bereiche">
        <Row l="Beschleunigung"><Select title={'Bereich Beschleunigung · dev.cmd range g'} value={g} onChange={(x) => { setG(x); void dcmd(d.id, 'range', { g: x, dps }); }} options={[2, 4, 8, 16].map((x) => ({ v: x, label: `±${x} g` }))} /></Row>
        <Row l="Drehrate"><Select title={'Bereich Drehrate · dev.cmd range dps'} value={dps} onChange={(x) => { setDps(x); void dcmd(d.id, 'range', { g, dps: x }); }} options={[250, 500, 1000, 2000].map((x) => ({ v: x, label: `±${x} °/s` }))} /></Row>
      </Section>
      <Section title="Verlauf">
        <div className="charts c3">
          <Chart src={src} title="Beschl." series={[{ field: 'ax', label: 'x' }, { field: 'ay', label: 'y' }, { field: 'az', label: 'z' }]} unit="g" digits={2} />
          <Chart src={src} title="Gyro" series={[{ field: 'gx', label: 'x' }, { field: 'gy', label: 'y' }, { field: 'gz', label: 'z' }]} unit="°/s" digits={1} />
          <Chart src={src} title="Magnet" series={[{ field: 'mx', label: 'x' }, { field: 'my', label: 'y' }, { field: 'mz', label: 'z' }]} unit="µT" digits={0} />
        </div>
      </Section>
    </>
  );
}

function St25({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  const [res, setRes] = useState<Record<string, unknown> | null>(null);
  return (
    <Section title="NFC-Speicher">
      <Meas l="UID" title={'UID\nEindeutige Kennung des NFC-Chips'}><span className="mono">{String(v.uid ?? '–')}</span></Meas>
      <Row l="Speichertest" sub="schreiben + zurücklesen">
        <Btn sm title={'Speichertest · dev.cmd memtest\nSchreibt ein Muster ins EEPROM und liest es zurück\nbis 20 s'} onClick={async () => {
          const r = await cmd<Record<string, unknown>>('dev.cmd', { dev: d.id, action: 'memtest' }, { timeout: 20000 });
          if (r.ok) setRes(r.data ?? { pass: true });
        }}>Start</Btn>
        {res && <Chip lvl={res.pass ? 'ok' : 'bad'} title={JSON.stringify(res)}>{res.pass ? 'PASS' : 'FAIL'}</Chip>}
      </Row>
    </Section>
  );
}

function Encoder({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  const [rgb, setRgb] = useState('00ff60');
  return (
    <>
      <div className="imu">
        <Dial pos={n(v.pos)} btn={!!v.btn} size={132} />
        <div className="imu-t">
          <Readout l="Position" tip={'Encoder-Position\nZähler der Rastungen, nullbar'}><Num size="xl" v={v.pos} d={0} w={5} /></Readout>
          <Lamp on={!!v.btn} lvl="accent" label="Taster" title={`Taster im Encoder\n${v.btn ? 'gedrückt' : 'offen'}`} />
        </div>
      </div>
      <Section title="Bedienung">
        <Row l="NeoPixel"><ColorField title={`NeoPixel · dev.cmd rgb\n#${rgb}`} value={rgb} onCommit={(c) => { setRgb(c); void dcmd(d.id, 'rgb', { rgb: c }); }} /></Row>
        <Row l="Zähler"><Btn sm title={'Nullen · dev.cmd zero\nSetzt die Position auf 0'} onClick={() => dcmd(d.id, 'zero')}>Nullen</Btn></Row>
      </Section>
    </>
  );
}

function Pcf({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  const [out, setOut] = useState(0xff);
  const inp = n(v.in);
  return (
    <>
      <Section title="Ausgänge" right={<span className="mono faint" data-tip={'Ausgangsbyte · dev.cmd write\nQuasi-bidirektional: 1 = high (schwach), 0 = low\nKlick auf ein Bit schaltet es'}>{hex2(out)}</span>}>
        <Bits value={out} onToggle={(b) => {
          const nv = out ^ (1 << b);
          setOut(nv);
          void dcmd(d.id, 'write', { v: nv });
        }} />
      </Section>
      <Section title="Eingänge" right={<span className="mono faint" data-tip={'Eingangsbyte\nGelesener Pegel P7–P0'}>{inp !== undefined ? hex2(inp) : '–'}</span>}>
        <Bits value={inp} />
      </Section>
    </>
  );
}

function Lps({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  return (
    <>
      <div className="readouts">
        <Readout l="Druck" tip={'Luftdruck LPS33HW\nBereich 260–1260 hPa'}><Num size="xl" v={v.hpa} d={2} unit="hPa" w={7} /></Readout>
        <Readout l="Temperatur" tip={'Temperatur LPS33HW'}><Num size="xl" v={v.t} d={1} unit="°C" w={5} /></Readout>
      </div>
      <Section title="Verlauf"><div className="charts c1"><Chart src={'dev:' + d.id} series={[{ field: 'hpa', label: 'Druck' }]} unit="hPa" digits={2} /></div></Section>
    </>
  );
}

function Mux({ d }: { d: DevEntry }) {
  const v = useV(d.id);
  const devs = useStore((s) => s.devList);
  return (
    <Section title="Kanäle">
      {[0, 1, 2, 3].map((c) => (
        <Meas key={c} title={`Kanal K${c}\n${v.ch === c ? 'gerade aktiv' : 'inaktiv'}\nGeräte hinter diesem Kanal`} l={<Lamp on={v.ch === c} lvl="accent" label={`K${c}`} />}>
          <span className="faint">{devs.filter((x) => x.mux === c && x.id !== d.id).map((x) => `${x.name} ${hex2(x.addr)}`).join(' · ') || '–'}</span>
        </Meas>
      ))}
    </Section>
  );
}

const BODIES: Record<string, Body> = {
  neoslider: Neoslider, is31fl3741: Matrix, sht40: Sht40, veml7700: Veml, mpr121: Mpr121, vl6180x: Vl6180,
  icm20948: Icm, st25dv: St25, encoder: Encoder, pcf8574: Pcf, lps33hw: Lps, pca9546: Mux,
};
