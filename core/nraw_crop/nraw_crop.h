#ifndef Z63_NRAW_CROP_H
#define Z63_NRAW_CROP_H

#include <stdint.h>
#include "z63_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define Z63_NRAW_CROP_CAVE_SIZE 0x400u

/*
 * Safe Stage-1 N-RAW digital framing presets on Z6III C2.01:
 * Output dims strictly stay <= sensor descriptor dims (16px aligned) without
 * mutating per-unit SNOR record 0x63.
 */
typedef enum z63_nraw_crop_mode {
    Z63_NRAW_CROP_STOCK = 0, /* Stock 16:9 (restore original instruction & zero cave) */
    Z63_NRAW_CROP_239   = 1, /* 2.39:1 Anamorphic/Scope width-fit */
    Z63_NRAW_CROP_185   = 2, /* 1.85:1 Cinema flat width-fit */
    Z63_NRAW_CROP_4_3   = 3, /* 4:3 Classic height-fit */
    Z63_NRAW_CROP_1_1   = 4  /* 1:1 Square height-fit */
} z63_nraw_crop_mode_t;

/*
 * Inspect current N-RAW crop state (0..4) or -1 if foreign words / mismatch.
 */
int z63_nraw_crop_detect_io(const z63_mem_io_t *io);

/*
 * Apply `mode` (0..4) safely on Z6III C2.01. Composable with core/nraw_codec_tiers/.
 * Returns 0 on success, -1 on mismatch/invalid arg, or negative io error.
 */
int z63_nraw_crop_apply_io(const z63_mem_io_t *io, z63_nraw_crop_mode_t mode);

#ifdef __cplusplus
}
#endif

#endif /* Z63_NRAW_CROP_H */
