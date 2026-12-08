#!/bin/sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
NLOADER=${NLOADER:-"$REPO/../NLoader"}
OUT=${1:-"$REPO/out/nloader_c201"}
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

DECL_FG="$HERE/z63ultra.json"
DECL_AUTO="$HERE/z63pauto.json"
if [ ! -f "$DECL_FG" ] || [ ! -f "$DECL_AUTO" ]; then
    echo "error: missing declaration json under $HERE" >&2
    exit 1
fi

mkdir -p "$OUT/obj"
RES=$($CC -print-resource-dir)/include
COMMON="--target=aarch64-none-elf -march=armv8-a -mgeneral-regs-only
 -ffreestanding -fno-common -fno-stack-protector -fno-unwind-tables
 -fno-asynchronous-unwind-tables -fPIC -fvisibility=hidden -nostdinc
 -isystem $RES -I $SDK -I $REPO/include -I $REPO/core/gyro_gcsv -I $REPO/core/z63patch_c201 -I $REPO/core/r3d_ne -I $REPO/core/h265_log3g10 -I $REPO/core/nraw_codec_tiers -I $REPO/core/nraw_crop -I $REPO/core/osd_overlay -I $REPO/core/peaking_unlock -I $REPO/core/quality_unlock -I $REPO/core/shooting_presets -I $REPO/core/ipu_models -I $REPO/core/zh_font -I $REPO/adapters/nloader
 -fno-jump-tables -fno-builtin -O2 -Wall -Wextra -Werror"

$CC $COMMON -c "$REPO/core/gyro_gcsv/gcsv.c" -o "$OUT/obj/gcsv.o"
$CC $COMMON -c "$REPO/core/z63patch_c201/z63patch_c201.c" -o "$OUT/obj/z63patch_c201.o"
$CC $COMMON -c "$REPO/core/r3d_ne/r3d_ne.c" -o "$OUT/obj/r3d_ne.o"
$CC $COMMON -c "$REPO/core/h265_log3g10/h265_log3g10.c" -o "$OUT/obj/h265_log3g10.o"
$CC $COMMON -c "$REPO/core/nraw_codec_tiers/nraw_codec_tiers.c" -o "$OUT/obj/nraw_codec_tiers.o"
$CC $COMMON -c "$REPO/core/nraw_crop/nraw_crop.c" -o "$OUT/obj/nraw_crop.o"
$CC $COMMON -c "$REPO/core/osd_overlay/osd_overlay.c" -o "$OUT/obj/osd_overlay.o"
$CC $COMMON -c "$REPO/core/peaking_unlock/peaking_unlock.c" -o "$OUT/obj/peaking_unlock.o"
$CC $COMMON -c "$REPO/core/quality_unlock/quality_unlock.c" -o "$OUT/obj/quality_unlock.o"
$CC $COMMON -c "$REPO/core/shooting_presets/shooting_presets.c" -o "$OUT/obj/shooting_presets.o"
$CC $COMMON -c "$REPO/core/ipu_models/ipu_models.c" -o "$OUT/obj/ipu_models.o"
$CC $COMMON -c "$REPO/core/zh_font/zh_font_loader.c" -o "$OUT/obj/zh_font_loader.o"
$CC $COMMON -c "$REPO/adapters/nloader/nlr_z63p_bridge.c" -o "$OUT/obj/nlr_z63p_bridge.o"
$CC $COMMON -c "$REPO/adapters/nloader/nlr_gyro_bg.c" -o "$OUT/obj/nlr_gyro_bg.o"
$CC $COMMON -c "$HERE/nloader_adapter.c" -o "$OUT/obj/nloader_adapter.o"
$CC $COMMON -c "$HERE/z63patch_auto.c" -o "$OUT/obj/z63patch_auto.o"
$CC --target=aarch64-none-elf -x assembler-with-cpp -DNLR_PROGRAM_FOREGROUND \
    -c "$SDK/crt0.s" -o "$OUT/obj/crt0_fg.o"
$CC --target=aarch64-none-elf -x assembler-with-cpp -DNLR_PROGRAM_EXTENSION \
    -c "$SDK/crt0.s" -o "$OUT/obj/crt0_ext.o"

rm -f "$OUT/Z63ULTRA.NLB" "$OUT/Z63PAUTO.NLB" "$OUT/MANIFEST" "$OUT/MANIFEST.fg" "$OUT/MANIFEST.auto"
"$NLOADER_BIN" program \
    --decl "$DECL_FG" \
    --object "$OUT/obj/crt0_fg.o" \
    --object "$OUT/obj/nloader_adapter.o" \
    --object "$OUT/obj/nlr_z63p_bridge.o" \
    --object "$OUT/obj/nlr_gyro_bg.o" \
    --object "$OUT/obj/gcsv.o" \
    --object "$OUT/obj/z63patch_c201.o" \
    --object "$OUT/obj/r3d_ne.o" \
    --object "$OUT/obj/h265_log3g10.o" \
    --object "$OUT/obj/nraw_codec_tiers.o" \
    --object "$OUT/obj/nraw_crop.o" \
    --object "$OUT/obj/osd_overlay.o" \
    --object "$OUT/obj/peaking_unlock.o" \
    --object "$OUT/obj/quality_unlock.o" \
    --object "$OUT/obj/shooting_presets.o" \
    --object "$OUT/obj/ipu_models.o" \
    --object "$OUT/obj/zh_font_loader.o" \
    --manifest "$OUT/MANIFEST.fg" \
    --out "$OUT/Z63ULTRA.NLB"

"$NLOADER_BIN" program \
    --decl "$DECL_AUTO" \
    --object "$OUT/obj/crt0_ext.o" \
    --object "$OUT/obj/z63patch_auto.o" \
    --object "$OUT/obj/nlr_z63p_bridge.o" \
    --object "$OUT/obj/nlr_gyro_bg.o" \
    --object "$OUT/obj/gcsv.o" \
    --object "$OUT/obj/z63patch_c201.o" \
    --object "$OUT/obj/r3d_ne.o" \
    --object "$OUT/obj/h265_log3g10.o" \
    --object "$OUT/obj/nraw_codec_tiers.o" \
    --object "$OUT/obj/nraw_crop.o" \
    --object "$OUT/obj/osd_overlay.o" \
    --object "$OUT/obj/peaking_unlock.o" \
    --object "$OUT/obj/quality_unlock.o" \
    --object "$OUT/obj/zh_font_loader.o" \
    --manifest "$OUT/MANIFEST.auto" \
    --out "$OUT/Z63PAUTO.NLB"

{
    grep '^#' "$OUT/MANIFEST.fg" | head -n 1
    grep -v '^#' "$OUT/MANIFEST.fg"
    grep -v '^#' "$OUT/MANIFEST.auto"
} > "$OUT/MANIFEST"
rm -f "$OUT/MANIFEST.fg" "$OUT/MANIFEST.auto"

ls -l "$OUT/Z63ULTRA.NLB" "$OUT/Z63PAUTO.NLB"
