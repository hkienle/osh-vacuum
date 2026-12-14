/**
 * Every fixed explanatory text of the UI, in one place so wording is reviewed together (PLAN §9.9).
 * Rules: at most two sentences, no flavour text, plain English. Parameter and port texts come from the device catalog.
 */
export const INFO = {
  preview: 'The device runs your edits live, but they are not stored. Apply stores them; without Apply the device returns to the stored configuration 10 s after the app disconnects.',
  apply: 'Stores the working configuration on the device and makes it the one that runs at power-on.',
  revert: 'Drops the unsaved changes; the device runs the stored configuration again. Undo brings them back.',
  safeMode: 'Safe mode: no configuration runs. Fix or switch the configuration, then restart the device normally (Device panel → Firmware).',
  outputsArmed: 'During a preview the motor and brush stay off until armed. Arming lasts until Apply, Revert or disconnect.',
  outputsArmedLasts: 'It lasts until Apply, Revert or disconnect.',
  stop: 'Stops motor and brush at once and keeps them off until released. Works from any connection.',

  connectUsb: 'Needs a USB-C cable and a Chromium-based browser (Chrome, Edge, Opera) or the desktop app.',
  connectBle: 'Needs Bluetooth and a Chromium-based browser or the desktop app. The device advertises as Caznic-XXXX.',
  connectFlash: 'Installs CaznicOS on an ESP32-S3 over USB. Stored configurations are kept unless you choose to erase.',
  simulator: 'Runs the real CaznicOS core in the app, with a virtual board and fake Qwiic devices.',

  protectCurrent: 'The motor is switched off when the current stays above this limit for longer than "Peaks allowed for". The board measures it with the power monitor.',
  protectPeak: 'Above this current the motor is switched off at once: the power monitor checks every millisecond. Starting motors draw more for a moment; short circuits draw far more.',
  protectPeakMs: 'How long the current may stay between the current limit and the peak limit, e.g. while the motor starts. 0 switches off at the current limit at once.',
  protectCells: 'Number of battery cells in series. Auto detects it from the voltage at power-on.',
  protectCellMin: 'The motor stops when a cell falls below this voltage, to protect the battery.',
  protectTemp: 'The motor stops when the temperature probe reads above this value.',
  sleepAfter: 'The device sleeps after this long without motor activity or button presses. 0 = never.',
  bleMode: 'Always: anyone nearby can connect. Button: visible for 2 minutes after PLUS and MINUS are held together for 2 seconds, or, with a display that shows the device menu, after its row Bluetooth visible; a connection made then stays. Off: USB only.',
  deviceName: 'Also the Bluetooth name.',

  mcp: 'AI tools connect to this address and can do everything the app can. Changes show up here live and can be undone.',
  followAi: 'Switches to the tab an AI is working in, so you see each change.',
} as const;

/** Custom blocks (code packages, M23): the source note, the timing of code logic and code nodes' errors in words. */
export const NO_SOURCE = 'The source is not on this computer. Import the package file to see it.';

/** Code logic computes from the inputs of one tick and its outputs reach the graph at the next (M23 contract §2.10). */
export function logicTiming(periodMs: number): string {
  return `updates every ${periodMs} ms, one step behind`;
}

/** Node error codes of code blocks: a short badge and one line on what happened and what the device does. */
export const CODE_ERRORS: Record<string, { label: string; text: string }> = {
  trap: { label: 'crashed', text: 'Its code crashed. The device starts it again after 5 s.' },
  budget: { label: 'too slow', text: 'Its code took longer than its limit for one step. The device starts it again after 5 s.' },
  stopped: { label: 'stopped', text: 'Its code failed three times in a row, so the device stopped it until the configuration changes.' },
};

export const LABEL = {
  tabs: { dashboard: 'Dashboard', configuration: 'Configuration', settings: 'Settings' },
  transports: { usb: 'USB', ble: 'Bluetooth', sim: 'Simulator' },
  sources: { you: 'YOU', ai: 'AI', device: 'DEVICE', app: 'APP' },
} as const;
