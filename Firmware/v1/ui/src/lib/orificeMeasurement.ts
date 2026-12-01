/** Orifice plate sizes (mm) — largest to smallest, matching the lab protocol. */
export const ORIFICE_SIZES_MM = [34, 30, 25, 20, 15, 10, 5, 0] as const;

export type OrificeSizeMm = (typeof ORIFICE_SIZES_MM)[number];

export interface OrificeDeviceSnapshot {
  voltageV: number | null;
  rpm: number | null;
  temperatureC: number | null;
  motorSpeedPercent: number | null;
  capturedAt: string | null;
}

export interface OrificeReading {
  orificeMm: OrificeSizeMm;
  /** Static suction (Unterdruck statisch), kPa — measured with flow at the same time. */
  negativePressureKpa: number | null;
  /** Flow meter reading, m/s. */
  airflowMs: number | null;
  /** Volumetric flow from meter: v × π × (40/2000)² × 60000 l/min. */
  airflowLMin: number | null;
  /** Excel reference: |kPa| × π × (d/2000)² × 2118.88 l/min. */
  calculatedAirflowLMin: number | null;
  voltageV: number | null;
  rpm: number | null;
  temperatureC: number | null;
  motorSpeedPercent: number | null;
  deviceCapturedAt: string | null;
  /** ASTM airwatts from measured flow + static pressure. */
  airwattsW: number | null;
}

export interface OrificeMeasurementSession {
  version: 2;
  type: 'orifice_measurement';
  label: string;
  startedAt: string;
  completedAt: string;
  motorDurationSec: number;
  motorTestSpeedPercent: number;
  /** Inner diameter of the airflow measurement device (mm). */
  flowMeterTubeDiameterMm: number;
  measuredAirflowUnit: 'm/s';
  airwattsFormula: 'excel_orifice_flow_and_astm_airwatts';
  readings: OrificeReading[];
}

/** Excel lab sheet constants (German: Unterdruck statisch). */
export const ORIFICE_FLOW_CONSTANT = 2118.88;
export const KPA_TO_INH2O = 249.0889;
export const AIRWATTS_DIVISOR = 8.5;
export const LMIN_TO_CFM = 28.316846592;

/** Inner diameter of the lab flow meter tube (mm). */
export const FLOW_METER_TUBE_DIAMETER_MM = 40;

export const ORIFICE_AIRWATTS_FORMULA_NOTE =
  `Meas. flow (l/min) = v × π × (${FLOW_METER_TUBE_DIAMETER_MM}/2000)² × 60000 · Calc. flow = |kPa| × π × (orifice/2000)² × 2118.88 · Airwatts = ((meas. flow ÷ 28.3168) × (|kPa|×1000÷249.0889)) ÷ 8.5`;

export function createEmptyReadings(): OrificeReading[] {
  return ORIFICE_SIZES_MM.map((orificeMm) => enrichOrificeReading({
    orificeMm,
    negativePressureKpa: null,
    airflowMs: null,
    voltageV: null,
    rpm: null,
    temperatureC: null,
    motorSpeedPercent: null,
    deviceCapturedAt: null,
  }));
}

/**
 * Excel calculated orifice airflow (l/min):
 * |kPa| × π × (d/2000)² × 2118.88
 */
export function calculateOrificeAirflowLMin(
  orificeMm: number,
  negativePressureKpa: number | null,
): number | null {
  if (negativePressureKpa === null) {
    return null;
  }
  if (orificeMm <= 0) {
    return 0;
  }
  const pressureKpa = Math.abs(negativePressureKpa);
  const radiusM = orificeMm / 2000;
  const airflow = pressureKpa * Math.PI * radiusM * radiusM * ORIFICE_FLOW_CONSTANT;
  return Math.round(airflow * 100) / 100;
}

/** Convert flow-meter velocity (m/s) to l/min using the 40 mm measurement tube. */
export function airflowMsToLMin(
  velocityMs: number,
  tubeDiameterMm: number = FLOW_METER_TUBE_DIAMETER_MM,
): number {
  const radiusM = tubeDiameterMm / 2000;
  const lMin = velocityMs * Math.PI * radiusM * radiusM * 60_000;
  return Math.round(lMin * 100) / 100;
}

export function kpaToInchesH2O(negativePressureKpa: number): number {
  return (Math.abs(negativePressureKpa) * 1000) / KPA_TO_INH2O;
}

