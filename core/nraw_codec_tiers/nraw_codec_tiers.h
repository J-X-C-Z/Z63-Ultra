#ifndef Z63_NRAW_CODEC_TIERS_H
#define Z63_NRAW_CODEC_TIERS_H

#include <stdint.h>
#include "z63_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define Z63_NRAW_TIER_CAVE_SIZE 0x400u

typedef enum z63_nraw_tier_mode {
    Z63_NRAW_TIER_STOCK = 0, /* Stock: High=30 (idx 2), Normal=15 (idx 7) */
    Z63_NRAW_TIER_40_25 = 1, /* High->40 (idx 3), Normal->25 (idx 8) */
    Z63_NRAW_TIER_50_25 = 2, /* High->50 (idx 4), Normal->25 (idx 8) */
    Z63_NRAW_TIER_60_30 = 3, /* High->60 (idx 5), Normal->30 (idx 2) [Exp >3.786G at 6K30] */
    Z63_NRAW_TIER_70_30 = 4, /* High->70 (idx 6), Normal->30 (idx 2) [Exp >3.786G] */
    Z63_NRAW_TIER_25_15 = 5  /* High->25 (idx 8), Normal->15 (idx 7) [Compact] */
} z63_nraw_tier_mode_t;

/*
 * Detect current active N-RAW bitrate tier mode on Z6III C2.01.
 * Returns Z63_NRAW_TIER_* (0..5) or -1 if foreign/corrupted state.
 */
int z63_nraw_tier_detect_io(const z63_mem_io_t *io);

/*
 * Apply `mode` (0..5) cleanly on Z6III C2.01 (transitioning directly between
 * active modes or restoring stock + zeroing cave when mode == STOCK).
 * Composable with core/r3d_ne/ (zero overlapping addresses).
 * Returns 0 on success, -1 on invalid args / foreign firmware words, or negative io error.
 */
int z63_nraw_tier_apply_io(const z63_mem_io_t *io, z63_nraw_tier_mode_t mode);

#ifdef __cplusplus
}
#endif

#endif /* Z63_NRAW_CODEC_TIERS_H */
