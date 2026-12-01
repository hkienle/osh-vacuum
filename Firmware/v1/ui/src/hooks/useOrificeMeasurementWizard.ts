import { useCallback, useMemo, useRef, useState } from 'react';
import {
  createEmptyReadings,
  enrichOrificeReading,
  ORIFICE_SIZES_MM,
  parseMeasurementInput,
  type OrificeDeviceSnapshot,
  type OrificeMeasurementSession,
  type OrificeReading,
} from '@/lib/orificeMeasurement';
import { buildOrificeMeasurementSession } from '@/lib/orificeMeasurementExport';
import { ORIFICE_MEASUREMENT_MOTOR_DURATION_MS, ORIFICE_MEASUREMENT_MOTOR_SPEED } from '@/services/orificeMeasurementMotorTest';
import { FLOW_METER_TUBE_DIAMETER_MM } from '@/lib/orificeMeasurement';
import { createOrificeRunId } from '@/lib/orificeMeasurementStorage';

export const ORIFICE_WIZARD_INTRO_STEP = 'intro' as const;
export const ORIFICE_WIZARD_SUMMARY_STEP = 'summary' as const;

export type OrificeWizardStep =
  | typeof ORIFICE_WIZARD_INTRO_STEP
  | typeof ORIFICE_WIZARD_SUMMARY_STEP
  | (typeof ORIFICE_SIZES_MM)[number];

export const ORIFICE_WIZARD_STEPS: OrificeWizardStep[] = [
  ORIFICE_WIZARD_INTRO_STEP,
  ...ORIFICE_SIZES_MM,
  ORIFICE_WIZARD_SUMMARY_STEP,
];

export interface OrificeDraftFields {
  negativePressure: string;
  airflowMs: string;
}

function readingToDraft(reading: OrificeReading): OrificeDraftFields {
  return {
    negativePressure:
      reading.negativePressureKpa === null ? '' : String(reading.negativePressureKpa).replace('.', ','),
    airflowMs: reading.airflowMs === null ? '' : String(reading.airflowMs).replace('.', ','),
  };
}

function draftToReading(
  orificeMm: (typeof ORIFICE_SIZES_MM)[number],
  draft: OrificeDraftFields,
  device?: OrificeDeviceSnapshot,
): OrificeReading {
  return enrichOrificeReading({
    orificeMm,
    negativePressureKpa: parseMeasurementInput(draft.negativePressure),
    airflowMs: parseMeasurementInput(draft.airflowMs),
    voltageV: device?.voltageV ?? null,
    rpm: device?.rpm ?? null,
    temperatureC: device?.temperatureC ?? null,
    motorSpeedPercent: device?.motorSpeedPercent ?? null,
    deviceCapturedAt: device?.capturedAt ?? null,
  });
}

