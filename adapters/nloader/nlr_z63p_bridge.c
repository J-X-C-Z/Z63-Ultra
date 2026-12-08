#include "nlr_z63p_bridge.h"
#include "nlr_gyro_bg.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"
#include "r3d_ne.h"
#include "h265_log3g10.h"
#include "nraw_codec_tiers.h"
#include "nraw_crop.h"
#include "osd_overlay.h"
#include "peaking_unlock.h"
#include "quality_unlock.h"
#if Z63_UI_ZH
#include "zh_font_loader.h"
#endif

#define Z63P_CFG_PATH       "APPS/Z63P.CFG"
#define Z63P_LIVE_CFG_PATH  "APPS/Z63LIVE.CFG"
#define Z63P_BIN_PATH_APPS  "APPS/Z63P201.BIN"
#define Z63P_BIN_PATH_ROOT  "Z63P201.BIN"
#define Z63P_DMA_ALLOC_SIZE 32768u
#define Z63P_IO_RETRY_MAX   4u
#define Z63P_IO_RETRY_MS    20u

#if defined(__aarch64__)
#define Z63_C201_DCACHE_INV_PRE  ((void (*)(void *, uint32_t))Z63_VA_DCACHE_INV)
#define Z63_C201_DCACHE_INV_POST ((void (*)(void *, uint32_t))Z63_VA_CACHE_FLUSH)
#else
#define Z63_C201_DCACHE_INV_PRE  ((void (*)(void *, uint32_t))0)
#define Z63_C201_DCACHE_INV_POST ((void (*)(void *, uint32_t))0)
#endif

static void nl_retry_pause(const struct nlr_api *api)
{
    if (api && api->sleep_ms)
        api->sleep_ms(Z63P_IO_RETRY_MS);
}

static uint32_t round_up_64(uint32_t n)
{
    return (n + 63u) & ~63u;
}

typedef struct nl_file_stream {
    const struct nlr_api *api;
    int fd;
    uint8_t *buf;
    uint32_t cap;
    uint32_t pos;
    uint32_t len;
} nl_file_stream_t;

uint64_t z63p_nl_read_cntpct(void)
{
#if defined(__aarch64__)
    uint64_t v;
    __asm__ volatile("isb\nmrs %0, cntpct_el0" : "=r"(v));
    return v;
#else
    return 1ULL;
#endif
}

static uint16_t nl_read16(void *ctx, uint64_t addr)
{
    (void)ctx;
    return *(volatile const uint16_t *)(uintptr_t)addr;
}

static void nl_write16(void *ctx, uint64_t addr, uint16_t val)
{
    (void)ctx;
    *(volatile uint16_t *)(uintptr_t)addr = val;
}

static uint32_t nl_read32(void *ctx, uint64_t addr)
{
    (void)ctx;
    return *(volatile const uint32_t *)(uintptr_t)addr;
}

static void nl_write32(void *ctx, uint64_t addr, uint32_t val)
{
    (void)ctx;
#if defined(__aarch64__)
    __atomic_store_n((uint32_t *)(uintptr_t)addr, val, __ATOMIC_RELEASE);
#else
    *(volatile uint32_t *)(uintptr_t)addr = val;
#endif
}

/*
 * NLoader's code_patch writes via a separate writable alias and only cleans that
 * alias's D-cache + invalidates the target VA's I-cache. Any prior read of W2
 * (or firmware text) through the target VA would otherwise leave stale cache
 * lines in L1/L2 D-cache. DC CIVAC only requires Read permission (safe on RO W2)
 * and discards clean stale lines across all Inner-Shareable cores.
 */
static void nl_dcache_civac_va(uint64_t addr, uint32_t len)
{
#if defined(__aarch64__)
    uint64_t line = addr & ~63ULL;
    uint64_t end = addr + (uint64_t)len;
    __asm__ volatile("dsb sy" ::: "memory");
    for (; line < end; line += 64ULL) {
        __asm__ volatile("dc civac, %0" :: "r"(line) : "memory");
    }
    __asm__ volatile("dsb sy\n\tisb" ::: "memory");
#else
    (void)addr;
    (void)len;
#endif
}

static int32_t nl_patch32(void *ctx, uint64_t addr, uint32_t insn)
{
    const struct nlr_api *api = (const struct nlr_api *)ctx;
    int32_t rc;
    if (!api || !api->code_patch)
        return -NLR_API_ENOSYS;
    rc = api->code_patch((void *)(uintptr_t)addr, &insn, (uint32_t)sizeof(insn));
    if (rc == 0)
        nl_dcache_civac_va(addr, (uint32_t)sizeof(insn));
    return rc;
}

