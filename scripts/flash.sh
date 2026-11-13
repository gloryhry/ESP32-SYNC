#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
port="${1:?Usage: scripts/flash.sh /dev/ttyACM0 [flash|monitor|reset-network]}"
action="${2:-flash}"
idf_image='espressif/idf:v5.5.5@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2'
if [[ ! -c "$port" ]]; then echo "Not a serial device: $port" >&2; exit 1; fi
case "$action" in
  flash) command=(idf.py -p "$port" flash) ;;
  monitor) command=(idf.py -p "$port" monitor) ;;
  reset-network) command=(python -m esptool --chip esp32c3 --port "$port" erase_region 0x9000 0x6000) ;;
  *) echo 'Action must be flash, monitor, or reset-network' >&2; exit 1 ;;
esac
tty_options=()
if [[ -t 0 && -t 1 ]]; then tty_options=(-it); fi
exec docker run --rm "${tty_options[@]}" --user "$(id -u):$(id -g)" \
  --group-add "$(stat -Lc '%g' "$port")" --device "$port:$port" \
  -e IDF_TARGET=esp32c3 -v "$project_dir:/project" -w /project "$idf_image" "${command[@]}"
