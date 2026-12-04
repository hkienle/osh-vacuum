#!/usr/bin/env bash
# Converts the test modules of test_vm.c (sim/tests/vm/*.wat) to the checked-in *.wasm. Run it after changing a .wat;
# the C build and ctest never run Node. Needs Node (npx fetches wabt 1.0.39 once).
#
# Bulk memory, reference types and SIMD are off for every module but r_bulk_memory, so a slip in a .wat fails here
# instead of being refused by the VM: the modules stay within what the SDK's -mcpu=mvp build produces (R6).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
for wat in "$here"/*.wat; do
  name="$(basename "$wat" .wat)"
  flags=(--disable-bulk-memory --disable-reference-types --disable-simd)
  [[ $name == r_bulk_memory ]] && flags=()
  npx --yes -p wabt@1.0.39 wat2wasm "${flags[@]}" -o "$here/$name.wasm" "$wat"
  echo "sim/tests/vm/build.sh: $name.wasm ($(wc -c < "$here/$name.wasm" | tr -d ' ') bytes)"
done
