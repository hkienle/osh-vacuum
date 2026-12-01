import { useCallback, useEffect, useRef, useState, type ReactNode } from 'react';
import { Gauge, Trash2, Wind } from 'lucide-react';
import { useWebSocketContext } from '@/contexts/WebSocketContext';
import {
  ORIFICE_WIZARD_INTRO_STEP,
  ORIFICE_WIZARD_SUMMARY_STEP,
  useOrificeMeasurementWizard,
} from '@/hooks/useOrificeMeasurementWizard';
import { useOrificeMeasurementHistory } from '@/hooks/useOrificeMeasurementHistory';
import { OrificeMeasurementCharts } from '@/components/OrificeMeasurementCharts';
import {
  airflowMsToLMin,
  calculateAirwatts,
  calculateOrificeAirflowLMin,
  formatMeasurementValue,
  FLOW_METER_TUBE_DIAMETER_MM,
  ORIFICE_AIRWATTS_FORMULA_NOTE,
  snapshotFromDeviceMessage,
  averageTelemetrySamples,
  type OrificeTelemetrySample,
} from '@/lib/orificeMeasurement';
import {
  downloadOrificeMeasurementCsv,
  downloadOrificeMeasurementJson,
} from '@/lib/orificeMeasurementExport';
import { formatOrificeRunLabel } from '@/lib/orificeMeasurementCharts';
import type { StoredOrificeMeasurementSession } from '@/lib/orificeMeasurementStorage';
import {
  ORIFICE_MEASUREMENT_MOTOR_DURATION_MS,
  ORIFICE_MEASUREMENT_MOTOR_SETTLE_MS,
  ORIFICE_MEASUREMENT_MOTOR_SPEED,
  sendOrificeMeasurementMotorStart,
  sendOrificeMeasurementMotorStop,
} from '@/services/orificeMeasurementMotorTest';
import { Button } from '@/components/ui/button';
import { Input } from '@/components/ui/input';
import { Label } from '@/components/ui/label';
import { InfoBox } from '@/components/ui/info-box';
import { cn } from '@/lib/utils';

interface OrificeMeasurementPanelProps {
  onBusyChange?: (busy: boolean) => void;
}

