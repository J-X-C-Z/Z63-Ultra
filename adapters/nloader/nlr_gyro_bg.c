#include "nlr_gyro_bg.h"
#include "nlr_z63p_bridge.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"

#define EVR_MSG10_STOCK_WORD    0xF81C0FFEU
#define EVR_MSG10_OK_STOCK_WORD 0x14000009U /* b #0x41025488 */
#define EVR_MSG10_CAVE_BYTES    0x100u
#define DCF_DIR_STOCK_WORD   0xA9BF4FFEU /* stp x30, x19, [sp, #-0x10]! */
#define DCF_NAME_CAVE_BYTES  0x100u

static uint16_t bg_rd16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t bg_rd32(const uint8_t *p)
{
    return (uint32_t)bg_rd16(p) | ((uint32_t)bg_rd16(p + 2) << 16);
}

static uint64_t bg_rd64(const uint8_t *p)
{
    return (uint64_t)bg_rd32(p) | ((uint64_t)bg_rd32(p + 4) << 32);
}

static void bg_zero(void *dst, uint32_t bytes)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < bytes; i++)
        p[i] = 0u;
}

static void bg_copy_str(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || cap == 0u)
        return;
    if (src) {
        while (src[i] && i + 1u < cap) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

uint64_t z63p_gyro_read_cntvct(void)
{
#if defined(__aarch64__)
    uint64_t v;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
#else
    return 1ULL;
#endif
}

uint64_t z63p_gyro_read_cntfrq(void)
{
#if defined(__aarch64__)
    uint64_t v;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v));
    return v;
#else
    return 24000000ULL;
#endif
}

void z63p_evr_parse_sample(const uint8_t *evr_obj, z63_evr_sample_t *out)
{
    int i;
    if (!evr_obj || !out)
        return;
    out->ts_ticks      = z63p_gyro_read_cntvct();
    out->evr_mode      = bg_rd16(evr_obj + 0x11D0u);
    out->msg7_flags[0] = evr_obj[0x11D8u];
    out->msg7_flags[1] = evr_obj[0x11D9u];
    out->param32       = bg_rd32(evr_obj + 0x1200u);
    out->param64       = bg_rd64(evr_obj + 0x1208u);
    for (i = 0; i < 6; i++)
        out->v[i] = (int16_t)bg_rd16(evr_obj + 0x1210u + (uint32_t)i * 2u);
}

int z63p_evr_trampoline_install(const z63_mem_io_t *io, z63_evr_cb_t cb)
{
    uint8_t cave[EVR_MSG10_CAVE_BYTES];
    uint32_t w[64];
    a64_buf_t b;
    uint32_t i;
    int all_zero = 0;
    int32_t rc;

    if (!io || !cb || !io->read32 || !io->patch32 || !io->patch_block)
        return -NLR_API_ENOSYS;
    /* Verify both function prologue and post-msg10-copy branch site before patching. */
    if (io->read32(io->ctx, Z63_VA_EVR_MSG10) != EVR_MSG10_STOCK_WORD ||
        io->read32(io->ctx, Z63_VA_EVR_MSG10_OK) != EVR_MSG10_OK_STOCK_WORD)
        return -1;

    for (i = 0u; i < EVR_MSG10_CAVE_BYTES; i++)
        cave[i] = 0u;
    if (z63_a64_range_matches_zero_or_bytes(io, Z63_VA_EVR_MSG10_CAVE, cave,
                                            EVR_MSG10_CAVE_BYTES, &all_zero, 0) != 0 || !all_zero) {
        return -1;
    }

    /*
     * Fire strictly at Z63_VA_EVR_MSG10_OK (0x41025464) after msg10 succeeded and wrote
     * evr_obj +0x1210..+0x121A / +0x1200 (skipping stale reads on error/unready paths).
     * Registers at 0x41025464: x21 = oscom, w20 = mode, x19 = evr_obj.
     */
    a64_init_buf(&b, w, Z63_VA_EVR_MSG10_CAVE);
    a64_emit(&b, a64_sub_imm(31u, 31u, 0x10u, 1u));
    a64_emit(&b, a64_str_x(30u, 31u, 0x00u));
    a64_emit(&b, 0xAA1503E0U); /* mov x0, x21 */
    a64_emit(&b, 0x2A1403E1U); /* mov w1, w20 */
    a64_emit(&b, 0xAA1303E2U); /* mov x2, x19 */
    a64_buf_mov64(&b, 16u, (uint64_t)(uintptr_t)cb);
    a64_emit(&b, 0xD63F0200U); /* blr x16 */
    a64_emit(&b, a64_ldr_x(30u, 31u, 0x00u));
    a64_emit(&b, a64_add_imm(31u, 31u, 0x10u, 1u));
    a64_emit_b(&b, Z63_VA_EVR_MSG10_OK_CONT);
    a64_flush_buf(&b, cave, 0u);

    rc = io->patch_block(io->ctx, Z63_VA_EVR_MSG10_CAVE, cave, EVR_MSG10_CAVE_BYTES);
    if (rc != 0)
        return (int)rc;
    rc = io->patch32(io->ctx, Z63_VA_EVR_MSG10_OK,
                     a64_b(Z63_VA_EVR_MSG10_OK, Z63_VA_EVR_MSG10_CAVE));
    if (rc != 0) {
        (void)z63_a64_zero_range(io, Z63_VA_EVR_MSG10_CAVE, EVR_MSG10_CAVE_BYTES);
        return (int)rc;
    }
    return 0;
}

