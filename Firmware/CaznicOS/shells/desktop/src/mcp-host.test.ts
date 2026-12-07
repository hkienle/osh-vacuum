import { beforeEach, describe, expect, it, vi } from 'vitest';
import { coreModule, eventModule, tauri } from './test/tauri-fakes';

const bridge = vi.hoisted(() => ({
  manifest: vi.fn(() => [{ name: 'device_status', title: 'Device status', description: '', inputSchema: {}, annotations: {} }]),
  call: vi.fn(async (_tool: string, _input: unknown, _callId?: number): Promise<unknown> => ({ motor: 'off' })),
  cancel: vi.fn((_callId: number) => undefined),
}));

vi.mock('@tauri-apps/api/core', () => coreModule());
vi.mock('@tauri-apps/api/event', () => eventModule());
vi.mock('@caznic/app', () => ({ mcpBridge: bridge }));
const { mcpHost, serveMcp, toToolError } = await import('./mcp-host');

/** Lets the async answer reach `mcp_result`. */
const settle = () => new Promise((resolve) => setTimeout(resolve, 0));

beforeEach(() => {
  tauri.reset();
  tauri.handlers.set('mcp_set_manifest', () => undefined);
  tauri.handlers.set('mcp_result', () => undefined);
});

describe('MCP host', () => {
  it('announces the App API tools to the server', async () => {
    await serveMcp();
    expect(tauri.argsOf('mcp_set_manifest')).toEqual({ tools: bridge.manifest() });
  });

  it('runs a call through the App API and returns the result', async () => {
    await serveMcp();
    tauri.emit('mcp:call', { callId: 7, name: 'device_status', args: {} });
    await settle();
    expect(bridge.call).toHaveBeenCalledWith('device_status', {}, 7);
    expect(tauri.argsOf('mcp_result')).toEqual({ callId: 7, ok: true, result: { motor: 'off' } });
  });

  it('cancels only the call the server gave up on', async () => {
    await serveMcp();
    tauri.emit('mcp:cancel', { callId: 12 });
    expect(bridge.cancel).toHaveBeenCalledExactlyOnceWith(12);
  });

  it('returns failures with code, message and hint', async () => {
    const failure = Object.assign(new Error('The device is not connected'), { code: 'disconnected', hint: 'Connect first.' });
    bridge.call.mockRejectedValueOnce(failure);
    await serveMcp();
    tauri.emit('mcp:call', { callId: 8, name: 'live_read', args: {} });
    await settle();
    expect(tauri.argsOf('mcp_result')).toEqual({
      callId: 8,
      ok: false,
      error: { code: 'disconnected', message: 'The device is not connected', hint: 'Connect first.' },
    });
  });

  it('sends null for a command without a result', async () => {
    bridge.call.mockResolvedValueOnce(undefined);
    await serveMcp();
    tauri.emit('mcp:call', { callId: 9, name: 'ui_navigate', args: { tab: 'dashboard' } });
    await settle();
    expect(tauri.argsOf('mcp_result')).toMatchObject({ ok: true, result: null });
  });

  it('reports the address and status changes', async () => {
    tauri.handlers.set('mcp_status', () => ({ running: true, clients: 0, url: 'http://127.0.0.1:47821/mcp' }));
    const host = mcpHost();
    expect(await host.url()).toBe('http://127.0.0.1:47821/mcp');
    const seen: unknown[] = [];
    host.onStatus((status) => seen.push(status));
    await settle();
    tauri.emit('mcp:status', { running: true, clients: 1, lastCallAt: 5 });
    expect(seen).toEqual([expect.objectContaining({ running: true, clients: 0 }), { running: true, clients: 1, lastCallAt: 5 }]);
  });

  it('turns unknown failures into internal errors', () => {
    expect(toToolError('boom')).toEqual({ code: 'internal', message: 'boom' });
  });
});
