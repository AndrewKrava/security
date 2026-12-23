#!/bin/bash
# Build a portable .AppImage of the demo so it can run on another PC.
#
#   ./build-appimage.sh
#
# Output: KeySignDemo-x86_64.AppImage in this folder.
#
# It bundles Qt, OpenSSL and the tss2 TPM libraries. On the target PC the TPM is
# used only if /dev/tpmrm0 exists and the user is in the "tss" group; otherwise
# the app falls back to the software key.
set -e

HERE="$(cd "$(dirname "$0")" && pwd)"
QT="${QT_DIR:-$HOME/Qt68/6.8.3/gcc_64}"
APPDIR="$HERE/AppDir"
TOOLS="$HERE/.appimage-tools"

if [ ! -x "$QT/bin/qmake" ]; then
    echo "ERROR: qmake not found at $QT/bin/qmake. Set QT_DIR to your Qt 6 kit." >&2
    exit 1
fi

# AppImage tooling often needs this when FUSE is not available.
export APPIMAGE_EXTRACT_AND_RUN=1

# 1. Build Release
echo "== building (Release) =="
cmake -S "$HERE" -B "$HERE/build-appimage" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$QT" >/dev/null
cmake --build "$HERE/build-appimage" -j"$(nproc)"

# 2. Assemble AppDir
echo "== assembling AppDir =="
rm -rf "$APPDIR"
mkdir -p "$APPDIR/usr/bin" \
         "$APPDIR/usr/share/applications" \
         "$APPDIR/usr/share/icons/hicolor/scalable/apps"
cp "$HERE/build-appimage/appKeySignDemo" "$APPDIR/usr/bin/"

cat > "$APPDIR/usr/share/applications/keysigndemo.desktop" <<'DESKTOP'
[Desktop Entry]
Type=Application
Name=Key Sign Demo
Exec=appKeySignDemo
Icon=keysigndemo
Categories=Utility;
Terminal=false
DESKTOP

cat > "$APPDIR/usr/share/icons/hicolor/scalable/apps/keysigndemo.svg" <<'ICON'
<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 256 256">
  <rect width="256" height="256" rx="40" fill="#0d1117"/>
  <circle cx="98" cy="128" r="46" fill="none" stroke="#2ea043" stroke-width="14"/>
  <rect x="120" y="118" width="110" height="20" rx="6" fill="#2ea043"/>
  <rect x="196" y="118" width="20" height="40" rx="6" fill="#2ea043"/>
  <rect x="168" y="118" width="16" height="32" rx="6" fill="#2ea043"/>
</svg>
ICON

# 3. Fetch linuxdeploy + the Qt plugin (cached in .appimage-tools)
mkdir -p "$TOOLS"
fetch() { # url dest
    if [ ! -x "$TOOLS/$2" ]; then
        echo "== downloading $2 =="
        curl -L --fail -o "$TOOLS/$2" "$1"
        chmod +x "$TOOLS/$2"
    fi
}
fetch "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage" "linuxdeploy-x86_64.AppImage"
fetch "https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases/download/continuous/linuxdeploy-plugin-qt-x86_64.AppImage" "linuxdeploy-plugin-qt-x86_64.AppImage"

# 4. Run linuxdeploy with the Qt plugin
echo "== running linuxdeploy =="
export QMAKE="$QT/bin/qmake"
export QML_SOURCES_PATHS="$HERE"
export PATH="$TOOLS:$PATH"
export OUTPUT="KeySignDemo-x86_64.AppImage"
cd "$HERE"

"$TOOLS/linuxdeploy-x86_64.AppImage" \
    --appdir "$APPDIR" \
    --executable "$APPDIR/usr/bin/appKeySignDemo" \
    --desktop-file "$APPDIR/usr/share/applications/keysigndemo.desktop" \
    --icon-file "$APPDIR/usr/share/icons/hicolor/scalable/apps/keysigndemo.svg" \
    --plugin qt \
    --output appimage

echo
echo "Done: $HERE/$OUTPUT"
echo "Copy it to another PC and run: ./$OUTPUT"
