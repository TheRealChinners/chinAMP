#!/usr/bin/env bash
set -euo pipefail
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export SDL_AUDIODRIVER=dummy

printf 'This file contains no audio.\n' > "$tmp/damaged.wav"
for rate in 48000 96000 192000; do
    # The 24-bit fixtures end in the middle of audio callbacks.
    ffmpeg -y -hide_banner -loglevel error -f lavfi \
        -i "aevalsrc=0.25|0.25:s=$rate,atrim=end_sample=$((rate/4+1))" \
        -sample_fmt s32 "$tmp/first.flac"
    ffmpeg -y -hide_banner -loglevel error -f lavfi \
        -i "aevalsrc=-0.5|-0.5:s=$rate,atrim=end_sample=$((rate/3+3))" \
        -sample_fmt s32 "$tmp/second.flac"
    export CHINAMP_TEST_RATE="$rate" CHINAMP_GAPLESS_FIRST="$tmp/first.flac"
    export CHINAMP_GAPLESS_SECOND="$tmp/second.flac" CHINAMP_GAPLESS_DAMAGED="$tmp/damaged.wav"
    "$CHINAMP_PLAYER_BIN" --self-test
    CHINAMP_TEST_GAP=1 "$CHINAMP_PLAYER_BIN" --self-test
done
