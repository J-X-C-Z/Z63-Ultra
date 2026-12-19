#ifndef FENESTRA_Z63_LUT3D_H
#define FENESTRA_Z63_LUT3D_H

#include <stdint.h>

#define FX_Z63_LUT3D_SLOTS 4u
#define FX_Z63_LUT3D_PAGE_SLOTS FX_Z63_LUT3D_SLOTS
#define FX_Z63_LUT3D_MAX_FILES 64u
#define FX_Z63_LUT3D_OFF FX_Z63_LUT3D_SLOTS
#define FX_Z63_LUT3D_FILE_OFF FX_Z63_LUT3D_MAX_FILES
#define FX_Z63_LUT3D_SLOT_COUNT (FX_Z63_LUT3D_SLOTS + 1u)
#define FX_Z63_LUT3D_DIR "A:\\FENESTRA\\LUTS"
#define FX_Z63_LUT3D_PREFIX FX_Z63_LUT3D_DIR "\\"
#define FX_Z63_LUT3D_RED_REC709_DIR "A:\\FENESTRA\\LUTS\\RED_REC709"
#define FX_Z63_LUT3D_RED_REC709_PREFIX FX_Z63_LUT3D_RED_REC709_DIR "\\"
#define FX_Z63_LUT3D_RED_CREATIVE_DIR "A:\\FENESTRA\\LUTS\\RED_CREATIVE"
#define FX_Z63_LUT3D_RED_CREATIVE_PREFIX FX_Z63_LUT3D_RED_CREATIVE_DIR "\\"
#define FX_Z63_LUT3D_PATH_MAX 128u
#define FX_Z63_LUT3D_NAME_MAX 32u
#define FX_Z63_LUT3D_FILE_NAME_MAX 64u
#define FX_Z63_LUT3D_FILE_MAX (16u * 1024u * 1024u)

enum {
    FX_Z63_LUT3D_SRC_USER = 0u,
    FX_Z63_LUT3D_SRC_RED_REC709 = 1u,
    FX_Z63_LUT3D_SRC_RED_CREATIVE = 2u,
    FX_Z63_LUT3D_SRC_COUNT = 3u,
};

/* Input colour space of a cube, decided from its gray axis (not its name):
 * a Log3G10->Rec709 restore LUT lifts mid grey ~0.333 to ~0.43..0.81 and
 * flattens below black, while a Rec709-input creative LUT stays near
 * identity.  Measured on the 64 stock RED cubes: restore |y-x| 0.12..0.24,
 * creative 0.00..0.11. */
enum {
    FX_Z63_LUT3D_IN_UNKNOWN = 0u,
    FX_Z63_LUT3D_IN_REC709 = 1u,
    FX_Z63_LUT3D_IN_LOG3G10 = 2u,
};
/* Group shown in the 0x7019 list; restore sorts first. */
enum {
    FX_Z63_LUT3D_GRP_RESTORE = 0u,
    FX_Z63_LUT3D_GRP_CREATIVE = 1u,
};
#define FX_Z63_LUT3D_LOG3G10_DEVIATION 8192u

#define FX_Z63_LUT3D_ERR_FORMAT (-1)
#define FX_Z63_LUT3D_ERR_IO (-2)
#define FX_Z63_LUT3D_ERR_RANGE (-3)
#define FX_Z63_LUT3D_ERR_LIMIT (-4)
#define FX_Z63_LUT3D_ERR_INSTALL (-5)
#define FX_Z63_LUT3D_ERR_SAVE (-6)
/* No cube matches the Log being shot (e.g. only Log3G10-input restores exist
 * while the camera shoots N-Log). */
#define FX_Z63_LUT3D_ERR_INPUT (-7)

enum {
    FX_Z63_LUT3D_STRENGTH_100 = 100u,
    FX_Z63_LUT3D_STRENGTH_75 = 75u,
    FX_Z63_LUT3D_STRENGTH_50 = 50u,
    FX_Z63_LUT3D_STRENGTH_25 = 25u,
};
#define FX_Z63_LUT3D_STRENGTH_DEFAULT FX_Z63_LUT3D_STRENGTH_100
enum {
    FX_Z63_VA_MODE_OFF = 0u,
    FX_Z63_VA_MODE_MONITOR = 1u,
    FX_Z63_VA_MODE_BURN = 2u,
    FX_Z63_VA_MODE_BOTH = 3u,
    FX_Z63_VA_MODE_COUNT = 4u,
};
#define FX_Z63_LUT3D_ROUTE_MONITOR FX_Z63_VA_MODE_MONITOR
#define FX_Z63_LUT3D_ROUTE_DUAL FX_Z63_VA_MODE_BOTH
#define FX_Z63_LUT3D_ROUTE_COUNT FX_Z63_VA_MODE_COUNT
#define FX_Z63_LUT3D_ROUTE_DEFAULT FX_Z63_VA_MODE_BOTH
#define FX_Z63_LUT3D_ROUTE_LEGACY_MONITOR 0u
#define FX_Z63_LUT3D_ROUTE_LEGACY_DUAL 1u
enum {
    FX_Z63_LUT3D_KIND_CREATIVE = 0u,
    FX_Z63_LUT3D_KIND_PASSTHROUGH = 1u,
    FX_Z63_LUT3D_KIND_COUNT = 2u,
};

/* Returns bytes read, 0 at EOF, or a negative error. */
typedef int (*fx_z63_lut3d_read_fn)(void *ctx, uint8_t *dst, uint32_t cap);

int fx_z63_lut3d_parse_stream(fx_z63_lut3d_read_fn read, void *ctx, uint32_t *out_size);
int fx_z63_lut3d_load_card(const char *path);
/* Last load/install failure (FX_Z63_LUT3D_ERR_*) or 0; shown on the LUT menu. */
int fx_z63_lut3d_error(void);
void fx_z63_lut3d_clear(void);
int fx_z63_lut3d_active(void);
uint32_t fx_z63_lut3d_size(void);
uint64_t fx_z63_lut3d_generation(void);
/* Normalized full-scale RGB in/out (0..65535), tetrahedral interpolation.
 * Returns 1 when applied. */
int fx_z63_lut3d_sample_q16(uint16_t r, uint16_t g, uint16_t b, uint16_t out[3]);
/* Blend the LUT result with identity RGB using a Q15 strength weight. */
int fx_z63_lut3d_sample_mix_q16(uint16_t r, uint16_t g, uint16_t b,
                                uint32_t strength, uint16_t out[3]);
/* Resample the active LUT along the neutral axis to a 229-point Q15 curve. */
int fx_z63_lut3d_resample_curve229_q15(uint32_t strength, uint16_t out[229]);

#endif
