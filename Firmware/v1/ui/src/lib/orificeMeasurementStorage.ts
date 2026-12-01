import type { OrificeMeasurementSession } from '@/lib/orificeMeasurement';

export const ORIFICE_MEASUREMENT_STORAGE_KEY = 'oshvac_orifice_measurements';
export const MAX_STORED_ORIFICE_SESSIONS = 30;

export interface StoredOrificeMeasurementSession extends OrificeMeasurementSession {
  id: string;
  savedAt: string;
}

function readRaw(): StoredOrificeMeasurementSession[] {
  if (typeof window === 'undefined') {
    return [];
  }
  try {
    const raw = localStorage.getItem(ORIFICE_MEASUREMENT_STORAGE_KEY);
    if (!raw) {
      return [];
    }
    const parsed = JSON.parse(raw) as unknown;
    if (!Array.isArray(parsed)) {
      return [];
    }
    return parsed.filter(isStoredSession);
  } catch {
    return [];
  }
}

function isStoredSession(value: unknown): value is StoredOrificeMeasurementSession {
  if (!value || typeof value !== 'object') {
    return false;
  }
  const session = value as StoredOrificeMeasurementSession;
  return (
    typeof session.id === 'string' &&
    session.type === 'orifice_measurement' &&
    Array.isArray(session.readings)
  );
}

function write(sessions: StoredOrificeMeasurementSession[]): void {
  localStorage.setItem(ORIFICE_MEASUREMENT_STORAGE_KEY, JSON.stringify(sessions));
}

export function loadOrificeMeasurementSessions(): StoredOrificeMeasurementSession[] {
  return readRaw();
}

export function saveOrificeMeasurementSession(
  session: OrificeMeasurementSession,
  id: string,
): StoredOrificeMeasurementSession {
  const stored: StoredOrificeMeasurementSession = {
    ...session,
    id,
    savedAt: new Date().toISOString(),
  };
  const next = [stored, ...readRaw().filter((entry) => entry.id !== id)].slice(
    0,
    MAX_STORED_ORIFICE_SESSIONS,
  );
  write(next);
  return stored;
}

export function deleteOrificeMeasurementSession(id: string): void {
  write(readRaw().filter((entry) => entry.id !== id));
}

export function clearOrificeMeasurementSessions(): void {
  localStorage.removeItem(ORIFICE_MEASUREMENT_STORAGE_KEY);
}

export function createOrificeRunId(): string {
  try {
    if (typeof crypto !== 'undefined' && typeof crypto.randomUUID === 'function') {
      return crypto.randomUUID();
    }
  } catch {
    // fall through to timestamp-based id
  }
  return `orifice-${Date.now()}-${Math.random().toString(36).slice(2, 9)}`;
}
