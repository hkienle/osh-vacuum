import { useState } from 'react';
import { useStore } from '../store';
import { cmd, startMock } from '../net/bridge';
import type { BleDevice } from '../proto';
import { load, save } from '../lib/local';
import { Board } from '../board/Board';
import { IconBle, IconMoon, IconSun, IconUsb, Rssi } from '../ui/icons';
import { toggleTheme, useTheme } from '../theme';
import { tip } from '../lib/tips';

interface Last { via: 'usb' | 'ble' | null; addr: string | null }

export function Start() {
  const conn = useStore((s) => s.conn);
  const mock = useStore((s) => s.mock);
  const failed = useStore((s) => s.failedConnects);
  const bkError = useStore((s) => s.bk.error);
  const theme = useTheme();
  const [last, setLast] = useState<Last>(() => load<Last>('last', { via: null, addr: null }));
  const [busy, setBusy] = useState<'usb' | 'ble' | 'scan' | null>(null);
  const [ble, setBle] = useState<BleDevice[] | null>(null);
  const open = conn === 'open';

  const remember = (l: Last) => {
    setLast(l);
    save('last', l);
  };

  const connect = async (via: 'usb' | 'ble', addr?: string) => {
    setBusy(via);
    remember({ via, addr: addr ?? last.addr });
    await cmd('bk.connect', addr ? { via, addr } : { via }, { timeout: 20000 });
    setBusy(null);
  };

  const scan = async () => {
    setBusy('scan');
    const r = await cmd<BleDevice[]>('bk.ble_scan', {}, { timeout: 20000 });
    setBle(r.ok && Array.isArray(r.data) ? [...r.data].sort((a, b) => b.rssi - a.rssi) : []);
    setBusy(null);
  };

  return (
    <div className="start">
      <button className="icon-btn start-theme" data-tip={`Darstellung: ${theme === 'dark' ? 'dunkel' : 'hell'}\nKlick: ${theme === 'dark' ? 'hell' : 'dunkel'}`} onClick={toggleTheme}>
        {theme === 'dark' ? <IconSun /> : <IconMoon />}
      </button>
      <div className="start-board"><Board still /></div>
      <div className="start-panel">
        <div className="start-title">
          <span className="cap">osh-v2-test</span>
          <h1>Main PCB V2</h1>
          <span className={`start-bk ${open ? 'ok' : failed ? 'warn' : ''}`} data-tip={tip('Backend', 'Python-Dienst osh-v2-test, hält die Verbindung zur Platine', `WebSocket: ${location.host}/ws`, failed ? `Fehlversuche: ${failed}` : undefined)}>
            <i />{open ? 'Backend verbunden' : failed ? 'Backend nicht erreichbar' : 'Verbinde mit Backend …'}
            {mock && <span className="chip chip-accent">Demo</span>}
          </span>
        </div>

        <div className="start-btns">
          <button className={`start-btn ${last.via === 'usb' ? 'last' : ''}`} disabled={!open || !!busy} data-tip={tip('Über USB verbinden · bk.connect via=usb', 'USB-C J1, natives USB des ESP32-S3', 'Telemetrie 10 Hz, geht auch ohne Akku')} onClick={() => connect('usb')}>
            <span className="start-ic"><IconUsb s={26} /></span>
            <span className="start-bt"><b>USB</b><small>{busy === 'usb' ? 'verbinde …' : 'USB-C · J1'}</small></span>
            {last.via === 'usb' && <span className="start-last">zuletzt</span>}
          </button>
          <button className={`start-btn ${last.via === 'ble' ? 'last' : ''}`} disabled={!open || !!busy} data-tip={tip('Bluetooth-Platinen suchen · bk.ble_scan', 'Gerätename OSH-V2-XXXX (letzte 2 MAC-Bytes)', 'Telemetrie 5 Hz')} onClick={scan}>
            <span className="start-ic"><IconBle s={26} /></span>
            <span className="start-bt"><b>Bluetooth</b><small>{busy === 'scan' ? 'suche …' : busy === 'ble' ? 'verbinde …' : 'OSH-V2-…'}</small></span>
            {last.via === 'ble' && <span className="start-last">zuletzt</span>}
          </button>
        </div>

        {open && bkError && !busy && <div className="start-err">{bkError}</div>}

        {ble && (
          <div className="ble">
            <div className="ble-h">
              <span className="cap">{ble.length} gefunden</span>
              <button className="btn btn-sm btn-ghost" disabled={!!busy} data-tip="Erneut suchen · bk.ble_scan" onClick={scan}>Erneut suchen</button>
            </div>
            {ble.map((d) => (
              <button key={d.addr} className="ble-item" disabled={!!busy} data-tip={tip(d.name, `Adresse: ${d.addr}`, `RSSI: ${d.rssi} dBm`, d.rssi > -60 ? 'Empfang: gut' : d.rssi > -80 ? 'Empfang: mittel' : 'Empfang: schwach', 'Klick: verbinden')} onClick={() => connect('ble', d.addr)}>
                <IconBle s={15} />
                <b>{d.name}</b>
                {last.addr === d.addr && <span className="chip chip-accent">zuletzt</span>}
                <span className="grow" />
                <span className="mono faint">{d.addr}</span>
                <span className="mono ble-rssi">{d.rssi} dBm</span>
                <Rssi v={d.rssi} />
              </button>
            ))}
            {ble.length === 0 && <span className="faint">keine Platine gefunden</span>}
          </div>
        )}

        {!open && failed > 0 && (
          <button className="btn btn-ghost start-demo" onClick={() => void startMock()} data-tip={'Demo ohne Backend\nSimulierte Platine direkt im Browser\nKeine Hardware, keine Tests im Backend'}>Demo ohne Backend</button>
        )}
      </div>
    </div>
  );
}
