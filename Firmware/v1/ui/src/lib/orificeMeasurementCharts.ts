import { ORIFICE_SIZES_MM } from '@/lib/orificeMeasurement';
import type { StoredOrificeMeasurementSession } from '@/lib/orificeMeasurementStorage';

export const ORIFICE_CHART_COLORS = [
  'var(--chart-1)',
  'var(--chart-2)',
  'var(--chart-3)',
  'var(--chart-4)',
  'var(--chart-5)',
  '#6366f1',
  '#34d399',
  '#f59e0b',
] as const;

export type OrificeChartMetric =
  | 'airwattsW'
  | 'airflowLMin'
  | 'negativePressureKpa'
  | 'voltageV';

export interface OrificeChartMetricConfig {
  key: OrificeChartMetric;
  title: string;
  unit: string;
  decimals: number;
}

export const ORIFICE_CHART_METRICS: OrificeChartMetricConfig[] = [
  { key: 'airwattsW', title: 'Airwatts', unit: 'W', decimals: 2 },
  { key: 'airflowLMin', title: 'Measured flow', unit: 'l/min', decimals: 1 },
  { key: 'negativePressureKpa', title: 'Static suction', unit: 'kPa', decimals: 2 },
  { key: 'voltageV', title: 'Voltage', unit: 'V', decimals: 2 },
];

export type OrificeChartPoint = {
  orifice: number;
  [seriesKey: string]: number | null;
};

export function orificeChartSeriesKey(sessionId: string, metric: OrificeChartMetric): string {
  return `${sessionId}_${metric}`;
}

export function buildOrificeChartData(
  sessions: StoredOrificeMeasurementSession[],
  metric: OrificeChartMetric,
): OrificeChartPoint[] {
  return ORIFICE_SIZES_MM.map((orificeMm) => {
    const point: OrificeChartPoint = { orifice: orificeMm };
    for (const session of sessions) {
      const reading = session.readings.find((row) => row.orificeMm === orificeMm);
      point[orificeChartSeriesKey(session.id, metric)] = reading?.[metric] ?? null;
    }
    return point;
  });
}

export function formatOrificeChartValue(value: number, decimals: number): string {
  return value.toLocaleString(undefined, {
    minimumFractionDigits: 0,
    maximumFractionDigits: decimals,
  });
}

export function formatOrificeRunLabel(session: StoredOrificeMeasurementSession): string {
  const date = new Date(session.completedAt);
  const dateLabel = Number.isNaN(date.getTime())
    ? session.completedAt
    : date.toLocaleString(undefined, {
        month: 'short',
        day: 'numeric',
        hour: '2-digit',
        minute: '2-digit',
      });
  return session.label ? `${session.label} (${dateLabel})` : dateLabel;
}
