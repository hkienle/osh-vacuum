#!/usr/bin/env bash
# Builds the WebAssembly simulator (PLAN §7.9) with Emscripten: sim/js/wasm/caznic-sim.{mjs,wasm}, the firmware core
# with the host port, loaded by @caznic/sim, and sim/js/wasm/caznic-gfx.mjs, the display screens for the app's mirror
# and preview (@caznic/sim/gfx). Needs emcmake on the PATH (brew install emscripten, or emsdk).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
sim="$(dirname "$here")"
out="$sim/out/wasm"

if ! command -v emcmake >/dev/null 2>&1; then
  echo "sim/wasm/build.sh: emcmake not found. Install Emscripten (brew install emscripten, or emsdk) and retry." >&2
  exit 1
fi

generator=()
command -v ninja >/dev/null 2>&1 && generator=(-G Ninja)

emcmake cmake -S "$sim" -B "$out" "${generator[@]}" -DCMAKE_BUILD_TYPE=Release >/dev/null
cmake --build "$out" --target caznic-sim caznic-gfx
echo "sim/wasm/build.sh: wrote sim/js/wasm/caznic-sim.mjs, caznic-sim.wasm and caznic-gfx.mjs"