static int32_t nl_patch_block(void *ctx, uint64_t addr, const void *bytes, uint32_t len)
{
    const struct nlr_api *api = (const struct nlr_api *)ctx;
    const uint8_t *src = (const uint8_t *)bytes;
    uint32_t off = 0u;

    if (!api || !api->code_patch)
        return -NLR_API_ENOSYS;
    if (!src || len == 0u || (len & 3u) != 0u || (addr & 3u) != 0u)
        return -NLR_API_EINVAL;

    while (off < len) {
        uint64_t cur = addr + off;
        uint32_t max_chunk = 64u - (uint32_t)(cur & 63u);
        uint32_t chunk = len - off;
        int32_t rc;
        if (chunk > max_chunk)
            chunk = max_chunk;
        rc = api->code_patch((void *)(uintptr_t)cur, src + off, chunk);
        if (rc != 0)
            return rc;
        nl_dcache_civac_va(cur, chunk);
        off += chunk;
    }
    return 0;
}

static uint64_t nl_read64(void *ctx, uint64_t addr)
{
    (void)ctx;
    return *(volatile const uint64_t *)(uintptr_t)addr;
}

static void nl_write64(void *ctx, uint64_t addr, uint64_t val)
{
    (void)ctx;
    *(volatile uint64_t *)(uintptr_t)addr = val;
}

void z63p_nl_init_io(const struct nlr_api *api, z63p_io_t *io)
{
    io->read16      = nl_read16;
    io->write16     = nl_write16;
    io->read32      = nl_read32;
    io->write32     = nl_write32;
    io->patch32     = nl_patch32;
    io->patch_block = nl_patch_block;
    io->read64      = nl_read64;
    io->write64     = nl_write64;
    io->ctx         = (void *)api;
}

static int32_t nl_stream_read(void *ctx, void *buf, uint32_t len)
{
    nl_file_stream_t *s = (nl_file_stream_t *)ctx;
    uint8_t *out = (uint8_t *)buf;
    uint32_t i, avail, take;

    if (!s || !s->api || !s->api->fs_read || s->fd < 0 || !s->buf || !s->cap || !out)
        return -NLR_API_EINVAL;
    if (len == 0u)
        return 0;

    if (s->pos >= s->len) {
        int n;
        void (*inv_pre)(void *, uint32_t) = Z63_C201_DCACHE_INV_PRE;
        void (*inv_post)(void *, uint32_t) = Z63_C201_DCACHE_INV_POST;
        if (inv_pre)
            inv_pre(s->buf, s->cap);
        n = s->api->fs_read(s->fd, s->buf, s->cap);
        if (n <= 0 || (uint32_t)n > s->cap)
            return (n < 0) ? n : -NLR_API_EIO;
        if (inv_post)
            inv_post(s->buf, round_up_64((uint32_t)n));
        s->pos = 0u;
        s->len = (uint32_t)n;
    }

    avail = s->len - s->pos;
    take = (len < avail) ? len : avail;
    for (i = 0u; i < take; i++)
        out[i] = s->buf[s->pos + i];
    s->pos += take;
    return (int32_t)take;
}

static int nl_load_from_card_once(const struct nlr_api *api, const z63p_io_t *io, uint64_t *out_build_id)
{
    nl_file_stream_t fs;
    z63p_stream_t strm;
    _Alignas(64) uint8_t stack_bounce[512];
    void *heap_raw = 0;
    int rc;

    fs.api = api;
    fs.pos = 0u;
    fs.len = 0u;
    fs.fd = api->fs_open(Z63P_BIN_PATH_APPS, NLR_OPEN_READ);
    if (fs.fd < 0)
        fs.fd = api->fs_open(Z63P_BIN_PATH_ROOT, NLR_OPEN_READ);
    if (fs.fd < 0)
        return Z63P_ERR_IO;

    if (api->mem_alloc && api->mem_free) {
        heap_raw = api->mem_alloc(Z63P_DMA_ALLOC_SIZE + 64u, 0u);
    }
    if (heap_raw) {
        fs.buf = (uint8_t *)(((uintptr_t)heap_raw + 63u) & ~(uintptr_t)63u);
        fs.cap = Z63P_DMA_ALLOC_SIZE;
    } else {
        fs.buf = stack_bounce;
        fs.cap = (uint32_t)sizeof(stack_bounce);
    }

    strm.read = nl_stream_read;
    strm.ctx  = &fs;
    rc = z63p_load_payload(io, &strm, out_build_id);
    if (heap_raw)
        api->mem_free(heap_raw);
    api->fs_close(fs.fd);
    return rc;
}

