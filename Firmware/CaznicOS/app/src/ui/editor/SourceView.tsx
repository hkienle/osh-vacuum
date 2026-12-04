/**
 * A code package's source, read-only (proposal §1.0: Expert mode inspects it, an AI writes it over MCP): one tab per
 * file, driver.json first, then the C sources, then licence and read-me. Nothing here edits a file.
 */
import { useState, type KeyboardEvent } from 'react';
import s from './source-view.module.css';
import { Button, Dialog } from '../components';

/** driver.json, then src/*.c, src/*.h, then the rest (LICENSE, README), each group by name. */
export function sourceTabs(files: Record<string, string>, manifest?: string): { path: string; text: string }[] {
  const rank = (path: string) => (path.endsWith('.c') ? 0 : path.endsWith('.h') ? 1 : 2);
  const sorted = Object.keys(files).sort((a, b) => rank(a) - rank(b) || a.localeCompare(b));
  return [...(manifest !== undefined ? [{ path: 'driver.json', text: manifest }] : []), ...sorted.map((path) => ({ path, text: files[path]! }))];
}

export function SourceView({ files, manifest }: { files: Record<string, string>; manifest?: string }) {
  const tabs = sourceTabs(files, manifest);
  const [active, setActive] = useState(0);
  const current = tabs[Math.min(active, tabs.length - 1)];
  if (!current) return <p className={s.meta}>The package has no files.</p>;

  // Arrow keys move between tabs, as in any tab list.
  const onKeyDown = (e: KeyboardEvent<HTMLDivElement>) => {
    const step = e.key === 'ArrowRight' ? 1 : e.key === 'ArrowLeft' ? -1 : 0;
    if (!step) return;
    e.preventDefault();
    setActive((i) => (i + step + tabs.length) % tabs.length);
  };

  return (
    <>
      <div className={s.tabs} role="tablist" aria-label="Files" onKeyDown={onKeyDown}>
        {tabs.map((tab, i) => (
          <button
            key={tab.path}
            type="button"
            role="tab"
            id={`source-tab-${i}`}
            aria-selected={i === active}
            aria-controls="source-panel"
            tabIndex={i === active ? 0 : -1}
            data-active={i === active}
            className={s.tab}
            onClick={() => setActive(i)}
          >
            {tab.path}
          </button>
        ))}
      </div>
      <pre className={s.file} role="tabpanel" id="source-panel" aria-labelledby={`source-tab-${active}`} tabIndex={0}>
        {current.text}
      </pre>
      <p className={s.meta}>
        {current.text.split('\n').length} lines · read-only
      </p>
    </>
  );
}

/** The source in a dialog, from the inspector or the driver list. */
export function SourceDialog({ title, files, manifest, onClose }: { title: string; files: Record<string, string>; manifest?: string; onClose(): void }) {
  return (
    <Dialog open wide onOpenChange={(open) => !open && onClose()} title={title} actions={<Button onClick={onClose}>Close</Button>}>
      <SourceView files={files} {...(manifest !== undefined ? { manifest } : {})} />
    </Dialog>
  );
}
