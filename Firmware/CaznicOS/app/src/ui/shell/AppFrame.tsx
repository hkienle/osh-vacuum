/**
 * The whole app: Connect screen until a device (or the simulator) is connected, then the frame — header, the
 * current tab, footer — plus the floating layers (device panel, dialogs, toasts).
 */
import { lazy, Suspense } from 'react';
import s from './shell.module.css';
import { useStore } from '../../state/store';
import { useConnectFlow } from '../../state/connect-flow';
import { ConfirmHost, EmptyState, Toaster, TooltipProvider } from '../components';
import { ConnectScreen } from '../connect/ConnectScreen';
import { FlashHost } from '../connect/FlashFlow';
import { Header } from './Header';
import { Footer } from './Footer';
import { useShortcuts } from './shortcuts';
import { useTheme } from './theme';
import { useDeviceNotices } from './notices';
import { PlatformProvider } from '../platform-context';
import type { Platform } from '../../platform';

// The tabs are split so the Connect screen loads fast (the editor pulls in React Flow).
const Dashboard = lazy(() => import('../dashboard/Dashboard'));
const Configuration = lazy(() => import('../editor/Configuration'));
const Settings = lazy(() => import('../settings/SettingsScreen'));
const DevicePanel = lazy(() => import('../device/DevicePanel'));

export function App({ platform }: { platform: Platform }) {
  useTheme();
  return (
    <PlatformProvider platform={platform}>
      <TooltipProvider>
        <Screens version={platform.version} />
        <FlashHost />
        <ConfirmHost />
        <Toaster />
      </TooltipProvider>
    </PlatformProvider>
  );
}

function Screens({ version }: { version: string }) {
  const status = useStore((st) => st.connection.status);
  const connected = status === 'ready' || status === 'reconnecting' || status === 'lost';
  // The guided setup keeps the Connect screen after its first connection, for its last steps.
  const setup = useConnectFlow((st) => st.view === 'setup');
  return connected && !setup ? <Frame version={version} /> : <ConnectScreen />;
}

function Frame({ version }: { version: string }) {
  const tab = useStore((st) => st.ui.tab);
  const status = useStore((st) => st.connection.status);
  const panel = useStore((st) => st.ui.devicePanel);
  useShortcuts();
  useDeviceNotices();

  return (
    <div className={s.frame}>
      <Header />
      <main className={s.content} data-dimmed={status !== 'ready'}>
        <Suspense fallback={<EmptyState text="Loading…" />}>
          <div key={tab} className={s.page}>
            {tab === 'dashboard' && <Dashboard />}
            {tab === 'configuration' && <Configuration />}
            {tab === 'settings' && <Settings />}
          </div>
        </Suspense>
      </main>
      <Footer version={version} />
      {panel && (
        <Suspense fallback={null}>
          <DevicePanel />
        </Suspense>
      )}
    </div>
  );
}
