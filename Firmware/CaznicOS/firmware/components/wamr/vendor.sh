#!/usr/bin/env bash
# Vendors the subset of WAMR (WebAssembly Micro Runtime) that CaznicOS code blocks use (proposal §1.4, M23):
# the fast interpreter, the loader, the common runtime and the shared utilities, at a pinned tag, with our patches.
#
#   ./vendor.sh            replace wasm-micro-runtime/ with a fresh copy of the tag plus patches/*.patch
#   ./vendor.sh --verify   build the same copy in a temporary directory and compare it with wasm-micro-runtime/
#
# Needs git and patch. The tag is checked against the pinned commit, so a moved tag fails instead of vendoring
# different code. README.caznic.md records why each path and patch is here.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
repo="https://github.com/bytecodealliance/wasm-micro-runtime"  # redirects to the wasm-micro-runtime organisation
tag="WAMR-2.4.6"
commit="0fa421193212b3fb45c7f59ec53662cc2851fcc7"
dest="$here/wasm-micro-runtime"

# Paths below the WAMR root, copied as they are. Directories are copied whole.
paths=(
  LICENSE
  core/config.h
  core/version.h
  core/iwasm/include/lib_export.h
  core/iwasm/include/wasm_c_api.h
  core/iwasm/include/wasm_export.h
  core/iwasm/common/arch/invokeNative_general.c
  core/iwasm/common/wasm_c_api_internal.h
  core/iwasm/common/wasm_exec_env.c
  core/iwasm/common/wasm_exec_env.h
  core/iwasm/common/wasm_loader_common.c
  core/iwasm/common/wasm_loader_common.h
  core/iwasm/common/wasm_memory.c
  core/iwasm/common/wasm_memory.h
  core/iwasm/common/wasm_native.c
  core/iwasm/common/wasm_native.h
  core/iwasm/common/wasm_runtime_common.c
  core/iwasm/common/wasm_runtime_common.h
  core/iwasm/common/wasm_shared_memory.h
  core/iwasm/common/wasm_suspend_flags.h
  core/iwasm/interpreter/wasm.h
  core/iwasm/interpreter/wasm_interp.h
  core/iwasm/interpreter/wasm_interp_fast.c
  core/iwasm/interpreter/wasm_loader.c
  core/iwasm/interpreter/wasm_loader.h
  core/iwasm/interpreter/wasm_opcode.h
  core/iwasm/interpreter/wasm_runtime.c
  core/iwasm/interpreter/wasm_runtime.h
  core/iwasm/aot/aot_runtime.h
  core/iwasm/compilation/aot.h
  core/shared/mem-alloc/ems
  core/shared/mem-alloc/mem_alloc.c
  core/shared/mem-alloc/mem_alloc.h
  core/shared/platform/include
  core/shared/utils/bh_assert.c
  core/shared/utils/bh_assert.h
  core/shared/utils/bh_atomic.h
  core/shared/utils/bh_bitmap.c
  core/shared/utils/bh_bitmap.h
  core/shared/utils/bh_common.c
  core/shared/utils/bh_common.h
  core/shared/utils/bh_hashmap.c
  core/shared/utils/bh_hashmap.h
  core/shared/utils/bh_leb128.c
  core/shared/utils/bh_leb128.h
  core/shared/utils/bh_list.c
  core/shared/utils/bh_list.h
  core/shared/utils/bh_log.c
  core/shared/utils/bh_log.h
  core/shared/utils/bh_platform.h
  core/shared/utils/bh_queue.h
  core/shared/utils/bh_vector.c
  core/shared/utils/bh_vector.h
  core/shared/utils/gnuc.h
  core/shared/utils/runtime_timer.h
)

verify=0
case "${1:-}" in
  "") ;;
  --verify) verify=1 ;;
  *) echo "usage: $0 [--verify]" >&2; exit 2 ;;
esac

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

git -c advice.detachedHead=false clone --quiet --depth 1 --branch "$tag" "$repo" "$work/src"
head="$(git -C "$work/src" rev-parse HEAD)"
if [[ "$head" != "$commit" ]]; then
  echo "vendor.sh: $tag is $head, expected $commit" >&2
  exit 1
fi

out="$work/out"
mkdir -p "$out"
for p in "${paths[@]}"; do
  mkdir -p "$out/$(dirname "$p")"
  cp -R "$work/src/$p" "$out/$p"
done
for patch in "$here"/patches/*.patch; do
  patch --quiet --no-backup-if-mismatch -p1 -d "$out" < "$patch"
done

if [[ $verify == 1 ]]; then
  if diff -r "$out" "$dest"; then
    echo "vendor.sh: wasm-micro-runtime/ matches $tag ($commit) plus patches"
    exit 0
  fi
  echo "vendor.sh: wasm-micro-runtime/ differs from $tag plus patches (see above)" >&2
  exit 1
fi

rm -rf "$dest"
cp -R "$out" "$dest"
count="$(ls "$here"/patches/*.patch | wc -l | tr -d ' ')"
echo "vendor.sh: wrote wasm-micro-runtime/ from $tag ($commit) with $count patch(es)"