/**
 * ASTM airwatts: (inH₂O × CFM) / 8.5 — uses measured volumetric flow + static pressure.
 */
export function calculateAirwatts(
  orificeMm: number,
  negativePressureKpa: number | null,
  measuredAirflowLMin: number | null,
): number | null {
  if (negativePressureKpa === null || measuredAirflowLMin === null) {
    return null;
  }
  if (orificeMm <= 0) {
    return 0;
  }
  const inH2O = kpaToInchesH2O(negativePressureKpa);
  const cfm = measuredAirflowLMin / LMIN_TO_CFM;
  const airwatts = (inH2O * cfm) / AIRWATTS_DIVISOR;
  return Math.round(airwatts * 100) / 100;
}

export function enrichOrificeReading(
  reading: Omit<OrificeReading, 'airwattsW' | 'airflowLMin' | 'calculatedAirflowLMin'>,
): OrificeReading {
  const airflowLMin =
    reading.airflowMs !== null ? airflowMsToLMin(reading.airflowMs) : null;
  const calculatedAirflowLMin = calculateOrificeAirflowLMin(
    reading.orificeMm,
    reading.negativePressureKpa,
  );
  return {
    ...reading,
    airflowLMin,
    calculatedAirflowLMin,
    airwattsW: calculateAirwatts(
      reading.orificeMm,
      reading.negativePressureKpa,
      airflowLMin,
    ),
  };
}

export interface OrificeTelemetrySample {
  voltageV: number | null;
  rpm: number | null;
  temperatureC: number | null;
  motorSpeedPercent: number | null;
  at: number;
}

export function snapshotFromDeviceMessage(message: {
  voltage?: number;
  battery?: number;
  rpm?: number;
  speed?: number;
  temperature?: number;
  temp?: number;
} | null): OrificeTelemetrySample | null {
  if (!message) {
    return null;
  }
  const voltage = message.voltage ?? message.battery;
  const rpm = message.rpm;
  const speed = message.speed;
  const temperature = message.temperature ?? message.temp;
  if (
    typeof voltage !== 'number' &&
    typeof rpm !== 'number' &&
    typeof speed !== 'number' &&
    typeof temperature !== 'number'
  ) {
    return null;
  }
  return {
    voltageV: typeof voltage === 'number' ? Math.round(voltage * 100) / 100 : null,
    rpm: typeof rpm === 'number' ? Math.round(rpm) : null,
    temperatureC: typeof temperature === 'number' ? Math.round(temperature * 10) / 10 : null,
    motorSpeedPercent:
      typeof speed === 'number' ? Math.max(0, Math.min(100, Math.round(speed))) : null,
    at: Date.now(),
  };
}

export function averageTelemetrySamples(samples: OrificeTelemetrySample[]): OrificeDeviceSnapshot {
  const average = (values: number[]): number | null => {
    if (values.length === 0) {
      return null;
    }
    return Math.round((values.reduce((sum, value) => sum + value, 0) / values.length) * 100) / 100;
  };

  const voltages = samples.map((sample) => sample.voltageV).filter((value): value is number => value !== null);
  const rpms = samples.map((sample) => sample.rpm).filter((value): value is number => value !== null);
  const temperatures = samples
    .map((sample) => sample.temperatureC)
    .filter((value): value is number => value !== null);
  const speeds = samples
    .map((sample) => sample.motorSpeedPercent)
    .filter((value): value is number => value !== null);

  return {
    voltageV: average(voltages),
    rpm: rpms.length > 0 ? Math.round(rpms.reduce((sum, value) => sum + value, 0) / rpms.length) : null,
    temperatureC: average(temperatures),
    motorSpeedPercent:
      speeds.length > 0 ? Math.round(speeds.reduce((sum, value) => sum + value, 0) / speeds.length) : null,
    capturedAt: samples.length > 0 ? new Date().toISOString() : null,
  };
}

/** Accepts European comma or dot decimal separators. */
export function parseMeasurementInput(value: string): number | null {
  const trimmed = value.trim().replace(',', '.');
  if (trimmed === '') {
    return null;
  }
  const n = Number(trimmed);
  if (!Number.isFinite(n)) {
    return null;
  }
  return Math.round(n * 100) / 100;
}

export function formatMeasurementValue(value: number | null): string {
  if (value === null) {
    return '—';
  }
  return value.toLocaleString(undefined, { maximumFractionDigits: 2 });
}