export function useOrificeMeasurementWizard() {
  const [stepIndex, setStepIndex] = useState(0);
  const [label, setLabel] = useState('');
  const [readings, setReadings] = useState<OrificeReading[]>(() => createEmptyReadings());
  const [draftByOrifice, setDraftByOrifice] = useState<Record<number, OrificeDraftFields>>(() => {
    const initial: Record<number, OrificeDraftFields> = {};
    for (const size of ORIFICE_SIZES_MM) {
      initial[size] = { negativePressure: '', airflowMs: '' };
    }
    return initial;
  });
  const draftByOrificeRef = useRef(draftByOrifice);
  draftByOrificeRef.current = draftByOrifice;
  const deviceSnapshotByOrificeRef = useRef<Record<number, OrificeDeviceSnapshot>>({});
  const [startedAt] = useState(() => new Date().toISOString());
  const [runId, setRunId] = useState(() => createOrificeRunId());

  const step = ORIFICE_WIZARD_STEPS[stepIndex];
  const isFirst = stepIndex === 0;
  const isLast = stepIndex === ORIFICE_WIZARD_STEPS.length - 1;

  const currentOrifice =
    typeof step === 'number' ? (step as (typeof ORIFICE_SIZES_MM)[number]) : null;

  const currentDraft = currentOrifice !== null ? draftByOrifice[currentOrifice] : null;

  const setCurrentDraft = useCallback(
    (patch: Partial<OrificeDraftFields>) => {
      if (currentOrifice === null) {
        return;
      }
      const next = {
        ...draftByOrificeRef.current,
        [currentOrifice]: { ...draftByOrificeRef.current[currentOrifice], ...patch },
      };
      draftByOrificeRef.current = next;
      setDraftByOrifice(next);
    },
    [currentOrifice],
  );

  const setCurrentDeviceSnapshot = useCallback(
    (snapshot: OrificeDeviceSnapshot) => {
      if (currentOrifice === null) {
        return;
      }
      deviceSnapshotByOrificeRef.current = {
        ...deviceSnapshotByOrificeRef.current,
        [currentOrifice]: snapshot,
      };
      setReadings((prev) =>
        prev.map((row) => {
          if (row.orificeMm !== currentOrifice) {
            return row;
          }
          const draft = draftByOrificeRef.current[currentOrifice];
          if (!draft) {
            return enrichOrificeReading({
              ...row,
              voltageV: snapshot.voltageV,
              rpm: snapshot.rpm,
              temperatureC: snapshot.temperatureC,
              motorSpeedPercent: snapshot.motorSpeedPercent,
              deviceCapturedAt: snapshot.capturedAt,
            });
          }
          return draftToReading(currentOrifice, draft, snapshot);
        }),
      );
    },
    [currentOrifice],
  );

  const persistCurrentOrifice = useCallback(() => {
    if (currentOrifice === null) {
      return;
    }
    const draft = draftByOrificeRef.current[currentOrifice];
    if (!draft) {
      return;
    }
    const device = deviceSnapshotByOrificeRef.current[currentOrifice];
    const nextReading = draftToReading(currentOrifice, draft, device);
    setReadings((prev) => prev.map((row) => (row.orificeMm === currentOrifice ? nextReading : row)));
  }, [currentOrifice]);

  const goNext = useCallback(() => {
    persistCurrentOrifice();
    setStepIndex((index) => Math.min(index + 1, ORIFICE_WIZARD_STEPS.length - 1));
  }, [persistCurrentOrifice]);

  const goBack = useCallback(() => {
    persistCurrentOrifice();
    setStepIndex((index) => Math.max(index - 1, 0));
  }, [persistCurrentOrifice]);

  const goToStep = useCallback(
    (index: number) => {
      persistCurrentOrifice();
      setStepIndex(Math.max(0, Math.min(index, ORIFICE_WIZARD_STEPS.length - 1)));
    },
    [persistCurrentOrifice],
  );

  const resetWizard = useCallback(() => {
    const empty = createEmptyReadings();
    setStepIndex(0);
    setLabel('');
    setRunId(createOrificeRunId());
    setReadings(empty);
    const initial: Record<number, OrificeDraftFields> = {};
    for (const size of ORIFICE_SIZES_MM) {
      initial[size] = readingToDraft(empty.find((row) => row.orificeMm === size)!);
    }
    setDraftByOrifice(initial);
    draftByOrificeRef.current = initial;
    deviceSnapshotByOrificeRef.current = {};
  }, []);

  const session = useMemo((): OrificeMeasurementSession | null => {
    if (step !== ORIFICE_WIZARD_SUMMARY_STEP) {
      return null;
    }
    return buildOrificeMeasurementSession({
      label: label.trim() || 'Unnamed run',
      startedAt,
      completedAt: new Date().toISOString(),
      motorDurationSec: ORIFICE_MEASUREMENT_MOTOR_DURATION_MS / 1000,
      motorTestSpeedPercent: ORIFICE_MEASUREMENT_MOTOR_SPEED,
      flowMeterTubeDiameterMm: FLOW_METER_TUBE_DIAMETER_MM,
      readings,
    });
  }, [label, readings, startedAt, step]);

  const orificeStepNumber =
    typeof step === 'number' ? ORIFICE_SIZES_MM.indexOf(step) + 1 : null;

  return {
    step,
    stepIndex,
    stepCount: ORIFICE_WIZARD_STEPS.length,
    isFirst,
    isLast,
    label,
    setLabel,
    runId,
    currentOrifice,
    orificeStepNumber,
    orificeCount: ORIFICE_SIZES_MM.length,
    currentDraft,
    setCurrentDraft,
    setCurrentDeviceSnapshot,
    readings,
    session,
    goNext,
    goBack,
    goToStep,
    resetWizard,
  };
}
