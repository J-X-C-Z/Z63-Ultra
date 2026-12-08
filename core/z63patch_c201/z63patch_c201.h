#ifndef Z63PATCH_C201_H
#define Z63PATCH_C201_H

#include <stdint.h>
#include "z63_platform.h"
#include "z63patch_c201_layout.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Bitmask IDs matching z63patch PLAN_IDS (1 << id) */
#define Z63P_GRP_INFRA      (1u << 0)
#define Z63P_GRP_MARKER     (1u << 1)
#define Z63P_GRP_MENU       (1u << 2)
#define Z63P_GRP_INDICATORS (1u << 3)
#define Z63P_GRP_PRORES     (1u << 4)
#define Z63P_GRP_H265       (1u << 5)
#define Z63P_GRP_NRAW       (1u << 6)
#define Z63P_GRP_DESQUEEZE  (1u << 7)
#define Z63P_GRP_LOG        (1u << 8)
#define Z63P_GRP_VIEWASSIST (1u << 9)
#define Z63P_GRP_OPENGATE   (1u << 10)
#define Z63P_GRP_PRECAPTURE (1u << 11)
#define Z63P_GRP_NLOGNR     (1u << 12)
#define Z63P_GRP_BLACKLEVEL (1u << 13)

#define Z63P_GRP_ALL_FEATURES \
    (Z63P_GRP_PRORES | Z63P_GRP_H265 | Z63P_GRP_NRAW | Z63P_GRP_DESQUEEZE | \
     Z63P_GRP_LOG | Z63P_GRP_VIEWASSIST | Z63P_GRP_OPENGATE |               \
     Z63P_GRP_PRECAPTURE | Z63P_GRP_NLOGNR | Z63P_GRP_BLACKLEVEL)

#define Z63P_GRP_ALL_RUNTIME \
    (Z63P_GRP_INFRA | Z63P_GRP_MARKER | Z63P_GRP_MENU | \
     Z63P_GRP_INDICATORS | Z63P_GRP_ALL_FEATURES)

/* Error codes (all negative; hardware patch errors pass through as <= -1) */
#define Z63P_ERR_INVALID      (-1)
#define Z63P_ERR_NO_PAYLOAD   (-2)
#define Z63P_ERR_CAVE_IN_USE  (-3)
#define Z63P_ERR_BAD_BIN      (-4)
#define Z63P_ERR_VERIFY_FAIL  (-5)
#define Z63P_ERR_BUSY_LIVE    (-6)
#define Z63P_ERR_BUSY_DISARM  (-7)
#define Z63P_ERR_FOREIGN_HOOK (-8)
#define Z63P_ERR_IO           (-9)
#define Z63P_ERR_CFG_LOWBYTE  (-10)

/* Control block @ Z63P_CTRL_VA (64 B = 1 cache line) */
#define Z63P_CTRL_MAGIC       0x4C5254434E33365AULL /* "Z63NCTRL" */
#define Z63P_CTRL_CMD_IDLE    0u
#define Z63P_CTRL_CMD_ARM     1u
#define Z63P_CTRL_CMD_DISARM  2u
#define Z63P_CTRL_FLAG_NO_CFX_OUT (1u << 0)

/* Gate magic / constants matching z63patch gate.c */
#define Z63P_GATE_MAGIC       0x314554414733365AULL /* "Z63GATE1" */
#define Z63P_PAGE_MAGIC       0x5447365Au           /* "Z6GT" */
#define Z63P_ANCHOR_MAGIC     0x5A41u               /* "ZA" */
#define Z63P_ANCHOR_FINISHED  0x80000000u

/* Video menu state page publication pointer (Z63_P) & firmware settings/save addresses */
#define Z63P_VIDEO_MENU_ROWS_PTR   0x0A028CAE20ULL
#define Z63P_VIDEO_MENU_ROWS_STOCK 0x0000000043CB3868ULL
#define Z63P_SETTINGS_WORD_VA      0x0A03F0EEF4ULL
#define Z63P_SAVE_SKIP_VA          0x0A03D9C232ULL
#define Z63P_SAVE_BUSY_VA          0x0A03D9C278ULL
#define Z63P_IMG_QUAL_VA           0x0A03F09CF8ULL
#define Z63P_REL_MODE_VA           0x0A03D84FD4ULL