void z63p_evr_trampoline_remove(const z63_mem_io_t *io, const struct nlr_api *api)
{
    if (!io || !io->patch32)
        return;
    (void)io->patch32(io->ctx, Z63_VA_EVR_MSG10_OK, EVR_MSG10_OK_STOCK_WORD);
    if (api && api->sleep_ms)
        api->sleep_ms(80u);
    (void)z63_a64_zero_range(io, Z63_VA_EVR_MSG10_CAVE, EVR_MSG10_CAVE_BYTES);
}

int z63p_dcf_trampoline_install(const z63_mem_io_t *io, z63_dcf_cb_t cb)
{
    uint8_t cave[DCF_NAME_CAVE_BYTES];
    uint32_t w[64];
    a64_buf_t b, bt;
    uint32_t idx_mov30, i;
    uint64_t post_ret_va;
    int all_zero = 0;
    int32_t rc;

    if (!io || !cb || !io->read32 || !io->patch32 || !io->patch_block)
        return -NLR_API_ENOSYS;
    if (io->read32(io->ctx, Z63_VA_DCF_DIR_WRAP) != DCF_DIR_STOCK_WORD)
        return -1;

    for (i = 0u; i < DCF_NAME_CAVE_BYTES; i++)
        cave[i] = 0u;
    if (z63_a64_range_matches_zero_or_bytes(io, Z63_VA_DCF_NAME_CAVE, cave,
                                            DCF_NAME_CAVE_BYTES, &all_zero, 0) != 0 || !all_zero) {
        return -1;
    }

    /*
     * Post-return detour at Z63_VA_DCF_DIR_WRAP (0x408BCE90):
     * Capture w2 (type_idx) on entry into callee-saved w20, invoke the stock body
     * with LR pointing to our epilog, then pass x0 ("A:\\DCIM\\100NCZ63\\DSC_0001.~OV")
     * and w1 (type_idx) to `cb` before restoring caller's x0/x19/x20/x30.
     */
    a64_init_buf(&b, w, Z63_VA_DCF_NAME_CAVE);
    a64_emit(&b, a64_sub_imm(31u, 31u, 0x20u, 1u));
    a64_emit(&b, a64_stp_off(19u, 20u, 31u, 0x00));
    a64_emit(&b, a64_str_x(30u, 31u, 0x10u));
    a64_emit(&b, 0x2A0203F4U);         /* mov w20, w2 (type_idx) */
    idx_mov30 = b.n;
    b.n += 4u;
    a64_emit(&b, DCF_DIR_STOCK_WORD);  /* stp x30, x19, [sp, #-0x10]! */
    a64_emit_b(&b, Z63_VA_DCF_DIR_CONT);
    post_ret_va = a64_pc(&b);

    a64_init_buf(&bt, w + idx_mov30,
                 Z63_VA_DCF_NAME_CAVE + (uint64_t)idx_mov30 * 4ULL);
    a64_buf_mov64(&bt, 30u, post_ret_va);

    a64_emit(&b, a64_str_x(0u, 31u, 0x18u));
    a64_emit(&b, 0x2A1403E1U);         /* mov w1, w20 */
    a64_buf_mov64(&b, 16u, (uint64_t)(uintptr_t)cb);
    a64_emit(&b, 0xD63F0200U);         /* blr x16 */
    a64_emit(&b, a64_ldr_x(0u, 31u, 0x18u));
    a64_emit(&b, a64_ldp_off(19u, 20u, 31u, 0x00));
    a64_emit(&b, a64_ldr_x(30u, 31u, 0x10u));
    a64_emit(&b, a64_add_imm(31u, 31u, 0x20u, 1u));
    a64_emit(&b, Z63_A64_RET);
    a64_flush_buf(&b, cave, 0u);

    rc = io->patch_block(io->ctx, Z63_VA_DCF_NAME_CAVE, cave, DCF_NAME_CAVE_BYTES);
    if (rc != 0)
        return (int)rc;
    rc = io->patch32(io->ctx, Z63_VA_DCF_DIR_WRAP,
                     a64_b(Z63_VA_DCF_DIR_WRAP, Z63_VA_DCF_NAME_CAVE));
    if (rc != 0) {
        (void)z63_a64_zero_range(io, Z63_VA_DCF_NAME_CAVE, DCF_NAME_CAVE_BYTES);
        return (int)rc;
    }
    return 0;
}

