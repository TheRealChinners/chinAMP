#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build_dir=${CHINAMP_BUILD_DIR:-"$source_dir/build-appimage"}
output_dir=${1:-"$source_dir/dist"}
appimagetool=${APPIMAGETOOL:-appimagetool}

if ! command -v "$appimagetool" >/dev/null; then
    echo "Set APPIMAGETOOL to the path of an executable appimagetool AppImage." >&2
    exit 1
fi
arch=$(uname -m)
case "$arch" in
    x86_64|aarch64) ;;
    *) echo "Unsupported AppImage build architecture: $arch" >&2; exit 1 ;;
esac

mkdir -p -- "$build_dir" "$output_dir"
build_dir=$(cd -- "$build_dir" && pwd)
output_dir=$(cd -- "$output_dir" && pwd)
appdir=$(mktemp -d "$build_dir/chinamp.AppDir.XXXXXX")
trap 'rm -rf -- "$appdir"' EXIT

cmake -S "$source_dir" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$build_dir" --parallel
(cd "$build_dir" && ctest --output-on-failure)
DESTDIR="$appdir" cmake --install "$build_dir"

install -m755 "$source_dir/packaging/AppRun" "$appdir/AppRun"
ln -s usr/share/applications/chinamp.desktop "$appdir/chinamp.desktop"
ln -s usr/share/icons/hicolor/256x256/apps/chinamp.png "$appdir/chinamp.png"
ln -s chinamp.png "$appdir/.DirIcon"
version=$(sed -n 's/^project(chinAMP VERSION \([^ ]*\) .*/\1/p' "$source_dir/CMakeLists.txt")
test -n "$version"
artifact="$output_dir/chinAMP-$version-$arch.AppImage"
ARCH="$arch" APPIMAGE_EXTRACT_AND_RUN=1 "$appimagetool" "$appdir" "$artifact"
APPIMAGE_EXTRACT_AND_RUN=1 "$artifact" --self-test
printf '\nBuilt %s\n' "$artifact"
