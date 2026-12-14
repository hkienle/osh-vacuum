/**
 * The app state (PLAN §7.4): one Zustand store with slices. Components subscribe with selectors.
 *
 * Rule: only App API commands (src/api/commands) and the device session write to the store. UI components read it and
 * call commands. This keeps every change visible in the activity feed and reachable over MCP.
 */
import { create } from 'zustand';
import type {
  ConfigDoc,
  ConfigListItem,
  DriverListItem,
  HelloResult,
  I2cScanResult,
  NodeStatus,
  Problem,
  SetValues,
  SysFrame,
  SysGetResult,
} from '../protocol/messages';
import { CatalogIndex, type HardwareProfile } from '../model/catalog';
import { emptyConfig } from '../model/graph';
import type { TransportKind } from '../platform';

export type ConnectionStatus = 'idle' | 'connecting' | 'ready' | 'reconnecting' | 'lost';
export type Tab = 'dashboard' | 'configuration' | 'settings';
export type Mode = 'simple' | 'expert';
export type ThemeChoice = 'light' | 'dark' | 'system';
/**
 * Modern (the default): the caznic connect look, soft dashed cards, pills, Jost, the caznic purple. Classic: hard lines,
 * mono labels, orange. Only a design the person chose is stored (ui.set_design), so a new person gets Modern and a
 * stored choice stays.
 */
export type Design = 'classic' | 'modern';
export type DevicePanelTab = 'configurations' | 'drivers' | 'bus' | 'firmware' | 'log' | 'simulator';
export type ActivitySource = 'you' | 'ai' | 'device' | 'app';

export interface ErrorInfo {
  code: string;
  message: string;
  hint?: string;
}

export interface ActivityEntry {
  seq: number;
  at: number;
  source: ActivitySource;
  command: string;
  /** The command's title, shown instead of its name in Simple mode. */
  title: string;
  /** Activity text with ids (Expert mode). */
  summary: string;
  /** The same in plain words (Simple mode); empty when the title says it all. */
  plain: string;
  ok: boolean;
  /** Not ok, but not failed either: the person said no to the command's question (error code `cancelled`). */
  cancelled?: boolean;
  error?: ErrorInfo;
}

export interface LogEntry {
  at: number;
  level: string;
  msg: string;
}

export interface AppState {
  connection: {
    status: ConnectionStatus;
    kind: TransportKind | null;
    label: string | null;
    /** Current step while connecting ("Handshake", "Catalog", …). */
    step: string | null;
    error: ErrorInfo | null;
  };
  device: {
    hello: HelloResult | null;
    settings: SysGetResult | null;
    sys: SysFrame | null;
    nodeStatus: Record<string, NodeStatus>;
    log: LogEntry[];
    /** Note shown once after the device reverted an unsaved preview. */
    notice: string | null;
    /** The last I2C scan (palette "On the bus", Device panel); `mux` is the multiplexer it looked behind. */
    bus: { found: I2cScanResult['found']; mux: I2cScanResult['mux']; truncated: boolean; at: number } | null;
    /**
     * Set values (proposal §5.2) of configuration `cfg`, keyed "<node>.<param>"; null when the device has none
     * (older firmware) or was never read. Kept after a disconnect: Settings shows them read-only.
     */
    values: { cfg: string | null; values: SetValues } | null;
    /** The hardware profile ("My vacuum"), keyed "<type>.<param>"; null as for `values`. Also in `catalog.index`. */
    hardware: HardwareProfile | null;
  };
  catalog: {
    index: CatalogIndex;
    hash: string | null;
    drivers: DriverListItem[];
  };
  configs: {
    items: ConfigListItem[];
    /** The device had more configurations than fit its answer; `items` misses some. */
    truncated: boolean;
    active: string | null;
    /** The stored active configuration; the working graph has unsaved changes when it differs. */
    stored: ConfigDoc | null;
  };
  graph: {
    /** The working graph: what the editor shows and the device previews. */
    doc: ConfigDoc;
    /** Local validation (instant). */
    problems: Problem[];
    /** The device's answer to the last preview. */
    deviceProblems: Problem[];
    generation: number;
    /** The device is running a preview that differs from its stored active configuration. */
    preview: boolean;
    /** The device runs an older graph than the editor shows: an edit could not be sent (problems, link loss). */
    behind: boolean;
    syncing: boolean;
    selection: string[];
    canUndo: boolean;
    canRedo: boolean;
  };
  ui: {
    tab: Tab;
    mode: Mode;
    theme: ThemeChoice;
    design: Design;
    devicePanel: DevicePanelTab | null;
    followAi: boolean;
    /** Node to centre in the editor once (set by "Show in Configuration" and by MCP). */
    focusNode: string | null;
    /** Modules an AI just changed; the editor flashes them once (`at` tells repeated changes apart). */
    aiChanged: { ids: string[]; at: number } | null;
  };
  mcp: {
    running: boolean;
    clients: number;
    lastCallAt: number | null;
    url: string | null;
  };
  activity: ActivityEntry[];
}

export const initialState = (): AppState => ({
  connection: { status: 'idle', kind: null, label: null, step: null, error: null },
  device: { hello: null, settings: null, sys: null, nodeStatus: {}, log: [], notice: null, bus: null, values: null, hardware: null },
  catalog: { index: CatalogIndex.empty(), hash: null, drivers: [] },
  configs: { items: [], truncated: false, active: null, stored: null },
  graph: {
    doc: emptyConfig('default', 'Default'),
    problems: [],
    deviceProblems: [],
    generation: 0,
    preview: false,
    behind: false,
    syncing: false,
    selection: [],
    canUndo: false,
    canRedo: false,
  },
  ui: {
    tab: 'dashboard',
    mode: 'simple',
    theme: 'system',
    design: 'modern',
    devicePanel: null,
    followAi: true,
    focusNode: null,
    aiChanged: null,
  },
  mcp: { running: false, clients: 0, lastCallAt: null, url: null },
  activity: [],
});

export const useStore = create<AppState>()(() => initialState());

/** Shallow-merges into one slice. For use by commands and the session only. */
export function patch<K extends keyof AppState>(slice: K, values: Partial<AppState[K]>): void {
  useStore.setState((state) => ({ [slice]: { ...(state[slice] as object), ...values } }) as Partial<AppState>);
}

/** Current state, outside React. */
export const getState = useStore.getState;
