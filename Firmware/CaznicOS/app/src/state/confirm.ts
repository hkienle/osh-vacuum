/**
 * Questions the app must put to the person in front of it, even when an AI started the action (flashing, deleting a
 * stored configuration, discarding unsaved changes). A command awaits `askUser`; the dialog in the UI shell answers.
 */
import { create } from 'zustand';

export interface ConfirmRequest {
  title: string;
  body: string;
  confirm: string;
  /** Red confirm button for things that cannot be undone. */
  danger?: boolean;
  /** Who asked: shown as "Requested by AI" when an MCP client started it. */
  requestedBy?: 'you' | 'ai' | 'device' | 'app';
}

interface Pending extends ConfirmRequest {
  id: number;
  resolve(answer: boolean): void;
}

interface ConfirmState {
  pending: Pending | null;
}

export const useConfirm = create<ConfirmState>()(() => ({ pending: null }));

let seq = 0;

/** Shows the confirmation dialog and resolves with the answer. A newer request cancels an older one. */
export function askUser(request: ConfirmRequest): Promise<boolean> {
  useConfirm.getState().pending?.resolve(false);
  return new Promise((resolve) => {
    const id = ++seq;
    useConfirm.setState({
      pending: {
        ...request,
        id,
        resolve: (answer) => {
          if (useConfirm.getState().pending?.id === id) useConfirm.setState({ pending: null });
          resolve(answer);
        },
      },
    });
  });
}

/** Withdraws a question an AI caused (its MCP call timed out): answered "no", so the action never runs later. */
export function dismissAiQuestion(): void {
  const pending = useConfirm.getState().pending;
  if (pending?.requestedBy === 'ai') pending.resolve(false);
}
