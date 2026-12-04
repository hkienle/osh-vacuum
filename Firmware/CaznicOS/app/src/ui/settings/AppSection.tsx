/**
 * Settings › App (proposal §5.3): how this app looks and behaves, stored in this app at once. Works without a device.
 * The footer's Appearance popover stays as a shortcut to Design and Theme.
 */
import { useStore } from '../../state/store';
import { act } from '../../api';
import { Field, Segmented, Toggle } from '../components';
import { INFO } from '../strings';
import { usePlatform } from '../platform-context';
import { McpPanel } from '../connect/McpPanel';
import type { SectionView, SettingRow } from './types';

export function useAppSection(): SectionView {
  const ui = useStore((st) => st.ui);
  const mcp = usePlatform().mcp;
  const rows: SettingRow[] = [
    {
      key: 'mode',
      label: 'Simple or Expert',
      words: 'mode expert simple advanced',
      element: (
        <Field label="Mode" note="Expert shows every parameter, module type and the device log">
          <Segmented
            value={ui.mode}
            options={[{ value: 'simple', label: 'Simple' }, { value: 'expert', label: 'Expert' }]}
            onChange={(mode) => void act('ui.set_mode', { mode })}
            aria-label="Mode"
          />
        </Field>
      ),
    },
    {
      key: 'design',
      label: 'Design',
      words: 'appearance look classic modern',
      element: (
        <Field label="Design">
          <Segmented
            value={ui.design}
            options={[{ value: 'classic', label: 'Classic' }, { value: 'modern', label: 'Modern' }]}
            onChange={(design) => void act('ui.set_design', { design })}
            aria-label="Design"
          />
        </Field>
      ),
    },
    {
      key: 'theme',
      label: 'Theme',
      words: 'appearance dark light',
      element: (
        <Field label="Theme">
          <Segmented
            value={ui.theme}
            options={[{ value: 'system', label: 'System' }, { value: 'light', label: 'Light' }, { value: 'dark', label: 'Dark' }]}
            onChange={(theme) => void act('ui.set_theme', { theme })}
            aria-label="Theme"
          />
        </Field>
      ),
    },
  ];
  // Following an AI needs an AI connection: only the shells with an MCP host have one.
  if (mcp) {
    rows.push({
      key: 'follow_ai',
      label: 'Follow AI',
      words: 'ai mcp claude',
      element: (
        <Field label="Follow AI" info={INFO.followAi}>
          <Toggle on={ui.followAi} onChange={(follow) => void act('ui.set_follow_ai', { follow })} aria-label="Follow AI" />
        </Field>
      ),
    });
  }
  return {
    id: 'app',
    title: 'App',
    status: 'Stored in this app at once',
    groups: [
      { key: 'app', title: 'This app', rows },
      ...(mcp
        ? [{ key: 'ai', title: 'AI connection', rows: [{ key: 'mcp', label: 'AI access', words: 'mcp ai agent connect claude codex gemini cursor vs code lm studio goose windsurf opencode', element: <McpPanel /> }] }]
        : []),
    ],
  };
}
