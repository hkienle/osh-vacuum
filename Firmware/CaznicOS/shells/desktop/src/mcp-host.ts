/**
 * The webview half of the MCP bridge (PLAN §8.3). The Rust server owns the HTTP side; this file announces the App
 * API's tools to it and answers its "mcp:call" events with `api.execute(…, 'ai')`, so an AI goes through the same
 * commands, checks and activity feed as a click.
 */
import { listen } from '@tauri-apps/api/event';
import { mcpBridge, type McpClientSetup, type McpHost, type McpStatus } from '@caznic/app';
import { call } from './ipc';

interface CallEvent {
  callId: number;
  name: string;
  args: unknown;
}

interface StatusReply extends McpStatus {
  url?: string;
  error?: string;
}

interface ToolError {
  code: string;
  message: string;
  hint?: string;
}

export function mcpHost(): McpHost {
  const status = () => call<StatusReply>('mcp_status');
  return {
    url: async () => (await status()).url ?? '',
    clients: () => call<McpClientSetup[]>('mcp_clients'),
    install: (clientId) => call<{ ok: boolean; message: string }>('mcp_install', { client: clientId }),
    onStatus(cb) {
      void status().then(cb, () => undefined);
      void listen<McpStatus>('mcp:status', (event) => cb(event.payload));
    },
  };
}

/** Starts answering MCP calls. Call after `mountApp`, which creates the App API. */
export async function serveMcp(): Promise<void> {
  await listen<CallEvent>('mcp:call', (event) => void answer(event.payload));
  // A call the server gave up on (timeout) must not run or finish later: drop it from the queue, or withdraw the
  // question it waits on. Only that call; the others go on.
  await listen<{ callId: number }>('mcp:cancel', (event) => mcpBridge.cancel(event.payload.callId));
  await call('mcp_set_manifest', { tools: mcpBridge.manifest() });
}

async function answer({ callId, name, args }: CallEvent): Promise<void> {
  try {
    const result = await mcpBridge.call(name, args, callId);
    await call('mcp_result', { callId, ok: true, result: result ?? null });
  } catch (error) {
    await call('mcp_result', { callId, ok: false, error: toToolError(error) });
  }
}

/** The app's AppError carries code, message and hint; anything else becomes an "internal" error. */
export function toToolError(error: unknown): ToolError {
  if (error instanceof Error && 'code' in error && typeof error.code === 'string') {
    const hint = 'hint' in error && typeof error.hint === 'string' ? error.hint : undefined;
    return { code: error.code, message: error.message, ...(hint ? { hint } : {}) };
  }
  return { code: 'internal', message: error instanceof Error ? error.message : String(error) };
}
