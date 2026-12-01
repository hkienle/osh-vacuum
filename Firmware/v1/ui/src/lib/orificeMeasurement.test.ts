import { describe, expect, it } from 'vitest';
import {
  airflowMsToLMin,
  averageTelemetrySamples,
  calculateAirwatts,
  calculateOrificeAirflowLMin,
  createEmptyReadings,
  enrichOrificeReading,
  FLOW_METER_TUBE_DIAMETER_MM,
  parseMeasurementInput,
} from '@/lib/orificeMeasurement';
import { buildOrificeMeasurementCsv, buildOrificeMeasurementSession } from '@/lib/orificeMeasurementExport';
import {
  AIRWATTS_DIVISOR,
  KPA_TO_INH2O,
  LMIN_TO_CFM,
  ORIFICE_FLOW_CONSTANT,
} from '@/lib/orificeMeasurement';

describe('orificeMeasurement', () => {
  it('parses comma decimals', () => {
    expect(parseMeasurementInput('14,6')).toBe(14.6);
    expect(parseMeasurementInput('122.4')).toBe(122.4);
    expect(parseMeasurementInput('')).toBeNull();
  });

  it('creates one row per orifice size', () => {
    expect(createEmptyReadings().map((row) => row.orificeMm)).toEqual([34, 30, 25, 20, 15, 10, 5, 0]);
  });

  it('converts m/s to l/min through the 40 mm flow meter tube', () => {
    expect(FLOW_METER_TUBE_DIAMETER_MM).toBe(40);
    const lMin = airflowMsToLMin(0.194);
    expect(lMin).toBeCloseTo(14.6, 0);
  });

  it('matches the Excel lab sheet for 34 mm / 6.1 kPa / measured flow', () => {
    expect(calculateOrificeAirflowLMin(34, 6.1)).toBeCloseTo(11.74, 1);
    expect(calculateAirwatts(34, 6.1, 14.6)).toBeCloseTo(1.48, 1);
    expect(calculateAirwatts(0, 0.2, 0)).toBe(0);
    expect(calculateAirwatts(34, 6.1, null)).toBeNull();
  });

  it('averages telemetry samples from the motor test', () => {
    const snapshot = averageTelemetrySamples([
      { voltageV: 20, rpm: 1000, temperatureC: 25, motorSpeedPercent: 98, at: 1 },
      { voltageV: 22, rpm: 1200, temperatureC: 27, motorSpeedPercent: 100, at: 2 },
    ]);
    expect(snapshot.voltageV).toBe(21);
    expect(snapshot.rpm).toBe(1100);
    expect(snapshot.temperatureC).toBe(26);
    expect(snapshot.motorSpeedPercent).toBe(99);
    expect(snapshot.capturedAt).not.toBeNull();
  });
});

describe('orificeMeasurementExport', () => {
  it('builds CSV with Excel formulas for derived flow and airwatts', () => {
    const session = buildOrificeMeasurementSession({
      label: 'Xiaomi G / Parkside',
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
              voltageV: 20.5,
              rpm: 18500,
              temperatureC: 24.3,
              motorSpeedPercent: 100,
              deviceCapturedAt: '2026-06-30T12:05:00.000Z',
            })
          : row,
      ),
    });

    const csv = buildOrificeMeasurementCsv(session);
    expect(csv).toContain('Flow meter tube diameter (mm),40');
    expect(csv).toContain('Airflow velocity (m/s),Measured airflow (l/min),Calculated airflow (l/min)');
    expect(csv).toContain('34,6.1,0.194,');

    const dataLine = csv.split('\n').find((line) => line.startsWith('34,'))!;
    expect(dataLine).toContain('=IF(C11=');
    expect(dataLine).toContain('B$6');
    expect(dataLine).toContain(String(ORIFICE_FLOW_CONSTANT));
    expect(dataLine).toContain(String(LMIN_TO_CFM));
    expect(dataLine).toContain(String(KPA_TO_INH2O));
    expect(dataLine).toContain(String(AIRWATTS_DIVISOR));
    expect(dataLine).toContain('=IF(OR(B11=');
    expect(dataLine).not.toMatch(/,1\.49[,\\n]/);

    expect(session.readings[0]!.airflowLMin).toBeCloseTo(14.6, 0);
    expect(session.readings[0]!.calculatedAirflowLMin).toBeCloseTo(11.74, 1);
    expect(session.readings[0]!.airwattsW).toBeCloseTo(1.49, 1);
  });
});
