#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
export XDG_CONFIG_HOME="$scratch/config" SDL_AUDIODRIVER=dummy
mkdir -p "$XDG_CONFIG_HOME/chinamp"
g++ -std=c++17 -O2 -Wall -Wextra tests/session-integration.cpp -lX11 -o "$scratch/check-session"
ffmpeg -v error -f lavfi -i 'sine=frequency=440:duration=10' "$scratch/first.wav"
cp "$scratch/first.wav" "$scratch/second.wav"
printf '#EXTM3U\n%s\n%s\n' "$scratch/first.wav" "$scratch/second.wav" > "$XDG_CONFIG_HOME/chinamp/playlist.m3u8"
state="$XDG_CONFIG_HOME/chinamp/state.conf"
cat > "$state" <<STATE
chinamp-state 1
audio 192000 63 1 0 0 0 1 4
eq -2 1 2 3 0 0 0 0 0 0 0
panels 1 1 1 1 1 1
scopes 1 1 120 580 610 257
windows 64 80 520 190 120 298 520 257 650 85 520 360
scroll 0
track 1 3.5 "$scratch/second.wav"
loop 1 1 1 6 0
played "$scratch/first.wav"
STATE
export CHINAMP_SESSION_SCRATCH="$scratch"
xvfb-run -a -s '-screen 0 1280x1024x24' bash -c '
    set -e
    "$CHINAMP_PLAYER_BIN" >"$CHINAMP_SESSION_SCRATCH/player.log" 2>&1 &
    app=$!
    trap "kill $app 2>/dev/null || true; wait $app 2>/dev/null || true" EXIT
    if ! "$CHINAMP_SESSION_SCRATCH/check-session"; then
        cat "$CHINAMP_SESSION_SCRATCH/player.log" >&2
        exit 1
    fi
    wait "$app"
'
grep -Fx 'audio 96000 63 1 0 0 0 1 4' "$state"
grep -Fx 'eq -2 1 2 3 0 0 0 0 0 0 0' "$state"
grep -Fx 'gap 1' "$state"
grep -Fx 'scopes 1 1 120 580 610 200' "$state"
grep -Fx 'panel-sizing 1' "$state"
grep -Fx 'panels 1 1 1 1 1 1' "$state"
grep -Fx 'loop 1 1 1 6 0' "$state"
grep -Fx "played \"$scratch/first.wav\"" "$state"
grep -Fx "played \"$scratch/second.wav\"" "$state"
awk '$1=="track" && $2==1 && $3>3.51 && $3<4.65 { matched=1; print } END { exit !matched }' "$state"
