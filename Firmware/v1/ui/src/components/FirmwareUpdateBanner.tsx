import { AlertTriangle } from 'lucide-react';
import { Button } from '@/components/ui/button';
import {
  getFirmwareCompatibility,
  MIN_FIRMWARE_VERSION,
  type FirmwareCompatibility,
} from '@/lib/firmwareCompatibility';
import { OSH_VACUUM_GITHUB_REPO } from '@/types/deviceTransport';
import type { DeviceMessage } from '@/types/deviceTransport';

interface FirmwareUpdateBannerProps {
  connected: boolean;
  lastMessage: DeviceMessage | null;
}

function bannerText(compatibility: FirmwareCompatibility): { title: string; body: string } {
  if (compatibility.status === 'incompatible') {
    return {
      title: 'Firmware update required',
      body: `Your vacuum is running firmware ${compatibility.version}. This app needs ${compatibility.required} or newer for setup wizard, live hardware previews, and reliable Bluetooth.`,
    };
  }
  return {
    title: 'Firmware update required',
    body: `Could not read a firmware version from the vacuum. Flash ${MIN_FIRMWARE_VERSION} or newer to use this Web UI.`,
  };
}

export function FirmwareUpdateBanner({ connected, lastMessage }: FirmwareUpdateBannerProps) {
  if (!connected) {
    return null;
  }

  const compatibility = getFirmwareCompatibility(lastMessage);
  if (compatibility.status === 'compatible') {
    return null;
  }

  const { title, body } = bannerText(compatibility);

  return (
    <div
      role="alert"
      className="border-b border-amber-500/30 bg-amber-500/10 px-4 py-3 text-sm text-amber-950 dark:text-amber-100"
    >
      <div className="mx-auto flex max-w-6xl flex-col gap-3 sm:flex-row sm:items-start sm:justify-between sm:gap-4">
        <div className="flex gap-3">
          <AlertTriangle className="mt-0.5 size-5 shrink-0 text-amber-600 dark:text-amber-400" aria-hidden />
          <div>
            <p className="font-semibold">{title}</p>
            <p className="mt-1 text-pretty text-amber-900/90 dark:text-amber-100/90">{body}</p>
            <p className="mt-2 text-pretty text-xs text-amber-900/80 dark:text-amber-100/80">
              Update via USB (PlatformIO upload) or WiFi OTA when the vacuum is on your network. See
              the firmware README in the repo for steps.
            </p>
          </div>
        </div>
        <Button asChild variant="outline" size="sm" className="shrink-0 border-amber-600/40 bg-background/80">
          <a href={OSH_VACUUM_GITHUB_REPO} target="_blank" rel="noopener noreferrer">
            Open firmware repo
          </a>
        </Button>
      </div>
    </div>
  );
}
