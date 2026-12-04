/**
 * Dashboard (PLAN §9.5): fixed vitals left, the board in the centre as the largest element, the configuration's
 * modules right, and the hardware as controls along the bottom.
 */
import s from './dashboard.module.css';
import { LiveColumn } from './LiveColumn';
import { BoardView } from './board/BoardView';
import { ModuleCards } from './ModuleCards';
import { HardwareControls } from './HardwareControls';

export default function Dashboard() {
  return (
    <div className={s.dashboard}>
      <LiveColumn />
      <section className={s.centre} aria-label="Board">
        <BoardView />
      </section>
      <ModuleCards />
      <HardwareControls />
    </div>
  );
}
