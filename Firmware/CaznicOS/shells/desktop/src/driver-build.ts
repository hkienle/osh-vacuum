/**
 * Builds code packages in the webview (M23): the SDK's clang and wasm-ld run as WebAssembly, so a build needs no
 * native toolchain. The SDK and the toolchain's resources (about 100 MB) load on the first build only, from their
 * own chunks, so the app starts without them.
 */
import type { DriverBuild, PackageFiles } from '@caznic/app';

let sdk: Promise<typeof import('@caznic/sdk')> | null = null;

export async function buildDriver(files: PackageFiles): Promise<DriverBuild> {
  const t0 = performance.now();
  try {
    sdk ??= import('@caznic/sdk');
    const { buildPackage } = await sdk;
    return await buildPackage(files);
  } catch (e) {
    // A failed chunk or resource load is retried on the next build; the editor shows the reason like a compiler error.
    sdk = null;
    const msg = e instanceof Error ? e.message : String(e);
    return {
      ok: false,
      manifest: files['driver.json'] ?? '',
      portsHeader: '',
      diagnostics: [{ file: 'toolchain', severity: 'error', msg: `the compiler could not be loaded: ${msg}` }],
      log: '',
      ms: Math.round(performance.now() - t0),
    };
  }
}
