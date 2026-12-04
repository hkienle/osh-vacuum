/**
 * The problems bar (PLAN §9.5, §9.7): everything that blocks or weakens the preview, errors first. A problem that
 * belongs to a module selects and centres it on click.
 */
import s from './editor.module.css';
import { act } from '../../api';
import { useStore } from '../../state/store';
import { findNode } from '../../model/graph';
import { useExpert, useHasControl, useHasErrors, useProblems } from '../hooks';
import { Button } from '../components';
import type { Problem } from '../../protocol/messages';

export function ProblemsBar() {
  const problems = useProblems();
  const behind = useStore((st) => st.graph.behind && st.connection.status === 'ready');
  return (
    <footer className={s.problems} aria-label="Problems" aria-live="polite">
      <span className="label">Problems</span>
      {behind && <BehindNote />}
      {problems.length === 0 && behind ? null : problems.length === 0 ? (
        <span className={s.problemsNone}>none</span>
      ) : (
        <ul className={s.problemList}>
          {problems.map((p) => (
            <li key={`${p.rule}|${p.node ?? ''}|${p.port ?? ''}|${p.param ?? ''}|${p.msg}`}>
              <ProblemItem problem={p} />
            </li>
          ))}
        </ul>
      )}
    </footer>
  );
}

/** The device runs an older graph than the editor shows: it skipped edits with errors, or the link dropped. */
function BehindNote() {
  const errors = useHasErrors();
  const control = useHasControl();
  if (errors) return <span className={s.behind}>The device keeps the last version without errors</span>;
  return (
    <span className={s.behind}>
      Not on the device yet
      <Button size="s" disabled={!control} onClick={() => void act('graph.send', {})}>
        Send
      </Button>
    </span>
  );
}

function ProblemItem({ problem }: { problem: Problem }) {
  const node = problem.node;
  const reveal = node ? () => void act('ui.select', { nodes: [node], reveal: true }) : undefined;
  return (
    <button type="button" className={s.problem} data-severity={problem.severity} disabled={!reveal} onClick={reveal}>
      {node && <ProblemModule node={node} port={problem.port} />}
      <span className={s.problemText}>{problem.msg}</span>
    </button>
  );
}

/** Which module a problem belongs to: its title in Simple mode, its id (and port) in Expert mode. */
function ProblemModule({ node, port }: { node: string; port: string | undefined }) {
  const expert = useExpert();
  const title = useStore((st) => {
    const found = findNode(st.graph.doc, node);
    return found ? st.catalog.index.title(found) : node;
  });
  if (!expert) return <span className={s.problemTitle}>{title}</span>;
  return <span className={s.problemNode}>{port ? `${node}.${port}` : node}</span>;
}
