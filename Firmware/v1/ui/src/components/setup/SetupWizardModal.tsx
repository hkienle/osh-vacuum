import { useEffect, useMemo, useState } from 'react';
import { ArrowDown, ArrowUp } from 'lucide-react';
import {
  Dialog,
  DialogContent,
  DialogDescription,
  DialogFooter,
  DialogHeader,
  DialogTitle,
} from '@/components/ui/dialog';
import { InfoBox } from '@/components/ui/info-box';
import { Button } from '@/components/ui/button';
import { SettingsField } from '@/components/settings/SettingsField';
import { LedBarPreview } from '@/components/LedBarPreview';
import { MotorTypeTestButtons } from '@/components/setup/MotorTypeTestButtons';
import { SETUP_WIZARD_STEPS } from '@/components/setup/setupWizardSteps';
import { SETUP_WIZARD_KEYS } from '@/hooks/setupWizardStorage';
import { formatSettingDisplayValue } from '@/lib/settingDisplay';
import { useDeviceConnectionContext } from '@/contexts/DeviceConnectionContext';
import { sendLedBarPreview } from '@/services/setupWizardLedPreview';
import { cn } from '@/lib/utils';
import type { SettingsSchema, SettingsValues } from '@/types/settings';

interface SetupWizardModalProps {
  open: boolean;
  schema: SettingsSchema | null;
  values: SettingsValues;
  onFieldChange: (key: string, value: number) => void;
  onComplete: () => void;
  onSkip: () => void;
}

function descriptorForKey(schema: SettingsSchema | null, key: string) {
  return schema?.entries.find((entry) => entry.key === key);
}

function ButtonDirectionPreview({ swapped }: { swapped: boolean }) {
  const upLabel = swapped ? 'Speed down' : 'Speed up';
  const downLabel = swapped ? 'Speed up' : 'Speed down';

  return (
    <div className="flex justify-center gap-8 py-2" aria-hidden="true">
      <div className="flex flex-col items-center gap-1 text-xs text-muted-foreground">
        <div className="flex size-10 items-center justify-center rounded-lg border bg-muted/40">
          <ArrowUp className="size-5" />
        </div>
        <span>UP</span>
        <span className="font-medium text-foreground">{upLabel}</span>
      </div>
      <div className="flex flex-col items-center gap-1 text-xs text-muted-foreground">
        <div className="flex size-10 items-center justify-center rounded-lg border bg-muted/40">
          <ArrowDown className="size-5" />
        </div>
        <span>DOWN</span>
        <span className="font-medium text-foreground">{downLabel}</span>
      </div>
    </div>
  );
}

