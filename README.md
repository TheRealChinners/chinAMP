# chinAMP 0.5.2 for Linux

Small, independently written, three-panel audio player inspired by the *layout* of classic Winamp. This is **not** a port or distribution of Winamp source, executable code or skins. Original code is provided under this project's MIT licence; third-party tools and their owners are credited in `THIRD_PARTY.md`.

## Docking and equalizer in 0.5.2

As a drag settles, nearby panels snap to the adjacent frame edge and align nearly matching leading edges. Docked panels follow move events independently of the visualizer redraws. The equalizer's gain labels mark the actual slider positions, and pitch and deck speed labels sit at the ends of their tracks.

## chinAMP skin

The player, equalizer and playlist use ChinTracker's dark purple palette. The player highlights the current transport state, and the playlist uses a cyan label for the playing track. Existing playlists continue to load from `$XDG_CONFIG_HOME/llamadeck` (usually `~/.config/llamadeck`).

## Playback features from v0.5

- **Two genuinely different playback controls:**
  - **PITCH** (top EQ slider): −15% to +15% musical pitch **without** changing tempo, using the system FFmpeg Rubber Band filter (if present).
  - **DECK SPEED** (second EQ slider): −15% to +15% true turntable-style speed control. Faster playback becomes shorter and higher pitched, slower playback becomes longer and lower pitched. Uses `asetrate` + `aresample`, not Rubber Band time stretching. Both controls can be combined. Right-click either slider to reset to 0%.
- **VINYL ON/OFF:** optional conservative, hard-coded de-click filter (`adeclick=window=55:overlap=75:arorder=2:threshold=3:burst=2`) for short impulse clicks in recordings. This is *repair*, not an artificial vinyl crackle effect. It is not guaranteed to remove all surface noise and can soften some transients. Requires a system FFmpeg build with `adeclick` enabled.
- **A/B loops:** Playlist window has SET A, SET B, LOOP, FIND B and WAV buttons. Mark two points from the playing track; turn on LOOP to repeat. Playback looping currently **restarts the FFmpeg decoder**, with an audible gap possible; it is *not gapless* or sample-accurate. `FIND B` uses a bounded 8 kHz mono waveform-comparison search to suggest a similar-sounding boundary 2–16 seconds after A; it is a heuristic, **not** automatic BPM, beat-grid or downbeat detection. Manually check the result.
- **WAV export:** the marked A–B segment exports asynchronously to `~/Music/chinAMP Loops/` as a **stereo 44.1 kHz 24-bit PCM WAV**. The exported source is at **original speed/pitch**, not the current playback adjustments. If VINYL is enabled, its de-click filter also processes the export. Existing filenames receive numbered suffixes and are not overwritten. An actual X11 GUI A/B→WAV export test is included.
- **Docking:** auto-attachment is delayed until dragging settles, and edge tolerance takes an Xft DPI value into account where available. The small **LINK** button in the main player header explicitly snaps the EQ below the player and the playlist to its right, then moves them as a group. Click FREE to decouple, or drag an attached peer away. On KDE/Wayland, window movement requests use EWMH when KWin exposes a supporting window manager. Behaviour with real KWin at 150% scale still needs testing.
- **Less bass-dominated spectrogram:** still logarithmic in frequency, with a gentle high-frequency tilt, darker floor and slower time history (~65 ms per column) so the tiny display retains more of the vocals/treble. Click the visualizer to cycle SCOPE → SPECTRUM → SPECTROGRAM → ANALOGUE VU → STEREO PHASE.
- **Source format:** source bit-depth (when meaningful and available) and source sampling rate (e.g. `24-bit / 44.1 kHz`) shown under the time counter. For lossy formats, a codec name appears instead of inventing a PCM bit depth.
- Corrected the volume hitbox to match the drawn slider. Preserved post-EQ stereo VU bars and peak hold.

## Build an AppImage on Kubuntu

A Git repository or CI account is optional. From the extracted source directory, install the build and playback dependencies:

```bash
sudo apt update
sudo apt install build-essential cmake libx11-dev libsdl2-2.0-0 ffmpeg kdialog
```

