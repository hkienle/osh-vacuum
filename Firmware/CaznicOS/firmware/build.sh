#!/usr/bin/env bash
# Builds the CaznicOS firmware with ESP-IDF 6.0.1 (EIM install, as in the other ESP-IDF projects of this repository).
#
#   ./build.sh                  build
#   ./build.sh flash [port]     build and flash (port: the first /dev/cu.usbmodem* if not given)
#   ./build.sh monitor [port]   serial monitor of the USB port (the log console is UART0 on J40)
#   ./build.sh size             size report of the last build
#
# Without EIM, an ESP-IDF checkout at $IDF_PATH (export.sh) works too. Then "npm run firmware:copy" puts the images
# and their manifest into the web and desktop apps.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"

ACTIVATE="$HOME/.espressif/tools/activate_idf_v6.0.1.sh"

# Loads the EIM environment without sourcing its interactive script (it prints and changes the prompt).
load_eim() {
  while IFS= read -r line || [[ -n "$line" ]]; do
    [[ -z "$line" || "$line" != *=* ]] && continue
    local key="${line%%=*}" value="${line#*=}"
    case "$key" in
      SYSTEM_PATH) continue ;;
      PATH) export PATH="${value}:${PATH}" ;;
      *) export "${key}=${value}" ;;
    esac
  done < <(sh "$ACTIVATE" -e)
}

if [[ -f "$ACTIVATE" ]]; then
  load_eim
  idf() { "$IDF_PYTHON_ENV_PATH/bin/python" "$IDF_PATH/tools/idf.py" "$@"; }
elif [[ -n "${IDF_PATH:-}" && -f "$IDF_PATH/export.sh" ]]; then
  # shellcheck source=/dev/null
  . "$IDF_PATH/export.sh" >/dev/null
  idf() { idf.py "$@"; }
else
  echo "ESP-IDF 6.0.1 not found: install it with EIM or set IDF_PATH." >&2
  exit 1
fi

board_port() {
  local port="${1:-$(ls /dev/cu.usbmodem* 2>/dev/null | head -1)}"
  [[ -n "$port" ]] || { echo "No board found (/dev/cu.usbmodem*). Connect it over USB." >&2; exit 1; }
  echo "$port"
}

[[ -f sdkconfig ]] || idf set-target esp32s3
case "${1:-build}" in
  build) idf build ;;
  flash) idf -p "$(board_port "${2:-}")" build flash ;;
  monitor) idf -p "$(board_port "${2:-}")" monitor ;;
  size) idf size ;;
  *) echo "usage: $0 [build | flash [port] | monitor [port] | size]" >&2; exit 2 ;;
esac
