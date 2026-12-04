/**
 * Applies the appearance to <html>: `data-design` (classic / modern) and `data-theme` (light / dark), which select the
 * token set in tokens.css. "system" follows prefers-color-scheme live. `mountApp` applies the stored choice before the
 * first render, so a reload does not flash the default look.
 */
import { useLayoutEffect } from 'react';
import { useStore, type Design, type ThemeChoice } from '../../state/store';

const darkQuery = () => window.matchMedia('(prefers-color-scheme: dark)');

export function applyAppearance(design: Design, theme: ThemeChoice): void {
  const dark = theme === 'dark' || (theme === 'system' && darkQuery().matches);
  document.documentElement.dataset.design = design;
  document.documentElement.dataset.theme = dark ? 'dark' : 'light';
}

export function useTheme(): void {
  const theme = useStore((st) => st.ui.theme);
  const design = useStore((st) => st.ui.design);
  useLayoutEffect(() => {
    const media = darkQuery();
    const apply = () => applyAppearance(design, theme);
    apply();
    media.addEventListener('change', apply);
    return () => media.removeEventListener('change', apply);
  }, [design, theme]);
}
