import { useState } from 'react';
import { useStore } from '../store';
import { cmd, runScan } from '../net/bridge';
import { hex2 } from '../catalog';
import { nav, openComp } from '../nav';
import { Btn, Chip, Dot, Meas, Num, Row, Section, Seg } from '../ui/basic';
import { AddrMap } from '../ui/AddrMap';
import { setSwitch } from '../live';
import { duration } from '../lib/fmt';
import { DEV_ST, MAIN_VALUES } from '../devices/meta';
import { useDevResult } from '../lib/tests';
import type { DevEntry, DevType } from '../proto';
import { PART_INFO } from '../board/model';
import { CONNECTORS } from '../board/pinout';
import { Head } from './Head';
import { DEV_ST_TIP, RES_TIP, devRowTip, tip } from '../lib/tips';

export function I2cPage() {
  const i2c = useStore((s) => s.tel?.i2c);
  const ext = useStore((s) => s.tel?.sw['3v3ext'] ?? false);
  const scan = useStore((s) => s.scan);
  const devs = useStore((s) => s.devList);
  const [bus, setBus] = useState<{ sda: number; scl: number } | null>(null);
  const lines = bus ?? scan?.bus;
  return (
    <>
      <Head comp="i2c" title="Qwiic / I2C" refs={['J62', 'J63', 'J64', 'J65']} chips={<>
        {!ext && <button className="btn btn-sm" data-tip={tip('3V3_EXT einschalten', 'sw name=3v3ext on (IO1)', 'I2C-Pull-ups und Qwiic-Versorgung hängen an 3V3_EXT')} onClick={() => void setSwitch('3v3ext', true)}>3V3_EXT an</button>}
        {i2c?.ina !== undefined && <Chip lvl={i2c.ina ? 'ok' : 'bad'} title={tip(`INA237 ${i2c.ina ? 'erreichbar' : 'fehlt'}`, 'Onboard-Teilnehmer U13 auf 0x45', 'Adresse ist für Geräte reserviert')}>INA {i2c.ina ? 'ok' : 'fehlt'}</Chip>}
      </>} />
      <div className="ibody">
        <Section title="Geräte" right={<button className="btn btn-sm btn-ghost" data-tip={'Extensions öffnen\nGeräte eintragen, Adressen und Mux-Kanäle setzen'} onClick={() => nav.set({ view: 'setup' })}>Extensions</button>}>
          <DevList devs={devs} />
        </Section>
        <Section title="Bus" right={<Btn sm kind="primary" onClick={runScan} title={tip('Scan · i2c.scan', 'Fragt 0x08–0x77 auf dem Hauptbus ab', 'Mit PCA9546: zusätzlich jeden Kanal', 'Liefert auch den Ruhepegel von SDA/SCL')}>Scan</Btn>}>
          <Row l="Takt" title={'Bustakt · i2c.speed\nPull-ups 2,2 kΩ, Ziel 400 kHz\nBei langen Kabeln 100 kHz'}><Seg value={i2c?.hz} onChange={(hz) => void cmd('i2c.speed', { hz })} options={[{ v: 100000, label: '100 kHz', title: 'Standard-Mode 100 kHz\ni2c.speed hz=100000' }, { v: 400000, label: '400 kHz', title: 'Fast-Mode 400 kHz\ni2c.speed hz=400000' }]} /></Row>
          <Row l="Fehler" title={'I2C-Fehler seit Start\nNACK oder Timeout'}><Num v={i2c?.err} d={0} w={4} lvl={i2c?.err ? 'warn' : undefined} /></Row>
          <Row l="Leitungen" title={'SDA / SCL\nRuhepegel aus Scan oder Bus freigeben\nhigh = frei, low = hängt (Gerät oder Kurzschluss)'}>
            {lines && <>
              <Chip lvl={lines.sda ? 'ok' : 'bad'}>SDA {lines.sda ? 'high' : 'low'}</Chip>
              <Chip lvl={lines.scl ? 'ok' : 'bad'}>SCL {lines.scl ? 'high' : 'low'}</Chip>
            </>}
            <Btn sm title={tip('Bus freigeben · i2c.recover', '9 Takte auf SCL, dann STOP', 'Löst ein Gerät, das SDA low hält')} onClick={async () => {
              const r = await cmd<{ sda: number; scl: number }>('i2c.recover');
              if (r.ok && r.data) setBus(r.data);
            }}>Bus freigeben</Btn>
          </Row>
          {scan ? (
            <AddrMap
              rows={[{ label: 'Haupt', found: scan.root }, ...Object.entries(scan.mux ?? {}).map(([ch, a]) => ({ label: `K${ch}`, found: a }))]}
              expected={devs.map((d) => ({ addr: d.addr, mux: d.mux === null ? 'Haupt' : `K${d.mux}`, name: d.name }))}
            />
          ) : <div className="empty">noch kein Scan</div>}
        </Section>
      </div>
    </>
  );
}

