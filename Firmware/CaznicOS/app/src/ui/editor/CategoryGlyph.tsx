/** The small glyph that tells a module's category at a glance (palette, node title, inspector). */
import { Cpu, GitBranch, Hash, LogIn, Palette, Puzzle, Sigma, Timer, Zap, type LucideIcon } from 'lucide-react';
import type { NodeCategory } from '../../protocol/messages';
import { Badge } from '../components';

const GLYPHS: Record<NodeCategory, LucideIcon> = {
  input: LogIn,
  output: Zap,
  device: Cpu,
  logic: GitBranch,
  custom: Puzzle,
  math: Sigma,
  time: Timer,
  color_text: Palette,
  constant: Hash,
};

export function CategoryGlyph({ category, size = 12 }: { category: NodeCategory; size?: number }) {
  const Icon = GLYPHS[category];
  return <Icon size={size} strokeWidth={1.5} aria-hidden />;
}

/**
 * The "custom" mark of a module that runs its own code (a code package, M23): a code driver keeps its device category,
 * so this mark is what tells it from a driver file.
 */
export function CustomMark() {
  return (
    <span title="Custom block: it runs its own code">
      <Badge>custom</Badge>
    </span>
  );
}
