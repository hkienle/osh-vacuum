/** Copies text to the system clipboard and says so (or why not) in a toast. */
import { toast } from '../state/toast';

export async function copyText(text: string, what: string): Promise<void> {
  try {
    await navigator.clipboard.writeText(text);
    toast({ kind: 'success', title: `${what} copied` });
  } catch {
    toast({ kind: 'error', title: `Could not copy the ${what.toLowerCase()}`, detail: 'The browser blocked clipboard access.' });
  }
}