export function DevList({ devs, compact }: { devs: DevEntry[]; compact?: boolean }) {
  const types = useStore((s) => s.devTypes);
  if (!devs.length) return <div className="empty">keine Geräte gewählt</div>;
  return (
    <div className={`devlist ${compact ? 'compact' : ''}`}>
      {devs.map((d) => {
        const t = types.find((x) => x.type === d.type);
        return <DevRow key={d.id} d={d} t={t} tname={t?.name ?? d.type} compact={compact} />;
      })}
    </div>
  );
}

function DevRow({ d, t, tname, compact }: { d: DevEntry; t?: DevType; tname: string; compact?: boolean }) {
  const v = useStore((s) => s.dev[d.id]?.v);
  const res = useDevResult(d.id);
  const st = d.st ? DEV_ST[d.st] : undefined;
  const vals = (MAIN_VALUES[d.type] ?? []).slice(0, compact ? 2 : 3);
  return (
    <button className="devrow" onClick={() => openComp('dev:' + d.id)} data-tip={devRowTip(d, t)}>
      <Dot st={st?.lvl === 'ok' ? 'ok' : st?.lvl === 'bad' ? 'bad' : st?.lvl === 'warn' ? 'warn' : 'off'} title={d.st ? DEV_ST_TIP[d.st] : 'Status unbekannt'} />
      <span className="devrow-n"><b>{d.name}</b>{!compact && <small>{tname}</small>}</span>
      <span className="devrow-a mono">{hex2(d.addr)}{d.mux !== null ? ` K${d.mux}` : ''}</span>
      <span className="devrow-v">
        {d.st === 'ok' && v ? vals.map((m) => <Num key={m.k} v={v[m.k]} d={m.d} unit={m.unit} w={5} />) : <span className={`txt-${st?.lvl ?? 'muted'}`}>{st?.label ?? '–'}</span>}
      </span>
      {!compact && <Dot st={res} title={`Gerätetest: ${RES_TIP[res ?? 'none']}`} />}
    </button>
  );
}

const J40_PINS: [string, string][] = [
  ['1', '5V_EXT'], ['2', 'GND'], ['3', '3V3_EXT'], ['4', 'GND'], ['5', 'CS · IO10'], ['6', 'SCK · IO12'], ['7', 'MOSI · IO11'],
  ['8', 'MISO · IO13'], ['9', 'SCL · IO9'], ['10', 'SDA · IO8'], ['11', 'TXD0'], ['12', 'RXD0'], ['13', 'IO2'], ['14', 'GND'],
];

const LOOP: Record<string, string> = { '7': 'Brücke zu 8', '8': 'Brücke zu 7', '11': 'Brücke zu 12', '12': 'Brücke zu 11', '5': 'Brücke zu 13', '13': 'Brücke zu 5' };

export function ExpPage() {
  const [res, setRes] = useState<Record<string, boolean> | null>(null);
  const L: Record<string, string> = { spi: 'SPI MOSI ↔ MISO', uart0: 'UART0 TX ↔ RX', gpio: 'CS ↔ IO2' };
  return (
    <>
      <Head comp="exp" title="Erweiterung" refs={['J40']} sub="2×7 · 2,54 mm · unbestückt" pins={null} />
      <div className="ibody">
        <Section title="Belegung">
          <div className="hdr2x7">
            {J40_PINS.map(([p, s]) => {
              const pin = CONNECTORS.J40.pins.find((x) => x.n === p);
              return <span key={p} className={`h-pin ${s === 'GND' ? 'gnd' : s.includes('V_EXT') ? 'pwr' : ''}`} data-tip={pin ? tip(`J40.${p} · ${pin.net}`, pin.fn, pin.dir !== '–' && pin.dir, LOOP[p] && `Loopback: ${LOOP[p]}`) : undefined}><i>{p}</i>{s}</span>;
            })}
          </div>
        </Section>
        <Section title="Loopback" right={<span className="faint" data-tip={'Jumper an J40\n7–8 MOSI–MISO, 11–12 TXD0–RXD0, 5–13 CS–IO2\nStiftleiste muss bestückt sein'}>Jumper an J40</span>}>
          <div className="btnrow">
            <Btn sm kind="primary" title={tip('Prüfen · exp.loop', 'SPI: MOSI → MISO', 'UART0: TXD0 → RXD0', 'GPIO: CS → IO2', 'Braucht die drei Brücken')} onClick={async () => {
              const r = await cmd<Record<string, boolean>>('exp.loop', {}, { timeout: 15000 });
              if (r.ok && r.data) setRes(r.data);
            }}>Prüfen</Btn>
            {res && Object.entries(res).map(([k, v]) => <Chip key={k} lvl={v ? 'ok' : 'bad'}>{L[k] ?? k} · {v ? 'PASS' : 'FAIL'}</Chip>)}
          </div>
        </Section>
      </div>
    </>
  );
}

