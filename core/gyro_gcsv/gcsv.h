#ifndef Z63_GCSV_H
#define Z63_GCSV_H

#include <stdint.h>
#include <stddef.h>

/*
 * 12-byte gyro/IBIS block at EG e-VR object +0x1210 (6 x int16_t).
 * Verified in Z-Firmware-Analysis/docs/Z6_3/GYRO_IBIS_EXPORT.md.
 */
typedef struct z63_evr_gyro_raw {
    int16_t v[6];
} z63_evr_gyro_raw_t;

/* Format standard Gyroflow .gcsv header into out[cap]. Returns bytes written or <0 on error. */
int z63_gcsv_format_header(char *out, size_t cap, double tscale_s, double gscale, double ascale);

/* Format one .gcsv sample row (timestamp_ticks, gx, gy, gz) into out[cap]. */
int z63_gcsv_format_sample(char *out, size_t cap, uint64_t ts_ticks, const z63_evr_gyro_raw_t *raw);

#endif /* Z63_GCSV_H */