Download the [official appimagetool AppImage](https://github.com/AppImage/appimagetool/releases) for the build machine's architecture, make it executable, and pass its path to the pipeline:

```bash
chmod +x "$HOME/Downloads/appimagetool-x86_64.AppImage"
APPIMAGETOOL="$HOME/Downloads/appimagetool-x86_64.AppImage" ./scripts/build-appimage.sh
./dist/chinAMP-0.5.2-x86_64.AppImage "$HOME/Music"
```

The pipeline builds, runs the configured tests, stages the desktop entry and icon, and smoke-tests the AppImage. You can pass an output directory as its first argument. Run the full suite with `ctest --test-dir build-appimage --output-on-failure`. Install `xvfb` and `xauth` before configuring to include the X11 integration tests.

The AppImage runs under X11 or XWayland and uses the host's FFmpeg, SDL2 and X11 libraries. The Add dialog uses `kdialog` or `zenity` when installed. If FUSE is unavailable, run with `APPIMAGE_EXTRACT_AND_RUN=1`. Build on the oldest Linux distribution you intend to support to keep the executable compatible with its system libraries.

### Verify optional audio filters

```bash
ffmpeg -hide_banner -filters | grep -E 'rubberband|adeclick'
```

If Rubber Band is absent, PITCH is disabled; DECK SPEED still functions. If `adeclick` is absent, VINYL mode is disabled. The code dynamically detects them on startup.

## Tests

To run the full integration suite, first install `xvfb` and `xauth`:

```bash
sudo apt install -y xvfb xauth python3
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
ctest --test-dir build --output-on-failure
```

The suite includes:

1. 120,000-track playlist indexing, EQ unity response, FFT silence/tone, URI parsing.
2. Tempo-preserving pitch shift using Rubber Band (when available).
3. X11 window docking, repeated drift-free linked moves, peer detaching, and explicit LINK snapping/movement.
4. GUI file drop through XDND and playlist save.
5. GUI-set A/B loop export, inspected with FFprobe.
6. Deck-speed frequency+duration change and a smoke test of the hard-coded `adeclick` filter.
7. A synthetic repeating four-second musical pattern to validate the automatic waveform-similarity end-point suggestion.

These pass on a Debian-based Linux test environment. **They do not establish correctness under KDE/KWin with 150% fractional scaling or confirm physical audio-device latency.** A real desktop test is essential.

## Behaviour, architecture, limitations

- Main player 520×190 X11 pixels; EQ 520×257; playlist 520×360, all resizable (with minimum sizes).
- FFmpeg decodes files to 44.1 kHz stereo float PCM through a bounded pipe/FIFO. SDL2's callback performs 10-band stereo EQ, volume and meter/FFT sample capture. Audio filters that change pitch, speed or vinyl de-clicking run inside the FFmpeg decoder process; moving their controls restarts that decoder at the current position, which can cause a short audio break.
- Stereo output VU bars are measured after EQ and volume, displayed in dBFS with peak hold.
- The source track time counter uses decoded output duration multiplied by the deck-speed ratio to report approximate original-source position. Hardware buffer latency can affect the precision of the display.
- Local MP3, FLAC, Ogg, Opus, WAV, M4A, AAC, WMA and other formats supported by FFmpeg. Recursive folder loading and local M3U/M3U8 are supported. No telemetry or DRM.
- WAV export is a **new file**. Original files are never modified. `FIND B` may suggest a loop that does not match a musical bar; please verify with your ears.
- No ReplayGain, gapless loop engine, live beat detection, audio-reactive animation shaders or custom skinnable borderless window management yet. No claim of fully automatic vinyl restoration.
- The provided x86-64 binary is experimental and may differ from Kubuntu's shared library versions. Building on Kubuntu is preferred.

## Copyright and attribution

The independent source code is MIT-licensed. Retain `LICENSE`, `THIRD_PARTY.md`, and applicable system-library/licence obligations if distributing. The original Winamp release has a distinct restrictive licence; see `ORIGINAL_ARCHIVE_NOTES.md`. This independent project does not redistribute Winamp code, logos or skins.
