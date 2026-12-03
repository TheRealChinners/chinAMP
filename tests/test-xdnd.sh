#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
g++ -std=c++17 -O2 -Wall -Wextra tests/xdnd-smoke.cpp -lX11 -o "$tmp/xdnd-smoke"
ffmpeg -nostdin -y -hide_banner -loglevel error \
  -f lavfi -i "sine=frequency=600:duration=3" "$tmp/drop with spaces.wav"
export CHINAMP_TEST_DIR="$tmp"
export CHINAMP_PLAYER_BIN="${CHINAMP_PLAYER_BIN:-./build/chinamp}"
if [[ ! -x "$CHINAMP_PLAYER_BIN" ]]; then CHINAMP_PLAYER_BIN="./build-test/chinamp"; fi
if [[ ! -x "$CHINAMP_PLAYER_BIN" ]]; then
  echo "Build the player first: cmake -S . -B build && cmake --build build" >&2
  exit 2
fi
xvfb-run -a bash -c '
  set -euo pipefail
  export SDL_AUDIODRIVER=dummy
  export XDG_CONFIG_HOME="$CHINAMP_TEST_DIR/config"
  mkdir -p "$XDG_CONFIG_HOME"
  "$CHINAMP_PLAYER_BIN" > "$CHINAMP_TEST_DIR/chinamp.log" 2>&1 &
  player=$!
  trap "kill $player 2>/dev/null || true; wait $player 2>/dev/null || true" EXIT
  "$CHINAMP_TEST_DIR/xdnd-smoke" "$CHINAMP_TEST_DIR/drop with spaces.wav" || {
    echo "Player log:"
    cat "$CHINAMP_TEST_DIR/chinamp.log"
    exit 1
  }
  cp "$CHINAMP_TEST_DIR/drop with spaces.wav" "$CHINAMP_TEST_DIR/docked drop.wav"
  "$CHINAMP_TEST_DIR/xdnd-smoke" "$CHINAMP_TEST_DIR/docked drop.wav" --docked
  grep -Fx "$CHINAMP_TEST_DIR/docked drop.wav" "$XDG_CONFIG_HOME/chinamp/playlist.m3u8"
  grep -Fx "$CHINAMP_TEST_DIR/drop with spaces.wav" "$XDG_CONFIG_HOME/chinamp/playlist.m3u8"
  echo "PASS: playlist correctly saved dropped file with spaces"
'
