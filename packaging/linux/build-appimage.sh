#!/bin/bash
# Builds lvd RF cad for Linux and packs it as an AppImage.
#
#   packaging/linux/build-appimage.sh [work folder]      (default: ~/lvdrfcad-appimage)
#
# Needs: cmake, g++, Qt 6 development packages (6.8 or newer), Python 3
# development files, curl, dpkg-deb and apt (for the ngspice packages).
# No root rights: ngspice is taken from its Debian packages without
# installing them, linuxdeploy is downloaded into the work folder.
#
# In the AppImage: the RF, antenna and SPICE parts, the Python console and
# scripts, libraries, examples and manual. Not in it: openEMS (full-wave
# antenna simulation), which has no Linux package to bundle.
set -euo pipefail

SOURCE="$(cd "$(dirname "$0")/../.." && pwd)"
WORK="${1:-$HOME/lvdrfcad-appimage}"
BUILD="$WORK/build"
APPDIR="$WORK/AppDir"
TOOLS="$WORK/tools"
VERSION="$(sed -n 's/^project(lvdRFcad VERSION \([0-9.]*\).*/\1/p' "$SOURCE/CMakeLists.txt")"
NGSPICE_VERSION=47
mkdir -p "$WORK" "$TOOLS"
echo "lvd RF cad $VERSION: source $SOURCE, work folder $WORK"

