# Dependencies, origins, and attribution

No original Winamp source or assets have been included, and no external
source code has been copied into this repository. The new audio engine,
graphical UI, DSP/FFT and XDND protocol client were independently written
for this project, with coding assistance from OpenAI ChatGPT.

| Component | How obtained | Authoritative source | Licence notes |
| --- | --- | --- | --- |
| libX11 headers/library | Ubuntu `libx11-dev`, `libx11-6` via `apt` | https://gitlab.freedesktop.org/xorg/lib/libx11 | MIT/X11-style X.Org licences. See `/usr/share/doc/libx11-6/copyright` after installation. |
| FFmpeg and FFprobe | Ubuntu `ffmpeg` via `apt` | https://ffmpeg.org/download.html and https://git.ffmpeg.org/ffmpeg.git | FFmpeg is LGPL-2.1-or-later by default, but optional compiled-in components may make a distribution GPL-licensed; see https://ffmpeg.org/legal.html and the distro package copyright. FFmpeg and FFprobe are external programs, not bundled. |
| libopenmpt | Resolved by Ubuntu-packaged FFmpeg for tracker module playback and loaded by the metadata worker at runtime | https://lib.openmpt.org/libopenmpt/ | BSD 3-Clause. See the distro package copyright for third-party components. |
| Rubber Band Library (optional pitch filter) | Resolved by Ubuntu-packaged FFmpeg when built with `--enable-librubberband` | https://breakfastquay.com/rubberband/ and https://github.com/breakfastquay/rubberband | Written by Chris Cannam; copyright Particular Programs Ltd / Breakfast Quay. GPL-2.0-or-later, with commercial licensing available. Do not bundle the library here; the player invokes the separate system FFmpeg executable. The FFmpeg binary with this filter may be GPL-licensed. See its installed package copyright files and https://ffmpeg.org/legal.html. |
| SDL2 audio runtime | Ubuntu `libsdl2-2.0-0` via `apt` | https://github.com/libsdl-org/SDL | SDL2 uses the zlib licence; see upstream `LICENSE.txt` and distro package copyright. Loaded from the system at runtime; neither code nor library binary is bundled. |
| GCC/libstdc++ | Ubuntu `build-essential` via `apt` | https://gcc.gnu.org/ | GCC GPL family and the GCC Runtime Library Exception for runtime libraries. |
| CMake | Ubuntu `cmake` via `apt` | https://cmake.org/download/ | BSD 3-Clause. Build tool, not distributed with the player. |
| KDE KDialog | Ubuntu `kdialog` via `apt` (optional file chooser) | https://invent.kde.org/utilities/kdialog | KDE licences are described in its upstream source and distro copyright files. External process, not bundled. |
| Standard POSIX / C++ APIs | Operating system/compiler | https://pubs.opengroup.org/onlinepubs/ | Supplied by platform. |
| Xvfb / SDL dummy backend | Development smoke test only | https://www.x.org/wiki/ | Not required to run the player normally. |

## Download binary packages from the Ubuntu package maintainers

```bash
sudo apt update
sudo apt install -y build-essential cmake libx11-dev libsdl2-2.0-0 ffmpeg kdialog
```

This is the recommended reproducible distro-integrated dependency install.
To download the resolved `.deb` files without installing them instead:

```bash
mkdir -p downloads
cd downloads
apt download libx11-dev libx11-6 libsdl2-2.0-0 ffmpeg cmake kdialog
```

For original **source packages**, use `apt source` (requires `deb-src` enabled
for your distro mirror, and may fetch large archives):

```bash
mkdir -p upstream-sources
cd upstream-sources
apt source libx11 libsdl2 ffmpeg kdialog
```

You can also access upstream code directly at the URLs above. Exact files,
transitive dependencies and licences are determined by the Kubuntu versions
that `apt` resolves on your machine. Check their copyright files with
`less /usr/share/doc/<package>/copyright` after installation.

## Historical acknowledgement

Classic Winamp was originally developed by Nullsoft, notably Justin Frankel,
and later maintained by successive rights holders. This project's three-panel
layout reflects a familiar class of late-1990s desktop audio players. It does
not embed or relicense Winamp's source, artwork, skins, names or trademarks.

If you distribute this independent program, retain the MIT `LICENSE` and this
file. If you separately modify the uploaded Winamp source, the Winamp
Collaborative License and each embedded third-party licence still apply.


## Optional pitch-filter check

```bash
ffmpeg -hide_banner -filters | grep rubberband
ffmpeg -hide_banner -h filter=rubberband
```

Pitch shifting is available only if the system's FFmpeg enables its
Rubber Band filter. No Rubber Band source, binary or headers are included
in this project. Distributors bundling FFmpeg/Rubber Band must satisfy
their respective GPL distribution and attribution requirements.

## v0.5 filter usage

- **Turntable speed control:** FFmpeg's inbuilt `asetrate` and `aresample` filters. No additional library.
- **Vinyl de-clicking:** FFmpeg's inbuilt `adeclick` audio filter using a conservative fixed parameter set. No separately vendored filter code.
- **Loop waveform matching:** original simple code in `src/main.cpp`; it uses temporary decoded PCM produced by the system FFmpeg executable. No third-party beat-analysis source or library is included.
- **WAV exporting:** system FFmpeg executable (`pcm_s24le` WAV), not a bundled decoder/encoder.

The optional pitch-only filter continues to use the system's Rubber Band implementation, whose licence and author are identified above. When distributing FFmpeg or its optional libraries, review the exact package licence and required notices for the version/build being redistributed.
