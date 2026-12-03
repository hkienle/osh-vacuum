/** The small glyph that tells a module's category at a glance (palette, node title, inspector). */
import { Cpu, GitBranch, Hash, LogIn, Palette, Sigma, Timer, Zap, type LucideIcon } from 'lucide-react';
import type { NodeCategory } from '../../protocol/messages';

const GLYPHS: Record<NodeCategory, LucideIcon> = {
  input: LogIn,
  output: Zap,
  device: Cpu,
  logic: GitBranch,
  math: Sigma,
  time: Timer,
  color_text: Palette,
  constant: Hash,
};

export function CategoryGlyph({ category, size = 12 }: { category: NodeCategory; size?: number }) {
  const Icon = GLYPHS[category];
  return <Icon size={size} strokeWidth={1.5} aria-hidden />;
}
