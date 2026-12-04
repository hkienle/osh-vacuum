import { useStore } from '../store';
import { cmd, estop } from '../net/bridge';
import { nav, type View } from '../nav';
import { Num } from '../ui/basic';
import { IconBle, IconMoon, IconSun, IconUnlink, IconUsb, Rssi } from '../ui/icons';
import { toggleTheme, useTheme } from '../theme';
import { duration, num } from '../lib/fmt';
import { tip } from '../lib/tips';

const TABS: { key: View; label: string; tip: string }[] = [
  { key: 'board', label: 'Platine', tip: 'Platine\nLive-Werte, Schalter, Platinenbild und Inspektor\nKlick auf Stecker: Pinbelegung' },
  { key: 'flows', label: 'Abläufe', tip: 'Abläufe\nPlatinen-Check, Sauger-Bedienung, Stufen-Messung' },
  { key: 'setup', label: 'Extensions', tip: 'Extensions\nWas angeschlossen ist und ob es antwortet\nQwiic-Geräte eintragen, Bus scannen\nAnschlüsse ohne I2C (LED, NTC, Motor …)' },
];

export function Header() {
  const bk = useStore((s) => s.bk);
  const hello = useStore((s) => s.hello);
  const conn = useStore((s) => s.conn);
  const mock = useStore((s) => s.mock);
  const view = nav.use((v) => v.view);
  const running = useStore((s) => Object.values(s.runs).some((r) => !r.ended));
  const theme = useTheme();
  const uptime = useStore((s) => s.tel?.ms);

  const linkLabel = bk.link === 'ble' ? 'BLE' : bk.link === 'sim' ? 'SIM' : 'USB';
  const linkTitle = tip(
    bk.link === 'ble' ? 'Verbunden über Bluetooth LE' : bk.link === 'sim' ? 'Simulierte Platine (Backend --sim)' : 'Verbunden über USB-C (J1)',
    bk.link === 'ble' ? 'Nordic-UART-Service, Telemetrie 5 Hz' : bk.link === 'usb' ? 'USB-Serial-JTAG (CDC), Telemetrie 10 Hz' : 'keine echte Hardware',
    bk.port && `Port: ${bk.port}`,
    (bk.ble_name || bk.name) && `Gerät: ${bk.ble_name ?? bk.name}`,
    bk.link === 'ble' && bk.rssi != null && `RSSI: ${bk.rssi} dBm`,
    bk.clients != null && `Clients am Backend: ${bk.clients}`,
    `Backend-WebSocket: ${conn === 'open' ? 'verbunden' : 'getrennt'}`,
  );
  return (
    <header className="hdr">
      <div className="hdr-id">
        <span className={`link ${conn === 'open' ? 'ok' : 'warn'}`} data-tip={linkTitle}>
          <i className="link-dot" />
          {bk.link === 'ble' ? <IconBle s={14} /> : <IconUsb s={14} />}
          <b>{linkLabel}</b>
          {bk.link === 'ble' && <Rssi v={bk.rssi} />}
          <button className="link-x" data-tip={'Trennen / wechseln\nbk.disconnect · zurück zur Startseite\nPlatine läuft weiter, Schalter bleiben'} onClick={() => void cmd('bk.disconnect')}><IconUnlink s={13} /></button>
        </span>
        <span className="hdr-name" data-tip={hello ? tip(hello.name, hello.board, `Firmware: ${hello.fw}`, `MAC: ${hello.mac}`, `Flash / PSRAM: ${hello.flash_mb} / ${hello.psram_mb} MB`, `Reset-Grund: ${hello.reset}`, uptime != null && `Laufzeit: ${duration(uptime)}`) : 'Platine\nwartet auf hello'}>
          <b>{hello?.name ?? bk.name ?? bk.ble_name ?? 'Main PCB V2'}</b>
          <span className="mono">{hello ? `fw ${hello.fw}` : '…'}</span>
          {mock && <span className="chip chip-accent" data-tip={'Demo\nSimulierte Platine im Browser, ohne Backend'}>Demo</span>}
        </span>
      </div>

      <nav className="tabs" role="tablist">
        {TABS.map((t) => (
          <button key={t.key} role="tab" aria-selected={view === t.key} className={view === t.key ? 'active' : ''} data-tip={t.tip} onClick={() => nav.set({ view: t.key })}>
            {t.label}
            {t.key === 'flows' && running && <i className="tab-dot" data-tip={'Ablauf läuft\nein Test oder Check ist aktiv'} />}
          </button>
        ))}
      </nav>

      <Readouts />

      <div className="hdr-r">
        <Fault />
        <button className="icon-btn" data-tip={`Darstellung: ${theme === 'dark' ? 'dunkel' : 'hell'}\nKlick: ${theme === 'dark' ? 'hell' : 'dunkel'}\nWird im Browser gespeichert`} onClick={toggleTheme}>
          {theme === 'dark' ? <IconSun /> : <IconMoon />}
        </button>
        <button className="estop" data-tip={tip('NOT-AUS · Befehl estop', 'MOT aus (IO42) → J20 und V_MOT stromlos', 'BRUSH aus (IO45) und Bürsten-PWM aus', 'Motorsignal J61 aus, Sauger-Bedienung aus', 'Bleibt an: 3V3_EXT, 5V_EXT, STAT', 'Kein Hart-Aus – Elektronik läuft mit Akku weiter')} onClick={() => void estop()}>
          <i />NOT-AUS
        </button>
      </div>
      {conn !== 'open' && <div className="banner">Backend getrennt · verbinde neu …</div>}
    </header>
  );
}