int z63p_nl_load_from_card(const struct nlr_api *api, const z63p_io_t *io, uint64_t *out_build_id)
{
    z63p_status_t st;
    uint32_t attempt;
    int rc = Z63P_ERR_IO;

    if (!api || !io || !api->fs_open || !api->fs_read || !api->fs_close)
        return Z63P_ERR_INVALID;

    /* Fast path: exact matching payload is already resident with valid CRC-32. */
    if (z63p_query_status_ex(io, 1, &st) == 0 &&
        st.payload_loaded && st.crc_ok && st.build_id == Z63P_EXPECTED_BUILD_ID) {
        if (out_build_id)
            *out_build_id = st.build_id;
        return 0;
    }

    for (attempt = 0u; attempt < Z63P_IO_RETRY_MAX; attempt++) {
        rc = nl_load_from_card_once(api, io, out_build_id);
        if (rc != Z63P_ERR_IO)
            return rc;
        if (attempt + 1u < Z63P_IO_RETRY_MAX)
            nl_retry_pause(api);
    }
    return rc;
}

/* Read a small (<64B) config file via a 64B cache-aligned bounce buffer with bounded I/O retry. */
static int nl_read_small_file(const struct nlr_api *api, const char *path, uint8_t *out, uint32_t len)
{
    _Alignas(64) uint8_t raw[64];
    void (*inv_pre)(void *, uint32_t) = Z63_C201_DCACHE_INV_PRE;
    void (*inv_post)(void *, uint32_t) = Z63_C201_DCACHE_INV_POST;
    uint32_t attempt;

    if (!api || !path || !out || len == 0u || len > (uint32_t)sizeof(raw) ||
        !api->fs_open || !api->fs_read || !api->fs_close)
        return -1;

    for (attempt = 0u; attempt < Z63P_IO_RETRY_MAX; attempt++) {
        uint32_t done = 0u;
        int io_fail = 0;
        int fd = api->fs_open(path, NLR_OPEN_READ);
        if (fd < 0) {
            if (attempt + 1u < Z63P_IO_RETRY_MAX)
                nl_retry_pause(api);
            continue;
        }
        if (inv_pre)
            inv_pre(raw, (uint32_t)sizeof(raw));
        while (done < len) {
            int n = api->fs_read(fd, raw + done, len - done);
            if (n <= 0 || (uint32_t)n > len - done) {
                io_fail = 1;
                break;
            }
            done += (uint32_t)n;
        }
        if (!io_fail && inv_post)
            inv_post(raw, (uint32_t)sizeof(raw));
        api->fs_close(fd);
        if (!io_fail) {
            uint32_t i;
            for (i = 0u; i < len; i++)
                out[i] = raw[i];
            return 0;
        }
        if (attempt + 1u < Z63P_IO_RETRY_MAX)
            nl_retry_pause(api);
    }
    return -1;
}

static int nl_write_small_file(const struct nlr_api *api, const char *path, const uint8_t *data, uint32_t len)
{
    uint32_t done = 0u;
    int fd;

    if (!api || !path || !data || len == 0u ||
        !api->fs_open || !api->fs_write || !api->fs_close)
        return -NLR_API_ENOSYS;

    fd = api->fs_open(path, NLR_OPEN_WRITE);
    if (fd < 0)
        return fd;

    while (done < len) {
        int n = api->fs_write(fd, data + done, len - done);
        if (n <= 0) {
            api->fs_close(fd);
            return -NLR_API_EIO;
        }
        done += (uint32_t)n;
    }
    api->fs_close(fd);
    return 0;
}

int z63p_nl_cfg_read(const struct nlr_api *api, z63p_cfg_t *cfg)
{
    uint8_t raw[Z63P_CFG_BYTES];

    if (!cfg)
        return -1;
    cfg->feature_mask = Z63P_GRP_ALL_FEATURES;
    cfg->autoload     = 0u;
    cfg->flags        = Z63P_CTRL_FLAG_NO_CFX_OUT;

    if (nl_read_small_file(api, Z63P_CFG_PATH, raw, Z63P_CFG_BYTES) != 0)
        return -1;
    return z63p_cfg_decode(raw, cfg);
}

