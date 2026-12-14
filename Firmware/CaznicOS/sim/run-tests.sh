#!/usr/bin/env bash
# Builds the core with the host port and runs all C test suites (PLAN §10.1).
#   sim/run-tests.sh            Debug build in sim/out/host
#   sim/run-tests.sh --asan     AddressSanitizer + UndefinedBehaviorSanitizer build in sim/out/asan
#   sim/run-tests.sh --build    build only (used by tools/*.mjs to get caznic-tool)
set -euo pipefail
cd "$(dirname "$0")"

build_dir="out/host"
cmake_args=(-G Ninja -DCMAKE_BUILD_TYPE=Debug)
run_tests=1
for arg in "$@"; do
  case "$arg" in
    --asan) build_dir="out/asan"; cmake_args+=(-DCAZNIC_SANITIZE=ON) ;;
    --build) run_tests=0 ;;
    *) echo "unknown option: $arg" >&2; exit 2 ;;
  esac
done

cmake -S . -B "$build_dir" "${cmake_args[@]}" > /dev/null
# -k 0: report every file that does not compile, not only the first.
cmake --build "$build_dir" -- -k 0
if [[ $run_tests == 1 ]]; then
  ctest --test-dir "$build_dir" --output-on-failure
fi
