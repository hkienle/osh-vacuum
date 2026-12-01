import { useCallback, useMemo, useState } from 'react';
import type { OrificeMeasurementSession } from '@/lib/orificeMeasurement';
import {
  deleteOrificeMeasurementSession,
  loadOrificeMeasurementSessions,
  saveOrificeMeasurementSession,
  type StoredOrificeMeasurementSession,
} from '@/lib/orificeMeasurementStorage';

export function useOrificeMeasurementHistory() {
  const [sessions, setSessions] = useState<StoredOrificeMeasurementSession[]>(() =>
    loadOrificeMeasurementSessions(),
  );
  const [selectedIds, setSelectedIds] = useState<Set<string>>(() => new Set());

  const refresh = useCallback(() => {
    setSessions(loadOrificeMeasurementSessions());
  }, []);

  const saveSession = useCallback(
    (session: OrificeMeasurementSession, id: string) => {
      const stored = saveOrificeMeasurementSession(session, id);
      setSessions(loadOrificeMeasurementSessions());
      setSelectedIds((prev) => {
        const next = new Set(prev);
        next.add(stored.id);
        return next;
      });
      return stored;
    },
    [],
  );

  const removeSession = useCallback((id: string) => {
    deleteOrificeMeasurementSession(id);
    setSessions(loadOrificeMeasurementSessions());
    setSelectedIds((prev) => {
      const next = new Set(prev);
      next.delete(id);
      return next;
    });
  }, []);

  const toggleSelected = useCallback((id: string) => {
    setSelectedIds((prev) => {
      const next = new Set(prev);
      if (next.has(id)) {
        next.delete(id);
      } else {
        next.add(id);
      }
      return next;
    });
  }, []);

  const selectAll = useCallback(() => {
    setSelectedIds(new Set(sessions.map((session) => session.id)));
  }, [sessions]);

  const clearSelection = useCallback(() => {
    setSelectedIds(new Set());
  }, []);

  const selectedSessions = useMemo(
    () => sessions.filter((session) => selectedIds.has(session.id)),
    [sessions, selectedIds],
  );

  return {
    sessions,
    selectedIds,
    selectedSessions,
    refresh,
    saveSession,
    removeSession,
    toggleSelected,
    selectAll,
    clearSelection,
  };
}
