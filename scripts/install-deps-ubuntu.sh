#!/usr/bin/env bash
set -euo pipefail
# Download and install distro-packaged build/runtime dependencies.
sudo apt-get update
sudo apt-get install -y --no-install-recommends \
  build-essential cmake libx11-dev libsdl2-2.0-0 ffmpeg kdialog
echo 'Dependencies installed. See README.md for appimagetool and AppImage build instructions.'
