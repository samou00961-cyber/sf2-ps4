#!/usr/bin/env bash
# Package the clean, prebuilt open-source PS4 runtime bundle (sf2-ps4-runtime.tar.gz)
# for GitHub Releases. Contains ZERO copyrighted game code, assets, or personal paths.
#
# Usage (from WSL after running ./build_ps4.sh):
#   bash tools/make_runtime_bundle.sh [output.tar.gz]
set -euo pipefail

SRC_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-$HOME/sf2-ps4-build}"
SF2_SRC="${SF2_SRC:-$HOME/sf2recomp-ps4}"
SF2_DEPS="${SF2_DEPS:-$HOME/sf2-ps4-deps}"
PSB="${PSB:-$HOME/ps4kit-build}"
OPENORBIS="${OPENORBIS:-/opt/pacbrew/ps4/openorbis}"
OO_PKG="${OO_PKG:-/opt/OpenOrbis/OpenOrbis/PS4Toolchain}"
OO_SSL="${OO_SSL:-/opt/OpenOrbis/libssl11}"
OUT_TAR="${1:-$SRC_DIR/out/sf2-ps4-runtime.tar.gz}"
RUNTIME_VERSION="${RUNTIME_VERSION:-0.2.0}"

AR="${AR:-llvm-ar-21}"
STRIP="${STRIP:-llvm-strip-21}"
NM="${NM:-llvm-nm-21}"
command -v "$AR" >/dev/null 2>&1 || AR="llvm-ar"
command -v "$STRIP" >/dev/null 2>&1 || STRIP="llvm-strip"
command -v "$NM" >/dev/null 2>&1 || NM="llvm-nm"

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
RT="$STAGE/sf2-ps4-runtime"
mkdir -p \
    "$RT/lib/mesa" \
    "$RT/lib/openorbis" \
    "$RT/lib/ssl11" \
    "$RT/runtime" \
    "$RT/include/libc-overlay" \
    "$RT/include/openorbis" \
    "$RT/bin" \
    "$RT/pkg/sce_module" \
    "$RT/pkg/sce_sys/about" \
    "$RT/tools/recompr"

echo "=== 1. Archiving clean non-game runtime objects ==="
OBJ_LIST=()
while IFS= read -r obj; do
    OBJ_LIST+=("$obj")
done < <(
    find "$BUILD_DIR/CMakeFiles/ps4kit_runtime.dir" "$BUILD_DIR/CMakeFiles/sf2_ps4.dir" \
        -type f \( -name "*.obj" -o -name "*.o" \) \
        ! -path "*/game/gen/*" \
        ! -name "game_gen_stub.c.obj" \
        | sort
)
if [ "${#OBJ_LIST[@]}" -eq 0 ]; then
    echo "ERROR: No runtime .obj files found in $BUILD_DIR. Run build_ps4.sh first." >&2
    exit 1
fi
echo "  Archiving ${#OBJ_LIST[@]} runtime object files -> libsf2_ps4_runtime.a"
"$AR" rcs "$RT/lib/libsf2_ps4_runtime.a" "${OBJ_LIST[@]}"

echo "=== 2. Copying prebuilt static libraries & linker script ==="
cp "$BUILD_DIR/libsf2_ps4_shims.a" "$RT/lib/"
cp "$BUILD_DIR/ps4-crt1-malloc-replace.o" "$RT/lib/"
cp "$BUILD_DIR/ps4-link.x" "$RT/lib/"

cp "$SF2_DEPS/glslang-ps4-prefix/lib/libglslang.a" \
   "$SF2_DEPS/glslang-ps4-prefix/lib/libglslang-default-resource-limits.a" \
   "$SF2_DEPS/glslang-ps4-prefix/lib/libSPVRemapper.a" \
   "$RT/lib/"

cp "$PSB/sysroot/lib/libz.a" \
   "$PSB/sysroot/lib/libc++.a" \
   "$PSB/sysroot/lib/libc++abi.a" \
   "$RT/lib/"

