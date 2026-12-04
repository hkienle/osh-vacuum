import { useStore } from '../store';
import { cmd } from '../net/bridge';
import { attach, jp60Text } from '../attach';
import { SWITCHES, usePowerSwitch, useSwitchDelta, type PowerSw } from '../live';
import { Num } from '../ui/basic';
import { TestButton } from '../ui/TestButton';
import { compCandidates } from '../lib/tests';
import type { StatMode } from '../proto';
import { SW_TIP, since, swClick, tip } from '../lib/tips';
import { switchedAt } from '../live';

/** The five board switches as a 2×2 grid of toggle tiles plus the STAT row (top of the left column). */
export function SwitchBar({ marked }: { marked?: boolean }) {
  return (
    <div className={`swbar ${marked ? 'marked' : ''}`}>
      <div className="swbar-h">
        <h3 data-tip={'Schalter\nDie schaltbaren Ausgänge der Platine\nNach dem Start: nur 3V3_EXT an'}>Schalter</h3>
        <TestButton candidates={compCandidates('sw')} />
      </div>
      <div className="swgrid">{SWITCHES.map((s) => <SwRow key={s.name} name={s.name} />)}</div>
      <StatRow />
    </div>
  );
}

function SwRow({ name }: { name: PowerSw }) {
  const def = SWITCHES.find((s) => s.name === name)!;
  const s = usePowerSwitch(name);
  const delta = useSwitchDelta(name);
  const a = attach.use((v) => v);
  const hint = name === 'mot' ? jp60Text(a.jp60) : name === 'brush' && !a.brush ? 'keine Bürste angeschlossen' : '';
  return (
    <button
      type="button" role="switch" aria-checked={s.on}
      className={`swr ${s.on ? 'on' : ''} ${s.armed ? 'armed' : ''} ${s.busy ? 'busy' : ''}`}
      data-tip={tip(SW_TIP[name], hint && `Hinweis: ${hint}`, `Zustand: ${s.on ? 'an' : 'aus'}`, since(switchedAt[name]), s.armed && 'Akku erkannt: zum Bestätigen nochmal klicken', swClick(name, s.armed))}
      onClick={() => void s.toggle()}
    >
      <span className="swr-top"><b>{def.label}</b><span className="swr-sw"><i /></span></span>
      <span className="swr-pin">
        {s.armed ? <span className="swr-armed">nochmal klicken</span>
          : delta !== null ? <span data-tip={'Strom-Delta seit dem Schalten\nÄnderung des INA237-Stroms, 60 s lang\nZeigt, was der Verbraucher zieht'}>Δ <Num v={delta} d={2} unit="A" w={4} /></span>
          : def.pin}
      </span>
    </button>
  );
}

const STAT_TIP: Record<StatMode, string> = {
  off: 'STAT aus\nsw name=stat mode=off · IO38 high',
  on: 'STAT an\nsw name=stat mode=on · IO38 low',
  blink: 'STAT blinkt\nsw name=stat mode=blink\nFrequenz: Inspektor Status-LEDs',
};

const STAT: { v: StatMode; label: string }[] = [{ v: 'off', label: 'Aus' }, { v: 'on', label: 'An' }, { v: 'blink', label: 'Blink' }];

function StatRow() {
  const stat = useStore((s) => s.tel?.sw.stat ?? 'off');
  return (
    <div className={`swr swr-stat ${stat !== 'off' ? 'on' : ''}`} data-tip={tip(SW_TIP.stat, `Zustand: ${stat}`, since(switchedAt.stat))}>
      <b>STAT</b>
      <span className="swr-pin">IO38</span>
      <span className="swr-seg">
        {STAT.map((o) => (
          <button key={o.v} type="button" className={stat === o.v ? 'active' : ''} data-tip={STAT_TIP[o.v]} onClick={() => { switchedAt.stat = Date.now(); void cmd('sw', { name: 'stat', on: o.v !== 'off', mode: o.v }); }}>{o.label}</button>
        ))}
      </span>
    </div>
  );
}
