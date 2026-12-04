#!/usr/bin/env bash
# Builds sim/tests/test_vm.c with Emscripten as a Node program and runs it (M23 contract §3 B): the code-block VM
# inside the 32-bit build the WebAssembly simulator uses. Fails when a test fails or when the interpreter runs slower
# than 20 M instructions/s under Node. Needs emcmake (brew install emscripten, or emsdk) and node on the PATH.
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
sim="$(dirname "$here")"
out="$sim/out/wasm-tests"
min_speed=20  # M instructions/s

for tool in emcmake node; do
  if ! command -v "$tool" >/dev/null 2>&1; then
    echo "sim/wasm/test-vm.sh: $tool not found." >&2
    exit 1
  fi
done

generator=()
command -v ninja >/dev/null 2>&1 && generator=(-G Ninja)

emcmake cmake -S "$sim" -B "$out" "${generator[@]}" -DCMAKE_BUILD_TYPE=Release -DCAZNIC_EM_TESTS=ON >/dev/null
cmake --build "$out" --target test_vm

log="$out/test_vm.log"
node "$out/test_vm.js" | tee "$log"

speed="$(sed -n 's/^test_vm: speed \([0-9]*\) M instructions.*/\1/p' "$log")"
if [[ -z $speed ]]; then
  echo "sim/wasm/test-vm.sh: test_vm printed no speed line" >&2
  exit 1
fi
if (( speed < min_speed )); then
  echo "sim/wasm/test-vm.sh: $speed M instructions/s under Node, below $min_speed" >&2
  exit 1
fi
echo "sim/wasm/test-vm.sh: passed, $speed M instructions/s under Node"
