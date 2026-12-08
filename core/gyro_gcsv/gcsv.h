#ifndef Z63_GCSV_H
#define Z63_GCSV_H

#include <stdint.h>
#include <stddef.h>

/*
 * 12-byte gyro/IBIS block at EG e-VR object +0x1210 (6 x int16_t)
 * plus VR/e-VR state fields populated by Z63_VA_EVR_MSG10.
 * Verified in Z-Firmware-Analysis/docs/Z6_3/GYRO_IBIS_EXPORT.md.
 */
typedef struct z63_evr_sample {
    uint64_t ts_ticks;
    int16_t  v[6];          /* +0x1210..+0x121A: 3-axis gyro + 3-axis IBIS/VR */
    uint16_t evr_mode;      /* +0x11D0 */
    uint8_t  msg7_flags[2]; /* +0x11D8 */
    uint32_t param32;       /* +0x1200 */
    uint64_t param64;       /* +0x1208 */
} z63_evr_sample_t;

#define Z63_GYRO_RING_CAP 2048u

typedef struct z63_gyro_ring {
    volatile uint32_t head;
    volatile uint32_t tail;
    uint32_t dropped;
    z63_evr_sample_t items[Z63_GYRO_RING_CAP];
} z63_gyro_ring_t;

void z63_gyro_ring_init(z63_gyro_ring_t *r);
int  z63_gyro_ring_push(z63_gyro_ring_t *r, const z63_evr_sample_t *s);
int  z63_gyro_ring_pop(z63_gyro_ring_t *r, z63_evr_sample_t *out);

/* Format Gyroflow .gcsv header (includes gx,gy,gz + ax,ay,az for IBIS channels). */
int z63_gcsv_format_header(char *out, size_t cap);

/* Format one .gcsv sample row: ts_ticks,v0,v1,v2,v3,v4,v5. */
int z63_gcsv_format_sample(char *out, size_t cap, const z63_evr_sample_t *s);

/* Format full IBIS + Gyro diagnostic CSV header and row. */
int z63_ibis_format_header(char *out, size_t cap);
int z63_ibis_format_sample(char *out, size_t cap, const z63_evr_sample_t *s);

#endif /* Z63_GCSV_H */