/* Anchor states */
enum {
    Z63P_ANCHOR_NONE      = 0u,
    Z63P_ANCHOR_OBSERVE   = 1u,
    Z63P_ANCHOR_READING   = 2u,
    Z63P_ANCHOR_VERIFY    = 3u,
    Z63P_ANCHOR_INSTALL   = 4u,
    Z63P_ANCHOR_ARMED     = 5u,
    Z63P_ANCHOR_STOCK     = 6u,
    Z63P_ANCHOR_DRAINING  = 7u,
    Z63P_ANCHOR_RESTORING = 8u,
    Z63P_ANCHOR_PARTIAL   = 9u,
    Z63P_ANCHOR_WAKE      = 10u
};

/* Gate phase inside 4 KiB state page */
enum {
    Z63P_PHASE_CLOSED    = 0u,
    Z63P_PHASE_LIVE      = 1u,
    Z63P_PHASE_DRAINING  = 2u,
    Z63P_PHASE_RESTORING = 3u,
    Z63P_PHASE_STOCK     = 4u
};

typedef enum z63p_hook_state {
    Z63P_HOOK_STOCK = 0,
    Z63P_HOOK_GUARD,
    Z63P_HOOK_ARMED,
    Z63P_HOOK_FOREIGN
} z63p_hook_state_t;

typedef enum z63p_rt_state {
    Z63P_RT_UNLOADED = 0,
    Z63P_RT_READY,
    Z63P_RT_ARM_PENDING,
    Z63P_RT_LIVE,
    Z63P_RT_DISARMING,
    Z63P_RT_STOCK,
    Z63P_RT_FAULT
} z63p_rt_state_t;

typedef struct z63p_ctrl {
    uint64_t magic;
    uint64_t build_id;
    uint32_t cmd;
    uint32_t requested_mask;
    uint32_t seq;
    uint32_t flags;
    uint64_t arm_tick;
    uint64_t reusable_page;
    uint64_t reserved[2];
} z63p_ctrl_t;

typedef z63_mem_io_t z63p_io_t;

typedef struct z63p_stream {
    int32_t (*read)(void *ctx, void *buf, uint32_t len);
    void *ctx;
} z63p_stream_t;

typedef struct z63p_status {
    uint8_t           payload_loaded;
    uint8_t           crc_checked;
    uint8_t           crc_ok;
    uint8_t           anchor_state;
    uint8_t           anchor_reason;
    uint8_t           anchor_finished;
    uint8_t           gate_phase;
    uint8_t           reserved0;
    z63p_hook_state_t hook_state;
    z63p_rt_state_t   runtime_state;
    uint32_t          hook_word;
    uint32_t          ctrl_cmd;
    uint32_t          ctrl_seq;
    uint32_t          ctrl_flags;
    uint32_t          requested_mask;
    uint32_t          active_mask;
    uint32_t          dropped_mask;
    uint32_t          broken_mask;
    uint32_t          fault_bits;
    uint32_t          polls;
    uint64_t          build_id;
    uint64_t          ctrl_magic;
    uint64_t          page_addr;
    uint64_t          reusable_page;
} z63p_status_t;

/* Configuration persisted to APPS/Z63P.CFG (16 bytes with CRC-32) */
#define Z63P_CFG_BYTES 16u
typedef struct z63p_cfg {
    uint32_t feature_mask;
    uint8_t  autoload;
    uint8_t  flags;
} z63p_cfg_t;

/* Live-patch settings persisted to APPS/Z63LIVE.CFG (24 bytes with CRC-32) */
#define Z63P_LIVE_CFG_BYTES 24u
#define Z63P_LIVE_CFG_MAGIC 0x4C33365Au /* "Z63L" LE */
#define Z63P_LIVE_CFG_VER   1u
typedef struct z63p_live_cfg {
    uint8_t version;
    uint8_t r3d_ne;
    uint8_t log3g10;
    uint8_t nraw_tier;
    uint8_t nraw_crop;
    uint8_t osd_frame;
    uint8_t osd_fc;
    uint8_t osd_crosshair;
    uint8_t peaking;
    uint8_t quality;
    uint8_t gyro_auto;
} z63p_live_cfg_t;

