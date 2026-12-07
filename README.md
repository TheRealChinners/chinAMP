# chinAMP 0.6.6 for Linux

Small, independently written, audio player inspired by the *layout* of classic Winamp. This is **not** a port or distribution of Winamp source, executable code or skins. Original code is provided under this project's MIT licence; third-party tools and their owners are credited in `THIRD_PARTY.md`.

**AI-generated software.** OpenAI Codex generated and modified chinAMP's source code.

## Docking

Click **Link** to put the equalizer below the player and the playlist on the right. You can also drag panels into place in any order. The EQ attaches below the player. The playlist can attach to the player on its right or below it, or below a floating EQ. If you dock the EQ after docking the playlist below the player, the playlist moves down to make room. Drag **Channel scopes** to the lower edge of the player or its docked EQ to place it between them. The EQ and Scopes both start at 520 × 200. Drag the small purple grip on either panel’s bottom edge to change its height while docked. When floating, resize either panel from its window border. The grid fits inside the panel as the channel count changes. **Link** docks it with the EQ and playlist. Attached panels move together in one native window. Use **Float** to detach a panel, or **Free** to detach all of them.

## chinAMP skin

The player, equalizer and playlist use a dark purple palette. The player highlights the current transport state, and the playlist uses a cyan label for the playing track. Playlists are stored in `$XDG_CONFIG_HOME/chinamp/playlist.m3u8`, or `~/.config/chinamp/playlist.m3u8` when `XDG_CONFIG_HOME` is unset. Use **Add** to import an existing M3U playlist. Drop files on the player to add them and start playback, or drop them on another panel to add them to the playlist.

## Playback and session settings

- **Output rate:** the player header shows the selected stream rate as **@48 kHz**, **@96 kHz**, or **@192 kHz**. Click it to cycle through the rates your audio device accepts. Changing rate restarts the stream at the current track position and preserves pause. The desktop audio server and hardware can still resample the stream. The line below the timer shows the original audio format or the tracker module type.
- **Save and resume:** **Save** in the playlist and a normal quit save the playlist and `state.conf` in the chinAMP config directory. The session includes the output rate, volume, EQ, playlist gap, shuffle, which files have played, window sizes, positions, dock layout, and the current track and time. Press **Play** to resume after reopening. The window manager can adjust a restored position to keep a panel reachable.

- **Gapless playlist playback:** chinAMP queues decoded audio from the next track in the same stream and keeps the audio device open across automatic track changes. Silence present in the source stays audible. A/B looping and manual seeks use a separate restart path. Click **Gap off** in the playlist to insert **0.5 seconds** of silence at automatic track changes. The highlighted **Gap 0.5 s** button shows that it is on. Click again for gapless playback.

- **Two genuinely different playback controls:**
  - **Pitch** (top EQ slider): −15% to +15% musical pitch **without** changing tempo, using the system FFmpeg Rubber Band filter (if present).
  - **Deck speed** (second EQ slider): −15% to +15% true turntable-style speed control. Faster playback becomes shorter and higher pitched, slower playback becomes longer and lower pitched. Uses `asetrate` + `aresample`, not Rubber Band time stretching. Both controls can be combined. Right-click either slider to reset to 0%.
- **Vinyl:** optional conservative, hard-coded de-click filter (`adeclick=window=55:overlap=75:arorder=2:threshold=3:burst=2`) for short impulse clicks in recordings. This is *repair*, not an artificial vinyl crackle effect. It is not guaranteed to remove all surface noise and can soften some transients. Requires a system FFmpeg build with `adeclick` enabled.
- **A/B loops:** Playlist window has **Set A**, **Set B**, **Loop**, **Find B** and **WAV** buttons. Mark two points from the playing track; turn on **Loop** to repeat. Playback looping currently **restarts the FFmpeg decoder**, with an audible gap possible; it is *not gapless* or sample-accurate. **Find B** uses a bounded 8 kHz mono waveform-comparison search to suggest a similar-sounding boundary 2–16 seconds after A; it is a heuristic, **not** automatic BPM, beat-grid or downbeat detection. Manually check the result.
- **WAV export:** the marked A–B segment exports asynchronously to `~/Music/chinAMP Loops/` as a **stereo 44.1 kHz 24-bit PCM WAV**. The exported source is at **original speed/pitch**, not the current playback adjustments. If **Vinyl** is enabled, its de-click filter also processes the export. Existing filenames receive numbered suffixes and are not overwritten. An actual X11 GUI A/B→WAV export test is included.
- **Less bass-dominated spectrogram:** still logarithmic in frequency, with a gentle high-frequency tilt, darker floor and slower time history (~65 ms per column) so the tiny display retains more of the vocals/treble. Click the visualizer to cycle Scope → Spectrum → Spectrogram → VU → Stereo phase → Info.
- **Scrolling Info:** Press **I** to switch between Info and Spectrum, or click the visualizer to cycle to Info. Info shows module instrument and sample names and any song message. For MP3, FLAC and other tagged audio it shows fields such as title, artist, album, comment and lyrics when present. Long lines wrap and scroll vertically. Consecutive blank lines become a single blank line.
- **Channel scopes.** Click **Scopes** beside **Equalizer** and **Playlist** or press **C** to show or hide the panel. Its visibility and dock position are saved separately from the player’s visualizer mode. It shows waveforms from the tracker pattern channels or the source audio channels of formats such as MP3 and FLAC. For tracker files, the grid shows channels with notes in the song’s ordered patterns. Channels keep their cells even during quiet passages. Ten channels use two rows of five, fourteen use two rows of seven, and twenty-eight use seven rows of four. The panel shows up to 32 channels and gives the source total when there are more. The scopes follow the source position before EQ and other audio effects.
- **Source format:** source bit-depth (when meaningful and available) and source sampling rate (e.g. `24-bit / 44.1 kHz`) shown under the time counter. For lossy formats, a codec name appears instead of inventing a PCM bit depth.
- Corrected the volume hitbox to match the drawn slider. Preserved post-EQ stereo VU bars and peak hold.

