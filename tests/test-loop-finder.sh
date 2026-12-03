#!/usr/bin/env bash
set -euo pipefail
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
python3 - "$tmp/motif.wav" <<'PY'
import sys, wave, array, math
with wave.open(sys.argv[1],'wb') as w:
    w.setnchannels(1);w.setsampwidth(2);w.setframerate(8000)
    frames=array.array('h')
    for i in range(8000*16):
        beat=(i//8000)%4
        hz=(263,397,571,829)[beat]
        frames.append(int(10000*math.sin(2*math.pi*hz*(i%8000)/8000)))
    w.writeframes(frames.tobytes())
PY
CHINAMP_LOOP_TEST_FILE="$tmp/motif.wav" "${CHINAMP_PLAYER_BIN:-./build/chinamp}" --self-test
