#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
bin="${CHINAMP_PLAYER_BIN:-./build/chinamp}"
if [[ ! -x "$bin" ]]; then echo "Build first: cmake -S . -B build && cmake --build build" >&2; exit 2; fi
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
g++ -std=c++17 -O2 -Wall -Wextra tests/dock-integration.cpp -lX11 -o "$tmp/check-docking"
export CHINAMP_PLAYER_BIN="$bin" CHINAMP_TEST_BIN="$tmp/check-docking" CHINAMP_TEST_HOME="$tmp/home"
xvfb-run -a -s '-screen 0 1280x1024x24' bash -c '
  set -euo pipefail
  export SDL_AUDIODRIVER=dummy XDG_CONFIG_HOME="$CHINAMP_TEST_HOME"
  mkdir -p "$XDG_CONFIG_HOME"
  "$CHINAMP_PLAYER_BIN" >/dev/null 2>"$CHINAMP_TEST_HOME/app.err" &
  pid=$!
  trap "kill $pid 2>/dev/null || true; wait $pid 2>/dev/null || true" EXIT
  "$CHINAMP_TEST_BIN"
'