export function SysPage() {
  const h = useStore((s) => s.hello);
  const bk = useStore((s) => s.bk);
  const ms = useStore((s) => s.tel?.ms);
  const chip = useStore((s) => s.tel?.temp.chip);
  return (
    <>
      <Head comp="sys" title="ESP32-S3" refs={['U1', 'J1']} sub={PART_INFO.U1.note} pins={null} />
      <div className="ibody">
        <div className="cols">
          <Section title="System">
            <Meas l="Name" title={'Name\nBLE-Name OSH-V2-XXXX aus den letzten 2 MAC-Bytes'}><span className="mono">{h?.name ?? '–'}</span></Meas>
            <Meas l="Board"><span>{h?.board ?? '–'}</span></Meas>
            <Meas l="Firmware" title={'Firmware-Version\nosh-v2-test-firmware (hello.fw)'}><span className="mono">{h?.fw ?? '–'}</span></Meas>
            <Meas l="MAC"><span className="mono">{h?.mac ?? '–'}</span></Meas>
            <Meas l="Flash / PSRAM" title={'Flash / PSRAM\nSoll: 16 MB / 8 MB (N16R8)\nIO35–IO37 gehören dem PSRAM'}><Num v={h?.flash_mb} d={0} unit="MB" w={2} /><span className="slash">/</span><Num v={h?.psram_mb} d={0} unit="MB" w={2} /></Meas>
            <Meas l="Chip-Rev."><Num v={h?.chip_rev} d={0} w={2} /></Meas>
            <Meas l="Chip-Temp." title={'Chip-Temperatur\nInterner Sensor des ESP32-S3'}><Num v={chip} d={1} unit="°C" w={5} /></Meas>
            <Meas l="Reset-Grund" title={'Reset-Grund\npoweron, sw, panic, wdt, deepsleep …'}><span className="mono">{h?.reset ?? '–'}</span></Meas>
            <Meas l="Laufzeit" title={'Laufzeit\nSeit dem letzten Reset (tel.ms)'}><span className="mono">{ms != null ? duration(ms) : '–'}</span></Meas>
          </Section>
          <Section title="Verbindung">
            <Meas l="Transport" title={'Transport\nusb: USB-Serial-JTAG · ble: Nordic UART · sim: Simulation'}><span className="mono">{bk.link.toUpperCase()}</span></Meas>
            {bk.port && <Meas l="Port"><span className="mono">{bk.port}</span></Meas>}
            {bk.ble_name && <Meas l="Funk · BLE"><span className="mono">{bk.ble_name}</span></Meas>}
            {bk.link === 'ble' && <Meas l="RSSI"><Num v={bk.rssi} d={0} unit="dBm" w={4} /></Meas>}
            {bk.clients != null && <Meas l="Clients" title={'Clients\nVerbundene WebSocket-Clients am Backend'}><Num v={bk.clients} d={0} w={2} /></Meas>}
            <div className="btnrow">
              <Btn sm title={'Neustart · reset\nESP32-S3 startet neu, alle Ausgänge aus\nmit Rückfrage'} onClick={() => (confirm('Platine neu starten?') ? cmd('reset') : undefined)}>Neustart</Btn>
              <Btn sm onClick={() => (confirm('Deep Sleep? Wecken mit TRIG/PLUS/MINUS.') ? cmd('sleep', { wake: 'btn' }) : undefined)} title={tip('Deep Sleep · sleep wake=btn', 'Vorher alles aus, INA237 in Shutdown', 'Wecken: TRIG, PLUS oder MINUS (ext1)', 'Mit Akku läuft der 5-V-Wandler weiter')}>Deep Sleep</Btn>
            </div>
          </Section>
        </div>
      </div>
    </>
  );
}
