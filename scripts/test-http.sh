#!/usr/bin/env bash
set -euo pipefail
project_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
idf_image='espressif/idf:v5.5.5@sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2'
exec docker run --rm --user "$(id -u):$(id -g)" -v "$project_dir:/project" -w /project \
  --entrypoint /bin/bash "$idf_image" -c '
  set -e
  mkdir -p build-host
  for core in 0 1; do
    cc -DCONFIG_SYNC_BOARD_CORE="$core" -std=gnu11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -g \
      -fsanitize=address,undefined -I tests/stubs -I main -I /opt/esp/idf/components/json/cJSON \
      tests/test_http.c main/sync_core.c /opt/esp/idf/components/json/cJSON/cJSON.c -lm -o build-host/test_http
    ./build-host/test_http
  done'
