import { useEffect, useRef, useState } from 'react';
import { useDeviceConnectionContext } from '@/contexts/DeviceConnectionContext';
import { getStoredIP } from '@/hooks/useDeviceConnection';
import {
  DEFAULT_VACUUM_HOST,
  isEmbeddedDeviceUi,
  isSafariBrowser,
  supportsWifiTransport,
} from '@/types/deviceTransport';
import { Button } from '@/components/ui/button';
import { InfoBox } from '@/components/ui/info-box';
import { Input } from '@/components/ui/input';
import { Label } from '@/components/ui/label';
import { RadioGroup, RadioGroupItem } from '@/components/ui/radio-group';
import { Separator } from '@/components/ui/separator';
import {
  Sheet,
  SheetContent,
  SheetDescription,
  SheetHeader,
  SheetTitle,
} from '@/components/ui/sheet';
import { HostedWifiNotice } from '@/components/HostedWifiNotice';
import { StatusBadge } from '@/components/StatusBadge';
import { ConsoleBox } from '@/components/ConsoleBox';

interface ConnectionPanelProps {
  open: boolean;
  onOpenChange: (open: boolean) => void;
}

export function ConnectionPanel({ open, onOpenChange }: ConnectionPanelProps) {
  const {
    connected,
    transport,
    setTransport,
    connect,
    disconnect,
    reconnect,
    consoleMessages,
    bleSupported,
    bleUnavailableReason,
  } = useDeviceConnectionContext();

  const [wifiIp, setWifiIp] = useState(() => getStoredIP());
  const wasConnectedRef = useRef(connected);

  useEffect(() => {
    if (!wasConnectedRef.current && connected && open) {
      onOpenChange(false);
    }
    wasConnectedRef.current = connected;
  }, [connected, open, onOpenChange]);

  const embeddedUi = isEmbeddedDeviceUi();
  const wifiAvailable = supportsWifiTransport();

  const resolveWifiHost = () => wifiIp.trim() || DEFAULT_VACUUM_HOST;

  const handleConnect = () => {
    if (connected) {
      disconnect();
      return;
    }
    if (transport === 'ble') {
      void connect();
      return;
    }
    void connect(resolveWifiHost());
  };

  return (
    <Sheet open={open} onOpenChange={onOpenChange}>
      <SheetContent side="left" className="flex w-full flex-col gap-0 overflow-y-auto p-0 sm:max-w-[380px]">
        <SheetHeader className="space-y-1 border-b px-4 py-4 pr-12">
          <SheetTitle className="lowercase tracking-tight">caznic connect</SheetTitle>
          <SheetDescription>
            {wifiAvailable
              ? 'Connect to your vacuum via WiFi or Bluetooth.'
              : 'Bluetooth only on this hosted site — self-host from GitHub for WiFi.'}
          </SheetDescription>
        </SheetHeader>

        <div className="flex flex-1 flex-col gap-5 px-4 py-4">
          <StatusBadge connected={connected} transport={transport} variant="detail" />

          <div className="space-y-3">
            {!wifiAvailable && <HostedWifiNotice />}

            {wifiAvailable && (
              <>
                <Label>Transport</Label>
                <RadioGroup
                  value={transport}
                  onValueChange={(v) => setTransport(v as 'ble' | 'wifi')}
                  className="flex gap-4"
                >
                  <div className="flex items-center gap-2">
                    <RadioGroupItem value="ble" id="transport-ble" />
                    <Label htmlFor="transport-ble" className={!bleSupported ? 'text-muted-foreground' : ''}>
                      Bluetooth
                    </Label>
                  </div>
                  <div className="flex items-center gap-2">
                    <RadioGroupItem value="wifi" id="transport-wifi" />
                    <Label htmlFor="transport-wifi">WiFi</Label>
                  </div>
                </RadioGroup>
              </>
            )}

            {(!wifiAvailable || transport === 'ble') && !bleSupported && bleUnavailableReason && (
              <InfoBox>{bleUnavailableReason}</InfoBox>
            )}

            {(!wifiAvailable || transport === 'ble') && bleSupported && (
              <InfoBox>
                Bluetooth works in Chrome and Edge on desktop and Android.
                {wifiAvailable ? ' Safari does not support Web Bluetooth — use Wi‑Fi there instead.' : ''}
              </InfoBox>
            )}

            {embeddedUi && transport === 'ble' && bleSupported && (
              <InfoBox>
                BLE from the ESP web page is experimental — hosted UI on localhost is preferred for now.
              </InfoBox>
            )}

            {wifiAvailable && transport === 'wifi' && (
              <InfoBox>
                The vacuum must be on the same Wi‑Fi network as this device.
                {isSafariBrowser() ? ' Safari supports Wi‑Fi only (no Bluetooth).' : ''}
              </InfoBox>
            )}

            {wifiAvailable && transport === 'wifi' && !embeddedUi && (
              <div className="space-y-2">
                <Label htmlFor="wifi-ip">Vacuum address</Label>
                <Input
                  id="wifi-ip"
                  value={wifiIp}
                  onChange={(e) => setWifiIp(e.target.value)}
                  placeholder={DEFAULT_VACUUM_HOST}
                />
              </div>
            )}

          </div>

          <div className="flex flex-col gap-2">
            <Button
              variant={connected ? 'destructive' : 'default'}
              onClick={handleConnect}
              className="rounded-full"
            >
              {connected
                ? 'Disconnect'
                : transport === 'ble' || !wifiAvailable
                  ? 'Pair via Bluetooth'
                  : 'Connect via WiFi'}
            </Button>
            {!connected && (
              <Button variant="outline" onClick={reconnect} className="rounded-full">
                Reconnect
              </Button>
            )}
          </div>

          <Separator className="-mx-4 w-auto" />

          <div className="space-y-2 pb-2">
            <Label>Console</Label>
            <ConsoleBox messages={consoleMessages} />
          </div>
        </div>
      </SheetContent>
    </Sheet>
  );
}