int z63p_nl_cfg_write(const struct nlr_api *api, const z63p_cfg_t *cfg)
{
    uint8_t raw[Z63P_CFG_BYTES];

    if (!cfg)
        return -NLR_API_EINVAL;
    z63p_cfg_encode(cfg, raw);
    return nl_write_small_file(api, Z63P_CFG_PATH, raw, Z63P_CFG_BYTES);
}

int z63p_nl_live_cfg_read(const struct nlr_api *api, z63p_live_cfg_t *cfg)
{
    uint8_t raw[Z63P_LIVE_CFG_BYTES];

    if (!cfg)
        return -1;
    z63p_live_cfg_init(cfg);
    if (nl_read_small_file(api, Z63P_LIVE_CFG_PATH, raw, Z63P_LIVE_CFG_BYTES) != 0)
        return -1;
    return z63p_live_cfg_decode(raw, cfg);
}

int z63p_nl_live_cfg_write(const struct nlr_api *api, const z63p_live_cfg_t *cfg)
{
    uint8_t raw[Z63P_LIVE_CFG_BYTES];

    if (!cfg)
        return -NLR_API_EINVAL;
    z63p_live_cfg_encode(cfg, raw);
    return nl_write_small_file(api, Z63P_LIVE_CFG_PATH, raw, Z63P_LIVE_CFG_BYTES);
}

void z63p_nl_live_capture(const z63p_io_t *io, z63p_live_cfg_t *out)
{
    z63_osd_cfg_t osd;
    int v;

    if (!out)
        return;
    z63p_live_cfg_init(out);
    if (!io)
        return;

    v = z63_r3d_ne_detect_io(io);
    out->r3d_ne = (v == 1) ? 1u : 0u;

    v = z63_log3g10_detect_io(io);
    out->log3g10 = (v == 1) ? 1u : 0u;

    v = z63_nraw_tier_detect_io(io);
    out->nraw_tier = (v > 0 && v <= 5) ? (uint8_t)v : 0u;

    v = z63_nraw_crop_detect_io(io);
    out->nraw_crop = (v > 0 && v <= 4) ? (uint8_t)v : 0u;

    v = z63_osd_overlay_detect_io(io, &osd);
    if (v == 1) {
        out->osd_frame     = (osd.frame_mode <= 5u) ? osd.frame_mode : 0u;
        out->osd_fc        = osd.false_color ? 1u : 0u;
        out->osd_crosshair = osd.crosshair ? 1u : 0u;
    }

    v = z63_peaking_unlock_detect_io(io);
    out->peaking = (v == 1) ? 1u : 0u;

    v = z63_quality_unlock_detect_io(io);
    out->quality = (v == 1) ? 1u : 0u;

    {
        z63_gyro_bg_t *bg = z63p_gyro_bg_get();
        out->gyro_auto = (bg && __atomic_load_n(&bg->enabled, __ATOMIC_ACQUIRE)) ? 1u : 0u;
    }
}

static void apply_live_step(int cur, int want, int (*apply_fn)(const z63p_io_t *, int),
                            const z63p_io_t *io, uint32_t bit,
                            uint32_t *app_mask, uint32_t *err_mask)
{
    if (cur < 0) {
        *err_mask |= bit;
        return;
    }
    if (cur == want)
        return;
    if (apply_fn(io, want) == 0)
        *app_mask |= bit;
    else
        *err_mask |= bit;
}

