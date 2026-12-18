#!/bin/sh
# Makes a self-contained MPC-HC.app (and a .dmg) from a finished build:
# copies Qt, FFmpeg, libass and their dependencies into the bundle, rewrites
# the library paths and signs the result ad hoc.
#
# Usage: make-macos-app.sh <build directory> [output directory]
#
# The bundle runs on Macs without Homebrew. It is not notarized: Gatekeeper
# asks for confirmation when it has been downloaded from the internet. Sign
# with a Developer ID by setting CODESIGN_IDENTITY.
set -eu

BUILD_DIR=${1:?usage: make-macos-app.sh <build directory> [output directory]}
OUTPUT_DIR=${2:-"$BUILD_DIR/dist"}
IDENTITY=${CODESIGN_IDENTITY:--}

SOURCE_APP=$(find "$BUILD_DIR" -maxdepth 3 -name MPC-HC.app -type d -not -path "$OUTPUT_DIR/*" | head -n 1)
if [ -z "$SOURCE_APP" ]; then
    echo "MPC-HC.app not found in $BUILD_DIR - build the project first" >&2
    exit 1
fi
MACDEPLOYQT=$(command -v macdeployqt6 || command -v macdeployqt || true)
if [ -z "$MACDEPLOYQT" ]; then
    echo "macdeployqt not found (it is part of Qt)" >&2
    exit 1
fi

APP="$OUTPUT_DIR/MPC-HC.app"
rm -rf "$APP"
mkdir -p "$OUTPUT_DIR"
cp -R "$SOURCE_APP" "$APP"

"$MACDEPLOYQT" "$APP" -always-overwrite -verbose=1

# Everything inside has been modified, so the signatures must be redone.
codesign --force --deep --sign "$IDENTITY" "$APP"
codesign --verify --deep --strict "$APP"

# Fail if a library outside the bundle and the system is still referenced.
LEFT=$(find "$APP" -type f \( -perm -u+x -o -name '*.dylib' \) -exec otool -L {} + 2>/dev/null \
       | awk '/^\t/ { print $1 }' | grep -v -e '^@' -e '^/System/' -e '^/usr/lib/' | sort -u || true)
if [ -n "$LEFT" ]; then
    echo "The bundle still depends on libraries outside of it:" >&2
    echo "$LEFT" >&2
    exit 1
fi

VERSION=$(/usr/libexec/PlistBuddy -c "Print :CFBundleShortVersionString" "$APP/Contents/Info.plist")
DMG="$OUTPUT_DIR/MPC-HC-$VERSION-$(uname -m).dmg"
rm -f "$DMG"
hdiutil create -quiet -volname "MPC-HC" -srcfolder "$APP" -ov -format UDZO "$DMG"
echo "Created $APP"
echo "Created $DMG"