repack_archive() {
    local src="$1"
    local dst="$2"
    if [ "$(head -c 7 "$src")" = "!<thin>" ]; then
        local dir
        dir="$(dirname "$src")"
        local members=()
        while IFS= read -r m; do
            [ -n "$m" ] || continue
            if [[ "$m" = /* ]]; then
                members+=("$m")
            else
                members+=("$dir/$m")
            fi
        done < <("$AR" t "$src")
        "$AR" rcs "$dst" "${members[@]}"
    else
        cp "$src" "$dst"
    fi
}

MESA_LIBS=(
    "$PSB/build/mesa/src/amd/vulkan/libvulkan_radeon.a"
    "$PSB/build/mesa/src/amd/common/libamd_common.a"
    "$PSB/build/mesa/src/amd/compiler/libaco.a"
    "$PSB/build/mesa/src/amd/addrlib/libaddrlib.a"
    "$PSB/build/mesa/src/vulkan/util/libvulkan_util.a"
    "$PSB/build/mesa/src/compiler/spirv/libvtn.a"
    "$PSB/build/mesa/src/compiler/nir/libnir.a"
    "$PSB/build/mesa/src/compiler/libcompiler.a"
    "$PSB/build/mesa/src/util/libxmlconfig.a"
    "$PSB/build/mesa/src/util/libmesa_util.a"
    "$PSB/build/mesa/src/util/libmesa_util_simd.a"
    "$PSB/build/mesa/src/util/libmesa_util_clflush.a"
    "$PSB/build/mesa/src/util/libmesa_util_clflushopt.a"
    "$PSB/build/mesa/src/util/libparson.a"
    "$PSB/build/mesa/src/util/blake3/libblake3.a"
    "$PSB/build/mesa/src/c11/impl/libmesa_util_c11.a"
)
for lib in "${MESA_LIBS[@]}"; do
    repack_archive "$lib" "$RT/lib/mesa/$(basename "$lib")"
done

# OpenOrbis stub/CRT libs required at link time
for lib in \
    libScePad.so libSceAudioOut.so libSceUserService.so libSceSysmodule.so \
    libSceVideoOut.so libSceSystemService.so libSceNet.so \
    libkernel_sys.so libkernel.so libSceLibcInternal.so \
    libc.a libclang_rt.builtins-x86_64.a libunwind.a; do
    if [ -f "$OPENORBIS/lib/$lib" ]; then
        cp -L "$OPENORBIS/lib/$lib" "$RT/lib/openorbis/"
    fi
done

echo "=== 3. Stripping debug info (removes build-host paths & reduces size) ==="
"$STRIP" --strip-debug "$RT/lib/libsf2_ps4_runtime.a" "$RT/lib/libsf2_ps4_shims.a" "$RT/lib/ps4-crt1-malloc-replace.o"
for a in "$RT/lib/mesa/"*.a "$RT/lib/libglslang"*.a "$RT/lib/libSPVRemapper.a" "$RT/lib/libc++"*.a "$RT/lib/libz.a"; do
    "$STRIP" --strip-debug "$a" 2>/dev/null || true
done

echo "=== 4. Copying headers & .inc files required to generate/compile game/gen/*.c ==="
# Only .h/.inc from sf2recomp/runtime (no .c, no game files)
(cd "$SF2_SRC/runtime" && find . \( -name "*.h" -o -name "*.inc" \) -exec cp --parents {} "$RT/runtime/" \;)
cp -a "$PSB/sysroot/libc-overlay/." "$RT/include/libc-overlay/"
cp -a "$OPENORBIS/include/." "$RT/include/openorbis/"

echo "=== 5. Copying OpenOrbis packaging tools & PRX templates ==="
cp -L "$OPENORBIS/bin/create-fself" "$RT/bin/create-fself"
cp -L "$OO_PKG/bin/linux/PkgTool.Core" "$RT/bin/PkgTool.Core"
cp -L "$OO_PKG/bin/linux/create-gp4" "$RT/bin/create-gp4"
chmod +x "$RT/bin/create-fself" "$RT/bin/PkgTool.Core" "$RT/bin/create-gp4"
if [ -d "$OO_SSL" ]; then
    cp -L "$OO_SSL/"*.so* "$RT/lib/ssl11/" 2>/dev/null || true
fi
cp -rn "$OO_PKG/samples/hello_world/sce_module/"* "$RT/pkg/sce_module/" 2>/dev/null || true
cp -n "$OO_PKG/samples/hello_world/sce_sys/about/right.sprx" "$RT/pkg/sce_sys/about/right.sprx" 2>/dev/null || true

echo "=== 6. Copying sf2recomp Python recompiler (tools/recompr) ==="
cp "$SF2_SRC/tools/recompr/"*.py "$RT/tools/recompr/"
cp "$SF2_SRC/tools/requirements.txt" "$RT/tools/recompr/requirements.txt"
# Export anonymized function boundary offsets (0xADDR fn — zero symbol names) so gen.py
# splits IL2CPP functions cleanly and keeps eboot.bin well under PS4's 512 MiB FMEM limit.
if [ -f "$SF2_SRC/game/il2cpp/sym_main.txt" ]; then
    awk '{print $1 " fn"}' "$SF2_SRC/game/il2cpp/sym_main.txt" > "$RT/tools/recompr/main_boundaries.txt"
fi
if [ -f "$SF2_SRC/assets/sf2recomp-readme.png" ]; then
    cp "$SF2_SRC/assets/sf2recomp-readme.png" "$RT/pkg/default_icon0.png"
fi
echo "$RUNTIME_VERSION" > "$RT/VERSION"

echo "=== 6b. BYOD cleanliness check (zero game code or embedded game art) ==="
BAD_SYMS="$("$NM" "$RT/lib/libsf2_ps4_runtime.a" 2>/dev/null | grep -E ' (main_table|sdk_table|k_sf2_boot_bg_jpg|k_sf2_boot_digits_png)$' || true)"
if [ -n "$BAD_SYMS" ]; then
    echo "ERROR: Forbidden game symbol found in libsf2_ps4_runtime.a:" >&2
    echo "$BAD_SYMS" >&2
    exit 1
fi
echo "  BYOD cleanliness check PASSED."

echo "=== 7. Scrubbing build-host username from binary __FILE__ paths & privacy check ==="
HOST_USER="$(whoami)"
python3 - "$RT/lib" "$HOST_USER" <<'PY'
import os, sys
from pathlib import Path

root, user = Path(sys.argv[1]), sys.argv[2].encode()
old_prefix = b"/home/" + user + b"/"
repl_user = (b"build" + b"_" * len(user))[:len(user)]
new_prefix = b"/home/" + repl_user + b"/"
assert len(old_prefix) == len(new_prefix)

for p in root.rglob("*"):
    if p.is_file() and p.suffix in (".a", ".o"):
        data = p.read_bytes()
        if old_prefix in data:
            p.write_bytes(data.replace(old_prefix, new_prefix))
PY

LEAKS="$(grep -rnI --binary-files=without-match "$HOST_USER" "$RT" 2>/dev/null || true)"
if [ -n "$LEAKS" ]; then
    echo "ERROR: Found text reference to '$HOST_USER' in bundle:" >&2
    echo "$LEAKS" | head -n 10 >&2
    exit 1
fi
BIN_LEAKS="$(find "$RT/lib" -type f \( -name "*.a" -o -name "*.o" \) -exec sh -c 'strings "$1" | grep -qiF "'"$HOST_USER"'" && echo "$1"' _ {} \;)"
if [ -n "$BIN_LEAKS" ]; then
    echo "ERROR: Remaining binary strings mentioning '$HOST_USER':" >&2
    echo "$BIN_LEAKS" >&2
    exit 1
fi
echo "  Privacy check PASSED: 0 occurrences of '$HOST_USER' in text or binaries."

echo "=== 8. Creating $OUT_TAR ==="
mkdir -p "$(dirname "$OUT_TAR")"
tar -C "$STAGE" -czf "$OUT_TAR" sf2-ps4-runtime
ls -lh "$OUT_TAR"
echo "=== DONE: Upload $OUT_TAR to your GitHub Release ==="
