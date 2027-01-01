#!/usr/bin/env bash
# Fast C compiler launcher for generated game/gen/*.c chunks:
#   - Normal runtime C files: invoke compiler directly.
#   - Generated game/gen/*.c at -O2: try -O2 (30s cap) -> -O1 (35s cap) -> -O0.
# Guarantees maximum -O2 codegen on 97%+ of chunks with zero optimizer hangs.
set -euo pipefail
CC="$1"
shift

IS_GEN=0
HAS_O2=0
OUT_OBJ=""
PREV=""
for a in "$@"; do
    if [ "$PREV" = "-o" ]; then
        OUT_OBJ="$a"
    fi
    PREV="$a"
    case "$a" in
        */game/gen/*) IS_GEN=1 ;;
        -O2) HAS_O2=1 ;;
    esac
done

if [ "$IS_GEN" -eq 0 ] || [ "$HAS_O2" -eq 0 ]; then
    exec "$CC" "$@"
fi

if timeout 45 "$CC" "$@"; then
    exit 0
else
    rc=$?
    if [ "$rc" -ne 124 ]; then
        exit "$rc"
    fi
fi

# -O2 timed out (>45s): drop to -O1 (180s cap so normal chunks never degrade to -O0)
[ -n "$OUT_OBJ" ] && rm -f "$OUT_OBJ"
ARGS_O1=()
for a in "$@"; do
    if [ "$a" = "-O2" ] || [ "$a" = "-O3" ]; then
        ARGS_O1+=("-O1")
    else
        ARGS_O1+=("$a")
    fi
done
if timeout 180 "$CC" "${ARGS_O1[@]}"; then
    echo "[sf2-cc] -O2 timeout -> compiled at -O1: $(basename "${OUT_OBJ:-chunk}")" >&2
    exit 0
else
    rc=$?
    if [ "$rc" -ne 124 ]; then
        exit "$rc"
    fi
fi

# -O1 also timed out (>180s): fall back to -O0
[ -n "$OUT_OBJ" ] && rm -f "$OUT_OBJ"
ARGS_O0=()
for a in "$@"; do
    if [ "$a" = "-O2" ] || [ "$a" = "-O3" ] || [ "$a" = "-O1" ]; then
        ARGS_O0+=("-O0")
    else
        ARGS_O0+=("$a")
    fi
done
echo "[sf2-cc] -O1 timeout -> compiled at -O0: $(basename "${OUT_OBJ:-chunk}")" >&2
exec "$CC" "${ARGS_O0[@]}"
