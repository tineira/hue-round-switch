#!/usr/bin/env bash
# Builds and runs the host tests (plain C++, no board). Run from anywhere.
# Needs g++ (or set CXX). CI runs this in build.yml's compile job.
# test_wifi_list opens the console's sealed test vectors with OpenSSL (libcrypto, headers from
# libssl-dev): the board uses mbedTLS for the same three primitives.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
for t in test_json test_font test_fill_dim test_usb_line test_wifi_join test_wifi_list; do
  out="${TMPDIR:-/tmp}/hue-round-host-$t"
  libs=()
  if [ "$t" = test_wifi_list ]; then
    libs=(-lcrypto)
  fi
  "${CXX:-g++}" -std=gnu++17 -g -O1 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
    -Wno-deprecated-declarations \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$here/stubs" -I "$here" -I "$root" \
    "$here/$t.cpp" -o "$out" "${libs[@]}"
  "$out"
done
