import { useStore } from '../store';
import { Btn, Chip, ColorField, NumField, Row, Section, Slider } from '../ui/basic';
import { setSwitch, usePixels, wsCmd, wsModel } from '../live';
import { Head } from './Head';
import { SW_TIP, tip } from '../lib/tips';

export function PixelStrip({ big, interactive = true }: { big?: boolean; interactive?: boolean }) {
  const { colors, bright, pwr } = usePixels();
  const paint = wsModel.use((v) => v.paint);
  const f = `brightness(${0.4 + (0.6 * bright) / 100})`;
  if (!colors.length) return <span className="faint">keine LEDs</span>;
  return (
    <div className={`strip ${big ? 'strip-big' : ''} ${pwr ? '' : 'nopwr'}`} data-tip={pwr ? tip(`${colors.length} LEDs · ${bright} %`, 'Pixel 0 = erste LED am Eingang (IN)', 'Farben aus dem UI-Modell, nicht zurückgelesen') : '5V_EXT aus\nLeiste ohne Versorgung, U60 aus'}>
      {colors.map((c, i) => (
        <button
          key={i} type="button" className={`px ${c ? 'lit' : ''}`} disabled={!interactive}
          style={c ? { background: c, filter: f, boxShadow: `0 0 ${big ? 14 : 8}px ${c}` } : undefined}
          data-tip={tip(`Pixel ${i}`, `Jetzt: ${c ?? 'aus'}`, `Klick: ws mode=px i=${i} rgb=${paint}`)}
          onClick={() => void wsCmd({ mode: 'px', i, rgb: paint })}
        >
          {big && <i>{i}</i>}
        </button>
      ))}
    </div>
  );
}

export function WsPage() {
  const ws = useStore((s) => s.tel?.ws);
  const pwr = useStore((s) => s.tel?.sw['5vext'] ?? false);
  const m = wsModel.use((v) => v);
  return (
    <>
      <Head comp="ws" title="LED-Leiste" refs={['J60']} chips={pwr ? <Chip lvl="ok" title={SW_TIP['5vext']}>5V_EXT</Chip> : <button className="btn btn-sm" data-tip={tip('5V_EXT einschalten', 'sw name=5vext on', 'Ohne 5V_EXT: keine Versorgung, kein Datenpegel')} onClick={() => void setSwitch('5vext', true)}>5V_EXT an</button>} />
      <div className="ibody">
        <Section title="Pixel" right={<span className="inline faint">Pinsel <ColorField title={`Pinselfarbe #${m.paint}\nKlick auf ein Pixel malt mit dieser Farbe`} value={m.paint} onCommit={(c) => wsModel.set({ paint: c })} /></span>}>
          <PixelStrip big />
        </Section>
        <Section title="Bedienung">
          <Row l="Anzahl"><NumField title={'Anzahl LEDs · ws n\nLeiste A: 10, B: 5, A+B: 15'} value={ws?.n} min={0} max={300} w={4} unit="LEDs" onCommit={(n) => void wsCmd({ n })} /></Row>
          <Row l="Helligkeit"><Slider title={'Helligkeit · ws bright\n5V_EXT max. 1,16–1,34 A: 15 LEDs weiß voll ≈ Grenze\nIm Test ≤ 30 %'} value={ws?.bright ?? 0} min={0} max={100} unit="%" w={3} onCommit={(bright) => void wsCmd({ bright })} /></Row>
          <Row l="Füllfarbe">
            <ColorField title={`Füllfarbe #${m.fill}\nAuch Farbe des Lauflichts`} value={m.fill} onCommit={(c) => wsModel.set({ fill: c })} />
            <Btn sm title={`Füllen · ws mode=fill rgb=${m.fill}\nAlle LEDs in einer Farbe`} onClick={() => wsCmd({ mode: 'fill', rgb: wsModel.get().fill })}>Füllen</Btn>
          </Row>
          <Row l="Muster">
            <Btn sm title={'Lauflicht · ws mode=chase\nEin Pixel wandert vom Eingang zum Ende\nPrüft Reihenfolge und Verkettung'} onClick={() => wsCmd({ mode: 'chase' })}>Lauflicht</Btn>
            <Btn sm title={'Regenbogen · ws mode=rainbow\nLaufender Farbverlauf'} onClick={() => wsCmd({ mode: 'rainbow' })}>Regenbogen</Btn>
            <Btn sm onClick={() => wsCmd({ mode: 'test' })} title={'RGBW-Test · ws mode=test\nRot, Grün, Blau, Weiß je 1 s\nPrüft alle drei Farbkanäle'}>RGBW</Btn>
            <Btn sm kind="ghost" title={'Aus · ws mode=off\n5V_EXT bleibt an'} onClick={() => wsCmd({ mode: 'off' })}>Aus</Btn>
          </Row>
        </Section>
      </div>
    </>
  );
}
