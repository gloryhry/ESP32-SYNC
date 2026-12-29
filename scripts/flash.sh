#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/board.sh"
port="${1:?Specify the serial device}"
action="${2:-flash}"
[[ $# -le 2 ]] || exit 2
package="$project_dir/dist/$board/$profile"
mounts=()
case "$action" in
  flash)
    python3 "$project_dir/scripts/verify_package.py" "$package" "$board" "$profile"
    mounts=(-v "$package:/fw:ro" -w /fw)
    app=esp32_sync
    if [[ $profile == ap-probe ]]; then app=esp32_sync_ap_probe; fi
    command=(python -m esptool --chip esp32c3 -p "$port" -b 460800 write_flash
             0x0 bootloader.bin 0x8000 partition-table.bin 0x10000 "$app.bin") ;;
  monitor) command=(python /monitor.py "$port") ;;
  reset-network)
    [[ $profile == production ]] || exit 2
    command=(python -m esptool --chip esp32c3 -p "$port" erase_region 0x9000 0x6000) ;;
  *) echo 'Action must be flash, monitor or reset-network' >&2; exit 2 ;;
esac
[[ -c "$port" ]] || { echo "Not a serial device: $port" >&2; exit 1; }
tty_options=()
if [[ -t 0 && -t 1 ]]; then tty_options=(-it); fi
exec docker run --rm "${tty_options[@]}" --user "$(id -u):$(id -g)" \
  --group-add "$(stat -Lc '%g' "$port")" --device "$port:$port" \
  -v "$project_dir/scripts/monitor.py:/monitor.py:ro" \
  "${mounts[@]}" "$idf_image" "${command[@]}"
