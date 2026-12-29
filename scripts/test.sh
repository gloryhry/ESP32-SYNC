#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
mkdir -p build-host
cc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -g \
  -fsanitize=address,undefined -I main main/sync_core.c tests/test_core.c -o build-host/test_core
./build-host/test_core
for core in 0 1; do
  for seeker in 0 1; do
    cc -std=c11 -D_POSIX_C_SOURCE=200809L -DCONFIG_SYNC_BOARD_CORE="$core" -DCONFIG_SYNC_SEEKER_TIME_PACKET="$seeker" \
      -Wall -Wextra -Werror -g -fsanitize=address,undefined \
      -I tests/output_stubs -I tests/stubs -I main \
      main/sync_core.c tests/test_output.c -o "build-host/test_output_$seeker"
    "./build-host/test_output_$seeker"
  done
done
cc -std=c11 -Wall -Wextra -Werror -g \
  -fsanitize=address,undefined -I tests/settings_stubs -I main \
  main/settings.c main/app_main.c tests/test_settings.c -o build-host/test_settings
./build-host/test_settings
for core in 0 1; do
  for power in 34 60; do
    cc -std=c11 -D_POSIX_C_SOURCE=200809L -DCONFIG_SYNC_BOARD_CORE="$core" -DCONFIG_SYNC_WIFI_TX_POWER_QDBM="$power" \
      -Wall -Wextra -Werror -g -fsanitize=address,undefined \
      -I tests/network_stubs -I main main/sync_core.c tests/test_network.c \
      -o "build-host/test_network_$power"
    "./build-host/test_network_$power"
    cc -std=c11 -DCONFIG_SYNC_BOARD_CORE="$core" -DCONFIG_SYNC_WIFI_TX_POWER_QDBM="$power" \
      -Wall -Wextra -Werror -g -fsanitize=address,undefined \
      -I tests/network_stubs tests/test_ap_probe.c -o "build-host/test_ap_probe_$power"
    "./build-host/test_ap_probe_$power"
  done
done
node --check main/web/app.js
node tests/test_time.cjs
node tests/test_led_ui.cjs
python3 tests/test_package_firmware.py
