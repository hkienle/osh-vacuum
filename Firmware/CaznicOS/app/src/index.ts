/**
 * Public entry of @caznic/app: a shell builds its Platform and calls `mountApp`.
 *
 *   mountApp(document.getElementById('root')!, webPlatform);
 */
import { StrictMode, createElement } from 'react';
import { createRoot } from 'react-dom/client';
import './ui/tokens.css';
import './ui/base.css';
import type { Platform, TransportProvider } from './platform';
import { initApi, getRegistry } from './api';
import { setProviders } from './device/transports';
import { getState, patch, type Design, type Mode, type ThemeChoice } from './state/store';
import { applyAppearance } from './ui/shell/theme';
import { restoreWorkspace, watchWorkspace } from './state/workspace';
import { watchDrafts } from './device/drafts';
import { App } from './ui/shell/AppFrame';
import { dismissAiQuestion } from './state/confirm';

export type * from './platform';
export { getRegistry } from './api';
export type { ToolManifestEntry } from './api/registry';

export interface MountOptions {
  /** Extra transport providers, e.g. the simulator (added by M6 for both shells). */
  extraTransports?: TransportProvider[];
}

/** Mounts the app into `root` and returns a function that unmounts it. */
export async function mountApp(root: HTMLElement, platform: Platform, options: MountOptions = {}): Promise<() => void> {
  initApi(platform);
  setProviders([...platform.transports, ...(options.extraTransports ?? [])]);
  await restorePreferences(platform);
  const stopWatching = [watchWorkspace(), watchDrafts(platform.prefs)];
  watchMcp(platform);
  const reactRoot = createRoot(root);
  reactRoot.render(createElement(StrictMode, null, createElement(App, { platform })));
  return () => {
    reactRoot.unmount();
    for (const stop of stopWatching) stop();
  };
}

/** The person's settings and workspace, before the first render so nothing flickers or jumps. */
async function restorePreferences(platform: Platform): Promise<void> {
  const [mode, theme, design, followAi] = await Promise.all([
    platform.prefs.get<Mode>('ui.mode'),
    platform.prefs.get<ThemeChoice>('ui.theme'),
    platform.prefs.get<Design>('ui.design'),
    platform.prefs.get<boolean>('ui.followAi'),
    restoreWorkspace(platform.prefs),
  ]);
  patch('ui', {
    ...(mode === 'simple' || mode === 'expert' ? { mode } : {}),
    ...(theme === 'system' || theme === 'light' || theme === 'dark' ? { theme } : {}),
    ...(design === 'classic' || design === 'modern' ? { design } : {}),
    ...(typeof followAi === 'boolean' ? { followAi } : {}),
  });
  applyAppearance(getState().ui.design, getState().ui.theme);
}

function watchMcp(platform: Platform): void {
  const mcp = platform.mcp;
  if (!mcp) return;
  void mcp.url().then((url) => patch('mcp', { url }));
  mcp.onStatus((status) => patch('mcp', { running: status.running, clients: status.clients, ...(status.lastCallAt ? { lastCallAt: status.lastCallAt } : {}) }));
}

/** For the desktop MCP host: tool list and execution with source "ai". */
export const mcpBridge = {
  manifest: () => getRegistry().manifest(),
  call: (tool: string, input: unknown) => {
    const command = getRegistry().commandForTool(tool);
    if (!command) return Promise.reject(new Error(`Unknown tool ${tool}`));
    return getRegistry().execute(command, input, 'ai');
  },
  /** An MCP call timed out on the server side: a question it is still waiting on must not be answered later. */
  cancelPending: () => dismissAiQuestion(),
};
