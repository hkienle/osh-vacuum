/** Applies the theme choice to <html data-theme>; "system" follows prefers-color-scheme live. */
import { useEffect } from 'react';
import { useStore } from '../../state/store';

export function useTheme(): void {
  const choice = useStore((st) => st.ui.theme);
  useEffect(() => {
    const media = window.matchMedia('(prefers-color-scheme: dark)');
    const apply = () => {
      const dark = choice === 'dark' || (choice === 'system' && media.matches);
      document.documentElement.dataset.theme = dark ? 'dark' : 'light';
    };
    apply();
    media.addEventListener('change', apply);
    return () => media.removeEventListener('change', apply);
  }, [choice]);
}
