#!/usr/bin/env bash
set -euo pipefail

tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
export XDG_CONFIG_HOME="$tmp/config"
mkdir -p "$XDG_CONFIG_HOME/chinamp"
printf 'unchanged\n' > "$tmp/original"
ln -s "$tmp/original" "$XDG_CONFIG_HOME/chinamp/playlist.m3u8"

touch "$tmp/good.wav" "$tmp/notes.txt"
mkfifo "$tmp/not-a-file.wav"
{
    printf '\357\273\277#EXTM3U\r\n'
    printf 'good.wav\r\nnotes.txt\r\nnot-a-file.wav\r\n'
    printf 'https://example.invalid/audio.wav\r\n'
    printf 'good.wav\000ignored.wav\r\n'
    printf '%4097s.wav\r\n' x
} > "$tmp/input.m3u8"

CHINAMP_HARDENING_FIXTURE="$tmp/input.m3u8" "$CHINAMP_PLAYER_BIN" --self-test
test "$(cat "$tmp/original")" = unchanged
test ! -L "$XDG_CONFIG_HOME/chinamp/playlist.m3u8"
grep -Fx -- "$tmp/good.wav" "$XDG_CONFIG_HOME/chinamp/playlist.m3u8"
