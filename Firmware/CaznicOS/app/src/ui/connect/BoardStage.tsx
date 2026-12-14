/**
 * The board on a dark stage, for the guided setup: the camera moves to what the step is about (the USB-C socket, the
 * ESP32-S3, BOOT and RESET, the status LEDs) and rings mark it. The photo and the part positions are the dashboard's
 * (`dashboard/board`): the photo spans exactly 0..68 × 0..90 mm, so marks are drawn in millimetres.
 */
import type { ReactNode } from 'react';
import st from './setup.module.css';
import boardImage from '../dashboard/board/board-top.webp';
import { BOARD, partByRef } from '../dashboard/board/geometry';

/** Where the camera looks: a centre in mm and a zoom (1 = the board's width fills the stage). */
const CAMERA = {
  board: { x: 34, y: 45, zoom: 68 / 90 },
  usb: { x: 17, y: 13, zoom: 1.8 },
  mcu: { x: 33, y: 24, zoom: 1.15 },
  buttons: { x: 48.5, y: 31.5, zoom: 2.4 },
} as const;
export type StageView = keyof typeof CAMERA;

/** Parts the setup points at that the dashboard does not list. Measured on the photo: the switch body with its side
 * tabs, without the printed name below it (their marks label them above, so the print stays readable). */
const EXTRA = {
  RESET: { x: 45.1, y: 30.3, w: 5.5, h: 2.9 },
  BOOT: { x: 52.55, y: 30.3, w: 5.5, h: 2.9 },
} as const;

type SpotId = 'J1' | 'U1' | 'RESET' | 'BOOT';

export interface Spot {
  id: SpotId;
  label?: string;
  /** accent: look here; ok: done; quiet: shown, not pulsing. */
  tone?: 'accent' | 'ok' | 'quiet';
}

interface Props {
  view: StageView;
  spots?: Spot[];
  /** Data moving from the USB-C socket into the ESP32-S3 (installing). */
  flow?: boolean;
  /** The status LEDs: blinking while the board starts, lit when it is ready. */
  leds?: 'off' | 'blink' | 'on';
  /** Darkens everything but the spots. */
  spotlight?: boolean;
  /** Confetti (setup done). */
  celebrate?: boolean;
  caption?: ReactNode;
}

function rect(id: SpotId) {
  if (id === 'RESET' || id === 'BOOT') return EXTRA[id];
  const part = partByRef(id)!;
  return { x: part.x, y: part.y, w: part.w, h: part.h };
}

/** The three status LEDs (SEC, MAIN, STAT), left to right. */
const LEDS = ['D28', 'D23', 'D2'].map((ref) => partByRef(ref)!);

export function BoardStage({ view, spots = [], flow, leds = 'off', spotlight = spots.length > 0, celebrate, caption }: Props) {
  const camera = CAMERA[view];
  // The stage is square; the board image is 68 wide and 90 high. Translate percentages are of the board box.
  const transform = `translate(50%, ${(50 * BOARD.w) / BOARD.h}%) scale(${camera.zoom}) translate(${(-camera.x / BOARD.w) * 100}%, ${(-camera.y / BOARD.h) * 100}%)`;
  const label = 2.4 / camera.zoom;
  const mcu = rect('U1');

  return (
    <div className={st.stage} data-view={view}>
      <div className={st.board} style={{ transform }}>
        <img src={boardImage} alt="" className={st.photo} draggable={false} />
        <svg className={st.marks} viewBox={`0 0 ${BOARD.w} ${BOARD.h}`} aria-hidden>
          <defs>
            <mask id="setup-spotlight">
              <rect x={-20} y={-20} width={BOARD.w + 40} height={BOARD.h + 40} fill="white" />
              {spots.map((spot) => {
                const r = rect(spot.id);
                return <rect key={spot.id} x={r.x - r.w / 2 - 1} y={r.y - r.h / 2 - 1} width={r.w + 2} height={r.h + 2} rx={1.2} fill="black" />;
              })}
            </mask>
            <filter id="setup-glow" x="-200%" y="-200%" width="500%" height="500%">
              <feGaussianBlur stdDeviation="0.9" />
            </filter>
          </defs>
          <rect
            className={st.shade}
            data-on={spotlight}
            x={-20}
            y={-20}
            width={BOARD.w + 40}
            height={BOARD.h + 40}
            mask="url(#setup-spotlight)"
          />
          {flow && (
            <path
              className={st.flow}
              d={`M15.2 9.2 V11.2 H${mcu.x - mcu.w / 2}`}
              pathLength={100}
            />
          )}
          {LEDS.map((led) => (
            <g key={led.ref} className={st.led} data-state={leds}>
              <circle cx={led.x} cy={led.y} r={1.6} filter="url(#setup-glow)" />
              <circle cx={led.x} cy={led.y} r={0.7} />
            </g>
          ))}
          {spots.map((spot) => {
            const r = rect(spot.id);
            // The switches sit close to their printed names: a tighter ring keeps those readable.
            const above = spot.id in EXTRA;
            const pad = above ? 0.5 : 0.8;
            const box = { x: r.x - r.w / 2 - pad, y: r.y - r.h / 2 - pad, width: r.w + 2 * pad, height: r.h + 2 * pad, rx: above ? 1.1 : 1.4 };
            return (
              <g key={spot.id} className={st.spot} data-tone={spot.tone ?? 'accent'}>
                <rect {...box} className={st.pulse} />
                <rect {...box} className={st.ring} />
                {spot.label && (
                  <text x={r.x} y={above ? box.y - label * 0.5 : box.y + box.height + label * 1.3} fontSize={label} textAnchor="middle" className={st.spotLabel}>
                    {spot.label}
                  </text>
                )}
              </g>
            );
          })}
        </svg>
      </div>
      {celebrate && <Confetti />}
      {caption && <div className={st.caption}>{caption}</div>}
    </div>
  );
}

/** A short burst of small squares from the middle of the stage; nothing moves with reduced motion. */
function Confetti() {
  return (
    <div className={st.confetti} aria-hidden>
      {Array.from({ length: 28 }, (_, i) => {
        const angle = (i / 28) * Math.PI * 2;
        const distance = 90 + ((i * 37) % 70);
        return (
          <span
            key={i}
            style={{
              ['--dx' as string]: `${Math.cos(angle) * distance}px`,
              ['--dy' as string]: `${Math.sin(angle) * distance - 30}px`,
              ['--spin' as string]: `${(i % 2 ? 1 : -1) * (180 + i * 23)}deg`,
              animationDelay: `${(i % 5) * 30}ms`,
            }}
            data-tone={i % 3}
          />
        );
      })}
    </div>
  );
}
