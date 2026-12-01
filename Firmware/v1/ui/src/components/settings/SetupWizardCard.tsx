import { Wrench } from 'lucide-react';
import { Button } from '@/components/ui/button';
import { Card, CardContent, CardDescription, CardHeader, CardTitle } from '@/components/ui/card';
import { cn } from '@/lib/utils';

interface SetupWizardCardProps {
  connected: boolean;
  onOpen: () => void;
  className?: string;
}

export function SetupWizardCard({ connected, onOpen, className }: SetupWizardCardProps) {
  return (
    <Card
      className={cn(
        'gap-0 border-primary/40 bg-primary/5 py-0 shadow-sm ring-1 ring-primary/25',
        className,
      )}
    >
      <CardHeader className="gap-1 border-b border-primary/15 px-4 py-3">
        <CardTitle className="flex items-center gap-2 text-base">
          <span className="flex size-8 items-center justify-center rounded-lg bg-primary/15 text-primary">
            <Wrench className="size-4" aria-hidden />
          </span>
          Hardware setup wizard
        </CardTitle>
        <CardDescription>
          Configure motor type, button directions, LED bar, and battery pack for your vacuum.
        </CardDescription>
      </CardHeader>
      <CardContent className="px-4 py-3">
        {connected ? (
          <Button type="button" className="w-full rounded-full" onClick={onOpen}>
            Open setup wizard
          </Button>
        ) : (
          <Button type="button" className="w-full rounded-full" disabled>
            Open setup wizard
          </Button>
        )}
      </CardContent>
    </Card>
  );
}
