#ifndef Z63_R3D_NE_H
#define Z63_R3D_NE_H

#include <stdint.h>
#include "z63_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define Z63_R3D_CAVE_SIZE 0x400u

/*
 * Inspect C2.01 firmware slots and W2 cave [0x416F0000..0x416F0400).
 * Returns:
 *   0 = stock (OFF)
 *   1 = armed (R3D NE enabled, composable with N-RAW bitrate tiers)
 *  -1 = foreign/corrupted words or cave occupied by unknown code
 */
int z63_r3d_ne_detect_io(const z63_mem_io_t *io);

/*
 * Apply (enable != 0) or disarm back to stock (enable == 0) R3D NE (.R3D)
 * on Nikon Z6III C2.01.
 * Returns 0 on success, -1 on pre-flight mismatch/invalid args, or negative io error.
 */
int z63_r3d_ne_apply_io(const z63_mem_io_t *io, int enable);

#ifdef __cplusplus
}
#endif

#endif /* Z63_R3D_NE_H */
