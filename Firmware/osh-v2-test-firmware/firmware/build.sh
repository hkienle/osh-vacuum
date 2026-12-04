#!/usr/bin/env bash
# Build (and optionally flash) osh-v2-test-firmware with ESP-IDF v6 (EIM install, same setup as AAT_001_01).
#   ./build.sh            build
#   ./build.sh flash      build + flash (port auto-detected)
#   ./build.sh flash /dev/cu.usbmodem1101
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

ACTIVATE="$HOME/.espressif/tools/activate_idf_v6.0.1.sh"
if [[ -f "$ACTIVATE" ]]; then
  while IFS= read -r line || [[ -n "$line" ]]; do
    [[ -z "$line" || "$line" != *=* ]] && continue
    key="${line%%=*}"; value="${line#*=}"
    case "$key" in
      SYSTEM_PATH) continue ;;
      PATH) export PATH="${value}:${PATH}" ;;
      *) export "${key}=${value}" ;;
    esac
  done < <(sh "$ACTIVATE" -e)
  idf() { "$IDF_PYTHON_ENV_PATH/bin/python" "$IDF_PATH/tools/idf.py" "$@"; }
else
  IDF_PATH="${IDF_PATH:-$HOME/.espressif/v6.0.1/esp-idf}"
  # shellcheck source=/dev/null
  . "$IDF_PATH/export.sh"
  idf() { idf.py "$@"; }
fi

[[ -f sdkconfig ]] || idf set-target esp32s3
if [[ "${1:-}" == "flash" ]]; then
  PORT="${2:-$(ls /dev/cu.usbmodem* 2>/dev/null | head -1)}"
  [[ -n "$PORT" ]] || { echo "keine Platine gefunden (/dev/cu.usbmodem*)" >&2; exit 1; }
  idf -p "$PORT" build flash
else
  idf build
fi
