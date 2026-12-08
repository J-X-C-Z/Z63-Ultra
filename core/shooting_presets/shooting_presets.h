#ifndef Z63_SHOOTING_PRESETS_H
#define Z63_SHOOTING_PRESETS_H

#include <stdint.h>
#include "z63_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct z63_setting_io {
    uint32_t (*get_setting)(void *ctx, uint32_t key);
    void     (*set_setting)(void *ctx, uint32_t key, uint32_t val);
    void      *ctx;
} z63_setting_io_t;

typedef struct z63_shoot_state {
    uint32_t picture_control; /* Z63_KEY_PICTURE_CONTROL (0..3) */
    uint32_t wb_mode;         /* Z63_KEY_WB_MODE (0..9) */
    uint32_t wb_sub;          /* Z63_KEY_WB_SUB (0..3) */
} z63_shoot_state_t;

typedef enum z63_shoot_preset_id {
    Z63_PRESET_PORTRAIT_DAY = 0, /* PC=1, WB=2 (Direct Sunlight), sub=0 */
    Z63_PRESET_CLOUDY_SOFT  = 1, /* PC=0, WB=3 (Cloudy), sub=1 */
    Z63_PRESET_TUNGSTEN_IND = 2, /* PC=2, WB=5 (Incandescent), sub=0 */
    Z63_PRESET_MANUAL_KELV  = 3  /* PC=3, WB=8 (Choose Color Temp), sub=0 */
} z63_shoot_preset_id_t;

/*
 * Verify C2.01 GetSetting / SetSetting thunks (0x403FFCD0 / 0x403FFCD4) match
 * stock firmware instructions before issuing native calls.
 * Returns 0 if safe, -1 on mismatch or invalid io.
 */
int z63_setting_verify_c201_io(const z63_mem_io_t *io);

/* Read current PC/WB keys through `sio`. Returns 0 on success, -1 on error. */
int z63_shoot_read_state(const z63_setting_io_t *sio, z63_shoot_state_t *out);

/* Write a single setting key cleanly with read-back verification. */
int z63_shoot_set_pc(const z63_setting_io_t *sio, uint32_t pc_val);
int z63_shoot_set_wb_mode(const z63_setting_io_t *sio, uint32_t wb_mode);
int z63_shoot_set_wb_sub(const z63_setting_io_t *sio, uint32_t wb_sub);

/* Apply one of the curated quick presets and verify read-back. */
int z63_shoot_apply_preset(const z63_setting_io_t *sio, z63_shoot_preset_id_t preset);

/* Image-quality type (key Z63_KEY_IMAGE_QUALITY). Only these three values are valid. */
#define Z63_QUALITY_RAW_JPEG 0u
#define Z63_QUALITY_RAW      1u
#define Z63_QUALITY_JPEG     3u

/* Read the stored image-quality type. Returns 0 on success, -1 on error. */
int z63_shoot_read_quality(const z63_setting_io_t *sio, uint32_t *out);

/* Write one of Z63_QUALITY_* with read-back verification. -1 on invalid value / mismatch. */
int z63_shoot_set_quality(const z63_setting_io_t *sio, uint32_t quality);

/* Cycle order RAW+JPEG -> RAW -> JPEG -> RAW+JPEG; any unknown value maps to RAW+JPEG. */
uint32_t z63_shoot_next_quality(uint32_t cur);

#ifdef __cplusplus
}
#endif

#endif /* Z63_SHOOTING_PRESETS_H */
