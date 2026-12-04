/**
 * Turns wall-clock time into device slots for a simulator that runs in real time (PLAN §7.9), the same rule as
 * `caznic-tool run`: virtual time follows the clock times the `sim.time` speed; a runner that fell far behind (a
 * background tab, a debugger) skips ahead instead of racing to catch up.
 */
export class SlotClock {
  /** Virtual milliseconds owed to the device, below one slot after each `take`. */
  private dueMs = 0;

  /**
   * @param slotMs     length of one device slot
   * @param maxCatchUp most slots run at once; anything beyond is dropped
   * @param last       the time the clock starts from, in ms
   */
  constructor(
    private readonly slotMs: number,
    private readonly maxCatchUp: number,
    private last: number,
  ) {}

  /** Number of slots to run at `now` (ms), given the current speed factor. */
  take(now: number, speed: number): number {
    this.dueMs += Math.max(0, now - this.last) * Math.max(0, speed);
    this.last = now;
    const owed = Math.floor(this.dueMs / this.slotMs);
    const slots = Math.min(owed, this.maxCatchUp);
    this.dueMs = owed > this.maxCatchUp ? 0 : this.dueMs - slots * this.slotMs;
    return slots;
  }
}