function Readouts() {
  const bat = useStore((s) => s.tel?.bat);
  const temp = useStore((s) => s.tel?.temp);
  const temps = [temp?.chip, temp?.ina, temp?.ntc_st === 'ok' ? temp?.ntc : null].filter((x): x is number => typeof x === 'number');
  const tmax = temps.length ? Math.max(...temps) : null;
  const usb = bat?.src === 'usb';
  return (
    <div className="hdr-vals">
      <span className="hv" data-tip={tip(
        usb ? 'Nur USB · kein Akku' : `Akkuspannung · ${bat?.cells ?? '?'}S`,
        'Quelle: INA237 VBUS (nach Shunt)',
        'Auflösung: 3,125 mV',
        usb ? 'VBUS < 2 V: Motor und Bürste ohne Leistung' : `Zelle: ${num(bat?.cell, 2)} V`,
        `Min / Max: ${num(bat?.vmin, 2)} / ${num(bat?.vmax, 2)} V`,
        'Bereich: 3S–7S, 9–30 V',
      )}>
        {usb ? <span className="hv-usb">USB</span> : <Num v={bat?.v} d={2} unit="V" w={5} />}
      </span>
      <span className="hv" data-tip={tip(
        'Strom Motorpfad',
        'Quelle: INA237, Shunt R100 1 mΩ',
        'Nur Motor + Bürste; Elektronik hängt vor dem Shunt',
        `I max: ${num(bat?.imax, 2)} A`,
        `Entnommen: ${num(bat?.ah, 3)} Ah`,
      )}><Num v={bat?.i} d={2} unit="A" w={5} /></span>
      <span className="hv" data-tip={tip(
        'Leistung Motorpfad',
        'P = U × I aus dem INA237',
        `Energie: ${num(bat?.wh, 2)} Wh`,
        'Zähler 0: Inspektor Akku',
      )}><Num v={bat?.p} d={1} unit="W" w={5} /></span>
      <Gauge soc={usb ? null : bat?.soc ?? null} cell={bat?.cell} />
      <span className="hv" data-tip={tip(
        'Höchste Temperatur',
        `ESP32-S3: ${num(temp?.chip, 1)} °C`,
        `INA237: ${num(temp?.ina, 1)} °C`,
        `NTC J53: ${temp?.ntc_st === 'ok' ? num(temp?.ntc, 1) + ' °C' : temp?.ntc_st ?? '–'}`,
        'Farbe: gelb > 55 °C, rot > 70 °C',
      )}>
        <Num v={tmax} d={0} unit="°C" w={3} lvl={tmax !== null && tmax > 70 ? 'bad' : tmax !== null && tmax > 55 ? 'warn' : undefined} />
      </span>
    </div>
  );
}

function Gauge({ soc, cell }: { soc: number | null; cell?: number | null }) {
  const lvl = soc === null ? 'off' : soc < 15 ? 'bad' : soc < 30 ? 'warn' : 'ok';
  const segs = soc === null ? 0 : Math.ceil(soc / 20);
  return (
    <span className={`gauge g-${lvl}`} data-tip={tip('Ladestand (grob)', 'Aus der Zellspannung, Li-Ion-Ruhekennlinie', `Zelle: ${num(cell, 2)} V`, '3,0 V = 0 % · 3,7 V = 40 % · 4,2 V = 100 %', 'Unter Last zu niedrig', soc === null && 'Nur USB: kein Wert')}>
      <span className="gauge-cells">{[0, 1, 2, 3, 4].map((i) => <i key={i} className={i < segs ? 'on' : ''} />)}</span>
      <Num v={soc} d={0} unit="%" w={3} />
    </span>
  );
}

function Fault() {
  const flt = useStore((s) => s.tel?.flt ?? false);
  const n = useStore((s) => s.tel?.flt_n ?? 0);
  return (
    <span className={`fault ${flt ? 'on' : ''}`} data-tip={tip(
      `Fault · PWR_FLT_N ${flt ? 'aktiv (low)' : 'frei (high)'}`,
      'Pin: IO39, aktiv low, Wired-OR',
      'Quellen: INA237 ALERT (Überstrom, Grenzwerte)',
      'und FAULT der Lastschalter U16 (3V3_EXT), U17 (5V_EXT), U62 (V_MOT)',
      'Überstromschutz an: Alarm schaltet MOT/BRUSH aus',
      `Auslösungen seit Start: ${n}`,
      'Testpunkte: TP18, TP34',
    )}>
      <i />Fault{n > 0 && <span className="fault-n">{n}×</span>}
    </span>
  );
}
