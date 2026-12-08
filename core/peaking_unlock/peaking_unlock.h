#ifndef Z63_PEAKING_UNLOCK_H
#define Z63_PEAKING_UNLOCK_H

#include "z63_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Inspect C2.01 focus peaking menu grey-out / visibility sites:
 *   Returns 0 = stock, 1 = unlocked, -1 = unexpected foreign words.
 */
int z63_peaking_unlock_detect_io(const z63_mem_io_t *io);

/*
 * Enable (enable != 0 -> force w1=1) or restore stock (enable == 0 -> mov w1, wzr)
 * on Z6III C2.01.
 * Returns 0 on success, -1 on mismatch/invalid args, or negative io error.
 */
int z63_peaking_unlock_apply_io(const z63_mem_io_t *io, int enable);

#ifdef __cplusplus
}
#endif

#endif /* Z63_PEAKING_UNLOCK_H */
