/** The firmware bundled with the app vs. the one on the device, and flashing it (PLAN §7.8). */
import { z } from 'zod';
import { defineCommand } from '../registry';
import { Empty } from './common';
import { getSession } from '../../device/session';
import { AppError } from '../../protocol/errors';
import { getState, patch } from '../../state/store';
import { askUser } from '../../state/confirm';
import type { FlashProgress } from '../../platform';
import { useFlash } from '../../state/flash';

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
        update_available: Boolean(manifest && device && manifest.version !== device.fw),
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

      // In the app the flash flow itself is the confirmation; anything else (an AI) must be confirmed by the user here.
      const ok = ctx.source === 'you' || await askUser({
        title: input.erase ? `Erase and flash CaznicOS ${manifest.version}?` : `Flash CaznicOS ${manifest.version}?`,
        body: input.erase
          ? 'The whole flash is erased: stored configurations, installed drivers and device settings are lost.'
          : 'Stored configurations, installed drivers and device settings are kept.',
        confirm: input.erase ? 'Erase and flash' : 'Flash',
        danger: input.erase,
        requestedBy: ctx.source,
      });
      if (!ok) throw new AppError('cancelled', 'Cancelled');

      // The port is needed for flashing; a running session on it must close first.
      if (getSession()?.kind === 'usb') await getSession()!.disconnect();
      patch('connection', { status: 'idle' });
      useFlash.setState({ running: true, progress: null, error: null });
      try {
        const hint = input.port ? { id: input.port, label: input.port } : undefined;
        await flasher.flash({ erase: input.erase, ...(hint ? { hint } : {}) }, (progress: FlashProgress) => useFlash.setState({ progress }));
        useFlash.setState({ running: false, progress: { stage: 'done', fraction: 1 } });
        return { version: manifest.version };
      } catch (error) {
        useFlash.setState({ running: false, error: (error as Error).message });
        throw error;
      }
    },
    summarize: (_input, result) => result.version,
  }),
};
