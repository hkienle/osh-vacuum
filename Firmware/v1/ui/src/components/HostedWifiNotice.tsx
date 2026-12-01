import type { ComponentProps } from 'react';
import { InfoBox } from '@/components/ui/info-box';
import { OSH_VACUUM_GITHUB_REPO } from '@/types/deviceTransport';
import { cn } from '@/lib/utils';

interface HostedWifiNoticeProps extends ComponentProps<'div'> {}

/** Explains that WiFi needs self-hosting; the public hosted site is Bluetooth-only. */
export function HostedWifiNotice({ className, ...props }: HostedWifiNoticeProps) {
  return (
    <InfoBox className={cn(className)} {...props}>
      <p>
        This hosted version connects via <strong className="font-medium text-foreground">Bluetooth
        only</strong>. WiFi is available with the{' '}
        <strong className="font-medium text-foreground">self-hosted</strong> app — clone and run it
        from the{' '}
        <a
          href={OSH_VACUUM_GITHUB_REPO}
          target="_blank"
          rel="noopener noreferrer"
          className="font-medium text-foreground underline underline-offset-2 hover:opacity-80"
        >
          GitHub repository
        </a>
        {' '}
        (<span className="font-mono text-xs">Firmware/server</span>).
      </p>
    </InfoBox>
  );
}
