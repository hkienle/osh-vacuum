import { useEffect, useState } from 'react';
import {
  Dialog,
  DialogContent,
  DialogHeader,
  DialogTitle,
} from '@/components/ui/dialog';
import { Tabs, TabsContent, TabsList, TabsTrigger } from '@/components/ui/tabs';
import { WebUiSettingsPanel } from '@/components/settings/WebUiSettingsPanel';
import { WifiProvisionPanel } from '@/components/settings/WifiProvisionPanel';
import { VacSettingsPanel } from '@/components/settings/VacSettingsPanel';
import { useDeviceSettings } from '@/contexts/DeviceSettingsContext';
import { useDeviceConnectionContext } from '@/contexts/DeviceConnectionContext';
import { getStoredSettingsTab, SETTINGS_TAB_KEY, type SettingsTab } from '@/hooks/useWebUiSettings';

interface SettingsModalProps {
  isOpen: boolean;
  onClose: () => void;
  onShowOnboarding?: () => void;
  onShowSetupWizard?: () => void;
}

export function SettingsModal({ isOpen, onClose, onShowOnboarding, onShowSetupWizard }: SettingsModalProps) {
  const [tab, setTab] = useState<SettingsTab>(() => getStoredSettingsTab());
  const { connected } = useDeviceConnectionContext();
  const vacSettings = useDeviceSettings();

  useEffect(() => {
    if (isOpen) {
      setTab(getStoredSettingsTab());
    }
  }, [isOpen]);

  const handleTabChange = (value: string) => {
    const next = value === 'webui' ? 'webui' : 'vac';
    setTab(next);
    localStorage.setItem(SETTINGS_TAB_KEY, next);
  };

  return (
    <Dialog open={isOpen} onOpenChange={(open) => !open && onClose()}>
      <DialogContent className="max-h-[90vh] max-w-lg">
        <DialogHeader>
          <DialogTitle>Settings</DialogTitle>
        </DialogHeader>

        <Tabs value={tab} onValueChange={handleTabChange} className="gap-4">
          <TabsList className="grid w-full grid-cols-2">
            <TabsTrigger value="webui">Caznic Connect Settings</TabsTrigger>
            <TabsTrigger value="vac">Vacuum Settings</TabsTrigger>
          </TabsList>

          <div className="h-[min(60vh,32rem)] overflow-y-auto scrollbar-gutter-stable pl-1 pt-1 pr-3">
            <TabsContent value="webui" className="mt-0 h-full">
              <WebUiSettingsPanel onShowOnboarding={onShowOnboarding} />
              <WifiProvisionPanel />
            </TabsContent>
            <TabsContent value="vac" className="mt-0 h-full">
              <VacSettingsPanel
                connected={connected}
                ready={vacSettings.ready}
                loadError={vacSettings.loadError}
                dirty={vacSettings.dirty}
                schema={vacSettings.schema}
                values={vacSettings.values}
                onFieldChange={vacSettings.setField}
                onSave={vacSettings.save}
                onResetToDefault={vacSettings.resetToDefault}
                onRetry={vacSettings.retry}
                onShowSetupWizard={onShowSetupWizard}
              />
            </TabsContent>
          </div>
        </Tabs>
      </DialogContent>
    </Dialog>
  );
}