void z63p_dcf_trampoline_remove(const z63_mem_io_t *io, const struct nlr_api *api)
{
    if (!io || !io->patch32)
        return;
    (void)io->patch32(io->ctx, Z63_VA_DCF_DIR_WRAP, DCF_DIR_STOCK_WORD);
    if (api && api->sleep_ms)
        api->sleep_ms(80u);
    (void)z63_a64_zero_range(io, Z63_VA_DCF_NAME_CAVE, DCF_NAME_CAVE_BYTES);
}

z63_gyro_bg_t *z63p_gyro_bg_get(void)
{
#if defined(__aarch64__)
    uint64_t va = *(volatile const uint64_t *)(uintptr_t)Z63_VA_GYRO_STATE_PTR;
    z63_gyro_bg_t *bg;
    if (!va || (va & 7ULL) != 0ULL)
        return 0;
    bg = (z63_gyro_bg_t *)(uintptr_t)va;
    if (bg->magic != Z63_GYRO_BG_MAGIC)
        return 0;
    return bg;
#else
    return 0;
#endif
}

static uint32_t read_movie_rec_state(void)
{
#if defined(__aarch64__)
    return *(volatile const uint32_t *)(uintptr_t)Z63_VA_MOVIE_REC_STATE;
#else
    return 0u;
#endif
}

static void bg_evr_capture(void *oscom, uint32_t mode, uint8_t *evr_obj)
{
    z63_gyro_bg_t *bg = z63p_gyro_bg_get();
    z63_evr_sample_t s;
    (void)oscom;
    (void)mode;
    if (!evr_obj || !bg)
        return;
    if (!__atomic_load_n(&bg->capturing, __ATOMIC_ACQUIRE))
        return;
    z63p_evr_parse_sample(evr_obj, &s);
    (void)z63_gyro_ring_push(&bg->ring, &s);
}

