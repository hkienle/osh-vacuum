import { useStore } from '../store';
import { abortRun, cmd } from '../net/bridge';
import { attach } from '../attach';
import { Btn, Chip, Num } from '../ui/basic';
import { IconPlay } from '../ui/icons';
import { tip } from '../lib/tips';

const OUT_LABEL = { pwm: 'PWM', servo: 'Servo-ESC', xiaomi: 'Xiaomi-UART' } as const;

export function Steps() {
  const out = attach.use((a) => a.motType);
  const res = useStore((s) => s.stepsRun);
  const running = res?.st === 'run';
  const maxP = Math.max(1, ...(res?.rows.map((r) => r.p ?? 0) ?? [1]));
  return (
    <div className="steps">
      <div className="flow-head">
        <div className="flow-title">
          <h2>Stufen-Messung</h2>
          <span className="faint" data-tip={'Motorsignal-Typ\nAus Extensions (Motor / ESC)\nBestimmt Sollwerte: PWM %, Servo µs oder Xiaomi-Stufe'}>{OUT_LABEL[out]}</span>
          {res && <Chip lvl={running ? 'accent' : 'ok'}>{running ? 'läuft' : 'fertig'}</Chip>}
        </div>
        <span className="grow" />
        {running && <Btn kind="danger" onClick={abortRun} title={'Abbrechen · bk.abort\nBeendet die Messung'}>Abbrechen</Btn>}
        <Btn kind="primary" disabled={running} onClick={() => cmd('bk.steps', { out })} title={tip(`Messen · bk.steps out=${out}`, 'Braucht Akku, ESC an J20, Signal an J61', 'Motor läuft Stufe für Stufe', 'Misst U, I, P (INA237) und Drehzahl (Tacho)')} icon={<IconPlay s={11} />}>Messen</Btn>
      </div>
      {!res ? <div className="empty">noch keine Messung</div> : (
        <table className="tbl">
          <thead>
            <tr><th>Stufe</th><th data-tip={'Sollwert\nPWM-Duty %, Servo-Puls µs oder Xiaomi-Stufe'}>Sollwert</th><th className="r" data-tip={'Spannung\nAkku unter Last (INA237 VBUS)'}>Spannung</th><th className="r" data-tip={'Strom\nMotorpfad über Shunt R100'}>Strom</th><th className="r" data-tip={'Leistung\nU × I'}>Leistung</th><th className="r" data-tip={'Drehzahl\nTacho J61 Pin 4'}>Drehzahl</th><th data-tip={'Balken\nLeistung relativ zur größten Stufe'} /></tr>
          </thead>
          <tbody>
            {res.rows.map((r, i) => (
              <tr key={i}>
                <td className="mono">{i + 1}</td>
                <td className="mono">{r.set}</td>
                <td className="r"><Num v={r.v} d={2} unit="V" w={5} /></td>
                <td className="r"><Num v={r.i} d={2} unit="A" w={5} /></td>
                <td className="r"><Num v={r.p} d={1} unit="W" w={5} /></td>
                <td className="r"><Num v={r.rpm} d={0} unit="rpm" w={6} /></td>
                <td className="bar-c"><span className="hbar" style={{ width: `${((r.p ?? 0) / maxP) * 100}%` }} /></td>
              </tr>
            ))}
            {running && <tr className="dim"><td className="mono">{res.rows.length + 1}</td><td colSpan={6}>misst …</td></tr>}
          </tbody>
        </table>
      )}
    </div>
  );
}