# --- ngspice runtime folder: libngspice.so.0, lib/ngspice/*.cm, start-up script
NGSPICE="$WORK/ngspice"
if [ ! -f "$NGSPICE/libngspice.so.0" ]; then
    rm -rf "$WORK/ngspice-debs" "$NGSPICE"
    mkdir -p "$WORK/ngspice-debs" "$NGSPICE/lib/ngspice" "$NGSPICE/share/ngspice/scripts"
    (cd "$WORK/ngspice-debs" && apt download libngspice0 ngspice >/dev/null 2>&1 || true)
    if ! ls "$WORK/ngspice-debs"/libngspice0_${NGSPICE_VERSION}* >/dev/null 2>&1; then
        # The release distribution has an older ngspice: take version 47 from backports.
        rm -f "$WORK/ngspice-debs"/*.deb
        codename="$(. /etc/os-release && echo "$VERSION_CODENAME")"
        (cd "$WORK/ngspice-debs" && apt download "libngspice0/$codename-backports" "ngspice/$codename-backports")
    fi
    for deb in "$WORK/ngspice-debs"/*.deb; do
        dpkg-deb -x "$deb" "$WORK/ngspice-debs/root"
    done
    library="$(find "$WORK/ngspice-debs/root" -name 'libngspice.so.0.*' | head -1)"
    cp "$library" "$NGSPICE/libngspice.so.0"
    find "$WORK/ngspice-debs/root" -name '*.cm' -exec cp {} "$NGSPICE/lib/ngspice/" \;
    cp "$WORK/ngspice-debs/root/usr/share/doc/libngspice0/copyright" "$NGSPICE/COPYING" 2>/dev/null || true
    printf '%s\n' '* ngspice start-up script for lvd RF cad.' \
        '* The application loads the code models from lib/ngspice itself.' \
        'alias exit quit' 'unset osdi_enabled' > "$NGSPICE/share/ngspice/scripts/spinit"
fi
echo "ngspice: $(ls "$NGSPICE/lib/ngspice" | wc -l) code models"

# --- build
cmake -S "$SOURCE" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release \
    -DLVD_NGSPICE_RUNTIME_DIR="$NGSPICE" -DLVD_NGSPICE_VERSION=$NGSPICE_VERSION \
    -DLVD_NGSPICE_CONSOLE="$WORK/ngspice-debs/root/usr/bin/ngspice" > "$WORK/configure.log"
cmake --build "$BUILD" -j"$(nproc)" > "$WORK/build.log" 2>&1 || { tail -30 "$WORK/build.log"; exit 1; }
# The programs of the build tree find ngspice next to them, as the packaged ones do (for ctest).
ln -sfn "$NGSPICE" "$BUILD/bin/ngspice"

# --- AppDir: everything the programs look for sits next to them in usr/bin
rm -rf "$APPDIR"
BIN="$APPDIR/usr/bin"
mkdir -p "$BIN" "$APPDIR/usr/share/applications"
cp "$BUILD/bin/lvdrfcad" "$BUILD/bin/lvdrfcad-cli" "$BIN/"
mkdir -p "$BIN/libraries" "$BIN/docs"
(cd "$SOURCE/libraries" && find . \( -name '*.lvdlib' -o -name '*.lvdantlib' -o -name '*.csv' -o -name substrates.json \) \
    -exec cp --parents {} "$BIN/libraries/" \;)
cp -r "$SOURCE/examples" "$BIN/examples"
cp -r "$SOURCE/docs/manual" "$BIN/docs/manual"
rm -f "$BIN/docs/manual/images/README.md"
cp "$SOURCE/docs/file-format.md" "$SOURCE/docs/libraries.md" "$SOURCE/docs/python-api.md" "$BIN/docs/"
cp "$SOURCE/LICENSE" "$SOURCE/README.md" "$SOURCE/THIRD-PARTY-NOTICES.md" "$BIN/"
cp -r "$SOURCE/licenses" "$BIN/licenses"
cp -r "$NGSPICE" "$BIN/ngspice"

# Embedded Python: the standard library under usr/bin/python (the PYTHONHOME of the application).
PYVER="$(python3 -c 'import sys; print("%d.%d" % sys.version_info[:2])')"
PYLIB="$(python3 -c 'import sysconfig; print(sysconfig.get_path("stdlib"))')"
mkdir -p "$BIN/python/lib"
cp -r "$PYLIB" "$BIN/python/lib/python$PYVER"
(cd "$BIN/python/lib/python$PYVER" && rm -rf test tests idlelib tkinter turtledemo ensurepip lib2to3 site-packages \
    dist-packages config-* && find . -name __pycache__ -prune -exec rm -rf {} +)

for size in 16 24 32 48 64 128 256; do
    mkdir -p "$APPDIR/usr/share/icons/hicolor/${size}x${size}/apps"
    cp "$SOURCE/src/gui/resources/lvdrfcad-$size.png" "$APPDIR/usr/share/icons/hicolor/${size}x${size}/apps/lvdrfcad.png"
done
cp "$SOURCE/packaging/linux/lvdrfcad.desktop" "$APPDIR/usr/share/applications/"

# --- linuxdeploy with its Qt plugin
for tool in linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage \
            linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage; do
    file="$TOOLS/$(basename "$tool")"
    [ -x "$file" ] || { curl -sSL -o "$file" "https://github.com/$tool"; chmod +x "$file"; }
done

cd "$WORK"
rm -f lvdRFcad-*.AppImage
export PATH="$TOOLS:$PATH"
export QMAKE="$(command -v qmake6)"
export APPIMAGE_EXTRACT_AND_RUN=1
export LINUXDEPLOY_OUTPUT_VERSION="$VERSION"
export LD_LIBRARY_PATH="$BIN/ngspice${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
"$TOOLS/linuxdeploy-x86_64.AppImage" --appdir "$APPDIR" \
    --executable "$BIN/lvdrfcad" --executable "$BIN/lvdrfcad-cli" \
    --library "$BIN/ngspice/libngspice.so.0" \
    --desktop-file "$APPDIR/usr/share/applications/lvdrfcad.desktop" \
    --icon-file "$APPDIR/usr/share/icons/hicolor/256x256/apps/lvdrfcad.png" \
    --plugin qt --output appimage > "$WORK/linuxdeploy.log" 2>&1 || { tail -40 "$WORK/linuxdeploy.log"; exit 1; }

OUTPUT="$WORK/lvdRFcad-$VERSION-x86_64.AppImage"
mv "$WORK"/lvd*RF*cad*.AppImage "$OUTPUT" 2>/dev/null || mv "$WORK"/*.AppImage "$OUTPUT"
ls -la "$OUTPUT"