int z63p_nl_live_apply(const z63p_io_t *io, const z63p_live_cfg_t *cfg,
                       uint32_t *out_applied, uint32_t *out_errors)
{
    uint32_t app = 0u, err = 0u;
    int cur;
    z63_osd_cfg_t cur_osd, want_osd;
    int osd_st, want_osd_on, osd_mismatch;

    if (!io || !cfg)
        return -1;

    apply_live_step(z63_r3d_ne_detect_io(io), cfg->r3d_ne ? 1 : 0,
                    z63_r3d_ne_apply_io, io, Z63P_LIVE_BIT_R3D_NE, &app, &err);
    apply_live_step(z63_log3g10_detect_io(io), cfg->log3g10 ? 1 : 0,
                    z63_log3g10_apply_io, io, Z63P_LIVE_BIT_LOG3G10, &app, &err);

    cur = z63_nraw_tier_detect_io(io);
    if (cur < 0) {
        err |= Z63P_LIVE_BIT_NRAW_TIER;
    } else if ((uint32_t)cur != (uint32_t)cfg->nraw_tier) {
        if (z63_nraw_tier_apply_io(io, (z63_nraw_tier_mode_t)cfg->nraw_tier) == 0)
            app |= Z63P_LIVE_BIT_NRAW_TIER;
        else
            err |= Z63P_LIVE_BIT_NRAW_TIER;
    }

    cur = z63_nraw_crop_detect_io(io);
    if (cur < 0) {
        err |= Z63P_LIVE_BIT_NRAW_CROP;
    } else if ((uint32_t)cur != (uint32_t)cfg->nraw_crop) {
        if (z63_nraw_crop_apply_io(io, (z63_nraw_crop_mode_t)cfg->nraw_crop) == 0)
            app |= Z63P_LIVE_BIT_NRAW_CROP;
        else
            err |= Z63P_LIVE_BIT_NRAW_CROP;
    }

    want_osd.frame_mode  = (cfg->osd_frame <= 5u) ? cfg->osd_frame : 0u;
    want_osd.false_color = cfg->osd_fc ? 1u : 0u;
    want_osd.crosshair   = cfg->osd_crosshair ? 1u : 0u;
    want_osd_on = (want_osd.frame_mode || want_osd.false_color || want_osd.crosshair) ? 1 : 0;
    osd_st = z63_osd_overlay_detect_io(io, &cur_osd);
    if (osd_st < 0) {
        err |= Z63P_LIVE_BIT_OSD;
    } else {
        osd_mismatch = want_osd_on
            ? (osd_st == 0 || cur_osd.frame_mode != want_osd.frame_mode ||
               cur_osd.false_color != want_osd.false_color ||
               cur_osd.crosshair != want_osd.crosshair)
            : (osd_st != 0);
        if (osd_mismatch) {
            if (z63_osd_overlay_apply_io(io, &want_osd) == 0)
                app |= Z63P_LIVE_BIT_OSD;
            else
                err |= Z63P_LIVE_BIT_OSD;
        }
    }

    apply_live_step(z63_peaking_unlock_detect_io(io), cfg->peaking ? 1 : 0,
                    z63_peaking_unlock_apply_io, io, Z63P_LIVE_BIT_PEAKING, &app, &err);
    apply_live_step(z63_quality_unlock_detect_io(io), cfg->quality ? 1 : 0,
                    z63_quality_unlock_apply_io, io, Z63P_LIVE_BIT_QUALITY, &app, &err);
    z63p_gyro_bg_set_enabled(cfg->gyro_auto ? 1 : 0);

    if (out_applied)
        *out_applied = app;
    if (out_errors)
        *out_errors = err;
    return err ? -1 : 0;
}

#if Z63_UI_ZH
typedef void *(*zhf_gui_malloc_fn)(uint32_t size);
typedef void (*zhf_gui_free_fn)(void *ptr);

typedef struct zhf_ctx {
    const struct nlr_api *api;
} zhf_ctx_t;

static void *zhf_alloc_persist(void *ctx, uint32_t bytes)
{
    (void)ctx;
    if (!bytes)
        return 0;
#if defined(__aarch64__)
    return ((zhf_gui_malloc_fn)(uintptr_t)Z63_VA_GUI_MALLOC)(bytes);
#else
    return 0;
#endif
}

static void zhf_free_persist(void *ctx, void *ptr)
{
    (void)ctx;
    if (!ptr)
        return;
#if defined(__aarch64__)
    ((zhf_gui_free_fn)(uintptr_t)Z63_VA_GUI_FREE)(ptr);
#endif
}

static void *zhf_alloc_dma_tmp(void *ctx, uint32_t bytes)
{
    const zhf_ctx_t *fc = (const zhf_ctx_t *)ctx;
    return fc->api->mem_alloc(bytes, 0u);
}

static void zhf_free_dma_tmp(void *ctx, void *ptr)
{
    const zhf_ctx_t *fc = (const zhf_ctx_t *)ctx;
    fc->api->mem_free(ptr);
}

static int zhf_fs_open(void *ctx, const char *path)
{
    const zhf_ctx_t *fc = (const zhf_ctx_t *)ctx;
    return fc->api->fs_open(path, NLR_OPEN_READ);
}

static int64_t zhf_fs_seek_end(void *ctx, int fd)
{
    const zhf_ctx_t *fc = (const zhf_ctx_t *)ctx;
    return (int64_t)fc->api->fs_seek(fd, 0, NLR_SEEK_END);
}

