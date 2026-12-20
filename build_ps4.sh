#!/usr/bin/env bash
# Build Shadow Fight 2 (sf2recomp) native PS4 PKG.
# Usage (from Linux / WSL with ps4-kit installed):
#   bash ./build_ps4.sh [--stub|--full] [version]
set -euo pipefail

MODE="${1:---stub}"
VERSION="${2:-00.01}"
SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${BUILD_DIR:-$HOME/sf2-ps4-build}"
TITLE="Shadow Fight 2"
TITLE_ID="SFTW00001"
CONTENT_ID="IV0000-${TITLE_ID}_00-SF2RECOMPS400000"

source "$HOME/ps4-kit/toolchain/env.sh"

NO_GAME_GEN=ON
if [ "$MODE" = "--full" ]; then
    NO_GAME_GEN=OFF
fi

echo "=== Configuring sf2_ps4 (mode=$MODE, SF2_NO_GAME_GEN=$NO_GAME_GEN) ==="
mkdir -p "$BUILD_DIR"
ps4_cmake -S "$SRC_DIR" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DSF2_NO_GAME_GEN="$NO_GAME_GEN"

echo "=== Building sf2_ps4 ==="
ninja -C "$BUILD_DIR" -j"$JOBS"

echo "=== Staging PKG ==="
STAGE="$BUILD_DIR/stage"
rm -rf "$STAGE"
mkdir -p "$STAGE/sce_sys"
cp "$BUILD_DIR/sf2_ps4_eboot/eboot.bin" "$STAGE/eboot.bin"
if [ -f "$SRC_DIR/icon0.png" ]; then
    cp "$SRC_DIR/icon0.png" "$STAGE/sce_sys/icon0.png"
elif [ -f "$HOME/sf2recomp-ps4/assets/sf2recomp-readme.png" ]; then
    cp "$HOME/sf2recomp-ps4/assets/sf2recomp-readme.png" "$STAGE/sce_sys/icon0.png"
fi

echo "=== Packaging PKG ==="
OUT_DIR="$SRC_DIR/out"
mkdir -p "$OUT_DIR"
OO_PKG="/opt/OpenOrbis/OpenOrbis/PS4Toolchain"
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
export LD_LIBRARY_PATH="/opt/OpenOrbis/libssl11:${LD_LIBRARY_PATH:-}"
PKGTOOL="$OO_PKG/bin/linux/PkgTool.Core"
SFO="$STAGE/sce_sys/param.sfo"
mkdir -p "$STAGE/sce_module" "$STAGE/sce_sys/about"
cp -rn "$OO_PKG/samples/hello_world/sce_module/"* "$STAGE/sce_module/" 2>/dev/null || true
cp -n "$OO_PKG/samples/hello_world/sce_sys/about/right.sprx" "$STAGE/sce_sys/about/right.sprx" 2>/dev/null || true

"$PKGTOOL" sfo_new "$SFO"
"$PKGTOOL" sfo_setentry "$SFO" APP_TYPE --type Integer --maxsize 4 --value 1
"$PKGTOOL" sfo_setentry "$SFO" APP_VER --type Utf8 --maxsize 8 --value "$VERSION"
"$PKGTOOL" sfo_setentry "$SFO" ATTRIBUTE --type Integer --maxsize 4 --value 0
"$PKGTOOL" sfo_setentry "$SFO" CATEGORY --type Utf8 --maxsize 4 --value "gd"
"$PKGTOOL" sfo_setentry "$SFO" CONTENT_ID --type Utf8 --maxsize 48 --value "$CONTENT_ID"
"$PKGTOOL" sfo_setentry "$SFO" DOWNLOAD_DATA_SIZE --type Integer --maxsize 4 --value 0
"$PKGTOOL" sfo_setentry "$SFO" SYSTEM_VER --type Integer --maxsize 4 --value 0
"$PKGTOOL" sfo_setentry "$SFO" TITLE --type Utf8 --maxsize 128 --value "$TITLE"
"$PKGTOOL" sfo_setentry "$SFO" TITLE_ID --type Utf8 --maxsize 12 --value "$TITLE_ID"
"$PKGTOOL" sfo_setentry "$SFO" VERSION --type Utf8 --maxsize 8 --value "$VERSION"

cd "$STAGE"
FILES=$(find eboot.bin sce_sys sce_module -type f | sort | tr '\n' ' ')
"$OO_PKG/bin/linux/create-gp4" -out "$STAGE/pkg.gp4" --content-id="$CONTENT_ID" --files "$FILES"
"$PKGTOOL" pkg_build "$STAGE/pkg.gp4" "$STAGE"
cp "$STAGE/${CONTENT_ID}.pkg" "$OUT_DIR/${CONTENT_ID}.pkg"
ls -lh "$OUT_DIR/${CONTENT_ID}.pkg"
echo "=== SF2 PS4 BUILD COMPLETE: $OUT_DIR/${CONTENT_ID}.pkg ==="
