#ifndef Z63_H265_LOG3G10_H
#define Z63_H265_LOG3G10_H

#include <stdint.h>
#include "z63_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define Z63_LOG3G10_CAVE_SIZE 0x800u

/*
 * Inspect C2.01 H.265 Log3G10 slots and W2 cave [0x416F1000..0x416F1800).
 * Returns:
 *   0 = stock (OFF)
 *   1 = armed (ToneMode 3 -> RWGLOG3G10 / 502 + 229-pt curve + colr/nclc)
 *  -1 = foreign/corrupted words or cave collision
 */
int z63_log3g10_detect_io(const z63_mem_io_t *io);

/*
 * Apply (enable != 0) or disarm back to stock (enable == 0) H.265 Log3G10
 * on Nikon Z6III C2.01.
 * Returns 0 on success, -1 on pre-flight mismatch/invalid args, or negative io error.
 */
int z63_log3g10_apply_io(const z63_mem_io_t *io, int enable);

#ifdef __cplusplus
}
#endif

#endif /* Z63_H265_LOG3G10_H */