static int zhf_fs_seek_set(void *ctx, int fd, uint32_t off)
{
    const zhf_ctx_t *fc = (const zhf_ctx_t *)ctx;
    return fc->api->fs_seek(fd, (int64_t)off, NLR_SEEK_SET);
}

static int zhf_fs_read(void *ctx, int fd, void *buf, uint32_t len)
{
    const zhf_ctx_t *fc = (const zhf_ctx_t *)ctx;
    return fc->api->fs_read(fd, buf, len);
}

static void zhf_fs_close(void *ctx, int fd)
{
    const zhf_ctx_t *fc = (const zhf_ctx_t *)ctx;
    (void)fc->api->fs_close(fd);
}

static void zhf_mem_barrier(void)
{
#if defined(__aarch64__)
    __asm__ volatile("dmb ishst" ::: "memory");
#endif
}
#endif

static void nl_install_utf8_ui_support(const struct nlr_api *api)
{
#if defined(__aarch64__)
    static const uint32_t utf8_cave_body[92] = {
        0xAA0803EAU, 0xD3407D29U, 0xB4000AC9U, 0x3840168BU, 0xD1000529U, 0x3738006BU,
        0x7800254BU, 0x17FFFFFBU, 0x5103096CU, 0x7100759FU, 0x54000188U, 0xB4FFFF69U,
        0x3940028CU, 0x121A058DU, 0x710201BFU, 0x54FFFEE1U, 0x1200116BU, 0x1200158CU,
        0x2A0B198BU, 0x91000694U, 0xD1000529U, 0x17FFFFF1U, 0x121C0D6CU, 0x7103819FU,
        0x54000341U, 0xF100093FU, 0x54FFFD83U, 0x3940028CU, 0x121A058EU, 0x710201DFU,
        0x54FFFD01U, 0x3940068DU, 0x121A05AEU, 0x710201DFU, 0x54FFFC81U, 0x12000D6EU,
        0x1200158CU, 0x120015ADU, 0x53144DCEU, 0x2A0C19CEU, 0x2A0D01CEU, 0x712001DFU,
        0x54FFFB83U, 0x530B7DCFU, 0x71006DFFU, 0x54FFFB20U, 0x2A0E03EBU, 0x91000A94U,
        0xD1000929U, 0x17FFFFD5U, 0x5103C16CU, 0x7100119FU, 0x54FFFA48U, 0xF1000D3FU,
        0x54FFFA03U, 0x3940028CU, 0x3940068DU, 0x39400A8EU, 0x121A058FU, 0x710201FFU,
        0x54FFF941U, 0x121A05AFU, 0x710201FFU, 0x54FFF8E1U, 0x121A05CFU, 0x710201FFU,
        0x54FFF881U, 0x1200096FU, 0x1200158CU, 0x120015ADU, 0x120015CEU, 0x530E35EFU,
        0x2A0C31EFU, 0x2A0D19EFU, 0x2A0E01EFU, 0x514041EFU, 0x53147DECU, 0x35FFF72CU,
        0x530A7DECU, 0x529B000DU, 0x0B0D018CU, 0x7800254CU, 0x120025EBU, 0x529B800DU,
        0x0B0D016BU, 0x91000E94U, 0xD1000D29U, 0x17FFFFAFU, 0x7900015FU, 0xCB08014BU,
        0xD341FD6BU, 0xB9002E6BU
    };
    uint32_t b_cave;
    uint32_t cur_widen;
    uint32_t cur_fid0;
    uint32_t cur_fid1;
    uint32_t s;

    if (!api || !api->code_patch)
        return;

    b_cave = a64_b(Z63_VA_TEXT_WIDEN_SITE, Z63_VA_UTF8_DECODE_CAVE);
    cur_widen = nl_read32((void *)api, Z63_VA_TEXT_WIDEN_SITE);
    if (cur_widen == 0xAA0803EAU) {
        uint32_t cave[93];
        uint32_t i;
        for (i = 0u; i < 92u; i++)
            cave[i] = utf8_cave_body[i];
        cave[92] = a64_b(Z63_VA_UTF8_DECODE_CAVE + 92ULL * 4ULL, Z63_VA_TEXT_WIDEN_CONT);
        if (nl_patch_block((void *)api, Z63_VA_UTF8_DECODE_CAVE, cave, (uint32_t)sizeof(cave)) == 0)
            (void)nl_patch32((void *)api, Z63_VA_TEXT_WIDEN_SITE, b_cave);
    }

    cur_fid0 = nl_read32((void *)api, Z63_VA_STYLE_FID_SITE);
    cur_fid1 = nl_read32((void *)api, Z63_VA_STYLE_FID_SITE + 4ULL);
    if (cur_fid0 == 0x52800248U && cur_fid1 == 0x7100001FU) {
        uint32_t fid_patch[2];
        fid_patch[0] = 0x52800040U; /* mov w0, #2 (Z63_FONT_FID_ZH_CN) */
        fid_patch[1] = a64_b(Z63_VA_STYLE_FID_SITE + 4ULL, Z63_VA_STYLE_FID_CONT);
        (void)nl_patch_block((void *)api, Z63_VA_STYLE_FID_SITE, fid_patch, (uint32_t)sizeof(fid_patch));
    }

    for (s = 0u; s < 16u; s++) {
        uint64_t slot = Z63_VA_FONT_STYLE_CACHE + (uint64_t)s * 16ULL;
        volatile uint8_t *fid_p = (volatile uint8_t *)(uintptr_t)slot;
        uint8_t cur_fid = *fid_p;
        if (cur_fid == 0x12u || cur_fid == 0x13u)
            *fid_p = (uint8_t)Z63_FONT_FID_ZH_CN;
    }
#else
    (void)api;
#endif
}