static void bg_dcf_capture(const char *full_path, uint32_t type_idx)
{
    z63_gyro_bg_t *bg = z63p_gyro_bg_get();
    char dir[48], stem[16];
    uint32_t seq;
    if (!bg || !full_path)
        return;
    if (!__atomic_load_n(&bg->enabled, __ATOMIC_RELAXED))
        return;
    if (!z63_gyro_extract_video_path(full_path, type_idx, read_movie_rec_state(), dir, stem))
        return;

    /* Single-producer seqlock update (even = stable, odd = updating). */
    seq = __atomic_load_n(&bg->stem_seq, __ATOMIC_RELAXED);
    __atomic_store_n(&bg->stem_seq, seq + 1u, __ATOMIC_RELEASE);
    bg_copy_str(bg->pending_dir, (uint32_t)sizeof(bg->pending_dir), dir);
    bg_copy_str(bg->pending_stem, (uint32_t)sizeof(bg->pending_stem), stem);
    bg->pending_tick = z63p_gyro_read_cntvct();
    __atomic_store_n(&bg->stem_seq, seq + 2u, __ATOMIC_RELEASE);
}

static int read_pending_path(const z63_gyro_bg_t *bg, uint32_t *out_seq,
                             char out_dir[48], char out_stem[16], uint64_t *out_tick)
{
    uint32_t s1, s2;
    do {
        s1 = __atomic_load_n(&bg->stem_seq, __ATOMIC_ACQUIRE);
        if (s1 & 1u)
            continue;
        if (out_dir)
            bg_copy_str(out_dir, 48u, bg->pending_dir);
        bg_copy_str(out_stem, 16u, bg->pending_stem);
        if (out_tick)
            *out_tick = bg->pending_tick;
        s2 = __atomic_load_n(&bg->stem_seq, __ATOMIC_ACQUIRE);
    } while (s1 != s2);
    *out_seq = s1;
    return out_stem[0] ? 1 : 0;
}

typedef struct bg_wctx {
    const struct nlr_api *api;
    int fd;
    int use_fw_io; /* 1 = firmware Z63_VA_FS_* beside video in DCIM, 0 = NLoader api->fs_* */
} bg_wctx_t;

static int fw_fs_open(const char *path, uint32_t flags, uint32_t attrs)
{
#if defined(__aarch64__)
    typedef int32_t (*fn_t)(const char *, uint32_t, uint32_t);
    return ((fn_t)(uintptr_t)Z63_VA_FS_OPEN)(path, flags, attrs);
#else
    (void)path; (void)flags; (void)attrs;
    return -1;
#endif
}

static int fw_fs_write(int fd, const void *buf, uint32_t len, uint32_t *out_done)
{
#if defined(__aarch64__)
    typedef void (*clean_t)(void *, uint32_t);
    typedef int32_t (*fn_t)(int32_t, const void *, uint32_t, uint32_t *);
    ((clean_t)(uintptr_t)Z63_VA_CACHE_FLUSH)((void *)buf, len);
    return ((fn_t)(uintptr_t)Z63_VA_FS_WRITE)(fd, buf, len, out_done);
#else
    (void)fd; (void)buf; (void)len; (void)out_done;
    return -1;
#endif
}

static void fw_fs_close(int fd)
{
#if defined(__aarch64__)
    typedef int32_t (*fn_t)(int32_t);
    (void)((fn_t)(uintptr_t)Z63_VA_FS_CLOSE)(fd);
#else
    (void)fd;
#endif
}

static int bg_write_all(void *ctx, const char *data, uint32_t len)
{
    bg_wctx_t *wc = (bg_wctx_t *)ctx;
    uint32_t done = 0u;
    if (!wc || wc->fd < 0)
        return -1;
    while (done < len) {
        if (wc->use_fw_io) {
            uint32_t step = 0u;
            if (fw_fs_write(wc->fd, data + done, len - done, &step) != 0 ||
                step == 0u || step > len - done) {
                return -1;
            }
            done += step;
        } else {
            int n;
            if (!wc->api || !wc->api->fs_write)
                return -1;
            n = wc->api->fs_write(wc->fd, data + done, len - done);
            if (n <= 0 || (uint32_t)n > len - done)
                return -1;
            done += (uint32_t)n;
        }
    }
    return 0;
}

static void bg_close_clip(bg_wctx_t *wc)
{
    if (!wc || wc->fd < 0)
        return;
    if (wc->use_fw_io)
        fw_fs_close(wc->fd);
    else if (wc->api && wc->api->fs_close)
        (void)wc->api->fs_close(wc->fd);
    wc->fd = -1;
    wc->use_fw_io = 0;
}

