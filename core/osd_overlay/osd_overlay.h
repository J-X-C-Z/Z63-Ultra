#ifndef Z63_OSD_OVERLAY_H
#define Z63_OSD_OVERLAY_H

#include <stdint.h>
#include "z63_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define Z63_OSD_CAVE_SIZE 0x1000u

typedef enum z63_osd_frame {
    Z63_OSD_FRAME_OFF = 0,
    Z63_OSD_FRAME_239 = 1, /* 2.39:1 */
    Z63_OSD_FRAME_185 = 2, /* 1.85:1 */
    Z63_OSD_FRAME_4_3 = 3, /* 4:3 */
    Z63_OSD_FRAME_1_1 = 4, /* 1:1 */
    Z63_OSD_FRAME_9_16 = 5 /* 9:16 vertical guide */
} z63_osd_frame_t;

typedef struct z63_osd_cfg {
    uint8_t frame_mode;  /* z63_osd_frame_t (0..5) */
    uint8_t false_color; /* 0 = OFF, 1 = IRE false color ON */
    uint8_t crosshair;   /* 0 = OFF, 1 = center crosshair ON */
} z63_osd_cfg_t;

/*
 * Fill the 256-entry ARRI-style IRE false color LUT ({Y', U', V', 0} per luma 0..255).
 * Exposed so host unit tests can inspect exact color stops cleanly.
 */
void z63_osd_build_ire_lut(uint8_t lut_bytes[256u * 4u]);

/*
 * Inspect C2.01 LiveView submit call site (0x40E7AA14) and W2 cave [0x416F4000..0x416F5000).
 * Returns:
 *   0 = stock (OFF)
 *   1 = armed (active overlay; `out_cfg` populated if non-NULL)
 *  -1 = foreign words or cave corruption
 */
int z63_osd_overlay_detect_io(const z63_mem_io_t *io, z63_osd_cfg_t *out_cfg);

/*
 * Apply `cfg` (if all fields are 0 -> disarm to stock BL and zero the cave).
 * Safe on live transitions (disarms BL before rewriting W2 cave, then re-arms).
 * Returns 0 on success, -1 on mismatch/invalid arg, or negative io error.
 */
int z63_osd_overlay_apply_io(const z63_mem_io_t *io, const z63_osd_cfg_t *cfg);

#ifdef __cplusplus
}
#endif

#endif /* Z63_OSD_OVERLAY_H */