typedef enum z63p_cfg_kind {
    Z63P_CFG_FOREIGN = -1,
    Z63P_CFG_EMPTY   = 0,
    Z63P_CFG_LEGACY  = 1,
    Z63P_CFG_V2      = 2,
    Z63P_CFG_V3      = 3
} z63p_cfg_kind_t;

typedef struct z63p_diag {
    z63p_status_t st;
    uint32_t      cfg_word;
    int32_t       cfg_kind;
    uint8_t       cfg_low_byte;
    uint8_t       save_skip;
    uint8_t       save_busy;
    uint8_t       page_ok;
    uint32_t      img_qual;
    uint32_t      rel_mode;
    uint32_t      save_inflight;
    uint32_t      save_seq;
    uint32_t      save_res;
    uint32_t      save_err;
    uint32_t      save_fatal;
    uint32_t      g11_latch;
    uint32_t      g11_last;
    uint32_t      g11_fault;
    uint32_t      g11_marks;
    uint32_t      g11_fills;
    uint32_t      g11_ends;
    uint32_t      g11_pvs;
} z63p_diag_t;

/* Compute dependency groups required for `group_mask`. */
uint32_t z63p_deps_for(uint32_t group_mask);

/* Standard IEEE 802.3 CRC-32 helpers. */
uint32_t z63p_crc32_update(uint32_t seed_crc, const void *buf, uint32_t len);
uint32_t z63p_crc32(const void *buf, uint32_t len);

/* Inspect full z63patch runtime status in memory (`verify_crc != 0` verifies span CRC-32). */
int z63p_query_status_ex(const z63p_io_t *io, int verify_crc, z63p_status_t *out);
int z63p_query_status(const z63p_io_t *io, z63p_status_t *out);

/*
 * Verify target W2 zero cave is unused and stream Z63PBIN1 container into
 * Z63P_CAVE_LO..Z63P_GUARD_VA+128 using 64-byte atomic patch_block calls.
 * Idempotent if identical build_id + valid CRC-32 is already present.
 */
int z63p_load_payload(const z63p_io_t *io, const z63p_stream_t *stream, uint64_t *out_build_id);

/*
 * Arm or update requested groups (expands G0 + G1 + feature_mask + dependencies).
 * Requires payload_loaded + valid CRC-32. Returns 0 on queued/updated, <0 on error.
 */
int z63p_request_arm(uint32_t feature_mask, uint64_t now_tick, uint32_t flags, const z63p_io_t *io);

/*
 * Safe disarm:
 * - HOOK == GUARD (before LIVE): synchronously unhooks back to stock (returns 0).
 * - HOOK == ARMED (LIVE/DRAINING): sets CTRL.cmd = DISARM for graceful restore (returns 1).
 * - HOOK == STOCK: clears pending CTRL command if any (returns 0).
 */
int z63p_request_disarm(const z63p_io_t *io);

/* Serialize / deserialize 16-byte APPS/Z63P.CFG config record. */
void z63p_cfg_encode(const z63p_cfg_t *cfg, uint8_t out16[Z63P_CFG_BYTES]);
int  z63p_cfg_decode(const uint8_t in16[Z63P_CFG_BYTES], z63p_cfg_t *out);

/* Serialize / deserialize 24-byte APPS/Z63LIVE.CFG live-patch config record. */
void z63p_live_cfg_init(z63p_live_cfg_t *cfg);
void z63p_live_cfg_encode(const z63p_live_cfg_t *cfg, uint8_t out24[Z63P_LIVE_CFG_BYTES]);
int  z63p_live_cfg_decode(const uint8_t in24[Z63P_LIVE_CFG_BYTES], z63p_live_cfg_t *out);
int  z63p_live_cfg_has_any(const z63p_live_cfg_t *cfg);

/* Decode / sanitize shared settings word at Z63P_SETTINGS_WORD_VA (0x0A03F0EEF4). */
int z63p_decode_settings_word(uint32_t word);
int z63p_sanitize_settings_word(const z63p_io_t *io, int force_reset,
                                uint32_t *out_before, uint32_t *out_after);

/* Collect live diagnostic snapshot covering gate, settings word, save worker, and G11. */
int z63p_read_diag(const z63p_io_t *io, z63p_diag_t *out);

#ifdef __cplusplus
}
#endif

#endif /* Z63PATCH_C201_H */
