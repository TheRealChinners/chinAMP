#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
g++ -std=c++17 -O2 tests/loop-export.cpp -lX11 -o "$tmp/loop-export"
ffmpeg -y -hide_banner -loglevel error -f lavfi -i 'sine=frequency=440:duration=15' "$tmp/test audio.wav"
export CHINAMP_TEST_DIR="$tmp" CHINAMP_PLAYER_BIN="${CHINAMP_PLAYER_BIN:-./build/chinamp}"
xvfb-run -a -s '-screen 0 1280x900x24' bash -c '
  set -euo pipefail
  export HOME="$CHINAMP_TEST_DIR/home" SDL_AUDIODRIVER=dummy XDG_CONFIG_HOME="$CHINAMP_TEST_DIR/config"
  mkdir -p "$HOME" "$XDG_CONFIG_HOME"
  "$CHINAMP_PLAYER_BIN" "$CHINAMP_TEST_DIR/test audio.wav" >"$CHINAMP_TEST_DIR/app.log" 2>&1 &
  pid=$!
  trap "kill $pid 2>/dev/null || true; wait $pid 2>/dev/null || true" EXIT
  "$CHINAMP_TEST_DIR/loop-export"
  for i in $(seq 1 70); do
    wav=$(find "$HOME/Music/chinAMP Loops" -maxdepth 1 -name "*.wav" -print -quit 2>/dev/null || true)
    if [[ -n "$wav" ]]; then
      samples=$(ffprobe -v error -show_entries stream=bits_per_raw_sample -of default=noprint_wrappers=1:nokey=1 "$wav" || true)
      dur=$(ffprobe -v error -show_entries format=duration -of default=noprint_wrappers=1:nokey=1 "$wav")
      python3 - "$dur" <<"PY"
import sys
seconds=float(sys.argv[1])
assert .9 < seconds < 3.5, f"Expected a short exported loop, got {seconds} seconds"
PY
      echo "PASS: GUI A/B -> $wav, duration ${dur}s, bits=$samples"
      exit 0
    fi
    sleep .10
  done
  echo "Loop export failed or timed out" >&2
  cat "$CHINAMP_TEST_DIR/app.log" >&2
  exit 3
'