static void open_clip_gcsv(bg_wctx_t *wc, z63_gyro_bg_t *bg, const char *dir, const char *stem)
{
    char path[72];
    int fd;

    wc->fd = -1;
    wc->use_fw_io = 0;

    /* Primary: write directly alongside the video inside DCIM (e.g. "A:\\DCIM\\100NCZ63\\DSC_0042.GCSV"). */
    if (dir && dir[0] && z63_gcsv_make_sidecar_path(dir, stem, path, sizeof(path)) > 0) {
        fd = fw_fs_open(path, Z63_FS_OPEN_WRITE_CREATE, Z63_FS_ATTR_NORMAL);
        if (fd >= 0) {
            wc->fd = fd;
            wc->use_fw_io = 1;
            __atomic_store_n(&bg->saved_in_dcim, 1u, __ATOMIC_RELEASE);
            return;
        }
    }

    __atomic_store_n(&bg->saved_in_dcim, 0u, __ATOMIC_RELEASE);
    /* Fallback: NLoader card space ("GYRO/<stem>.GCSV", then "<stem>.GCSV"). */
    if (wc->api && wc->api->fs_open) {
        if (z63_gcsv_make_filename(stem, path, sizeof(path), 1) > 0) {
            fd = wc->api->fs_open(path, NLR_OPEN_WRITE);
            if (fd >= 0) {
                wc->fd = fd;
                return;
            }
        }
        if (z63_gcsv_make_filename(stem, path, sizeof(path), 0) > 0)
            wc->fd = wc->api->fs_open(path, NLR_OPEN_WRITE);
    }
}

static void format_fallback_stem(uint32_t idx, char out[16])
{
    out[0] = 'C'; out[1] = 'L'; out[2] = 'I'; out[3] = 'P';
    out[4] = (char)('0' + ((idx / 1000u) % 10u));
    out[5] = (char)('0' + ((idx / 100u) % 10u));
    out[6] = (char)('0' + ((idx / 10u) % 10u));
    out[7] = (char)('0' + (idx % 10u));
    out[8] = '\0';
}

static void drain_ring_to_writer(z63_gyro_bg_t *bg, z63_gcsv_writer_t *w, uint32_t *rows,
                                 uint64_t min_tick, int *have_t0, uint64_t *t0_ticks)
{
    char line[128];
    z63_evr_sample_t s;
    while (z63_gyro_ring_pop(&bg->ring, &s) > 0) {
        int n;
        if (!*have_t0 && min_tick > 0ULL && s.ts_ticks < min_tick)
            continue;
        if (!*have_t0) {
            *t0_ticks = s.ts_ticks;
            *have_t0 = 1;
        }
        s.ts_ticks = (s.ts_ticks >= *t0_ticks) ? (s.ts_ticks - *t0_ticks) : 0ULL;
        n = z63_gcsv_format_sample(line, sizeof(line), &s);
        (*rows)++;
        if (n > 0)
            (void)z63_gcsv_writer_write(w, line, (uint32_t)n);
    }
}

static void install_bg_hooks(z63_gyro_bg_t *bg, const z63_mem_io_t *io)
{
    if (z63p_evr_trampoline_install(io, bg_evr_capture) != 0) {
        __atomic_store_n(&bg->hook_err, 1u, __ATOMIC_RELEASE);
        return;
    }
    if (z63p_dcf_trampoline_install(io, bg_dcf_capture) != 0) {
        z63p_evr_trampoline_remove(io, bg->api);
        __atomic_store_n(&bg->hook_err, 1u, __ATOMIC_RELEASE);
        return;
    }
    __atomic_store_n(&bg->hook_err, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&bg->hooks_installed, 1u, __ATOMIC_RELEASE);
}

static void remove_bg_hooks(z63_gyro_bg_t *bg, const z63_mem_io_t *io)
{
    __atomic_store_n(&bg->capturing, 0u, __ATOMIC_RELEASE);
    z63p_dcf_trampoline_remove(io, bg->api);
    z63p_evr_trampoline_remove(io, bg->api);
    __atomic_store_n(&bg->hooks_installed, 0u, __ATOMIC_RELEASE);
}

