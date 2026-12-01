import { beforeEach, describe, expect, it, vi } from 'vitest';
import { buildOrificeChartData, orificeChartSeriesKey } from '@/lib/orificeMeasurementCharts';
import {
  createOrificeRunId,
  loadOrificeMeasurementSessions,
  ORIFICE_MEASUREMENT_STORAGE_KEY,
  saveOrificeMeasurementSession,
  deleteOrificeMeasurementSession,
} from '@/lib/orificeMeasurementStorage';
import { buildOrificeMeasurementSession } from '@/lib/orificeMeasurementExport';
import { createEmptyReadings, enrichOrificeReading } from '@/lib/orificeMeasurement';

describe('orificeMeasurementStorage', () => {
  beforeEach(() => {
    localStorage.clear();
  });

  it('saves and loads sessions by id', () => {
    const session = buildOrificeMeasurementSession({
      label: 'Run A',
      startedAt: '2026-06-30T12:00:00.000Z',
      completedAt: '2026-06-30T12:30:00.000Z',
      motorDurationSec: 5,
      motorTestSpeedPercent: 100,
      flowMeterTubeDiameterMm: 40,
      readings: createEmptyReadings(),
    });

    saveOrificeMeasurementSession(session, 'run-a');
    const loaded = loadOrificeMeasurementSessions();
    expect(loaded).toHaveLength(1);
    expect(loaded[0]?.id).toBe('run-a');
    expect(loaded[0]?.label).toBe('Run A');
  });

  it('updates an existing session with the same id', () => {
    const base = buildOrificeMeasurementSession({
      label: 'First',
      startedAt: '2026-06-30T12:00:00.000Z',
      completedAt: '2026-06-30T12:30:00.000Z',
      motorDurationSec: 5,
      motorTestSpeedPercent: 100,
      flowMeterTubeDiameterMm: 40,
      readings: createEmptyReadings(),
    });
    saveOrificeMeasurementSession(base, 'run-a');
    saveOrificeMeasurementSession({ ...base, label: 'Updated' }, 'run-a');
    expect(loadOrificeMeasurementSessions()).toHaveLength(1);
    expect(loadOrificeMeasurementSessions()[0]?.label).toBe('Updated');
  });

  it('deletes a stored session', () => {
    const session = buildOrificeMeasurementSession({
      label: 'Run A',
      startedAt: '2026-06-30T12:00:00.000Z',
      completedAt: '2026-06-30T12:30:00.000Z',
      motorDurationSec: 5,
      motorTestSpeedPercent: 100,
      flowMeterTubeDiameterMm: 40,
      readings: createEmptyReadings(),
    });
    saveOrificeMeasurementSession(session, 'run-a');
    deleteOrificeMeasurementSession('run-a');
    expect(loadOrificeMeasurementSessions()).toHaveLength(0);
    expect(localStorage.getItem(ORIFICE_MEASUREMENT_STORAGE_KEY)).toBe('[]');
  });

  it('creates a run id fallback when randomUUID is unavailable', () => {
    const uuid = vi.spyOn(crypto, 'randomUUID').mockImplementation(() => {
      throw new Error('unsupported');
    });
    const id = createOrificeRunId();
    expect(id.startsWith('orifice-')).toBe(true);
    uuid.mockRestore();
  });
});

describe('orificeMeasurementCharts', () => {
  it('builds chart points keyed by session and metric', () => {
    const session = {
      ...buildOrificeMeasurementSession({
        label: 'Run A',
        startedAt: '2026-06-30T12:00:00.000Z',
        completedAt: '2026-06-30T12:30:00.000Z',
        motorDurationSec: 5,
        motorTestSpeedPercent: 100,
        flowMeterTubeDiameterMm: 40,
        readings: createEmptyReadings().map((row, index) =>
          index === 0
            ? enrichOrificeReading({
                ...row,
                negativePressureKpa: 6.1,
                airflowMs: 0.194,
              })
            : row,
        ),
      }),
      id: 'run-a',
      savedAt: '2026-06-30T12:30:00.000Z',
    };

    const data = buildOrificeChartData([session], 'airwattsW');
    expect(data).toHaveLength(8);
    expect(data[0]?.orifice).toBe(34);
    expect(data[0]?.[orificeChartSeriesKey('run-a', 'airwattsW')]).toBeCloseTo(1.49, 1);
    expect(data[1]?.[orificeChartSeriesKey('run-a', 'airwattsW')]).toBeNull();
  });
});
