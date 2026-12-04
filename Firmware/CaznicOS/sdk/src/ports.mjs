// ports.mjs – src/cz_ports.h, generated from driver.json (M23 contract §2.6): the package id and version, the period
// and the index of every input, output and parameter, in manifest order. The C back end hand-writes the same format
// for its fixtures, so the text is pinned line by line.

const ID = /^[a-z][a-z0-9_]{1,23}$/;
const NAME = /^[a-z][a-z0-9_]*$/;

function list(manifest, key) {
  const v = manifest[key] ?? [];
  if (!Array.isArray(v)) throw new Error(`"${key}" must be an array`);
  return v.map((item, k) => {
    if (typeof item?.id !== 'string' || !NAME.test(item.id)) throw new Error(`${key}[${k}].id must match [a-z][a-z0-9_]*`);
    return item.id;
  });
}

/**
 * The text of src/cz_ports.h for a parsed manifest. Throws on what the header cannot be made from (a missing id,
 * version or period_ms, a bad port id); every other manifest rule is checked elsewhere.
 * @param {Record<string, any>} manifest
 * @returns {string}
 */
export function generatePortsHeader(manifest) {
  if (!manifest || typeof manifest !== 'object' || Array.isArray(manifest)) throw new Error('the manifest must be an object');
  if (typeof manifest.id !== 'string' || !ID.test(manifest.id)) throw new Error('"id" must match [a-z][a-z0-9_]{1,23}');
  if (typeof manifest.version !== 'string' || !/^[0-9A-Za-z.+-]+$/.test(manifest.version)) {
    throw new Error('"version" must be a semantic version');
  }
  if (!Number.isInteger(manifest.period_ms)) throw new Error('"period_ms" must be an integer');
  const inputs = list(manifest, 'inputs');
  const outputs = list(manifest, 'outputs');
  const params = list(manifest, 'params');
  const lines = [
    '// cz_ports.h – generated from driver.json by caznic-driver build; do not edit.',
    '#pragma once',
    `#define CZ_PACKAGE_ID "${manifest.id}"`,
    `#define CZ_PACKAGE_VERSION "${manifest.version}"`,
    `#define CZ_PERIOD_MS ${manifest.period_ms}`,
    `#define CZ_NUM_IN ${inputs.length}`,
    `#define CZ_NUM_OUT ${outputs.length}`,
    `#define CZ_NUM_PARAM ${params.length}`,
    ...inputs.map((id, k) => `#define CZ_IN_${id.toUpperCase()} ${k}`),
    ...outputs.map((id, k) => `#define CZ_OUT_${id.toUpperCase()} ${k}`),
    ...params.map((id, k) => `#define CZ_PARAM_${id.toUpperCase()} ${k}`),
  ];
  return `${lines.join('\n')}\n`;
}
