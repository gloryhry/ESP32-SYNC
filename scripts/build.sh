#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
idf_image='espressif/idf:v5.5.5@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2'
exec docker run --rm --user "$(id -u):$(id -g)" \
  -e IDF_TARGET=esp32c3 -v "$project_dir:/project" -w /project "$idf_image" \
  bash -c 'idf.py build size && python scripts/check_iram.py && python scripts/package_firmware.py'
