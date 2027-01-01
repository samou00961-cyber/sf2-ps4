#!/usr/bin/env bash
# Shadow Fight 2 PS4 — One-click PKG builder (BYOD: Bring Your Own Switch Dump)
#
# Usage:
#   ./build.sh [path/to/dump_or_game_gen]
#
# What it does:
#   1. Downloads the prebuilt open-source PS4 runtime bundle (or uses a local copy).
#   2. If given extracted Switch exefs (main + sdk), generates C code via recompr.
#   3. Compiles only your generated game code with Clang (parallel).
#   4. Links against the prebuilt PS4 runtime (Mesa RADV + ps4-kit + sf2recomp) and packs the PKG.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Set this to your GitHub repo once published (e.g. "username/sf2-ps4")
GITHUB_REPO="${GITHUB_REPO:-samou00961-cyber/sf2-ps4}"
RUNTIME_VERSION="0.2.0"
RUNTIME_TAG="${RUNTIME_TAG:-latest}"
if [ "$RUNTIME_TAG" = "latest" ]; then
    DEFAULT_URL="https://github.com/${GITHUB_REPO}/releases/latest/download/sf2-ps4-runtime.tar.gz"
else
    DEFAULT_URL="https://github.com/${GITHUB_REPO}/releases/download/${RUNTIME_TAG}/sf2-ps4-runtime.tar.gz"
fi
RUNTIME_URL="${RUNTIME_URL:-$DEFAULT_URL}"

TITLE="Shadow Fight 2"
TITLE_ID="SFTW00001"
CONTENT_ID="IV0000-${TITLE_ID}_00-SF2RECOMPS400000"
VERSION="${VERSION:-00.02}"
JOBS="${JOBS:-$(nproc)}"

PS4_PAID="0x3800000000000035"
PS4_AUTH_INFO="000000000000000000000000001C004000FF000000000080000000000000000000000000000000000000008000400040000000000000008000000000000000080040FFFF000000F000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000"

# ---- 1. Find Clang + LLD ----
find_tool() {
    for cand in "$@"; do
        if command -v "$cand" >/dev/null 2>&1; then
            echo "$cand"
            return 0
        fi
    done
    return 1
}

CC="${CC:-$(find_tool clang-21 clang-20 clang-19 clang-18 clang || true)}"
LD="${LD:-$(find_tool ld.lld-21 ld.lld-20 ld.lld-19 ld.lld-18 ld.lld || true)}"
if [ -z "$CC" ] || [ -z "$LD" ]; then
    echo "ERROR: clang and ld.lld are required." >&2
    echo "Install on Ubuntu/Debian/WSL:  sudo apt update && sudo apt install -y clang lld python3-venv curl" >&2
    exit 1
fi
echo "=== Using CC=$CC  LD=$LD  JOBS=$JOBS ==="

# ---- 2. Fetch or unpack prebuilt open-source PS4 runtime bundle ----
RT_CACHE="$ROOT/.runtime"
RT="$RT_CACHE/sf2-ps4-runtime"
CACHED_VER="$(cat "$RT/VERSION" 2>/dev/null || true)"
if [ ! -f "$RT/lib/libsf2_ps4_runtime.a" ] || [ "$CACHED_VER" != "$RUNTIME_VERSION" ]; then
    if [ -d "$RT" ]; then
        echo "=== Refreshing cached PS4 runtime (${CACHED_VER:-old} -> ${RUNTIME_VERSION}) ==="
        rm -rf "$RT"
    fi
    mkdir -p "$RT_CACHE"
    TAR_LOCAL=""
    for cand in "$ROOT/sf2-ps4-runtime.tar.gz" "$ROOT/out/sf2-ps4-runtime.tar.gz"; do
        if [ -f "$cand" ]; then
            TAR_LOCAL="$cand"
            break
        fi
    done
    if [ -z "$TAR_LOCAL" ]; then
        if [[ "$RUNTIME_URL" == *"OWNER/sf2-ps4"* ]]; then
            echo "ERROR: No local sf2-ps4-runtime.tar.gz found and GITHUB_REPO is not configured." >&2
            echo "Either place sf2-ps4-runtime.tar.gz in this folder or set RUNTIME_URL=<url>." >&2
            exit 1
        fi
        TAR_LOCAL="$RT_CACHE/sf2-ps4-runtime-${RUNTIME_VERSION}.tar.gz"
        if [ ! -f "$TAR_LOCAL" ]; then
            echo "=== Downloading prebuilt PS4 runtime v${RUNTIME_VERSION} from $RUNTIME_URL ==="
            curl -fSL --progress-bar "$RUNTIME_URL" -o "${TAR_LOCAL}.tmp"
            mv -f "${TAR_LOCAL}.tmp" "$TAR_LOCAL"
        fi
    else
        echo "=== Using local runtime bundle: $TAR_LOCAL ==="
    fi
    tar -C "$RT_CACHE" -xzf "$TAR_LOCAL"
