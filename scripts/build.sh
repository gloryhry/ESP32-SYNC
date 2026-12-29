#!/usr/bin/env bash
set -euo pipefail
source "$(dirname "$0")/board.sh"
[[ $# == 0 ]] || exit 2
exec docker run --rm --user "$(id -u):$(id -g)" \
  -e CCACHE_DIR=/tmp/esp32-sync-ccache \
  -e IDF_TARGET=esp32c3 -e board="$board" -e profile="$profile" \
  -v "$project_dir:/project" -w /project "$idf_image" bash -ec '
  build="/project/build-$board/$profile"
  src=/project
  args=()
  if [[ $profile == ap-probe ]]; then
    src=/project/diagnostics/softap
    args+=(--diagnostic)
  fi
  mkdir -p "$build"
  idf.py -C "$src" -B "$build" -D SYNC_BOARD="$board" -D SDKCONFIG="$build/sdkconfig" \
    -D SDKCONFIG_DEFAULTS="$src/sdkconfig.defaults;/project/boards/$board.defaults" build size
  if [[ $profile == production ]]; then python scripts/check_iram.py "$build"; fi
  python scripts/package_firmware.py --board "$board" --build-dir "$build" \
    --output-dir "dist/$board/$profile" "${args[@]}"'