int z63p_nl_font_enable(const struct nlr_api *api, int *out_rc)
{
#if Z63_UI_ZH
    zhf_ctx_t fctx;
    struct z63_font_ops ops;
    uint32_t attempt;
    int rc = Z63_FONT_ERR_INVALID_ARG;

    if (!api || !api->fs_open || !api->fs_seek || !api->fs_read || !api->fs_close) {
        if (out_rc)
            *out_rc = rc;
        return -1;
    }

    fctx.api = api;
    ops.ptrs_slot      = (volatile uint64_t *)(uintptr_t)Z63_C201_FONT_PTRS_SLOT;
    ops.sizes_slot     = (volatile uint64_t *)(uintptr_t)Z63_C201_FONT_SIZES_SLOT;
    ops.stock_ptrs_va  = Z63_C201_STOCK_FONT_PTRS;
    ops.stock_sizes_va = Z63_C201_STOCK_FONT_SIZES;
    ops.cache          = (volatile const struct z63_font_cache *)(uintptr_t)Z63_C201_FONT_CACHE_BASE;
    ops.fs_open        = zhf_fs_open;
    ops.fs_seek_end    = zhf_fs_seek_end;
    ops.fs_seek_set    = zhf_fs_seek_set;
    ops.fs_read        = zhf_fs_read;
    ops.fs_close       = zhf_fs_close;
    ops.alloc_persist  = zhf_alloc_persist;
    ops.free_persist   = zhf_free_persist;
    ops.alloc_dma_tmp  = 0;
    ops.free_dma_tmp   = 0;
    if (api->mem_alloc && api->mem_free) {
        ops.alloc_dma_tmp = zhf_alloc_dma_tmp;
        ops.free_dma_tmp  = zhf_free_dma_tmp;
    }
    ops.dcache_inv_pre  = (void (*)(void *, uint32_t))(uintptr_t)Z63_VA_DCACHE_INV;
    ops.dcache_inv_post = (void (*)(void *, uint32_t))(uintptr_t)Z63_VA_CACHE_FLUSH;
    ops.dcache_clean    = (void (*)(void *, uint32_t))(uintptr_t)Z63_VA_CACHE_FLUSH;
    ops.mem_barrier     = zhf_mem_barrier;
    ops.ctx             = &fctx;

    for (attempt = 0u; attempt < 3u; attempt++) {
        rc = z63_font_enable(&ops, Z63_FONT_DEFAULT_PATH);
        if (rc != Z63_FONT_ERR_OPEN && rc != Z63_FONT_ERR_READ && rc != Z63_FONT_ERR_ALLOC)
            break;
        if (attempt + 1u < 3u)
            nl_retry_pause(api);
    }
    if (rc >= 0)
        nl_install_utf8_ui_support(api);
    if (out_rc)
        *out_rc = rc;
    return (rc >= 0) ? 0 : -1;
#else
    (void)api;
    if (out_rc)
        *out_rc = 0;
    return 0;
#endif
}

