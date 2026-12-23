#!/bin/sh
# make_release.sh - packs the release zip from the built files (run "make" and build WadGen first).
# Takes only the built program files, never game data (WAD, SoundFont, ROM):
#   doom64.cia, 3ds/doom64/doom64.3dsx, wadgen/WadGen.exe, wadgen/WadGen, wadgen/Content/,
#   README.md, LICENSE, CHANGELOG.md
# Usage (in the project folder): sh tools/make_release.sh   ->  doom64-3ds-v<version>.zip

set -e

cd "$(dirname "$0")/.."

# version from the Makefile (APP_VERSION := 1.0)
VERSION=$(sed -n 's/^APP_VERSION[[:space:]]*:=[[:space:]]*//p' Makefile)
ZIP="doom64-3ds-v$VERSION.zip"
STAGE="release_tmp"

WADGEN_LINUX="wadgen/build/WadGen"
WADGEN_WIN="wadgen/build_win/WadGen.exe"
CONTENT="wadgen/Content"

# everything there?
for f in doom64.cia doom64.3dsx "$WADGEN_LINUX" "$WADGEN_WIN" README.md LICENSE CHANGELOG.md; do
    if [ ! -f "$f" ]; then
        echo "missing: $f"
        exit 1
    fi
done

if [ ! -d "$CONTENT" ]; then
    echo "missing: $CONTENT/"
    exit 1
fi

if ! command -v zip >/dev/null; then
    echo "zip is not installed (sudo apt install zip)"
    exit 1
fi

rm -rf "$STAGE" "$ZIP"
mkdir -p "$STAGE/3ds/doom64" "$STAGE/wadgen"

cp doom64.cia "$STAGE/"
cp doom64.3dsx "$STAGE/3ds/doom64/"
cp "$WADGEN_WIN" "$WADGEN_LINUX" "$STAGE/wadgen/"
chmod +x "$STAGE/wadgen/WadGen"
cp -r "$CONTENT" "$STAGE/wadgen/Content"
cp README.md LICENSE CHANGELOG.md "$STAGE/"

# zip with the folders at the top level (3ds/, wadgen/, ...); the 3DSX goes into 3ds/doom64/,
# next to the WAD and SoundFont the player copies there, keeps the Linux exec bit
(cd "$STAGE" && zip -r -X "../$ZIP" .)
rm -rf "$STAGE"

echo
echo "$ZIP:"
unzip -l "$ZIP"
