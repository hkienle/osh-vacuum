/** Turns one-off device notices (preview reverted, control taken, boot note) into a toast, once. */
import { useEffect } from 'react';
import { patch, useStore } from '../../state/store';
import { toast } from '../../state/toast';

export function useDeviceNotices(): void {
  const notice = useStore((st) => st.device.notice);
  useEffect(() => {
    if (!notice) return;
    toast({ kind: 'info', title: notice });
    patch('device', { notice: null });
  }, [notice]);
}
