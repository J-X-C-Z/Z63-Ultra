#ifndef NLR_GYRO_BG_H
#define NLR_GYRO_BG_H

#include <stdint.h>
#include "nlr.h"
#include "gcsv.h"
#include "z63_platform.h"

#ifdef __cplusplus
extern "C" {
#endif

#define Z63_GYRO_BG_MAGIC 0x5A364247u /* "Z6BG" */

typedef void (*z63_evr_cb_t)(void *oscom, uint32_t mode, uint8_t *evr_obj);
typedef void (*z63_dcf_cb_t)(const char *name, uint32_t type_idx);

typedef struct z63_gyro_bg {
    uint32_t magic;
    const struct nlr_api *api;
    volatile uint32_t enabled;         /* 1 = background rec armed, 0 = disabled */
    volatile uint32_t manual_busy;     /* 1 = foreground manual mode wants hooks free */
    volatile uint32_t hooks_installed; /* 1 when EVR + DCF trampolines are live */
    volatile uint32_t capturing;       /* 1 while actively pushing evr_msg10 samples */
    volatile uint32_t recording;       /* 1 while a clip .GCSV file is open */
    volatile uint32_t hook_err;        /* non-zero if trampoline install failed */
    volatile uint32_t clips_done;      /* completed clip count since boot */
    volatile uint32_t cur_rows;        /* rows flushed in current/last clip */
    volatile uint32_t cur_werr;        /* write errors in current/last clip */
    volatile uint32_t cur_drop;        /* ring drops in current/last clip */
    volatile uint32_t stem_seq;        /* seqlock counter: odd = write in progress */
    volatile uint32_t saved_in_dcim;   /* 1 if last/current .GCSV opened beside video in DCIM */
    uint64_t pending_tick;             /* cntvct tick when pending_stem was captured */
    char     pending_dir[48];          /* e.g. "A:\\DCIM\\100NCZ63\\" */
    char     pending_stem[16];         /* e.g. "DSC_0001" */
    char     active_stem[16];          /* active/last clip stem */
    z63_gyro_ring_t ring;              /* 512-entry lockless SPSC sample ring */
    _Alignas(64) char write_buf[2048]; /* 2 KiB 64B-aligned write batching buffer */
} z63_gyro_bg_t;

/* Shared counter and sample helpers */
uint64_t z63p_gyro_read_cntvct(void);
uint64_t z63p_gyro_read_cntfrq(void);
void     z63p_evr_parse_sample(const uint8_t *evr_obj, z63_evr_sample_t *out);

/* Shared W2 trampoline install/remove helpers */
int  z63p_evr_trampoline_install(const z63_mem_io_t *io, z63_evr_cb_t cb);
void z63p_evr_trampoline_remove(const z63_mem_io_t *io, const struct nlr_api *api);
int  z63p_dcf_trampoline_install(const z63_mem_io_t *io, z63_dcf_cb_t cb);
void z63p_dcf_trampoline_remove(const z63_mem_io_t *io, const struct nlr_api *api);

/* Resident background recorder control (Z63PAUTO init + Z63ULTRA UI) */
z63_gyro_bg_t *z63p_gyro_bg_get(void);
int  z63p_gyro_bg_init_and_start(const struct nlr_api *api, const z63_mem_io_t *io,
                                 int enable_now, int32_t *out_detail);
void z63p_gyro_bg_set_enabled(int enable);
int  z63p_gyro_bg_pause_for_manual(const struct nlr_api *api, int pause);

#ifdef __cplusplus
}
#endif

#endif /* NLR_GYRO_BG_H */
