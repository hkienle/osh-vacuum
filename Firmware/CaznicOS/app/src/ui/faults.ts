/** Fault codes of the safety layer (PLAN §3.8) as short names and one line on what clears them. */
const FAULTS: Record<string, { name: string; clears: string }> = {
  overcurrent: { name: 'Overcurrent', clears: 'Motor current exceeded the limit. Release the trigger, then press STOP · RESET.' },
  undervoltage: { name: 'Battery low', clears: 'Charge or replace the battery. Clears when the voltage recovers.' },
  overtemp: { name: 'Too hot', clears: 'Let the motor cool down. Clears when the temperature drops 10 °C below the limit.' },
  power_fault: { name: 'Power fault', clears: 'The power stage reported a fault. Check the motor wiring, then press STOP · RESET.' },
  rail_3v3: { name: 'Qwiic power', clears: 'The Qwiic 3.3 V rail is overloaded or shorted. Unplug devices to find the cause.' },
  rail_5v: { name: '5 V rail', clears: 'The 5 V rail is overloaded (LED strip?). Reduce brightness or the number of LEDs.' },
  tacho_lost: { name: 'No tacho', clears: 'The motor runs but reports no speed. Check the tacho wire or set the pulses per revolution to 0.' },
  link_lost: { name: 'Link lost', clears: 'The app disconnected during a preview; the device returned to the stored configuration.' },
};

export function faultLabel(code: string): { name: string; clears: string } {
  return FAULTS[code] ?? { name: code.replace(/_/g, ' '), clears: 'Press STOP · RESET when the cause is gone.' };
}
