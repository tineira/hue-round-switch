#!/usr/bin/env bash
# Builds and runs the host tests (plain C++, no board). Run from anywhere.
# Needs g++ (or set CXX). CI runs this in build.yml's compile job.
# test_wifi_list opens the console's sealed test vectors with OpenSSL (libcrypto, headers from
# libssl-dev): the board uses mbedTLS for the same three primitives.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
# test_wifi_list runs twice: with the P2-2 erase policy on (the release value) and off.
for t in test_json test_font test_fill_dim test_unconfirmed test_sides test_side_state test_sea test_battery test_power test_usb_line test_wifi_tx test_restart_offer test_wifi_ap_time test_wifi_join test_wifi_list:1 test_wifi_list:0; do
  name="${t%%:*}"
  out="${TMPDIR:-/tmp}/hue-round-host-${t/:/-}"
  extra=()
  if [ "$name" = test_wifi_list ]; then
    extra=(-DWIFI_ERASE_DROPPED_WITHOUT_SAME_ROLE="${t##*:}" -lcrypto)
  fi
  "${CXX:-g++}" -std=gnu++17 -g -O1 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
    -Wno-deprecated-declarations \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$here/stubs" -I "$here" -I "$root" \
    "$here/$name.cpp" -o "$out" "${extra[@]}"
  "$out"
done
