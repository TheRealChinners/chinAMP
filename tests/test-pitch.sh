#!/usr/bin/env bash
set -euo pipefail
if ! command -v ffmpeg >/dev/null; then
  echo "SKIP pitch test: FFmpeg unavailable"
  exit 0
fi
if ! ffmpeg -hide_banner -filters 2>/dev/null | grep -q rubberband; then
  echo "SKIP pitch test: Rubber Band filter not enabled in FFmpeg"
  exit 0
fi
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
ffmpeg -hide_banner -loglevel error -y -f lavfi \
  -i 'sine=frequency=440:sample_rate=44100:duration=3' \
  -c:a pcm_s16le "$tmp/in.wav"
ffmpeg -hide_banner -loglevel error -y -i "$tmp/in.wav" \
  -af 'rubberband=tempo=1:pitch=1.15000:formant=preserved' \
  -ar 44100 -c:a pcm_s16le "$tmp/out.wav"
python3 - "$tmp/in.wav" "$tmp/out.wav" <<'PY'
import array, sys, wave
def measure(path):
    with wave.open(path,'rb') as w:
        sr = w.getframerate()
        samples = array.array('h')
        samples.frombytes(w.readframes(w.getnframes()))
        section = samples[sr:2*sr]
        crossings = sum(section[i-1] <= 0 < section[i] for i in range(1,len(section)))
        return crossings, w.getnframes()/sr
original=measure(sys.argv[1])
shifted=measure(sys.argv[2])
print("Original:",original,"Shifted:",shifted)
assert abs(original[0]-440)<3
assert abs(shifted[0]-506)<7
assert abs(shifted[1]-original[1])<0.15
PY
