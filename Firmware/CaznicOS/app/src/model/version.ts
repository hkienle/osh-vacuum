/**
 * Firmware version order, as semver has it: the numbers part by part, a pre-release ("0.2.0-rc.1") before its release,
 * build metadata ("+3f2a") ignored. A leading "v" is allowed.
 */
export function compareVersions(a: string, b: string): number {
  const [numsA, preA] = parse(a);
  const [numsB, preB] = parse(b);
  for (let k = 0; k < Math.max(numsA.length, numsB.length); k++) {
    const d = (numsA[k] ?? 0) - (numsB[k] ?? 0);
    if (d !== 0) return Math.sign(d);
  }
  if (preA === preB) return 0;
  if (!preA) return 1;
  if (!preB) return -1;
  return preA < preB ? -1 : 1;
}

function parse(version: string): [number[], string] {
  const plain = version.trim().replace(/^v/i, '').split('+')[0] ?? '';
  const dash = plain.indexOf('-');
  const core = dash < 0 ? plain : plain.slice(0, dash);
  return [core.split('.').map((n) => Number.parseInt(n, 10) || 0), dash < 0 ? '' : plain.slice(dash + 1)];
}
