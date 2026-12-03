/**
 * Undo / redo of graph edits. Stores whole document snapshots: documents are small (≤ 32 kB) and immutable, so a
 * snapshot is just a reference and structural sharing (immer) keeps memory low.
 */
import type { ConfigDoc } from '../protocol/messages';

const MAX_ENTRIES = 200;

export class History {
  private past: ConfigDoc[] = [];
  private future: ConfigDoc[] = [];

  /** Records the state before an edit. Clears the redo stack. */
  record(before: ConfigDoc): void {
    this.past.push(before);
    if (this.past.length > MAX_ENTRIES) this.past.shift();
    this.future = [];
  }

  undo(current: ConfigDoc): ConfigDoc | null {
    const previous = this.past.pop();
    if (!previous) return null;
    this.future.push(current);
    return previous;
  }

  redo(current: ConfigDoc): ConfigDoc | null {
    const next = this.future.pop();
    if (!next) return null;
    this.past.push(current);
    return next;
  }

  get canUndo(): boolean {
    return this.past.length > 0;
  }

  get canRedo(): boolean {
    return this.future.length > 0;
  }

  reset(): void {
    this.past = [];
    this.future = [];
  }
}
