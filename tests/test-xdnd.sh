#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
g++ -std=c++17 -O2 -Wall -Wextra tests/xdnd-smoke.cpp -lX11 -o "$tmp/xdnd-smoke"
ffmpeg -nostdin -y -hide_banner -loglevel error \
  -f lavfi -i "sine=frequency=600:duration=20" "$tmp/drop with spaces.wav"
export CHINAMP_TEST_DIR="$tmp"
export CHINAMP_PLAYER_BIN="${CHINAMP_PLAYER_BIN:-./build/chinamp}"
if [[ ! -x "$CHINAMP_PLAYER_BIN" ]]; then CHINAMP_PLAYER_BIN="./build-test/chinamp"; fi
if [[ ! -x "$CHINAMP_PLAYER_BIN" ]]; then
  echo "Build the player first: cmake -S . -B build && cmake --build build" >&2
  exit 2
fi
xvfb-run -a bash <<'XVFB_TEST'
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
  state="$XDG_CONFIG_HOME/chinamp/state.conf"
  grep -Fx "track 0 0 \"$CHINAMP_TEST_DIR/drop with spaces.wav\"" "$state"

  cp "$CHINAMP_TEST_DIR/drop with spaces.wav" "$CHINAMP_TEST_DIR/play now.wav"
  "$CHINAMP_TEST_DIR/xdnd-smoke" "$CHINAMP_TEST_DIR/play now.wav" --player
  assert_player_track() {
    awk -v path="\"$CHINAMP_TEST_DIR/play now.wav\""       '$1=="track" && $2==1 && $3>0 && substr($0,index($0,"\""))==path {seen=1} END {exit !seen}' "$state"
  }
  assert_player_track
  for destination in docked grouped-playlist equalizer scopes; do
      name="$CHINAMP_TEST_DIR/$destination drop.wav"
      cp "$CHINAMP_TEST_DIR/drop with spaces.wav" "$name"
      "$CHINAMP_TEST_DIR/xdnd-smoke" "$name" "--$destination"
      grep -Fx "$name" "$XDG_CONFIG_HOME/chinamp/playlist.m3u8"
      assert_player_track
  done
  echo "PASS: dropping on the player starts playback and panel drops append"
XVFB_TEST
