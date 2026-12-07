#!/usr/bin/env bash
set -euo pipefail

fixtures=$(mktemp -d)
trap 'rm -rf "$fixtures"' EXIT
python3 - "$fixtures" <<'PY'
from pathlib import Path
from struct import pack, pack_into
import sys

root = Path(sys.argv[1])
wave = [64 if i < 32 else -64 for i in range(64)]


def field(value, length):
    return value.encode('ascii').ljust(length, b'\0')


# MOD instrument text is stored in the sample names. Leave two empty names.
module = field('MOD fixture', 20)
for index in range(31):
    name = {0: 'Opening instrument', 3: 'Closing instrument'}.get(index, '')
    length = len(wave) // 2 if index == 0 else 0
    module += field(name, 22) + pack('>HBBHH', length, 0, 64, 0, length)
module += bytes([1, 0]) + bytes(128) + b'M.K.'
module += bytes([1, 0xac, 0x10, 0]) + bytes(64 * 4 * 4 - 4)
module += bytes(sample % 256 for sample in wave)
(root / 'fixture.MOD').write_bytes(module)

# FastTracker II XM with one pattern, instrument and forward-looped sample.
def make_xm(channels, active_channel):
    module = b'Extended Module: ' + field('XM fixture', 20) + b'\x1a'
    module += field('chinAMP test', 20) + pack('<HI8H', 0x104, 276, 1, 0, channels, 1, 1, 1, 6, 125)
    module += bytes(256)
    pattern = bytearray(32 * channels * 5)
    pattern[active_channel * 5:active_channel * 5 + 5] = bytes([49, 1, 0, 0, 0])
    module += pack('<IBHH', 9, 0, 32, len(pattern)) + pattern
    instrument = pack('<I', 263) + field('XM instrument', 22) + pack('<BHI', 0, 1, 40)
    module += instrument.ljust(263, b'\0')
    module += pack('<III6B', len(wave), 0, len(wave), 64, 0, 1, 128, 0, 0)
    module += field('XM sample', 22)
    module += bytes((sample - previous) % 256 for sample, previous in zip(wave, [0] + wave))
    return module


(root / 'fixture.xm').write_bytes(make_xm(8, 0))
(root / 'sixteen.xm').write_bytes(make_xm(16, 12))
(root / 'twenty-four.xm').write_bytes(make_xm(24, 18))
(root / 'thirty-two.xm').write_bytes(make_xm(32, 31))
(root / 'forty.xm').write_bytes(make_xm(40, 39))

# Scream Tracker 3 uses offsets measured in 16-byte paragraphs.
module = bytearray(288)
module[:28] = field('S3M fixture', 28)
module[28:30] = bytes([0x1a, 0x10])
pack_into('<6H', module, 32, 2, 1, 1, 0, 0x1320, 2)
module[44:52] = b'SCRM' + bytes([64, 6, 125, 192])
module[64:96] = bytes([0, 1, 8, 9] + [255] * 28)
pack_into('<2B2H', module, 96, 0, 255, 7, 12)
module[112] = 1
pack_into('<HIII', module, 112 + 14, 18, len(wave), 0, len(wave))
module[112 + 28] = 64
module[112 + 31] = 1
pack_into('<I', module, 112 + 32, 8363)
module[112 + 48:112 + 80] = field('S3M sample', 28) + b'SCRS'
pattern = bytes([0x20, 0x40, 1, 0]) + bytes(63)
pack_into('<H', module, 192, len(pattern) + 2)
module[194:194 + len(pattern)] = pattern
module += bytes(128 + sample for sample in wave)
(root / 'fixture.s3m').write_bytes(module)
PY

for format in flac mp3; do
    ffmpeg -v error -f lavfi -i sine=d=0.25 \
        -metadata 'title=Notes | take \ 2' -metadata 'artist=Björk' \
        -metadata comment=$'First line\r\n\r\n  \r\nLast line' "$fixtures/tags.$format"
done

ffmpeg -v error -f lavfi -i 'aevalsrc=0|0|0.25*sin(2*PI*440*t)|0|0|0:c=5.1:d=0.5' \
    "$fixtures/surround.flac"

export CHINAMP_TRACK_INFO_FIXTURES="$fixtures"
export SDL_AUDIODRIVER=dummy
"${CHINAMP_PLAYER_BIN:?Set CHINAMP_PLAYER_BIN to the built player}" --self-test
