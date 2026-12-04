// index.mjs – @caznic/sdk: building code packages (proposal §1.6, M23 contract §2.4–§2.6). Importing it is cheap: the
// compiler (@yowasp/clang, about 100 MB) loads on the first buildPackage call.
export { buildPackage, parseDiagnostics, CFLAGS, LDFLAGS } from './build.mjs';
export { generatePortsHeader } from './ports.mjs';
export { packBundle, unpackBundle, BUNDLE_FILE, BUNDLE_FILES_MAX, BUNDLE_TEXT_MAX, MANIFEST_MAX } from './bundle.mjs';
export { checkModule, IMPORT_TYPES, EXPORT_TYPES, WASM_MAX } from './wasm-rules.mjs';
export { sha256Hex } from './sha256.mjs';
