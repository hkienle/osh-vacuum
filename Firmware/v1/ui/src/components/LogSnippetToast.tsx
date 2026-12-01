import { useState, type SyntheticEvent } from 'react';
import { Check, ChevronDown, Copy } from 'lucide-react';
import { cn } from '@/lib/utils';

interface LogSnippetToastProps {
  lines: string[];
  /** Notification headline — included when copying console context. */
  message?: string;
}

/** Stop Sonner from treating clicks inside the snippet as "dismiss toast". */
function stopToastDismiss(event: SyntheticEvent) {
  event.stopPropagation();
}

function buildCopyText(message: string | undefined, lines: string[]): string {
  const body = lines.join('\n');
  if (!message) {
    return body;
  }
  return body ? `${message}\n\n${body}` : message;
}

/** Collapsible snippet of recent context, rendered inside a device notification toast. */
export function LogSnippetToast({ lines, message }: LogSnippetToastProps) {
  const [open, setOpen] = useState(false);
  const [copied, setCopied] = useState(false);

  if (lines.length === 0) {
    return null;
  }

  const handleCopy = async (event: SyntheticEvent) => {
    stopToastDismiss(event);
    try {
      await navigator.clipboard.writeText(buildCopyText(message, lines));
      setCopied(true);
      window.setTimeout(() => setCopied(false), 1500);
    } catch {
      setCopied(false);
    }
  };

  return (
    <div
      className="mt-1.5 w-full"
      onClick={stopToastDismiss}
      onPointerDown={stopToastDismiss}
      onMouseDown={stopToastDismiss}
    >
      <div className="flex items-center gap-2">
        <button
          type="button"
          className="flex min-w-0 flex-1 items-center gap-1 text-left text-xs opacity-80 hover:opacity-100"
          onClick={(event) => {
            stopToastDismiss(event);
            setOpen((value) => !value);
          }}
        >
          <ChevronDown
            className={cn('size-3 shrink-0 transition-transform', open && 'rotate-180')}
            aria-hidden
          />
          <span className="truncate">
            {open ? 'Hide' : 'Show'} recent context ({lines.length}{' '}
            {lines.length === 1 ? 'entry' : 'entries'})
          </span>
        </button>
        <button
          type="button"
          className="inline-flex shrink-0 items-center gap-1 rounded px-1.5 py-0.5 text-xs opacity-80 hover:bg-black/10 hover:opacity-100 dark:hover:bg-white/10"
          aria-label={copied ? 'Copied' : 'Copy console text'}
          title={copied ? 'Copied' : 'Copy console text'}
          onClick={handleCopy}
        >
          {copied ? <Check className="size-3" aria-hidden /> : <Copy className="size-3" aria-hidden />}
          <span>{copied ? 'Copied' : 'Copy'}</span>
        </button>
      </div>
      {open ? (
        <pre
          className="mt-1.5 max-h-40 overflow-auto whitespace-pre-wrap rounded bg-black/10 p-2 font-mono text-[10px] leading-snug dark:bg-white/10"
          onClick={stopToastDismiss}
          onPointerDown={stopToastDismiss}
        >
          {lines.join('\n')}
        </pre>
      ) : null}
    </div>
  );
}