static void gyro_bg_task(void *arg)
{
    z63_gyro_bg_t *bg = (z63_gyro_bg_t *)arg;
    const struct nlr_api *api;
    z63p_io_t io;
    bg_wctx_t wctx;
    z63_gcsv_writer_t writer;
    uint32_t state = 0u; /* 0 = idle, 1 = waiting stem, 2 = writing */
    uint32_t seen_seq = 0u;
    uint32_t wait_ms = 0u;
    uint32_t fallback_idx = 1u;
    uint32_t clip_rows = 0u;
    int have_t0 = 0;
    uint64_t t0_ticks = 0ULL;
    char clip_dir[48];
    char clip_stem[16];
    uint64_t tick_hz;

    if (!bg || !bg->api || !bg->api->sleep_ms)
        return;
    api = bg->api;
    z63p_nl_init_io(api, &io);
    tick_hz = z63p_gyro_read_cntfrq();
    wctx.api = api;
    wctx.fd  = -1;
    wctx.use_fw_io = 0;
    clip_dir[0] = '\0';
    clip_stem[0] = '\0';

    for (;;) {
        uint32_t en = __atomic_load_n(&bg->enabled, __ATOMIC_ACQUIRE);
        uint32_t paused = __atomic_load_n(&bg->manual_busy, __ATOMIC_ACQUIRE);
        uint32_t rec_state;

        if (!en || paused) {
            if (state == 2u && wctx.fd >= 0) {
                drain_ring_to_writer(bg, &writer, &clip_rows, 0ULL, &have_t0, &t0_ticks);
                (void)z63_gcsv_writer_flush(&writer);
                bg_close_clip(&wctx);
                __atomic_store_n(&bg->cur_rows, clip_rows, __ATOMIC_RELEASE);
                __atomic_store_n(&bg->cur_werr, writer.errors, __ATOMIC_RELEASE);
                __atomic_store_n(&bg->cur_drop, z63_gyro_ring_dropped(&bg->ring), __ATOMIC_RELEASE);
                __atomic_fetch_add(&bg->clips_done, 1u, __ATOMIC_RELAXED);
            }
            __atomic_store_n(&bg->capturing, 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&bg->recording, 0u, __ATOMIC_RELEASE);
            __atomic_store_n(&bg->hook_err, 0u, __ATOMIC_RELEASE);
            state = 0u;
            if (__atomic_load_n(&bg->hooks_installed, __ATOMIC_ACQUIRE))
                remove_bg_hooks(bg, &io);
            api->sleep_ms(100u);
            continue;
        }

        if (!__atomic_load_n(&bg->hooks_installed, __ATOMIC_ACQUIRE)) {
            install_bg_hooks(bg, &io);
            if (!__atomic_load_n(&bg->hooks_installed, __ATOMIC_ACQUIRE)) {
                api->sleep_ms(1000u);
                continue;
            }
        }

        rec_state = read_movie_rec_state();

        if (state == 0u) {
            if (rec_state == 1u || rec_state == 2u) {
                uint32_t cur_seq = 0u;
                char tmp_dir[48], tmp_stem[16];
                uint64_t stem_tick = 0ULL;
                uint64_t now_tick = z63p_gyro_read_cntvct();

                z63_gyro_ring_init(&bg->ring);
                clip_rows = 0u;
                have_t0 = 0;
                t0_ticks = 0ULL;
                wait_ms = 0u;
                clip_dir[0] = '\0';
                clip_stem[0] = '\0';
                __atomic_store_n(&bg->cur_rows, 0u, __ATOMIC_RELEASE);
                __atomic_store_n(&bg->cur_werr, 0u, __ATOMIC_RELEASE);
                __atomic_store_n(&bg->cur_drop, 0u, __ATOMIC_RELEASE);
                __atomic_store_n(&bg->capturing, 1u, __ATOMIC_RELEASE);

                /* Pick up temp video path if DCF_DIR_WRAP ran right before rec_state latched. */
                if (read_pending_path(bg, &cur_seq, tmp_dir, tmp_stem, &stem_tick) &&
                    cur_seq != seen_seq && tick_hz > 0ULL &&
                    (now_tick - stem_tick) < tick_hz) {
                    bg_copy_str(clip_dir, (uint32_t)sizeof(clip_dir), tmp_dir);
                    bg_copy_str(clip_stem, (uint32_t)sizeof(clip_stem), tmp_stem);
                    seen_seq = cur_seq;
                }
                state = 1u;
            } else {
                api->sleep_ms(25u);
            }
        } else if (state == 1u) {
            uint32_t cur_seq = 0u;
            char tmp_dir[48], tmp_stem[16];
            if (!clip_stem[0] &&
                read_pending_path(bg, &cur_seq, tmp_dir, tmp_stem, 0) && cur_seq != seen_seq) {
                bg_copy_str(clip_dir, (uint32_t)sizeof(clip_dir), tmp_dir);
                bg_copy_str(clip_stem, (uint32_t)sizeof(clip_stem), tmp_stem);
                seen_seq = cur_seq;
            }

            /* Wait until live recording (rec_state==2) so DCIM clip folder exists before creating sidecar. */
            if ((clip_stem[0] && rec_state == 2u) || wait_ms >= 1500u || rec_state == 0u) {
                char hdr[256];
                uint64_t live_min_tick = 0ULL;
                int nh;
                if (!clip_stem[0]) {
                    if (rec_state == 0u) {
                        __atomic_store_n(&bg->capturing, 0u, __ATOMIC_RELEASE);
                        state = 0u;
                        continue;
                    }
                    format_fallback_stem(fallback_idx++, clip_stem);
                }
                if (rec_state == 2u && tick_hz > 20ULL) {
                    uint64_t now_live = z63p_gyro_read_cntvct();
                    uint64_t pre_roll = tick_hz / 20ULL; /* keep up to 50 ms before rec_state==2 */
                    if (now_live > pre_roll)
                        live_min_tick = now_live - pre_roll;
                }
                open_clip_gcsv(&wctx, bg, clip_dir, clip_stem);
                z63_gcsv_writer_init(&writer, bg->write_buf, (uint32_t)sizeof(bg->write_buf),
                                     bg_write_all, &wctx);
                if (wctx.fd < 0) {
                    writer.errors++;
                } else {
                    nh = z63_gcsv_format_header(hdr, sizeof(hdr), tick_hz);
                    if (nh <= 0 || z63_gcsv_writer_write(&writer, hdr, (uint32_t)nh) != 0)
                        writer.errors++;
                }
                drain_ring_to_writer(bg, &writer, &clip_rows, live_min_tick, &have_t0, &t0_ticks);
                bg_copy_str(bg->active_stem, (uint32_t)sizeof(bg->active_stem), clip_stem);
                __atomic_store_n(&bg->recording, 1u, __ATOMIC_RELEASE);
                state = 2u;
            } else {
                api->sleep_ms(10u);
                wait_ms += 10u;
            }
        } else {
            drain_ring_to_writer(bg, &writer, &clip_rows, 0ULL, &have_t0, &t0_ticks);
            __atomic_store_n(&bg->cur_rows, clip_rows, __ATOMIC_RELEASE);
            __atomic_store_n(&bg->cur_werr, writer.errors, __ATOMIC_RELEASE);
            __atomic_store_n(&bg->cur_drop, z63_gyro_ring_dropped(&bg->ring), __ATOMIC_RELEASE);

            if (rec_state == 0u) {
                api->sleep_ms(60u);
                __atomic_store_n(&bg->capturing, 0u, __ATOMIC_RELEASE);
                drain_ring_to_writer(bg, &writer, &clip_rows, 0ULL, &have_t0, &t0_ticks);
                (void)z63_gcsv_writer_flush(&writer);
                bg_close_clip(&wctx);
                __atomic_store_n(&bg->recording, 0u, __ATOMIC_RELEASE);
                __atomic_store_n(&bg->cur_rows, clip_rows, __ATOMIC_RELEASE);
                __atomic_store_n(&bg->cur_werr, writer.errors, __ATOMIC_RELEASE);
                __atomic_store_n(&bg->cur_drop, z63_gyro_ring_dropped(&bg->ring), __ATOMIC_RELEASE);
                __atomic_fetch_add(&bg->clips_done, 1u, __ATOMIC_RELAXED);
                state = 0u;
            } else {
                api->sleep_ms(40u);
            }
        }
    }
}

