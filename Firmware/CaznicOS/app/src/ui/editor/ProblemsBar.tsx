/**
 * The problems bar (PLAN §9.5, §9.7): everything that blocks or weakens the preview, errors first. A problem that
 * belongs to a module selects and centres it on click.
 */
import s from './editor.module.css';
import { act } from '../../api';
import { useProblems } from '../hooks';
import type { Problem } from '../../protocol/messages';

export function ProblemsBar() {
  const problems = useProblems();
  return (
    <footer className={s.problems} aria-label="Problems" aria-live="polite">
      <span className="label">Problems</span>
      {problems.length === 0 ? (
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

function ProblemItem({ problem }: { problem: Problem }) {
  const node = problem.node;
  const reveal = node ? () => void act('ui.select', { nodes: [node], reveal: true }) : undefined;
  return (
    <button type="button" className={s.problem} data-severity={problem.severity} disabled={!reveal} onClick={reveal}>
      {node && <span className={s.problemNode}>{problem.port ? `${node}.${problem.port}` : node}</span>}
      <span className={s.problemText}>{problem.msg}</span>
    </button>
  );
}
