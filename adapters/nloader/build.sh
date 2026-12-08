#!/bin/sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/../.." && pwd)
NLOADER=${NLOADER:-/c/WorkSpace/NLoader}
OUT=${1:-"$REPO/out/nloader"}
CC=${CC:-clang}
SDK=${SDK:-"$NLOADER/sdk"}

rm -rf "$OUT"
mkdir -p "$OUT/obj"
RES=$($CC -print-resource-dir)/include
COMMON="--target=aarch64-none-elf -march=armv8-a -mgeneral-regs-only
 -ffreestanding -fno-common -fno-stack-protector -fno-unwind-tables
 -fno-asynchronous-unwind-tables -fPIC -fvisibility=hidden -nostdinc
 -isystem $RES -I $SDK -I $REPO/include -I $REPO/core/gyro_gcsv
 -DZ63_FW_200 -fno-jump-tables -fno-builtin -O2 -Wall -Wextra -Werror"

$CC $COMMON -c "$REPO/core/gyro_gcsv/gcsv.c" -o "$OUT/obj/gcsv.o"
$CC $COMMON -c "$HERE/nloader_adapter.c" -o "$OUT/obj/nloader_adapter.o"
$CC --target=aarch64-none-elf -x assembler-with-cpp -DNLR_PROGRAM_EXTENSION \
    -c "$SDK/crt0.s" -o "$OUT/obj/crt0.o"

"$NLOADER/tool/nloader/target/debug/nloader" program \
    --decl "$HERE/z63ultra.json" \
    --object "$OUT/obj/crt0.o" \
    --object "$OUT/obj/nloader_adapter.o" \
    --object "$OUT/obj/gcsv.o" \
    --manifest "$OUT/MANIFEST" \
    --out "$OUT/Z63ULTRA.NLB"
ls -l "$OUT/Z63ULTRA.NLB"
