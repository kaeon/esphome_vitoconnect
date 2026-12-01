#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
TEST="$ROOT/tests/optolink"
SRC="$ROOT/components/vitoconnect"
BIN="$(mktemp)"
trap 'rm -f "$BIN"' EXIT
# Build production transport/scheduler code against a deterministic UART stub.
# Override SANITIZERS= to run on hosts without sanitizer support.
SANITIZERS="${SANITIZERS--fsanitize=address,undefined -fno-omit-frame-pointer}"
# shellcheck disable=SC2086
"${CXX:-g++}" -std=c++17 -g -O1 -Wall -Wextra -Werror=deprecated-copy -Werror=cast-function-type -Werror=deprecated-declarations $SANITIZERS \
  -I"$TEST/stubs" -I"$SRC" "$TEST/test_optolink.cpp" \
  "$SRC/vitoconnect_datapoint.cpp" "$SRC/vitoconnect_optolinkDP.cpp" \
  "$SRC/vitoconnect_optolink.cpp" "$SRC/vitoconnect_optolinkKW.cpp" \
  "$SRC/vitoconnect_optolinkP300.cpp" "$SRC/vitoconnect.cpp" \
  "$SRC/number/vitoconnect_number.cpp" "$SRC/switch/vitoconnect_switch.cpp" -o "$BIN"
"$BIN"