export function SetupWizardModal({
  open,
  schema,
  values,
  onFieldChange,
  onComplete,
  onSkip,
}: SetupWizardModalProps) {
  const { lastMessage, sendMessage } = useDeviceConnectionContext();
  const [stepIndex, setStepIndex] = useState(0);
  const [ledDemoPercent, setLedDemoPercent] = useState(35);
  const steps = SETUP_WIZARD_STEPS;
  const step = steps[stepIndex];
  const isFirst = stepIndex === 0;
  const isLast = stepIndex === steps.length - 1;

  useEffect(() => {
    if (open) {
      setStepIndex(0);
      setLedDemoPercent(35);
    }
  }, [open]);

  useEffect(() => {
    if (!open || step.id !== 'leds') {
      return;
    }
    let direction = 1;
    const timer = window.setInterval(() => {
      setLedDemoPercent((current) => {
        let next = current + direction * 6;
        if (next >= 85) {
          next = 85;
          direction = -1;
        } else if (next <= 15) {
          next = 15;
          direction = 1;
        }
        return next;
      });
    }, 140);
    return () => window.clearInterval(timer);
  }, [open, step.id]);

  useEffect(() => {
    if (!open || step.id !== 'leds') {
      sendLedBarPreview(sendMessage, false, 0);
      return;
    }
    sendLedBarPreview(sendMessage, true, ledDemoPercent);
    return () => {
      sendLedBarPreview(sendMessage, false, 0);
    };
  }, [ledDemoPercent, open, sendMessage, step.id]);

  const summary = useMemo(
    () =>
      SETUP_WIZARD_KEYS.map((key) => {
        const descriptor = descriptorForKey(schema, key);
        const value = values[key] ?? descriptor?.def ?? 0;
        return {
          key,
          label: descriptor?.title ?? key,
          display: formatSettingDisplayValue(key, value, descriptor?.enum_options),
        };
      }),
    [schema, values],
  );

  const handleOpenChange = (nextOpen: boolean) => {
    if (!nextOpen) {
      onSkip();
    }
  };

  const settingDescriptor = step.settingKey ? descriptorForKey(schema, step.settingKey) : undefined;
  const settingValue =
    step.settingKey !== undefined
      ? (values[step.settingKey] ?? settingDescriptor?.def ?? 0)
      : undefined;
  const liveSpeed =
    typeof lastMessage?.speed === 'number' ? Math.round(lastMessage.speed) : undefined;

  return (
    <Dialog open={open} onOpenChange={handleOpenChange}>
      <DialogContent
        className="flex max-h-[92vh] max-w-[calc(100%-2rem)] flex-col gap-0 overflow-hidden p-0 sm:max-w-lg"
        onOpenAutoFocus={(e) => e.preventDefault()}
      >
        <div className="flex flex-1 flex-col overflow-y-auto px-6 pt-6 pb-4 sm:px-8">
          <DialogHeader className="space-y-1 text-left">
            <p className="text-xs font-medium tracking-wide text-muted-foreground uppercase">
              Setup {stepIndex + 1} of {steps.length}
            </p>
            <DialogTitle>{step.title}</DialogTitle>
            <DialogDescription className="text-left text-sm leading-relaxed">
              {step.description}
            </DialogDescription>
          </DialogHeader>

          <div className="mt-5 space-y-4">
            {settingDescriptor && step.settingKey && settingValue !== undefined && (
              <SettingsField
                descriptor={settingDescriptor}
                value={settingValue}
                onChange={(value) => onFieldChange(step.settingKey!, value)}
              />
            )}

            {step.id === 'motor' && (
              <MotorTypeTestButtons
                active={open && step.id === 'motor'}
                onSelectType={(motorType) => onFieldChange('mtr_type', motorType)}
                sendMessage={sendMessage}
              />
            )}

            {step.id === 'buttons' && (
              <>
                <div className="flex flex-col items-center gap-1 rounded-lg border bg-muted/30 py-4">
                  <span className="text-xs text-muted-foreground">Live speed from vacuum</span>
                  <span className="font-mono text-4xl font-bold tabular-nums">
                    {liveSpeed !== undefined ? `${liveSpeed}%` : '—'}
                  </span>
                </div>
                <ButtonDirectionPreview swapped={(values.btn_rev ?? 0) === 1} />
                <InfoBox>
                  Changes apply on the vacuum immediately. Press UP and DOWN and watch the speed
                  readout and LED bar — you do not need to run the motor.
                </InfoBox>
              </>
            )}

            {step.id === 'leds' && (
              <>
                <div className="space-y-3 rounded-lg border bg-muted/20 p-4">
                  <p className="text-center text-xs text-muted-foreground">
                    The vacuum LED bar animates with this preview using your direction choice above
                  </p>
                  <LedBarPreview
                    percent={ledDemoPercent}
                    theme={values.led_theme ?? 1}
                    dimPercent={values.led_dim ?? 0}
                    onPercent={values.led_on ?? 100}
                    reversed={(values.led_rev ?? 0) === 1}
                    className="justify-center"
                  />
                </div>
                <InfoBox>
                  The physical LED bar updates as you switch direction. Pick the option that matches
                  how your bar fills when level rises.
                </InfoBox>
              </>
            )}

            {step.id === 'done' && (
              <dl className="space-y-2 rounded-lg border bg-muted/20 p-4 text-sm">
                {summary.map((item) => (
                  <div key={item.key} className="flex items-start justify-between gap-4">
                    <dt className="text-muted-foreground">{item.label}</dt>
                    <dd className="font-medium text-right">{item.display}</dd>
                  </div>
                ))}
              </dl>
            )}
          </div>

          <div
            className="mt-5 flex justify-center gap-1.5"
            role="tablist"
            aria-label="Setup progress"
          >
            {steps.map((s, i) => (
              <span
                key={s.id}
                role="tab"
                aria-selected={i === stepIndex}
                aria-label={`Step ${i + 1}: ${s.title}`}
                className={cn(
                  'size-2 rounded-full transition-colors',
                  i === stepIndex ? 'bg-primary' : 'bg-muted-foreground/30',
                )}
              />
            ))}
          </div>
        </div>

        <DialogFooter className="flex-row items-center justify-between gap-2 border-t bg-muted/20 px-6 py-4 sm:px-8 sm:justify-between">
          <Button type="button" variant="ghost" size="sm" className="text-muted-foreground" onClick={onSkip}>
            Skip setup
          </Button>

          <div className="flex gap-2">
            {!isFirst && (
              <Button type="button" variant="outline" onClick={() => setStepIndex((i) => i - 1)}>
                Back
              </Button>
            )}
            {isLast ? (
              <Button type="button" onClick={onComplete}>
                Save to vacuum
              </Button>
            ) : (
              <Button type="button" onClick={() => setStepIndex((i) => Math.min(i + 1, steps.length - 1))}>
                Next
              </Button>
            )}
          </div>
        </DialogFooter>
      </DialogContent>
    </Dialog>
  );
}
