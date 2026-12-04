import { X } from 'lucide-react';
import s from './overlay.module.css';
import { dismissToast, useToasts } from '../../state/toast';
import { Button } from './Button';

/** Renders the toast queue (state/toast.ts) above the footer, bottom right. */
export function Toaster() {
  const toasts = useToasts((state) => state.toasts);
  return (
    <div className={s.toasts} role="status" aria-live="polite" data-toaster>
      {toasts.map((t) => (
        <div key={t.id} className={s.toast} data-kind={t.kind}>
          <span className={s.toastTitle}>{t.title}</span>
          {t.detail && <span className={s.toastDetail}>{t.detail}</span>}
          <span className={s.toastActions}>
            {t.action && (
              <Button size="s" variant="quiet" onClick={() => { t.action!.run(); dismissToast(t.id); }}>
                {t.action.label}
              </Button>
            )}
            <Button size="s" variant="quiet" aria-label="Dismiss" onClick={() => dismissToast(t.id)}>
              <X size={14} strokeWidth={1.5} />
            </Button>
          </span>
        </div>
      ))}
    </div>
  );
}
