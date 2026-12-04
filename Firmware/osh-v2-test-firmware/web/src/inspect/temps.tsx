import { useState } from 'react';
import { useStore } from '../store';
import { cmd } from '../net/bridge';
import { Chip, Meas, Num, NumField, Readout, Row, Section } from '../ui/basic';
import { Chart } from '../ui/Chart';
import { Spark } from '../ui/Spark';
import { load, save } from '../lib/local';
import { Head } from './Head';
import { TEMP_TIP, tip } from '../lib/tips';

export const NTC_ST: Record<string, { label: string; lvl: 'ok' | 'bad' | 'muted' }> = {
  ok: { label: 'ok', lvl: 'ok' }, open: { label: 'offen', lvl: 'bad' }, short: { label: 'Kurzschluss', lvl: 'bad' }, off: { label: '3V3_EXT aus', lvl: 'muted' },
};

export function NtcPage() {
  const t = useStore((s) => s.tel?.temp);
  const st = NTC_ST[t?.ntc_st ?? 'off'];
  const [cfg, setCfg] = useState(() => load('ntc', { b: 3950, r25: 10000 }));
  const apply = (p: Partial<typeof cfg>) => {
    const n = { ...cfg, ...p };
    setCfg(n);
    save('ntc', n);
    return cmd('ntc.cfg', n);
  };
  return (
    <>
      <Head comp="ntc" title="NTC" refs={['J53']} chips={<Chip lvl={st.lvl} title={tip(`NTC-Status: ${st.label}`, 'ok: Spannung zwischen 0,05 und 3,0 V', 'offen: > 3,0 V (kein Fühler)', 'Kurzschluss: < 0,05 V', '3V3_EXT aus: Teiler ohne Versorgung')}>{st.label}</Chip>} />
      <div className="ibody">
        <div className="readouts">
          <Readout l="Temperatur" tip={TEMP_TIP.ntc}><Num size="xl" v={t?.ntc} d={1} unit="°C" w={5} /></Readout>
          <Readout l="Widerstand" tip={tip('NTC-Widerstand', 'R = 10 kΩ × U / (3,3 V − U)', 'U am ADC IO4, kalibriert (mV)', '≈ 10 kΩ bei 25 °C')}><Num size="xl" v={t?.ntc_r != null ? t.ntc_r / 1000 : null} d={2} unit="kΩ" w={6} /></Readout>
        </div>
        <Section title="Fühler">
          <Row l="B-Wert"><NumField title={'B-Wert · ntc.cfg b\nAus dem Fühler-Datenblatt (B25/85)\nÜblich: 3950 K'} value={cfg.b} min={1000} max={6000} step={10} unit="K" w={5} onCommit={(b) => void apply({ b })} /></Row>
          <Row l="R25"><NumField title={'R25 · ntc.cfg r25\nNennwiderstand bei 25 °C\nTeiler ausgelegt für 10 kΩ'} value={cfg.r25} min={100} max={1000000} step={100} unit="Ω" w={7} onCommit={(r25) => void apply({ r25 })} /></Row>
        </Section>
        <Section title="Verlauf"><div className="charts"><Chart src="tel" series={[{ field: 'ntc', label: 'NTC' }]} unit="°C" height={150} /></div></Section>
      </div>
    </>
  );
}

export function TempPage() {
  const t = useStore((s) => s.tel?.temp);
  return (
    <>
      <Head comp="temp" title="Temperaturen" refs={['J53', 'U13', 'U1']} pins={null} />
      <div className="ibody">
        <Section title="Messstellen">
          <Meas l="NTC · J53" title={TEMP_TIP.ntc} spark={<Spark field="ntc" />}><Num v={t?.ntc} d={1} unit="°C" w={5} /></Meas>
          <Meas l="INA237 · U13" title={TEMP_TIP.ina} spark={<Spark field="ina" />}><Num v={t?.ina} d={1} unit="°C" w={5} /></Meas>
          <Meas l="ESP32-S3 · U1" title={TEMP_TIP.chip} spark={<Spark field="chip" />}><Num v={t?.chip} d={1} unit="°C" w={5} /></Meas>
        </Section>
        <Section title="Verlauf">
          <div className="charts c1">
            <Chart src="tel" title="Temperaturen" series={[{ field: 'ntc', label: 'NTC' }, { field: 'ina', label: 'INA' }, { field: 'chip', label: 'Chip' }]} unit="°C" height={180} />
          </div>
        </Section>
      </div>
    </>
  );
}
