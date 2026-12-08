#!/usr/bin/env bash
# Builds and runs the host tests (plain C++, no board). Run from anywhere.
# Needs g++ (or set CXX). CI runs this in build.yml's compile job.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/../.." && pwd)"
for t in test_json test_font test_fill_dim; do
  out="${TMPDIR:-/tmp}/hue-round-host-$t"
  "${CXX:-g++}" -std=gnu++17 -g -O1 -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I "$here/stubs" -I "$root" \
    "$here/$t.cpp" -o "$out"
  "$out"
done
