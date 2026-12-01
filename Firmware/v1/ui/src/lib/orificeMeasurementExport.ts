import type { OrificeMeasurementSession, OrificeReading } from '@/lib/orificeMeasurement';
import {
  AIRWATTS_DIVISOR,
  enrichOrificeReading,
  formatMeasurementValue,
  KPA_TO_INH2O,
  LMIN_TO_CFM,
  ORIFICE_FLOW_CONSTANT,
} from '@/lib/orificeMeasurement';
import { downloadTextFile } from '@/lib/motorRampTestExport';

/** Metadata rows before the column header (Excel rows 1–8). */
export const ORIFICE_CSV_METADATA_ROW_COUNT = 8;
/** Excel row of the column header. */
export const ORIFICE_CSV_HEADER_ROW = ORIFICE_CSV_METADATA_ROW_COUNT + 2;
/** Excel row of the first data row (after blank line + header). */
export const ORIFICE_CSV_DATA_START_ROW = ORIFICE_CSV_HEADER_ROW + 1;
/** Flow meter tube diameter stored in column B of row 6. */
export const ORIFICE_CSV_FLOW_METER_DIAMETER_CELL = 'B$6';

function orificeTestFilename(ext: string): string {
  const now = new Date();
  const pad = (n: number) => String(n).padStart(2, '0');
  return `orifice-measurement-${now.getFullYear()}-${pad(now.getMonth() + 1)}-${pad(now.getDate())}-${pad(now.getHours())}${pad(now.getMinutes())}${pad(now.getSeconds())}.${ext}`;
}

/** Wrap an Excel formula for CSV (quote field, escape inner quotes). */
export function escapeCsvFormula(formula: string): string {
  return `"${formula.replace(/"/g, '""')}"`;
}

export function buildMeasFlowFormula(excelRow: number): string {
  return escapeCsvFormula(
    `=IF(C${excelRow}="","",C${excelRow}*PI()*((${ORIFICE_CSV_FLOW_METER_DIAMETER_CELL}/1000)/2)^2*60000)`,
  );
}

export function buildCalcFlowFormula(excelRow: number): string {
  return escapeCsvFormula(
    `=IF(B${excelRow}="","",IF(A${excelRow}=0,0,ABS(B${excelRow})*PI()*((A${excelRow}/1000)/2)^2*${ORIFICE_FLOW_CONSTANT}))`,
  );
}

export function buildAirwattsFormula(excelRow: number): string {
  return escapeCsvFormula(
    `=IF(OR(B${excelRow}="",D${excelRow}=""),"",IF(A${excelRow}=0,0,(D${excelRow}/${LMIN_TO_CFM})*(ABS(B${excelRow})*1000/${KPA_TO_INH2O})/${AIRWATTS_DIVISOR}))`,
  );
}

export function buildOrificeMeasurementCsv(session: OrificeMeasurementSession): string {
  const lines = [
    `Test run,${session.label}`,
    `Started,${session.startedAt}`,
    `Completed,${session.completedAt}`,
    `Motor run (s),${session.motorDurationSec}`,
    `Motor test speed (%),${session.motorTestSpeedPercent}`,
    `Flow meter tube diameter (mm),${session.flowMeterTubeDiameterMm}`,
    `Measured airflow unit,${session.measuredAirflowUnit}`,
    `Airwatts formula,ASTM from measured flow + static pressure; calc flow from Excel orifice constant`,
    '',
    'Orifice (mm),Negative pressure (kPa),Airflow velocity (m/s),Measured airflow (l/min),Calculated airflow (l/min),Voltage (V),RPM,Temperature (C),Motor speed (%),Airwatts (W)',
  ];

  session.readings.forEach((row, index) => {
    const excelRow = ORIFICE_CSV_DATA_START_ROW + index;
    lines.push(
      [
        row.orificeMm,
        row.negativePressureKpa ?? '',
        row.airflowMs ?? '',
        buildMeasFlowFormula(excelRow),
        buildCalcFlowFormula(excelRow),
        row.voltageV ?? '',
        row.rpm ?? '',
        row.temperatureC ?? '',
        row.motorSpeedPercent ?? '',
        buildAirwattsFormula(excelRow),
      ].join(','),
    );
  });

  return lines.join('\n');
}

export function buildOrificeMeasurementSession(
  params: Omit<
    OrificeMeasurementSession,
    'version' | 'type' | 'measuredAirflowUnit' | 'airwattsFormula' | 'readings'
  > & {
    readings: OrificeReading[];
  },
): OrificeMeasurementSession {
  return {
    version: 2,
    type: 'orifice_measurement',
    measuredAirflowUnit: 'm/s',
    airwattsFormula: 'excel_orifice_flow_and_astm_airwatts',
    ...params,
    readings: params.readings.map(
      ({ airwattsW: _airwatts, airflowLMin: _flow, calculatedAirflowLMin: _calc, ...reading }) =>
        enrichOrificeReading(reading),
    ),
  };
}

export function downloadOrificeMeasurementCsv(session: OrificeMeasurementSession): void {
  downloadTextFile(buildOrificeMeasurementCsv(session), orificeTestFilename('csv'), 'text/csv;charset=utf-8');
}

export function downloadOrificeMeasurementJson(session: OrificeMeasurementSession): void {
  downloadTextFile(
    JSON.stringify(session, null, 2),
    orificeTestFilename('json'),
    'application/json;charset=utf-8',
  );
}

export function formatOrificeSummaryTable(session: OrificeMeasurementSession): string[][] {
  return session.readings.map((row) => [
    String(row.orificeMm),
    formatMeasurementValue(row.negativePressureKpa),
    formatMeasurementValue(row.airflowMs),
    formatMeasurementValue(row.airflowLMin),
    formatMeasurementValue(row.calculatedAirflowLMin),
    formatMeasurementValue(row.voltageV),
    row.rpm === null ? '—' : String(row.rpm),
    formatMeasurementValue(row.temperatureC),
    row.motorSpeedPercent === null ? '—' : String(row.motorSpeedPercent),
    formatMeasurementValue(row.airwattsW),
  ]);
}
