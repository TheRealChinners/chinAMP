#!/usr/bin/env bash
set -euo pipefail
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
ffmpeg -y -hide_banner -loglevel error -f lavfi -i 'sine=frequency=440:sample_rate=44100:duration=3' "$tmp/in.wav"
ffmpeg -y -hide_banner -loglevel error -i "$tmp/in.wav" -af 'aresample=44100,asetrate=50715,aresample=44100' -c:a pcm_s16le "$tmp/out.wav"
python3 - "$tmp/in.wav" "$tmp/out.wav" <<'PY'
import array,sys,wave

def measure(path):
    with wave.open(path, 'rb') as f:
        rate=f.getframerate(); samples=array.array('h');samples.frombytes(f.readframes(f.getnframes()))
        part=samples[rate:min(2*rate,len(samples))]
        count=sum(part[i-1]<=0<part[i] for i in range(1,len(part)))
        return count, f.getnframes()/rate
original=measure(sys.argv[1]); shifted=measure(sys.argv[2]);print('Deck speed test:',original,'->',shifted)
assert 438<original[0]<443
assert 500<shifted[0]<513
assert 2.55<shifted[1]<2.67
PY
# Exercise the exact hard-coded vinyl filter too.
ffmpeg -y -hide_banner -loglevel error -i "$tmp/in.wav" -af 'adeclick=window=55:overlap=75:arorder=2:threshold=3:burst=2' -f null -
echo 'PASS: DJ-style rate/pitch increase and optional vinyl de-click filter'
