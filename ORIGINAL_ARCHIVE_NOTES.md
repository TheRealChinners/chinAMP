# Audit notes on user-provided `winamp-community.zip`

This document is **not a licence clearance certificate** and is not a
component-by-component compliance determination for the original Winamp tree.

The examined archive's root `LICENSE.md` says **Winamp Collaborative License
(WCL), version 1.0**. This version contains both a private-only modification
permission and explicit no-distribution/no-fork restrictions. A later
publicly reported WCL 1.0.1 relaxed the no-fork wording but kept the
no-distribution-of-modified-versions restriction. It is not an OSI-approved
open-source licence.

The root README requests Visual Studio 2019, legacy Intel IPP **6.1.1.035**,
the June 2010 DirectX SDK, and OpenSSL 1.0.1u. It also names libvpx and
libmpg123. This is a Windows-targeted tree with many `.sln` and `.vcxproj`
files, not a native Linux CMake/Rust project.

A preliminary scan found IPP-specific references in:
- `Src/h264/h264.vcxproj`
- `Src/h264dec/ldecod/inc/global.h`
- `Src/h264dec/ldecod_vc9.vcxproj`
- `Src/mpeg4dec/mp4decvop.c`
- `Src/mpeg4dec/mp4def.h`
- `Src/nsutil/main.cpp` (`ippsFFTInitAlloc_R_32f`)
- `Src/nsutil/nsutil.vcxproj`
- bundled r8brain/OpenMPT headers (IPP FFT compatibility)

The uploaded ZIP currently lacks a readable end-of-archive central directory;
local ZIP headers allowed inspection of over 17,000 entries. Consequently an
exhaustive third-party attribution audit is **not** possible from this
container snapshot. Individual files may have different owners or separate
licences. Older distributed binary archives also warrant review. In
particular, do not assume that the WCL alone grants rights to distribute
every bundled dependency.

No copies or modified excerpts of this archive are present in LlamaDeck.
This independent program was implemented from scratch with its own MIT
licence and separate, acknowledged system dependencies.

For the **original Winamp** codebase, a genuine private Linux port would need
a separate project to replace Win32, D3D, DirectSound/WASAPI, MFC/ATL, registry
and integration APIs, installers, codecs and proprietary/expired build
dependencies. It is not a one-click compiler/FFI change, and reimplementing
it in Rust does not automatically resolve legal or technical dependencies.
