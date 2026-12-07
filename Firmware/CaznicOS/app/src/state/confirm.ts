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
  /** The MCP call whose command asked, if any (see `setQuestionOwner`). */
  owner: number | undefined;
  resolve(answer: boolean): void;
}

interface ConfirmState {
  pending: Pending | null;
}

export const useConfirm = create<ConfirmState>()(() => ({ pending: null }));

let seq = 0;
let owner: number | undefined;

/**
 * Names the MCP call whose queued command runs now (the App API registry sets it; queued commands run one at a
 * time), so that its questions can be withdrawn without touching anyone else's.
 */
export function setQuestionOwner(callId: number | undefined): void {
  owner = callId;
}

/** Shows the confirmation dialog and resolves with the answer. A newer request cancels an older one. */
export function askUser(request: ConfirmRequest): Promise<boolean> {
  useConfirm.getState().pending?.resolve(false);
  return new Promise((resolve) => {
    const id = ++seq;
    useConfirm.setState({
      pending: {
        ...request,
        id,
        owner,
        resolve: (answer) => {
          if (useConfirm.getState().pending?.id === id) useConfirm.setState({ pending: null });
          resolve(answer);
        },
      },
    });
  });
}

/** Withdraws the question an MCP call asked (the call timed out): answered "no", so the action never runs later. */
export function dismissAiQuestion(callId: number): void {
  const pending = useConfirm.getState().pending;
  if (pending?.requestedBy === 'ai' && pending.owner === callId) pending.resolve(false);
}