## Network access

chinAMP and its playback helpers cannot open IP sockets. The runtime still permits local Unix sockets for X11 and audio. Files on SMB or NFS shares are supported through their mounted filesystem paths. Streaming URLs and network resource references in media are excluded, and chinAMP gives FFmpeg verified regular files and restricts its input formats and protocols. Obtaining source, dependencies, and AppImage tools is a separate build-time operation.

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
./dist/chinAMP-0.6.6-x86_64.AppImage "$HOME/Music"
```

The pipeline builds, runs the configured tests, stages the desktop entry and icon, and smoke-tests the AppImage. You can pass an output directory as its first argument. Run the full suite with `ctest --test-dir build-appimage --output-on-failure`. Install `xvfb` and `xauth` before configuring to include the X11 integration tests.

The AppImage runs under X11 or XWayland and uses the host's FFmpeg, SDL2 and X11 libraries. The Add dialog uses `kdialog` or `zenity` when installed. If FUSE is unavailable, run with `APPIMAGE_EXTRACT_AND_RUN=1`. Build on the oldest Linux distribution you intend to support to keep the executable compatible with its system libraries.

### Tracker playback

Open XM, MOD, S3M, IT, MPTM and other libopenmpt formats using **Add**, drag and drop, a local playlist or a command-line path. Modules can share a queue with MP3 and FLAC files and use the same gapless playback stream, stereo visualizers and audio controls.

Module playback uses the host FFmpeg's libopenmpt demuxer. The system libopenmpt library supplies instrument and sample names and renders the individual tracker scopes. Libopenmpt 0.8 supports up to 192 pattern channels, while 0.7 supports up to 127. Individual tracker formats can impose lower limits. To check your FFmpeg build, run:

```bash
ffmpeg -hide_banner -demuxers | grep libopenmpt
```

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
cmake --build build
ctest --test-dir build --output-on-failure
```

The suite includes:

1. 120,000-track playlist indexing, EQ unity response, FFT silence/tone, URI parsing.
2. Tempo-preserving pitch shift using Rubber Band (when available).
3. X11 docking slots, shared-window movement, panel visibility, and detaching.
4. GUI file drop through XDND and playlist save.
5. GUI-set A/B loop export, inspected with FFprobe.
6. Deck-speed frequency+duration change and a smoke test of the hard-coded `adeclick` filter.
7. A synthetic repeating four-second musical pattern to validate the automatic waveform-similarity end-point suggestion.
8. Generated MOD, XM and S3M fixtures decoded through the player, plus MP3 and FLAC tag handling.

These pass on a Debian-based Linux test environment. **They do not establish correctness under KDE/KWin with 150% fractional scaling or confirm physical audio-device latency.** A real desktop test is essential.

## Behaviour, architecture, limitations

- Main player 520×190 X11 pixels; EQ and Scopes 520×200; playlist 520×360. The EQ can shrink to 172 pixels high and Scopes to 140.
- FFmpeg decodes files to stereo float PCM at the selected output rate through a bounded pipe/FIFO. SDL2's callback performs 10-band stereo EQ, volume and meter/FFT sample capture. Audio filters that change pitch, speed or vinyl de-clicking run inside the FFmpeg decoder process; moving their controls restarts that decoder at the current position, which can cause a short audio break.
- Stereo output VU bars are measured after EQ and volume, displayed in dBFS with peak hold.
- The source track time counter uses decoded output duration multiplied by the deck-speed ratio to report approximate original-source position. Hardware buffer latency can affect the precision of the display.
- Local MP3, FLAC, Ogg, Opus, WAV, M4A, AAC, WMA and other formats supported by FFmpeg. Recursive folder loading and local M3U/M3U8 are supported. No telemetry or DRM.
- WAV export is a **new file**. Original files are never modified. **Find B** may suggest a loop that does not match a musical bar; please verify with your ears.
- No ReplayGain, gapless loop engine, live beat detection, audio-reactive animation shaders or custom skinnable borderless window management yet. No claim of fully automatic vinyl restoration.
- The provided x86-64 binary is experimental and may differ from Kubuntu's shared library versions. Building on Kubuntu is preferred.

## Copyright and attribution

The independent source code is MIT-licensed. Retain `LICENSE`, `THIRD_PARTY.md`, and applicable system-library/licence obligations if distributing. The original Winamp release has a distinct restrictive licence; see `ORIGINAL_ARCHIVE_NOTES.md`. This independent project does not redistribute Winamp code, logos or skins.