int z63p_gyro_bg_init_and_start(const struct nlr_api *api, const z63_mem_io_t *io,
                                int enable_now, int32_t *out_detail)
{
    z63_gyro_bg_t *existing = z63p_gyro_bg_get();
    void *raw;
    z63_gyro_bg_t *bg;
    uint64_t ptr_val;
    int32_t prc, trc;

    if (out_detail)
        *out_detail = 0;

    if (existing) {
        __atomic_store_n(&existing->enabled, enable_now ? 1u : 0u, __ATOMIC_RELEASE);
        return 0;
    }

    if (!api || !io || api->abi < 7u || !api->task_start || !api->mem_alloc ||
        !api->sleep_ms || !api->fs_open || !api->fs_write || !api->fs_close ||
        !io->read32 || !io->patch_block) {
        if (out_detail)
            *out_detail = api ? (int32_t)api->abi : -1;
        return -11;
    }

    /* Check Z63_VA_GYRO_STATE_PTR is pristine (zero) before writing pointer slot. */
    if (io->read32(io->ctx, Z63_VA_GYRO_STATE_PTR) != 0u ||
        io->read32(io->ctx, Z63_VA_GYRO_STATE_PTR + 4ULL) != 0u) {
        return -12;
    }

    raw = api->mem_alloc((uint32_t)sizeof(z63_gyro_bg_t) + 64u, 0u);
    if (!raw)
        return -13;
    bg = (z63_gyro_bg_t *)(((uintptr_t)raw + 63u) & ~(uintptr_t)63u);
    bg_zero(bg, (uint32_t)sizeof(*bg));
    bg->magic   = Z63_GYRO_BG_MAGIC;
    bg->api     = api;
    bg->enabled = enable_now ? 1u : 0u;
    z63_gyro_ring_init(&bg->ring);

    ptr_val = (uint64_t)(uintptr_t)bg;
    prc = io->patch_block(io->ctx, Z63_VA_GYRO_STATE_PTR, &ptr_val, 8u);
    if (prc != 0) {
        if (out_detail)
            *out_detail = prc;
        if (api->mem_free)
            api->mem_free(raw);
        return -14;
    }

    trc = api->task_start(gyro_bg_task, bg, 20480u, 0u);
    if (trc < 0) {
        if (out_detail)
            *out_detail = trc;
        return -15;
    }
    return 0;
}

void z63p_gyro_bg_set_enabled(int enable)
{
    z63_gyro_bg_t *bg = z63p_gyro_bg_get();
    if (!bg)
        return;
    __atomic_store_n(&bg->enabled, enable ? 1u : 0u, __ATOMIC_RELEASE);
}

int z63p_gyro_bg_pause_for_manual(const struct nlr_api *api, int pause)
{
    z63_gyro_bg_t *bg = z63p_gyro_bg_get();
    uint32_t waited = 0u;
    if (!bg)
        return 0;
    __atomic_store_n(&bg->manual_busy, pause ? 1u : 0u, __ATOMIC_RELEASE);
    if (pause) {
        while (__atomic_load_n(&bg->hooks_installed, __ATOMIC_ACQUIRE) && waited < 1500u) {
            if (api && api->sleep_ms)
                api->sleep_ms(50u);
            waited += 50u;
        }
        if (__atomic_load_n(&bg->hooks_installed, __ATOMIC_ACQUIRE)) {
            __atomic_store_n(&bg->manual_busy, 0u, __ATOMIC_RELEASE);
            return -1;
        }
    }
    return 0;
}
