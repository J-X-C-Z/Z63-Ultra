#!/bin/sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
NLOADER=${NLOADER:-"$REPO/../NLoader"}
OUT=${1:-"$REPO/out/nloader_zhfont"}
SDK=${SDK:-"$NLOADER/sdk"}

if [ -z "${CC:-}" ]; then
    if command -v clang >/dev/null 2>&1; then
        CC=clang
    elif [ -x /c/msys64/mingw64/bin/clang.exe ]; then
        CC=/c/msys64/mingw64/bin/clang.exe
    elif [ -x /mingw64/bin/clang.exe ]; then
        CC=/mingw64/bin/clang.exe
    else
        echo "error: clang not found (set CC=...)" >&2
        exit 1
    fi
fi

NLOADER_BIN=""
for cand in \
    "${NLOADER_CLI:-}" \
    "$NLOADER/tool/nloader/target/debug/nloader.exe" \
    "$NLOADER/tool/nloader/target/debug/nloader"; do
    if [ -n "$cand" ] && [ -x "$cand" ]; then
        NLOADER_BIN="$cand"
        break
    fi
done
if [ -z "$NLOADER_BIN" ]; then
    echo "error: nloader CLI not found under $NLOADER" >&2
    exit 1
fi

DECL="$HERE/zhfont.json"
if [ ! -f "$DECL" ]; then
    echo "error: missing $DECL" >&2
    exit 1
fi

mkdir -p "$OUT/obj"
RES=$($CC -print-resource-dir)/include
COMMON="--target=aarch64-none-elf -march=armv8-a -mgeneral-regs-only
 -ffreestanding -fno-common -fno-stack-protector -fno-unwind-tables
 -fno-asynchronous-unwind-tables -fPIC -fvisibility=hidden -nostdinc
 -isystem $RES -I $SDK -I $REPO/core/zh_font
 -fno-jump-tables -fno-builtin -O2 -Wall -Wextra -Werror"

$CC $COMMON -c "$REPO/core/zh_font/zh_font_loader.c" -o "$OUT/obj/zh_font_loader.o"
$CC $COMMON -c "$HERE/zhfont_nlb.c" -o "$OUT/obj/zhfont_nlb.o"
$CC --target=aarch64-none-elf -x assembler-with-cpp -DNLR_PROGRAM_FOREGROUND \
    -c "$SDK/crt0.s" -o "$OUT/obj/crt0_fg.o"

rm -f "$OUT/ZHFONT.NLB" "$OUT/MANIFEST"
"$NLOADER_BIN" program \
    --decl "$DECL" \
    --object "$OUT/obj/crt0_fg.o" \
    --object "$OUT/obj/zhfont_nlb.o" \
    --object "$OUT/obj/zh_font_loader.o" \
    --manifest "$OUT/MANIFEST" \
    --out "$OUT/ZHFONT.NLB"

ls -l "$OUT/ZHFONT.NLB" "$OUT/MANIFEST"
