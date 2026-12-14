import { act, cleanup, fireEvent, render, screen } from '@testing-library/react';
import { afterEach, describe, expect, it, vi } from 'vitest';
import { McpPanel } from './McpPanel';
import { PlatformProvider } from '../platform-context';
import { TooltipProvider } from '../components';
import type { McpClientSetup, McpHost, Platform } from '../../platform';

function host(rows: McpClientSetup[][]) {
  let call = 0;
  const mcp: McpHost = {
    url: vi.fn(async () => 'http://127.0.0.1:47821/mcp'),
    clients: vi.fn(async () => rows[Math.min(call++, rows.length - 1)]!),
    install: vi.fn(async () => ({ ok: true, message: 'Added to Claude Code.' })),
    onStatus: vi.fn(),
  };
  return mcp;
}

async function show(mcp: McpHost) {
  render(
    <PlatformProvider platform={{ kind: 'desktop', mcp } as unknown as Platform}>
      <TooltipProvider>
        <McpPanel />
      </TooltipProvider>
    </PlatformProvider>,
  );
  await act(async () => undefined);
}

const claudeCode = (state?: McpClientSetup['state']): McpClientSetup => ({
  id: 'claude-code',
  name: 'Claude Code',
  snippet: 'claude mcp add --scope user caznicos -- /x/caznicos mcp-stdio',
  install: 'cli',
  ...(state ? { state } : {}),
});

describe('AI access panel', () => {
  afterEach(cleanup);

  it('says what each client has and names the button after it', async () => {
    await show(
      host([
        [
          claudeCode('connected'),
          { id: 'cursor', name: 'Cursor', snippet: '{}', install: 'link', state: 'outdated' },
          { id: 'codex', name: 'Codex', snippet: 'codex mcp add', install: 'cli', state: 'foreign' },
          { id: 'goose', name: 'Goose', snippet: 'extensions:' },
        ],
      ]),
    );
    expect(screen.getByText('Connected')).toBeTruthy();
    expect(screen.getByText('Needs update')).toBeTruthy();
    expect(screen.getByText('Name in use')).toBeTruthy();
    expect(screen.getByRole('button', { name: 'Reconnect' })).toBeTruthy();
    expect(screen.getByRole('button', { name: 'Update' })).toBeTruthy();
    expect(screen.getAllByRole('button', { name: 'Connect' })).toHaveLength(1);
    // Every client has its setup to copy; Goose has no official route, so that is its only action, under "Add by hand".
    expect(screen.getAllByRole('button', { name: 'Copy setup' })).toHaveLength(4);
    expect(screen.getByText('Add by hand')).toBeTruthy();
    expect(screen.getByRole('button', { name: 'Copy address' })).toBeTruthy();
  });

  it('connects, then reads the list again; and again when the window comes back', async () => {
    const mcp = host([[claudeCode()], [claudeCode('connected')], [claudeCode('connected')]]);
    await show(mcp);
    await act(async () => {
      fireEvent.click(screen.getByRole('button', { name: 'Connect' }));
    });
    expect(mcp.install).toHaveBeenCalledWith('claude-code');
    expect(screen.getByText('Connected')).toBeTruthy();
    expect(mcp.clients).toHaveBeenCalledTimes(2);
    await act(async () => {
      window.dispatchEvent(new Event('focus'));
    });
    expect(mcp.clients).toHaveBeenCalledTimes(3);
  });
});