export function OrificeMeasurementPanel({ onBusyChange }: OrificeMeasurementPanelProps) {
  const { connected, sendMessage, lastMessage } = useWebSocketContext();
  const wizard = useOrificeMeasurementWizard();
  const history = useOrificeMeasurementHistory();
  const { setCurrentDeviceSnapshot } = wizard;
  const savedRunIdRef = useRef<string | null>(null);
  const [motorTesting, setMotorTesting] = useState(false);
  const [motorSecondsLeft, setMotorSecondsLeft] = useState(0);
  const motorTestingRef = useRef(false);
  const sendMessageRef = useRef(sendMessage);
  sendMessageRef.current = sendMessage;
  const setSnapshotRef = useRef(setCurrentDeviceSnapshot);
  setSnapshotRef.current = setCurrentDeviceSnapshot;
  const settleTimerRef = useRef<number | null>(null);
  const stopTimerRef = useRef<number | null>(null);
  const countdownTimerRef = useRef<number | null>(null);
  const speedKeepAliveRef = useRef<number | null>(null);
  const motorSamplesRef = useRef<OrificeTelemetrySample[]>([]);

  const clearMotorTimers = useCallback(() => {
    if (settleTimerRef.current !== null) {
      window.clearTimeout(settleTimerRef.current);
      settleTimerRef.current = null;
    }
    if (stopTimerRef.current !== null) {
      window.clearTimeout(stopTimerRef.current);
      stopTimerRef.current = null;
    }
    if (countdownTimerRef.current !== null) {
      window.clearInterval(countdownTimerRef.current);
      countdownTimerRef.current = null;
    }
    if (speedKeepAliveRef.current !== null) {
      window.clearInterval(speedKeepAliveRef.current);
      speedKeepAliveRef.current = null;
    }
  }, []);

  const runMotorTest = useCallback(() => {
    if (!connected || motorTestingRef.current) {
      return;
    }
    clearMotorTimers();
    motorSamplesRef.current = [];
    motorTestingRef.current = true;
    setMotorTesting(true);
    setMotorSecondsLeft(ORIFICE_MEASUREMENT_MOTOR_DURATION_MS / 1000);

    settleTimerRef.current = window.setTimeout(() => {
      settleTimerRef.current = null;
      sendOrificeMeasurementMotorStart(sendMessageRef.current);

      speedKeepAliveRef.current = window.setInterval(() => {
        sendMessageRef.current({ speed: ORIFICE_MEASUREMENT_MOTOR_SPEED });
      }, 1000);

      const startedAt = Date.now();
      countdownTimerRef.current = window.setInterval(() => {
        const elapsed = Date.now() - startedAt;
        const remaining = Math.max(0, Math.ceil((ORIFICE_MEASUREMENT_MOTOR_DURATION_MS - elapsed) / 1000));
        setMotorSecondsLeft(remaining);
      }, 200);

      stopTimerRef.current = window.setTimeout(() => {
        stopTimerRef.current = null;
        sendOrificeMeasurementMotorStop(sendMessageRef.current);
        const snapshot = averageTelemetrySamples(motorSamplesRef.current);
        setSnapshotRef.current({
          ...snapshot,
          motorSpeedPercent: ORIFICE_MEASUREMENT_MOTOR_SPEED,
          capturedAt: snapshot.capturedAt ?? new Date().toISOString(),
        });
        motorSamplesRef.current = [];
        clearMotorTimers();
        motorTestingRef.current = false;
        setMotorTesting(false);
        setMotorSecondsLeft(0);
      }, ORIFICE_MEASUREMENT_MOTOR_DURATION_MS);
    }, ORIFICE_MEASUREMENT_MOTOR_SETTLE_MS);
  }, [clearMotorTimers, connected]);

  useEffect(() => {
    onBusyChange?.(motorTesting);
  }, [motorTesting, onBusyChange]);

  useEffect(() => {
    if (!motorTesting) {
      return;
    }
    const sample = snapshotFromDeviceMessage(lastMessage);
    if (sample) {
      motorSamplesRef.current.push(sample);
    }
  }, [lastMessage, motorTesting]);

  useEffect(() => {
    return () => {
      clearMotorTimers();
      if (motorTestingRef.current) {
        sendOrificeMeasurementMotorStop(sendMessageRef.current);
        motorTestingRef.current = false;
      }
    };
  }, [clearMotorTimers]);

  useEffect(() => {
    if (wizard.step !== ORIFICE_WIZARD_SUMMARY_STEP || !wizard.session) {
      return;
    }
    if (savedRunIdRef.current === wizard.runId) {
      return;
    }
    history.saveSession(wizard.session, wizard.runId);
    savedRunIdRef.current = wizard.runId;
  }, [history.saveSession, wizard.runId, wizard.session, wizard.step]);

  useEffect(() => {
    if (wizard.step === ORIFICE_WIZARD_INTRO_STEP) {
      savedRunIdRef.current = null;
    }
  }, [wizard.runId, wizard.step]);

  const { step, stepIndex, stepCount, isFirst, isLast, label, setLabel } = wizard;
  const currentReading =
    typeof step === 'number' ? wizard.readings.find((row) => row.orificeMm === step) : undefined;
  const previewPressure = wizard.currentDraft
    ? parsePreviewNumber(wizard.currentDraft.negativePressure)
    : null;
  const previewVelocity = wizard.currentDraft
    ? parsePreviewNumber(wizard.currentDraft.airflowMs)
    : null;
  const previewMeasFlow =
    previewVelocity !== null ? airflowMsToLMin(previewVelocity) : null;
  const previewCalcFlow =
    typeof step === 'number' && previewPressure !== null
      ? calculateOrificeAirflowLMin(step, previewPressure)
      : null;
  const previewAirwatts =
    typeof step === 'number'
      ? calculateAirwatts(step, previewPressure, previewMeasFlow)
      : null;

  if (!connected) {
    return (
      <InfoBox role="status">Connect your vacuum to run the orifice measurement protocol.</InfoBox>
    );
  }

  return (
    <div className="space-y-5">
      <div className="space-y-1">
        <p className="text-xs font-medium tracking-wide text-muted-foreground uppercase">
          Step {stepIndex + 1} of {stepCount}
        </p>
        <h3 className="text-lg font-semibold">{stepTitle(step)}</h3>
        <p className="text-sm text-muted-foreground">{stepDescription(step)}</p>
      </div>

      {step === ORIFICE_WIZARD_INTRO_STEP && (
        <div className="space-y-4">
          <div className="space-y-2">
            <Label htmlFor="orifice-test-label">Test run name (optional)</Label>
            <Input
              id="orifice-test-label"
              value={label}
              onChange={(e) => setLabel(e.target.value)}
              placeholder="e.g. Xiaomi G w/ Parkside battery"
            />
          </div>
          <InfoBox>
            You will measure each orifice plate size in order. On every step, install the orifice
            restriction, run the motor for 5 seconds, then enter static suction (kPa) and airflow
            velocity (m/s) from your instruments at the same time. Airwatts uses both measured values.
          </InfoBox>
          {history.sessions.length > 0 && (
            <OrificeSavedRunsSection history={history} />
          )}
        </div>
      )}

      {typeof step === 'number' && wizard.currentDraft && (
        <div className="space-y-4">
          <div className="flex items-center justify-center rounded-xl border bg-muted/30 py-6">
            <div className="text-center">
              <p className="text-xs text-muted-foreground">Orifice plate</p>
              <p className="font-mono text-5xl font-bold tabular-nums">{step}</p>
              <p className="text-sm text-muted-foreground">mm</p>
              <p className="mt-2 text-xs text-muted-foreground">
                Measurement {wizard.orificeStepNumber} of {wizard.orificeCount}
              </p>
            </div>
          </div>

          <div className="grid gap-4 sm:grid-cols-2">
            <MeasurementField
              id={`pressure-${step}`}
              label="Static suction (Unterdruck)"
              unit="kPa"
              icon={<Gauge className="size-4" aria-hidden="true" />}
              value={wizard.currentDraft.negativePressure}
              onChange={(value) => wizard.setCurrentDraft({ negativePressure: value })}
              disabled={motorTesting}
            />
            <MeasurementField
              id={`airflow-${step}`}
              label="Airflow velocity"
              unit="m/s"
              icon={<Wind className="size-4" aria-hidden="true" />}
              value={wizard.currentDraft.airflowMs}
              onChange={(value) => wizard.setCurrentDraft({ airflowMs: value })}
              disabled={motorTesting}
            />
          </div>

          <div className="rounded-lg border bg-muted/20 p-3 text-sm">
            <p className="mb-2 text-xs font-medium tracking-wide text-muted-foreground uppercase">
              Vacuum telemetry {currentReading?.deviceCapturedAt ? '(saved from motor test)' : '(run motor test to capture)'}
            </p>
            <div className="grid grid-cols-2 gap-2 font-mono tabular-nums sm:grid-cols-4">
              <TelemetryStat label="Voltage" value={formatMeasurementValue(currentReading?.voltageV ?? null)} unit="V" />
              <TelemetryStat label="RPM" value={currentReading?.rpm ?? null} unit="" />
              <TelemetryStat label="Temp" value={formatMeasurementValue(currentReading?.temperatureC ?? null)} unit="°C" />
              <TelemetryStat
                label="Motor"
                value={currentReading?.motorSpeedPercent ?? null}
                unit="%"
              />
            </div>
            {previewMeasFlow !== null && (
              <p className="mt-2 text-xs text-muted-foreground">
                Measured flow ({FLOW_METER_TUBE_DIAMETER_MM} mm meter):{' '}
                <span className="font-mono font-medium text-foreground">{previewMeasFlow} l/min</span>
                {previewVelocity !== null && (
                  <span>
                    {' '}
                    · {previewVelocity} m/s
                  </span>
                )}
              </p>
            )}
            {previewCalcFlow !== null && (
              <p className="mt-1 text-xs text-muted-foreground">
                Calculated flow (Excel):{' '}
                <span className="font-mono font-medium text-foreground">{previewCalcFlow} l/min</span>
              </p>
            )}
            {previewAirwatts !== null && (
              <p className="mt-1 text-xs text-muted-foreground">
                Airwatts (Excel): <span className="font-mono font-medium text-foreground">{previewAirwatts} W</span>
              </p>
            )}
          </div>

          <Button
            type="button"
            variant="outline"
            className="w-full"
            disabled={motorTesting}
            onClick={runMotorTest}
          >
            {motorTesting
              ? `Motor running at 100%… ${motorSecondsLeft}s`
              : 'Run motor test at 100% (5 s)'}
          </Button>

          <InfoBox>
            Change the orifice plate to <strong>{step} mm</strong>, seal the setup, then run the motor
            test before taking readings.
          </InfoBox>
        </div>
      )}

      {step === ORIFICE_WIZARD_SUMMARY_STEP && wizard.session && (
        <div className="space-y-4">
          <p className="text-sm">
            <span className="text-muted-foreground">Test run: </span>
            <span className="font-medium">{wizard.session.label}</span>
          </p>

          <div className="overflow-x-auto rounded-lg border">
            <table className="w-full min-w-176 text-sm">
              <thead>
                <tr className="border-b bg-muted/40 text-left">
                  <th className="px-3 py-2 font-medium">Orifice (mm)</th>
                  <th className="px-3 py-2 font-medium">− Pressure (kPa)</th>
                  <th className="px-3 py-2 font-medium">Velocity (m/s)</th>
                  <th className="px-3 py-2 font-medium">Meas. flow (l/min)</th>
                  <th className="px-3 py-2 font-medium">Calc. flow (l/min)</th>
                  <th className="px-3 py-2 font-medium">Voltage (V)</th>
                  <th className="px-3 py-2 font-medium">RPM</th>
                  <th className="px-3 py-2 font-medium">Temp (°C)</th>
                  <th className="px-3 py-2 font-medium">Motor (%)</th>
                  <th className="px-3 py-2 font-medium">Airwatts (W)</th>
                </tr>
              </thead>
              <tbody>
                {wizard.readings.map((row) => (
                  <tr key={row.orificeMm} className="border-b last:border-b-0">
                    <td className="px-3 py-2 font-mono tabular-nums">{row.orificeMm}</td>
                    <td className="px-3 py-2 font-mono tabular-nums">
                      {formatMeasurementValue(row.negativePressureKpa)}
                    </td>
                    <td className="px-3 py-2 font-mono tabular-nums">
                      {formatMeasurementValue(row.airflowMs)}
                    </td>
                    <td className="px-3 py-2 font-mono tabular-nums">
                      {formatMeasurementValue(row.airflowLMin)}
                    </td>
                    <td className="px-3 py-2 font-mono tabular-nums">
                      {formatMeasurementValue(row.calculatedAirflowLMin)}
                    </td>
                    <td className="px-3 py-2 font-mono tabular-nums">
                      {formatMeasurementValue(row.voltageV)}
                    </td>
                    <td className="px-3 py-2 font-mono tabular-nums">
                      {row.rpm ?? '—'}
                    </td>
                    <td className="px-3 py-2 font-mono tabular-nums">
                      {formatMeasurementValue(row.temperatureC)}
                    </td>
                    <td className="px-3 py-2 font-mono tabular-nums">
                      {row.motorSpeedPercent ?? '—'}
                    </td>
                    <td className="px-3 py-2 font-mono tabular-nums">
                      {formatMeasurementValue(row.airwattsW)}
                    </td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>

          <p className="text-xs text-muted-foreground">{ORIFICE_AIRWATTS_FORMULA_NOTE}</p>

          <OrificeSavedRunsSection history={history} />

          <div className="flex flex-wrap gap-2">
            <Button
              type="button"
              variant="outline"
              size="sm"
              onClick={() => downloadOrificeMeasurementCsv(wizard.session!)}
            >
              Download CSV
            </Button>
            <Button
              type="button"
              variant="outline"
              size="sm"
              onClick={() => downloadOrificeMeasurementJson(wizard.session!)}
            >
              Download JSON
            </Button>
            <Button type="button" variant="ghost" size="sm" onClick={wizard.resetWizard}>
              New test run
            </Button>
          </div>
        </div>
      )}

      <div className="flex justify-center gap-1.5" role="tablist" aria-label="Measurement progress">
        {Array.from({ length: stepCount }, (_, index) => (
          <button
            key={index}
            type="button"
            role="tab"
            aria-selected={index === stepIndex}
            aria-label={`Step ${index + 1}`}
            disabled={motorTesting}
            onClick={() => wizard.goToStep(index)}
            className={cn(
              'size-2 rounded-full transition-colors',
              index === stepIndex ? 'bg-primary' : 'bg-muted-foreground/30',
              motorTesting ? 'cursor-not-allowed opacity-50' : 'cursor-pointer hover:bg-primary/70',
            )}
          />
        ))}
      </div>

      <div className="flex items-center justify-between gap-2 border-t pt-4">
        <Button type="button" variant="outline" disabled={isFirst || motorTesting} onClick={wizard.goBack}>
          Back
        </Button>
        {!isLast ? (
          <Button type="button" disabled={motorTesting} onClick={wizard.goNext}>
            Next
          </Button>
        ) : (
          <Button type="button" variant="secondary" disabled={motorTesting} onClick={wizard.resetWizard}>
            Start new run
          </Button>
        )}
      </div>
    </div>
  );
}

function OrificeSavedRunsSection({
  history,
}: {
  history: ReturnType<typeof useOrificeMeasurementHistory>;
}) {
  const { sessions, selectedIds, selectedSessions, toggleSelected, removeSession, selectAll, clearSelection } =
    history;

  if (sessions.length === 0) {
    return null;
  }

  return (
    <div className="space-y-3 rounded-lg border bg-muted/10 p-3">
      <div className="flex flex-wrap items-center justify-between gap-2">
        <p className="text-sm font-medium">Saved runs ({sessions.length})</p>
        <div className="flex gap-2">
          <Button type="button" variant="ghost" size="sm" className="h-7 px-2 text-xs" onClick={selectAll}>
            Select all
          </Button>
          <Button type="button" variant="ghost" size="sm" className="h-7 px-2 text-xs" onClick={clearSelection}>
            Clear
          </Button>
        </div>
      </div>

      <div className="max-h-32 space-y-2 overflow-y-auto pr-1">
        {sessions.map((session) => (
          <OrificeSavedRunRow
            key={session.id}
            session={session}
            selected={selectedIds.has(session.id)}
            onToggle={() => toggleSelected(session.id)}
            onDelete={() => removeSession(session.id)}
          />
        ))}
      </div>

      <OrificeMeasurementCharts sessions={selectedSessions} />
    </div>
  );
}

function OrificeSavedRunRow({
  session,
  selected,
  onToggle,
  onDelete,
}: {
  session: StoredOrificeMeasurementSession;
  selected: boolean;
  onToggle: () => void;
  onDelete: () => void;
}) {
  return (
    <div className="flex items-center gap-2 rounded-md border bg-background px-2 py-1.5">
      <input
        type="checkbox"
        checked={selected}
        onChange={onToggle}
        className="size-4 shrink-0 rounded border"
        aria-label={`Compare ${formatOrificeRunLabel(session)}`}
      />
      <button type="button" className="min-w-0 flex-1 text-left text-sm" onClick={onToggle}>
        <span className="block truncate font-medium">{session.label || 'Unnamed run'}</span>
        <span className="block truncate text-xs text-muted-foreground">{formatOrificeRunLabel(session)}</span>
      </button>
      <Button
        type="button"
        variant="ghost"
        size="icon"
        className="size-7 shrink-0 text-muted-foreground hover:text-destructive"
        onClick={onDelete}
        aria-label={`Delete ${session.label || 'run'}`}
      >
        <Trash2 className="size-3.5" />
      </Button>
    </div>
  );
}

function stepTitle(step: ReturnType<typeof useOrificeMeasurementWizard>['step']): string {
  if (step === ORIFICE_WIZARD_INTRO_STEP) {
    return 'Pressure & airflow protocol';
  }
  if (step === ORIFICE_WIZARD_SUMMARY_STEP) {
    return 'Measurement summary';
  }
  return `Orifice ${step} mm`;
}

function stepDescription(step: ReturnType<typeof useOrificeMeasurementWizard>['step']): string {
  if (step === ORIFICE_WIZARD_INTRO_STEP) {
    return 'Multi-step protocol for negative pressure and airflow across standard orifice sizes.';
  }
  if (step === ORIFICE_WIZARD_SUMMARY_STEP) {
    return 'Review your readings and export the measurement protocol.';
  }
  return 'Install the orifice, run the motor, then record your instrument readings.';
}

function parsePreviewNumber(value: string): number | null {
  const trimmed = value.trim().replace(',', '.');
  if (trimmed === '') {
    return null;
  }
  const n = Number(trimmed);
  return Number.isFinite(n) ? n : null;
}

function TelemetryStat({
  label,
  value,
  unit,
}: {
  label: string;
  value: string | number | null;
  unit: string;
}) {
  return (
    <div>
      <p className="text-xs text-muted-foreground">{label}</p>
      <p className="font-medium">
        {value === null || value === '—' ? '—' : `${value}${unit ? ` ${unit}` : ''}`}
      </p>
    </div>
  );
}

function MeasurementField({
  id,
  label,
  unit,
  icon,
  value,
  onChange,
  disabled,
}: {
  id: string;
  label: string;
  unit: string;
  icon: ReactNode;
  value: string;
  onChange: (value: string) => void;
  disabled: boolean;
}) {
  return (
    <div className="space-y-2">
      <Label htmlFor={id} className="flex items-center gap-2">
        {icon}
        {label}
      </Label>
      <div className="relative">
        <Input
          id={id}
          type="text"
          inputMode="decimal"
          value={value}
          disabled={disabled}
          onChange={(e) => onChange(e.target.value)}
          placeholder="0,0"
          className="pr-14 font-mono"
        />
        <span className="pointer-events-none absolute inset-y-0 right-3 flex items-center text-xs text-muted-foreground">
          {unit}
        </span>
      </div>
    </div>
  );
}