void z63p_nl_write_stat(const struct nlr_api *api, const char *fname,
                        int sel, int rc, const z63p_status_t *st)
{
    char buf[48];
    int fd;
    uint32_t pos = 0u;

    if (!api || !fname || !api->fs_open || !api->fs_write || !api->fs_close)
        return;
    fd = api->fs_open(fname, NLR_OPEN_WRITE);
    if (fd < 0)
        return;

    buf[pos++] = 's'; buf[pos++] = '=';
    if (sel >= 0 && sel < 10)
        buf[pos++] = (char)('0' + sel);
    else if (sel >= 10 && sel < 36)
        buf[pos++] = (char)('a' + (sel - 10));
    else
        buf[pos++] = '?';
    buf[pos++] = ' '; buf[pos++] = 'r'; buf[pos++] = '=';
    if (rc < 0) {
        int v = -rc;
        buf[pos++] = '-';
        buf[pos++] = (char)('0' + ((v / 10) % 10));
        buf[pos++] = (char)('0' + (v % 10));
    } else {
        buf[pos++] = (char)('0' + ((rc / 100) % 10));
        buf[pos++] = (char)('0' + ((rc / 10) % 10));
        buf[pos++] = (char)('0' + (rc % 10));
    }
    if (st) {
        buf[pos++] = ' '; buf[pos++] = 't'; buf[pos++] = '=';
        buf[pos++] = (char)('0' + ((uint32_t)st->runtime_state % 10u));
        buf[pos++] = ' '; buf[pos++] = 'h'; buf[pos++] = '=';
        buf[pos++] = (char)('0' + ((uint32_t)st->hook_state % 10u));
        buf[pos++] = ' '; buf[pos++] = 'a'; buf[pos++] = '=';
        buf[pos++] = (char)('0' + ((uint32_t)st->anchor_state % 10u));
        buf[pos++] = ' '; buf[pos++] = 'p'; buf[pos++] = '=';
        buf[pos++] = (char)('0' + ((uint32_t)st->gate_phase % 10u));
    }
    buf[pos++] = '\n';
    api->fs_write(fd, buf, pos);
    api->fs_close(fd);
}

const char *z63p_nl_status_text(const z63p_status_t *st)
{
    z63p_rt_state_t rs = st ? st->runtime_state : Z63P_RT_UNLOADED;
    switch (rs) {
#if Z63_UI_ZH
    case Z63P_RT_UNLOADED:    return "状态: 未装载(需点激活)";
    case Z63P_RT_READY:       return "状态: 已装载(待激活)";
    case Z63P_RT_ARM_PENDING: return "状态: 待回取景后生效";
    case Z63P_RT_LIVE:        return "状态: 运行中 (LIVE)";
    case Z63P_RT_DISARMING:   return "状态: 正在退场恢复...";
    case Z63P_RT_STOCK:       return "状态: 已恢复原厂(可重装)";
    default:                  return "状态: 异常(请重启相机)";
#else
    case Z63P_RT_UNLOADED:    return "Status: Unloaded (Arm Needed)";
    case Z63P_RT_READY:       return "Status: Loaded (Ready)";
    case Z63P_RT_ARM_PENDING: return "Status: Pending (Exit to LV)";
    case Z63P_RT_LIVE:        return "Status: LIVE";
    case Z63P_RT_DISARMING:   return "Status: Disarming...";
    case Z63P_RT_STOCK:       return "Status: Stock (Re-arm OK)";
    default:                  return "Status: Fault (Reboot Cam)";
#endif
    }
}

const char *z63p_nl_error_text(int rc)
{
    if (rc == Z63P_ERR_IO)
        return "Missing APPS/Z63P201.BIN on card";
    if (rc == Z63P_ERR_CAVE_IN_USE)
        return "W2 zero cave (0x41680000) busy!";
    if (rc == Z63P_ERR_BAD_BIN)
        return "Bad Z63P201.BIN (CRC mismatch)";
    if (rc == Z63P_ERR_VERIFY_FAIL || rc == Z63P_ERR_NO_PAYLOAD)
        return "Payload verify failed!";
    if (rc == Z63P_ERR_FOREIGN_HOOK)
        return "Hook modified by other plugin!";
    if (rc == Z63P_ERR_BUSY_LIVE)
        return "Disarm first before re-arming.";
    if (rc == Z63P_ERR_BUSY_DISARM)
        return "Wait: disarm still in progress.";
    if (rc == Z63P_ERR_INVALID)
        return "Select at least 1 feature first.";
    return "Apply failed (see Z63STAT.TXT)";
}