fi

# ---- 3. Locate game/gen or generate it from Switch exefs dump ----
INPUT_DIR="${1:-}"
GEN_DIR=""

if [ -n "$INPUT_DIR" ] && [ -f "$INPUT_DIR/main/main_table.c" ] && [ -f "$INPUT_DIR/sdk/sdk_table.c" ]; then
    GEN_DIR="$INPUT_DIR"
elif [ -f "$ROOT/game/gen/main/main_table.c" ] && [ -f "$ROOT/game/gen/sdk/sdk_table.c" ]; then
    GEN_DIR="$ROOT/game/gen"
else
    # Look for Switch exefs (main + sdk)
    EXEFS_DIR=""
    for cand in \
        "${INPUT_DIR:+$INPUT_DIR/exefs}" \
        "$INPUT_DIR" \
        "$ROOT/dump/exefs" \
        "$ROOT/dump/update/exefs" \
        "$ROOT/game/extracted/update/exefs"; do
        if [ -n "$cand" ] && [ -f "$cand/main" ] && [ -f "$cand/sdk" ]; then
            EXEFS_DIR="$cand"
            break
        fi
    done

    if [ -z "$EXEFS_DIR" ]; then
        cat >&2 <<EOF
ERROR: Switch game dump not found.
Place your legally dumped Shadow Fight 2 Switch files in one of:
  - ./dump/exefs/main  and  ./dump/exefs/sdk
  - ./game/gen/main/*.c  and  ./game/gen/sdk/*.c
Or pass the path directly:
  ./build.sh /path/to/dump
EOF
        exit 1
    fi

    echo "=== Generating C code from Switch exefs ($EXEFS_DIR) ==="
    VENV="$RT_CACHE/venv"
    if [ ! -f "$VENV/.ready" ]; then
        rm -rf "$VENV"
        python3 -m venv "$VENV"
        "$VENV/bin/pip" install --quiet --upgrade pip
        "$VENV/bin/pip" install --quiet unicorn capstone lz4
        touch "$VENV/.ready"
    fi
    GEN_DIR="$ROOT/game/gen"
    mkdir -p "$GEN_DIR/main" "$GEN_DIR/sdk"
    SYM_ARG=()
    for sc in "$ROOT/game/il2cpp/sym_main.txt" "$ROOT/dump/sym_main.txt" "$RT/tools/recompr/main_boundaries.txt"; do
        if [ -f "$sc" ]; then
            SYM_ARG=(--symbols "$sc")
            break
        fi
    done
    "$VENV/bin/python3" "$RT/tools/recompr/gen.py" main "$EXEFS_DIR/main" 0x7000000000 "$GEN_DIR/main" "${SYM_ARG[@]}" --simd=c
    "$VENV/bin/python3" "$RT/tools/recompr/gen.py" sdk  "$EXEFS_DIR/sdk"  0x7004000000 "$GEN_DIR/sdk"  --simd=c
fi

# ---- 4. Compile game/gen/*.c -> .o in parallel ----
WORK="$ROOT/build"
OBJ_DIR="$WORK/obj"
if [ "$(cat "$OBJ_DIR/.runtime_version" 2>/dev/null || true)" != "$RUNTIME_VERSION" ]; then
    rm -rf "$OBJ_DIR"
fi
mkdir -p "$OBJ_DIR/main" "$OBJ_DIR/sdk"
echo "$RUNTIME_VERSION" > "$OBJ_DIR/.runtime_version"

COMMON_CFLAGS=(
    -target x86_64-pc-freebsd12-elf
    -D_GNU_SOURCE -D__PS4__ -D__OPENORBIS__ -D__ORBIS__
    -DPS4 -D__BSD_VISIBLE -D_BSD_SOURCE
    -DSF2_MOVIE_SDL_PROCESS=1 -DSF2_PLATFORM_PS4=1 -DNDEBUG
    -fPIC -funwind-tables -march=btver2 -mcx16 -fno-math-errno -fno-trapping-math
    -fno-strict-aliasing -fvisibility=hidden
    -Wno-return-type -Wno-unused-label -Wno-unused-command-line-argument
    -isystem "$RT/include/libc-overlay"
    -isystem "$RT/include/openorbis"
    -I"$RT/runtime"
    -I"$RT/runtime/nvn"
    -I"$ROOT/ps4/sdl3"
    -I"$ROOT/ps4"
)

# Monolithic generated chunks that stall Clang -O1: compile at -O0; mid-large Unity chunks at -O1
SLOW_REGEX='^(main_048|main_183|main_188|main_526|main_673|main_715|main_746|main_770|sdk_090)\.c$'
O1_REGEX='^(main_047|main_662|main_704|main_735|main_739|main_759)\.c$'

echo "=== Compiling generated game C files ($GEN_DIR) ==="
export CC OBJ_DIR SLOW_REGEX O1_REGEX
CFLAGS_STR="$(printf '%q ' "${COMMON_CFLAGS[@]}")"
export CFLAGS_STR

compile_one() {
    local src="$1"
    local sub="$2"
    local base
    base="$(basename "$src")"
    local obj="$OBJ_DIR/$sub/${base}.o"
    if [ -f "$obj" ] && [ "$obj" -nt "$src" ]; then
        return 0
    fi
    if [[ "$base" =~ $SLOW_REGEX ]]; then
        # shellcheck disable=SC2086
        eval "$CC $CFLAGS_STR -O0 -c \"\$src\" -o \"\$obj\""
        return $?
    fi
    local opt="-O2"
    if [[ "$base" =~ $O1_REGEX ]]; then
        opt="-O1"
    fi
    local tmp="${obj}.tmp.$$"
    # Automatic -O2 (35s) -> -O1 (45s) -> -O0 fallback: max speed on 97%+ of chunks, zero hangs.
    # shellcheck disable=SC2086
    if timeout 35 bash -c "$CC $CFLAGS_STR $opt -c \"\$1\" -o \"\$2\"" _ "$src" "$tmp"; then
        mv -f "$tmp" "$obj"
    else
        local rc=$?
        rm -f "$tmp"
        if [ "$rc" -eq 124 ]; then
            if [ "$opt" = "-O2" ] && timeout 45 bash -c "$CC $CFLAGS_STR -O1 -c \"\$1\" -o \"\$2\"" _ "$src" "$tmp"; then
                mv -f "$tmp" "$obj"
            else
                rm -f "$tmp"
                # shellcheck disable=SC2086
                eval "$CC $CFLAGS_STR -O0 -c \"\$src\" -o \"\$obj\""
            fi
        else
            return "$rc"
        fi
    fi
}
export -f compile_one

find "$GEN_DIR/main" -maxdepth 1 -name "*.c" -print0 \
    | xargs -0 -P "$JOBS" -I{} bash -c 'compile_one "$1" main' _ {}
find "$GEN_DIR/sdk" -maxdepth 1 -name "*.c" -print0 \
    | xargs -0 -P "$JOBS" -I{} bash -c 'compile_one "$1" sdk' _ {}

# ---- 5. Link sf2_ps4 ELF ----
echo "=== Linking sf2_ps4 ELF ==="
RSP="$WORK/game_objs.rsp"
find "$OBJ_DIR/main" "$OBJ_DIR/sdk" -name "*.o" | sort > "$RSP"

LINK_WRAPS=(
    --undefined=__inet_aton
    --wrap=malloc --wrap=free --wrap=calloc --wrap=realloc --wrap=memalign --wrap=__memalign --wrap=malloc_usable_size
    --wrap=pthread_once --wrap=mmap --wrap=clock_gettime --wrap=pthread_create --wrap=exit
    --wrap=munmap --wrap=mprotect --wrap=sceKernelMunmap --wrap=sceKernelMprotect --wrap=sceKernelMtypeprotect
    --wrap=getaddrinfo --wrap=open --wrap=close --wrap=stat --wrap=lstat --wrap=mkdir --wrap=rmdir
    --wrap=unlink --wrap=rename --wrap=access --wrap=getcwd --wrap=chdir --wrap=fchdir
    --wrap=fstatat --wrap=openat --wrap=unlinkat --wrap=fchmodat --wrap=utimensat --wrap=realpath
    --wrap=readlink --wrap=statvfs --wrap=fstatvfs
    --wrap=vfprintf --undefined=vfprintf --wrap=vprintf --undefined=vprintf
    --wrap=fprintf --undefined=fprintf --wrap=printf --undefined=printf
    --wrap=fputs --undefined=fputs --wrap=puts --undefined=puts
    --wrap=fputc --undefined=fputc --wrap=putc --undefined=putc
    --wrap=putchar --undefined=putchar --wrap=fwrite --undefined=fwrite
    --wrap=fflush --undefined=fflush --wrap=perror --undefined=perror
    --undefined=openat --undefined=fstatat --undefined=unlinkat --undefined=fchdir
    --undefined=fchmodat --undefined=getcwd --undefined=realpath --undefined=utimensat
    --undefined=malloc_usable_size
)

"$LD" \
    -m elf_x86_64 -pie --eh-frame-hdr \
    --script "$RT/lib/ps4-link.x" \
    -L"$RT/lib/openorbis" \
    "${LINK_WRAPS[@]}" \
    --no-dependent-libraries \
    "$RT/lib/ps4-crt1-malloc-replace.o" \
    @"$RSP" \
    --whole-archive "$RT/lib/libsf2_ps4_runtime.a" --no-whole-archive \
    -o "$WORK/sf2_ps4" \
    --start-group \
        "$RT/lib/libsf2_ps4_shims.a" \
        "$RT/lib/libglslang.a" \
        "$RT/lib/libglslang-default-resource-limits.a" \
        "$RT/lib/libSPVRemapper.a" \
        -lScePad -lSceAudioOut -lSceUserService -lSceSysmodule \
        --whole-archive "$RT/lib/mesa/"*.a --no-whole-archive \
        "$RT/lib/libz.a" \
        -lSceVideoOut -lSceSystemService \
        "$RT/lib/libc++.a" "$RT/lib/libc++abi.a" \
        -lSceNet -lSceSysmodule -lSceSystemService \
        -lkernel_sys -lkernel -lc -lSceLibcInternal -lclang_rt.builtins-x86_64 \
        "$RT/lib/libc++.a" "$RT/lib/libc++abi.a" \
        "$RT/lib/openorbis/libunwind.a" \
    --end-group

# ---- 6. Create eboot.bin (fake SELF) ----
echo "=== Creating eboot.bin ==="
STAGE="$WORK/stage"
rm -rf "$STAGE"
mkdir -p "$STAGE/sce_sys/about" "$STAGE/sce_module"

mkdir -p "$WORK/oo_root"
ln -sfn "$RT/lib/openorbis" "$WORK/oo_root/lib"
OO_PS4_TOOLCHAIN="$WORK/oo_root" "$RT/bin/create-fself" \
    -in="$WORK/sf2_ps4" \
    -out="$WORK/sf2_ps4.oelf" \
    --eboot "$STAGE/eboot.bin" \
    --paid "$PS4_PAID" \
    --authinfo "$PS4_AUTH_INFO"

# ---- 7. Package PS4 PKG ----
echo "=== Packaging PS4 PKG ==="
cp -rn "$RT/pkg/sce_module/"* "$STAGE/sce_module/" 2>/dev/null || true
cp -n "$RT/pkg/sce_sys/about/right.sprx" "$STAGE/sce_sys/about/right.sprx" 2>/dev/null || true
if [ -f "$ROOT/icon0.png" ]; then
    cp "$ROOT/icon0.png" "$STAGE/sce_sys/icon0.png"
elif [ -f "$RT/pkg/default_icon0.png" ]; then
    cp "$RT/pkg/default_icon0.png" "$STAGE/sce_sys/icon0.png"
fi

export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1
export LD_LIBRARY_PATH="$RT/lib/ssl11:${LD_LIBRARY_PATH:-}"
PKGTOOL="$RT/bin/PkgTool.Core"
SFO="$STAGE/sce_sys/param.sfo"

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

OUT_DIR="$ROOT/out"
mkdir -p "$OUT_DIR"
(
    cd "$STAGE"
    FILES="$(find eboot.bin sce_sys sce_module -type f | sort | tr '\n' ' ')"
    "$RT/bin/create-gp4" -out "$STAGE/pkg.gp4" --content-id="$CONTENT_ID" --files "$FILES"
    "$PKGTOOL" pkg_build "$STAGE/pkg.gp4" "$STAGE"
)
cp "$STAGE/${CONTENT_ID}.pkg" "$OUT_DIR/${CONTENT_ID}.pkg"
ls -lh "$OUT_DIR/${CONTENT_ID}.pkg"

# Optional: build official SF2 boot splash pack from user's own romfs.img if present
if [ -f "$ROOT/tools/gen_boot_splash.py" ] && [ ! -f "$OUT_DIR/boot_splash.bin" ]; then
    ROMFS_CAND=""
    for rc in \
        "$INPUT_DIR" \
        "${INPUT_DIR:+$(dirname "$INPUT_DIR")}" \
        "$ROOT/dump" \
        "$ROOT/dump/update" \
        "$ROOT/game/extracted/update"; do
        if [ -n "$rc" ] && { [ -f "$rc/romfs.img" ] || [ -f "$rc/romfs/Data/sharedassets0.assets" ]; }; then
            ROMFS_CAND="$rc"
            break
        fi
    done
    if [ -n "$ROMFS_CAND" ] && python3 -c "import UnityPy, PIL" >/dev/null 2>&1; then
        echo "=== Generating native boot splash pack from your RomFS ==="
        python3 "$ROOT/tools/gen_boot_splash.py" --extracted "$ROMFS_CAND" --ini "$ROOT/ps4/sf2recomp_ps4.ini" --out "$OUT_DIR/boot_splash.bin" || true
    fi
fi

echo "=== DONE: $OUT_DIR/${CONTENT_ID}.pkg ==="
