import { ChevronLeft, ChevronRight } from 'lucide-react';
import { Button } from '@/components/ui/button';

interface StepperProps {
  value: number;
  values: number[];
  onChange: (value: number) => void;
  formatDisplay?: (value: number) => string;
}

export function Stepper({ value, values, onChange, formatDisplay }: StepperProps) {
  const index = values.indexOf(value);
  const displayValue = index >= 0 ? value : values[0];
  const displayIndex = index >= 0 ? index : 0;
  const canDec = displayIndex > 0;
  const canInc = displayIndex < values.length - 1;
  const label = formatDisplay ? formatDisplay(displayValue) : String(displayValue);

  return (
    <div className="flex items-center gap-2">
      <Button
        type="button"
        variant="outline"
        size="icon"
        className="size-8 rounded-full"
        disabled={!canDec}
        onClick={() => canDec && onChange(values[displayIndex - 1])}
        aria-label="Decrease"
      >
        <ChevronLeft className="size-4" />
      </Button>
      <span className="min-w-[4.5rem] text-center font-mono text-sm tabular-nums">{label}</span>
      <Button
        type="button"
        variant="outline"
        size="icon"
        className="size-8 rounded-full"
        disabled={!canInc}
        onClick={() => canInc && onChange(values[displayIndex + 1])}
        aria-label="Increase"
      >
        <ChevronRight className="size-4" />
      </Button>
    </div>
  );
}
