/** Drive the physical LED bar during the setup wizard LEDs step. */
export function sendLedBarPreview(
  sendMessage: (message: object) => void,
  active: boolean,
  percent: number,
): void {
  const clamped = Math.max(0, Math.min(100, Math.round(percent)));
  sendMessage({ command: 'led_preview', active, percent: clamped });
}
