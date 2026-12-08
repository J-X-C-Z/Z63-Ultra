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

#define Z63_GYRO_RING_CAP 512u

typedef struct z63_gyro_ring {
    volatile uint32_t head;
    volatile uint32_t tail;
    volatile uint32_t dropped;
    z63_evr_sample_t items[Z63_GYRO_RING_CAP];
} z63_gyro_ring_t;

void     z63_gyro_ring_init(z63_gyro_ring_t *r);
int      z63_gyro_ring_push(z63_gyro_ring_t *r, const z63_evr_sample_t *s);
int      z63_gyro_ring_pop(z63_gyro_ring_t *r, z63_evr_sample_t *out);
uint32_t z63_gyro_ring_dropped(const z63_gyro_ring_t *r);

/*
 * Format the Gyroflow .gcsv header. `tick_hz` is the frequency of the counter that produced
 * z63_evr_sample_t::ts_ticks (cntfrq_el0); tscale is written as 1/tick_hz so the time axis is
 * correct whatever the counter runs at. Only the three gyro-ordered channels (v[0..2]) are
 * exported: the firmware analysis (GYRO_IBIS_EXPORT.md sec. 8.2) leaves which of the six s16
 * are gyro vs IBIS displacement unresolved, so v[3..5] stay in the diagnostic CSV only and are
 * NOT labelled as accelerometer. gscale is unverified (no firmware-proven unit).
 * Returns the byte count, or -1 on tick_hz == 0 / small buffer.
 */
int z63_gcsv_format_header(char *out, size_t cap, uint64_t tick_hz);

/* Format one .gcsv sample row: ts_ticks,v0,v1,v2. */
int z63_gcsv_format_sample(char *out, size_t cap, const z63_evr_sample_t *s);

/* Format full IBIS + Gyro diagnostic CSV header and row. */
int z63_ibis_format_header(char *out, size_t cap);
int z63_ibis_format_sample(char *out, size_t cap, const z63_evr_sample_t *s);

/*
 * Extract folder prefix (e.g. "A:\\DCIM\\100NCZ63\\") and 8.3-style basename stem
 * (e.g. "DSC_0001") from a DCF_DIR_WRAP / DCF_NAME_ENTRY path when `type_idx` names a
 * video clip (5=MOV, 6=NEV/R3D, 7=MP4) while `rec_state != 0`, or a video temp file
 * (9=~EV, 10=~OV, 11=~P4). `out_dir` is optional (may be NULL). Returns 1 on match, 0 else.
 */
int z63_gyro_extract_video_path(const char *dcf_path, uint32_t type_idx,
                                uint32_t rec_state, char out_dir[48], char out_stem[16]);
int z63_gyro_extract_video_stem(const char *dcf_name, uint32_t type_idx,
                                uint32_t rec_state, char out_stem[16]);

/* Build "<stem>.GCSV", "GYRO/<stem>.GCSV", or "<dir><stem>.GCSV" cleanly. */
int z63_gcsv_make_filename(const char *stem, char *out, size_t cap, int with_dir);
int z63_gcsv_make_sidecar_path(const char *dir, const char *stem, char *out, size_t cap);

/* Batching buffered writer so high-rate captures don't issue a card syscall per sample line. */
typedef int (*z63_gcsv_write_fn)(void *ctx, const char *data, uint32_t len);
typedef struct z63_gcsv_writer {
    char *buf;
    uint32_t cap;
    uint32_t pos;
    z63_gcsv_write_fn write_fn;
    void *ctx;
    uint32_t errors;
} z63_gcsv_writer_t;

void z63_gcsv_writer_init(z63_gcsv_writer_t *w, char *buf, uint32_t cap,
                          z63_gcsv_write_fn write_fn, void *ctx);
int  z63_gcsv_writer_write(z63_gcsv_writer_t *w, const char *data, uint32_t len);
int  z63_gcsv_writer_flush(z63_gcsv_writer_t *w);

#endif /* Z63_GCSV_H */
