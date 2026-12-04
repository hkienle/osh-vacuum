/** The firmware bundled with the app vs. the one on the device, and flashing it (PLAN §7.8). */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { Empty } from './common';
import { closeSession } from './connection';
import { getSession } from '../../device/session';
import { getProvider } from '../../device/transports';
import { AppError } from '../../protocol/errors';
import { getState } from '../../state/store';
import { askUser } from '../../state/confirm';
import type { DeviceHint, FlashProgress } from '../../platform';
import { compareVersions } from '../../model/version';
import { useFlash } from '../../state/flash';

/**
 * The board to flash. Where the app lists USB boards itself (desktop) a given port must be one of them, so a caller
 * cannot point the flasher at some other serial device. In the browser the system chooser picks the port.
 */
async function flashTarget(port: string | undefined): Promise<DeviceHint | undefined> {
  const provider = getProvider('usb');
  if (!port) return undefined;
  if (!provider?.list) throw new AppError('unsupported', 'In the browser the port is chosen in the system dialog');
  const board = (await provider.list()).find((b) => b.id === port);
  if (!board) throw new AppError('not_found', `"${port}" is not a connected ESP32-S3 board. Call connection_list with transport "usb".`);
  return board;
}

export const firmwareCommands = {
  info: defineCommand({
    name: 'firmware.info',
    title: 'Firmware versions',
    description: 'The firmware version bundled with this app and the one running on the connected device.',
    input: Empty,
    needs: 'none',
    readOnly: true,
    run: async (ctx) => {
      const manifest = await ctx.platform.flasher?.manifest();
      const device = getState().device.hello;
      return {
        bundled: manifest?.version ?? null,
        device: device?.fw ?? null,
        // only a newer bundled version is an update; a device ahead of the app needs an app update instead
        update_available: Boolean(manifest && device && compareVersions(manifest.version, device.fw) > 0),
        flashing: ctx.platform.flasher?.availability() ?? { ok: false, reason: 'This app cannot flash firmware' },
      };
    },
  }),

  flash: defineCommand({
    name: 'firmware.flash',
    title: 'Flash firmware',
    description: 'Writes the bundled firmware to an ESP32-S3 over USB. The user confirms in the app. erase=true also wipes stored configurations.',
    input: z.object({ erase: z.boolean().default(false), port: z.string().optional().describe('Desktop: port id from connection_list') }),
    needs: 'none',
    destructive: true,
    run: async (ctx, input) => {
      const flasher = ctx.platform.flasher;
      if (!flasher) throw new AppError('unsupported', 'This app cannot flash firmware');
      const availability = flasher.availability();
      if (!availability.ok) throw new AppError('unsupported', availability.reason ?? 'Flashing is not available here');
      const manifest = await flasher.manifest();
      if (!manifest) throw new AppError('not_found', 'No firmware is bundled with this app');
      const board = await flashTarget(input.port);

      // In the app the flash flow itself is the confirmation; anything else (an AI) must be confirmed by the user here.
      const where = board ? ` Board: ${board.detail ?? board.label}.` : '';
      const ok = ctx.source === 'you' || await askUser({
        title: input.erase ? `Erase and flash CaznicOS ${manifest.version}?` : `Flash CaznicOS ${manifest.version}?`,
        body: (input.erase
          ? 'The whole flash is erased: stored configurations, installed drivers and device settings are lost.'
          : 'Stored configurations, installed drivers and device settings are kept.') + where,
        confirm: input.erase ? 'Erase and flash' : 'Flash',
        danger: input.erase,
        requestedBy: ctx.source,
      });
      if (!ok) throw new AppError('cancelled', 'Cancelled');

      // Flashing needs the USB port: a session over it closes the normal way. A Bluetooth session stays and
      // reconnects by itself once the device has restarted.
      if (getSession()?.kind === 'usb') await closeSession();
      useFlash.setState({ dialog: true, running: true, progress: null, error: null });
      try {
        await flasher.flash({ erase: input.erase, ...(board ? { hint: board } : {}) }, (progress: FlashProgress) => useFlash.setState({ progress }));
        useFlash.setState({ running: false, progress: { stage: 'done', fraction: 1 } });
        return { version: manifest.version };
      } catch (error) {
        useFlash.setState({ running: false, error: (error as Error).message });
        throw error;
      }
    },
    summarize: (_input, result) => result.version,
    describe: (_input, result) => result.version,
  }),
};
