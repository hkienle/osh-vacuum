/** Joins class names, skipping falsy entries: cx(s.button, primary && s.primary). */
export function cx(...names: (string | false | null | undefined)[]): string {
  return names.filter(Boolean).join(' ');
}
