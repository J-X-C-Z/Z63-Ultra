#ifndef Z63_QUALITY_UNLOCK_H
#define Z63_QUALITY_UNLOCK_H

#include "z63_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * C2.01 Image-quality menu & i-menu unlock for HSFC burst modes (C15/C30/C60/C120).
 * Stock: in HSFC modes the menu, secondary strip, and i-menu UI sites see "HSFC = true"
 * and fall back to a 2-option JPEG-only key (0x04000F64: Fine/Norm) instead of 0x06000502.
 * Unlock: the 20 UI `bl 0x403BDD94` call sites become `mov w0, wzr` (HSFC = false for UI/menu
 * and i-menu only; capture pipeline callers and G11 pre-capture hooks stay stock).
 * Display fix (HSFC only): the setting service forces effective-quality key 0x2403 to a JPEG value, so
 * the i-menu tile icon and live-view info bar show FINE while 0x06000502 = RAW (capture is RAW via G11).
 * Keeps 0x403FFCD0 stock and hooks the UI-only 0x2403 reads (3 single-key BLs + UI batch getter 0x406E8978)
 * into a 0x180-byte cave at Z63_VA_QUALITY_DISP_CAVE that returns 3 (RAW) for 0x2403 iff HSFC predicate
 * 0x403BDD94 is true and 0x06000502 == 1.
 *   detect: 0 = stock, 1 = unlocked, 2 = clean mixed/partial (upgradeable & revertible), -1 = foreign / invalid io
 *   apply : enable != 0 unlock/upgrade, enable == 0 restore stock; 0 on success, -1 / negative io error
 */
#define Z63_QUALITY_DISP_CAVE_SIZE 0x180u

int z63_quality_unlock_detect_io(const z63_mem_io_t *io);
int z63_quality_unlock_apply_io(const z63_mem_io_t *io, int enable);

#ifdef __cplusplus
}
#endif

#endif /* Z63_QUALITY_UNLOCK_H */
