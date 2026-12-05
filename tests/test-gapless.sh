#!/usr/bin/env bash
set -euo pipefail
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

# Neither track ends on a 512-frame SDL callback boundary.
ffmpeg -hide_banner -loglevel error -f lavfi \
    -i 'aevalsrc=0.25|0.25:s=44100,atrim=end_sample=10001' "$tmp/first.flac"
ffmpeg -hide_banner -loglevel error -f lavfi \
    -i 'aevalsrc=-0.5|-0.5:s=44100,atrim=end_sample=16003' "$tmp/second.flac"

printf 'This file contains no audio.\n' > "$tmp/damaged.wav"
CHINAMP_GAPLESS_FIRST="$tmp/first.flac" CHINAMP_GAPLESS_SECOND="$tmp/second.flac" \
    CHINAMP_GAPLESS_DAMAGED="$tmp/damaged.wav" "$CHINAMP_PLAYER_BIN" --self-test
