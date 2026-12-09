#include "nlr.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"
#include "z63_platform.h"
#include "gcsv.h"
#include "r3d_ne.h"
#include "h265_log3g10.h"
#include "nraw_codec_tiers.h"
#include "nraw_crop.h"
#include "osd_overlay.h"
#include "peaking_unlock.h"
#include "quality_unlock.h"
#include "shooting_presets.h"
#include "ipu_models.h"
#include "nlr_z63p_bridge.h"
#include "nlr_gyro_bg.h"

static z63_gyro_ring_t g_ring;
static char g_cap_gcsv_buf[4096];
static char g_cap_ibis_buf[4096];
static uint32_t g_cap_samples; /* rows popped from the ring in this capture */
static uint32_t g_cap_werr;    /* failed/short fs_write calls in this capture */
static int      g_cap_have_t0;
static uint64_t g_cap_t0;

#if Z63_UI_ZH
static void auto_enable_zh_font(const struct nlr_api *api)
{
    int rc = 0;
    (void)z63p_nl_font_enable(api, &rc);
    if (api && api->log)
        api->log("z63ultra: zhfont rc=%d\n", rc);
}
#endif

static void save_live_cfg_snapshot(const struct nlr_api *api, const z63p_io_t *io)
{
    z63p_live_cfg_t live;
    z63p_nl_live_capture(io, &live);
    (void)z63p_nl_live_cfg_write(api, &live);
}

static size_t str_append(char *dst, size_t cap, size_t pos, const char *src)
{
    if (!dst || !src || cap == 0u)
        return pos;
    while (*src && pos + 1u < cap)
        dst[pos++] = *src++;
    dst[pos] = '\0';
    return pos;
}

static size_t append_hex16(char *dst, size_t cap, size_t pos, uint16_t v)
{
    int shift;
    if (!dst || cap == 0u)
        return pos;
    for (shift = 12; shift >= 0 && pos + 1u < cap; shift -= 4) {
        uint32_t nib = ((uint32_t)v >> (uint32_t)shift) & 0xFu;
        dst[pos++] = (nib < 10u) ? (char)('0' + nib) : (char)('A' + (nib - 10u));
    }
    dst[pos] = '\0';
    return pos;
}

static size_t append_hex32(char *dst, size_t cap, size_t pos, uint32_t v)
{
    int shift;
    if (!dst || cap == 0u)
        return pos;
    for (shift = 28; shift >= 0 && pos + 1u < cap; shift -= 4) {
        uint32_t nib = (v >> (uint32_t)shift) & 0xFu;
        dst[pos++] = (nib < 10u) ? (char)('0' + nib) : (char)('A' + (nib - 10u));
    }
    dst[pos] = '\0';
    return pos;
}

static size_t append_dec32(char *dst, size_t cap, size_t pos, uint32_t v)
{
    char tmp[12];
    size_t n = 0u;
    if (!dst || cap == 0u)
        return pos;
    if (v == 0u)
        return str_append(dst, cap, pos, "0");
    while (v > 0u && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    }
    while (n > 0u && pos + 1u < cap)
        dst[pos++] = tmp[--n];
    dst[pos] = '\0';
    return pos;
}

static void format_prefixed_row(char *dst, size_t cap, int state, const char *label)
{
    const char *pfx = (state == 1) ? "[ON] " : ((state == 0) ? "[OFF] " : "[--] ");
    size_t pos = str_append(dst, cap, 0u, pfx);
    str_append(dst, cap, pos, label);
}

static void init_platform(const struct nlr_api *api, z63_platform_t *plat)
{
    uint32_t caps = 0u;

    if (api->fs_write)
        caps |= Z63_CAP_FS_WRITE;
    if (api->code_patch)
        caps |= Z63_CAP_CODE_PATCH;
    if (api->code_hook && api->code_unhook)
        caps |= Z63_CAP_CODE_HOOK;
    if (api->ui_list)
        caps |= Z63_CAP_UI_LIST;
    if (api->input_poll)
        caps |= Z63_CAP_INPUT_POLL;

    /* ABI 6 fields: only read when api->abi >= 6 */
    if (api->abi >= 6u) {
        if (api->ui_rows)
            caps |= Z63_CAP_UI_ROWS;
        if (api->ui_caution)
            caps |= Z63_CAP_UI_CAUTION;
    }

    /* ABI 7 fields: only read when api->abi >= 7 */
    if (api->abi >= 7u) {
        if (api->queue_wait)
            caps |= Z63_CAP_EVENT_QUEUE;
        if (api->timer_start && api->timer_stop)
            caps |= Z63_CAP_TIMER;
    }

    plat->loader_name  = "nloader";
    plat->loader_abi   = api->abi;
    plat->fw_version   = Z63_FW_VERSION;
    plat->caps         = caps;
    z63p_nl_init_io(api, &plat->mem);
    plat->log          = api->log;
    plat->fs_open      = api->fs_open;
    plat->fs_write     = api->fs_write;
    plat->fs_close     = api->fs_close;
    plat->ui_draw_text = api->ui_draw_text;
    plat->ui_present   = api->ui_present;
    plat->ui_list      = api->ui_list;
    plat->time_ms      = api->time_ms;
    plat->sleep_ms     = api->sleep_ms;
}

static void show_caution(const struct nlr_api *api, const z63_platform_t *plat, const char *msg)
{
    int32_t rc = -NLR_API_ENOSYS;
    if ((plat->caps & Z63_CAP_UI_CAUTION) != 0u && api->ui_caution)
        rc = api->ui_caution(msg, NLR_CAUTION_OK);
    if (rc == -NLR_API_ENOSYS && (plat->caps & Z63_CAP_UI_LIST) != 0u && api->ui_list) {
        const char *rows[2];
        rows[0] = msg;
        rows[1] = "OK";
        (void)api->ui_list("Z63-Ultra", rows, 2u, 1u);
        return;
    }
    if (rc != 0 && rc != 1 && plat->log)
        plat->log("%s", msg);
}

static void evr_msg10_capture(void *oscom, uint32_t mode, uint8_t *evr_obj)
{
    z63_evr_sample_t s;
    (void)oscom;
    (void)mode;
    if (!evr_obj)
        return;
    z63p_evr_parse_sample(evr_obj, &s);
    (void)z63_gyro_ring_push(&g_ring, &s);
}

typedef struct plat_wctx {
    const z63_platform_t *plat;
    int fd;
} plat_wctx_t;

static int plat_write_all(void *ctx, const char *buf, uint32_t len)
{
    plat_wctx_t *wc = (plat_wctx_t *)ctx;
    uint32_t done = 0u;
    if (!wc || !wc->plat || !wc->plat->fs_write || wc->fd < 0)
        return -1;
    while (done < len) {
        int n = wc->plat->fs_write(wc->fd, buf + done, len - done);
        if (n <= 0 || (uint32_t)n > len - done)
            return -1;
        done += (uint32_t)n;
    }
    return 0;
}

static void flush_ring(z63_gcsv_writer_t *wg, z63_gcsv_writer_t *wi)
{
    char line[192];
    z63_evr_sample_t s;
    while (z63_gyro_ring_pop(&g_ring, &s) > 0) {
        int n1, n2;
        if (!g_cap_have_t0) {
            g_cap_t0 = s.ts_ticks;
            g_cap_have_t0 = 1;
        }
        s.ts_ticks = (s.ts_ticks >= g_cap_t0) ? (s.ts_ticks - g_cap_t0) : 0ULL;
        n1 = z63_gcsv_format_sample(line, sizeof(line), &s);
        g_cap_samples++;
        if (wg && n1 > 0)
            (void)z63_gcsv_writer_write(wg, line, (uint32_t)n1);
        if (wi) {
            n2 = z63_ibis_format_sample(line, sizeof(line), &s);
            if (n2 > 0)
                (void)z63_gcsv_writer_write(wi, line, (uint32_t)n2);
        }
    }
}

static void write_stat(const z63_platform_t *plat, int sel, int rc)
{
    char buf[32];
    int fd;
    if (!plat->fs_open || !plat->fs_write || !plat->fs_close)
        return;
    fd = plat->fs_open("Z63STAT.TXT", Z63_FS_WRITE);
    if (fd < 0)
        return;
    buf[0] = 's'; buf[1] = '=';
    if (sel >= 0 && sel < 10)
        buf[2] = (char)('0' + sel);
    else if (sel >= 10 && sel < 36)
        buf[2] = (char)('a' + (sel - 10));
    else
        buf[2] = '?';
    buf[3] = ' '; buf[4] = 'r'; buf[5] = '=';
    if (rc < 0) {
        int v = -rc;
        buf[6] = '-';
        buf[7] = (char)('0' + ((v / 10) % 10));
        buf[8] = (char)('0' + (v % 10));
        buf[9] = '\n';
        plat->fs_write(fd, buf, 10u);
    } else {
        buf[6] = (char)('0' + ((rc / 100) % 10));
        buf[7] = (char)('0' + ((rc / 10) % 10));
        buf[8] = (char)('0' + (rc % 10));
        buf[9] = '\n';
        plat->fs_write(fd, buf, 10u);
    }
    plat->fs_close(fd);
}

static int run_gyro_capture(const struct nlr_api *api, const z63_platform_t *plat)
{
    char hdr[256];
    plat_wctx_t wcg = { plat, -1 };
    plat_wctx_t wci = { plat, -1 };
    z63_gcsv_writer_t wg, wi;
    int have_g = 0, have_i = 0;
    int32_t timer_id = -1;
    int rc;

    if ((plat->caps & Z63_CAP_CODE_PATCH) == 0u || !plat->mem.patch32 || !plat->mem.patch_block) {
        write_stat(plat, 0, -NLR_API_ENOSYS);
        return 2;
    }

    if (z63p_gyro_bg_pause_for_manual(api, 1) != 0) {
        show_caution(api, plat, "Background gyro busy; retry");
        return 2;
    }

    z63_gyro_ring_init(&g_ring);
    g_cap_samples = 0u;
    g_cap_werr = 0u;
    g_cap_have_t0 = 0;
    g_cap_t0 = 0ULL;

    if (plat->fs_open && plat->fs_write) {
        wcg.fd = plat->fs_open("Z63ULTRA.GCSV", Z63_FS_WRITE);
        if (wcg.fd >= 0) {
            int nh = z63_gcsv_format_header(hdr, sizeof(hdr), z63p_gyro_read_cntfrq());
            z63_gcsv_writer_init(&wg, g_cap_gcsv_buf, (uint32_t)sizeof(g_cap_gcsv_buf),
                                 plat_write_all, &wcg);
            if (nh <= 0 || z63_gcsv_writer_write(&wg, hdr, (uint32_t)nh) != 0) {
                plat->fs_close(wcg.fd);
                wcg.fd = -1;
                g_cap_werr++;
            } else {
                have_g = 1;
            }
        }

        wci.fd = plat->fs_open("Z63IBIS.CSV", Z63_FS_WRITE);
        if (wci.fd >= 0) {
            int ni = z63_ibis_format_header(hdr, sizeof(hdr));
            z63_gcsv_writer_init(&wi, g_cap_ibis_buf, (uint32_t)sizeof(g_cap_ibis_buf),
                                 plat_write_all, &wci);
            if (ni > 0 && z63_gcsv_writer_write(&wi, hdr, (uint32_t)ni) != 0)
                g_cap_werr++;
            have_i = 1;
        }
    }

    rc = z63p_evr_trampoline_install(&plat->mem, evr_msg10_capture);
    if (rc < 0) {
        write_stat(plat, 0, rc);
        if (wcg.fd >= 0) plat->fs_close(wcg.fd);
        if (wci.fd >= 0) plat->fs_close(wci.fd);
        (void)z63p_gyro_bg_pause_for_manual(api, 0);
        show_caution(api, plat, "Failed to hook e-VR msg10");
        return 2;
    }

    if (plat->ui_draw_text)
        plat->ui_draw_text(0, 0, "Z63-Ultra Gyro+IBIS (" Z63_FW_TAG ") REC - MENU/OK stop");
    if (plat->ui_present)
        plat->ui_present();

    if ((plat->caps & Z63_CAP_EVENT_QUEUE) != 0u && api->queue_wait) {
        if ((plat->caps & Z63_CAP_TIMER) != 0u && api->timer_start)
            timer_id = api->timer_start(200u, 1u);
        for (;;) {
            struct nlr_event ev;
            int32_t wrc = api->queue_wait(&ev, 250u);
            if (wrc == 1) {
                if (ev.type == NLR_EV_CONTROL && ev.value == 1 &&
                    (ev.code == NLR_CTL_MENU || ev.code == NLR_CTL_OK)) {
                    break;
                }
            } else if (wrc < 0 && wrc != -NLR_API_ENOSYS) {
                break;
            }
            flush_ring(have_g ? &wg : 0, have_i ? &wi : 0);
        }
        if (timer_id >= 0 && api->timer_stop)
            api->timer_stop(timer_id);
    } else {
        for (;;) {
            struct nlr_key_event kev;
            int stop = 0;
            while (api->input_poll && api->input_poll(&kev) == 1) {
                if (kev.down && (kev.key == NLR_KEY_MENU || kev.key == NLR_KEY_OK)) {
                    stop = 1;
                    break;
                }
            }
            if (stop)
                break;
            flush_ring(have_g ? &wg : 0, have_i ? &wi : 0);
            if (plat->sleep_ms)
                plat->sleep_ms(50u);
        }
    }

    z63p_evr_trampoline_remove(&plat->mem, api);
    flush_ring(have_g ? &wg : 0, have_i ? &wi : 0);
    if (have_g) {
        (void)z63_gcsv_writer_flush(&wg);
        g_cap_werr += wg.errors;
    }
    if (have_i) {
        (void)z63_gcsv_writer_flush(&wi);
        g_cap_werr += wi.errors;
    }

    if (wcg.fd >= 0) plat->fs_close(wcg.fd);
    if (wci.fd >= 0) plat->fs_close(wci.fd);
    (void)z63p_gyro_bg_pause_for_manual(api, 0);
    write_stat(plat, 0, g_cap_werr ? -NLR_API_EIO : 0);

    /* Show what actually arrived, so an empty capture is obvious on the spot. */
    {
        char msg[64];
        size_t mp = 0u;
        mp = str_append(msg, sizeof(msg), mp, "GCSV rows=");
        mp = append_dec32(msg, sizeof(msg), mp, g_cap_samples);
        mp = str_append(msg, sizeof(msg), mp, " drop=");
        mp = append_dec32(msg, sizeof(msg), mp, z63_gyro_ring_dropped(&g_ring));
        mp = str_append(msg, sizeof(msg), mp, " werr=");
        (void)append_dec32(msg, sizeof(msg), mp, g_cap_werr);
        show_caution(api, plat, msg);
    }
    return g_cap_werr ? 2 : 0;
}

typedef struct z63p_menu_item {
    const char *label;
    uint32_t    mask;
} z63p_menu_item_t;

static int32_t prompt_menu(const struct nlr_api *api, const z63_platform_t *plat,
                           const char *title, const struct nlr_row *ui_r,
                           const char *const *list_ptrs, uint32_t count,
                           uint32_t cursor)
{
    int32_t sel = -NLR_API_ENOSYS;
    if ((plat->caps & Z63_CAP_UI_ROWS) != 0u && api->ui_rows)
        sel = api->ui_rows(title, ui_r, count, cursor);
    if (sel == -NLR_API_ENOSYS && (plat->caps & Z63_CAP_UI_LIST) != 0u && api->ui_list)
        sel = api->ui_list(title, list_ptrs, count, cursor);
    return sel;
}

static void toggle_cfg_mask(const struct nlr_api *api, const z63p_io_t *io,
                            z63p_cfg_t *cfg, uint32_t mask, int stat_sel)
{
    z63p_status_t st;
    int rc;
    if ((cfg->feature_mask & mask) == mask)
        cfg->feature_mask &= ~mask;
    else
        cfg->feature_mask |= mask;
    rc = z63p_nl_cfg_write(api, cfg);
    (void)z63p_query_status(io, &st);
    z63p_nl_write_stat(api, "Z63STAT.TXT", stat_sel, rc, &st);
}

static void show_bg_needext_diag(const struct nlr_api *api, const z63_platform_t *plat,
                                 const char *fallback_msg)
{
    _Alignas(64) char raw[64];
    char msg[96];
    int fd = -1;
    int got = 0;

    if (api && api->fs_open && api->fs_read && api->fs_close) {
        fd = api->fs_open("APPS/Z63PAUTO.LOG", NLR_OPEN_READ);
        if (fd >= 0) {
            int n;
#if defined(__aarch64__)
            ((void (*)(void *, uint32_t))(uintptr_t)Z63_VA_DCACHE_INV)(raw, (uint32_t)sizeof(raw));
#endif
            n = api->fs_read(fd, raw, (uint32_t)sizeof(raw) - 1u);
            if (n > 0 && (uint32_t)n < (uint32_t)sizeof(raw)) {
#if defined(__aarch64__)
                ((void (*)(void *, uint32_t))(uintptr_t)Z63_VA_CACHE_FLUSH)(raw, (uint32_t)sizeof(raw));
#endif
                while (n > 0 && (raw[n - 1] == '\n' || raw[n - 1] == '\r' || raw[n - 1] == ' '))
                    n--;
                raw[n] = '\0';
                if (n > 0)
                    got = 1;
            }
            api->fs_close(fd);
        }
    }

    if (got) {
        size_t pos = str_append(msg, sizeof(msg), 0u, raw);
        (void)pos;
        show_caution(api, plat, msg);
        return;
    }
    show_caution(api, plat, fallback_msg);
}

static int run_gyro_submenu(const struct nlr_api *api, const z63_platform_t *plat)
{
    uint32_t cursor = 1u;
#if Z63_UI_ZH
    const char *title     = "陀螺仪与减震导出 (GCSV)";
    const char *l_auto    = "随录像存视频同目录 (.GCSV)";
    const char *l_manual  = "立即手动采集测试 (当前界面)";
    const char *l_needext = "请先在 NLoader 目录启用 Z63PAUTO";
#else
    const char *title     = "Gyro & IBIS Export (GCSV)";
    const char *l_auto    = "Auto-Save Beside Video (.GCSV)";
    const char *l_manual  = "Manual Foreground Capture";
    const char *l_needext = "Enable Z63PAUTO in NLoader first";
#endif

    for (;;) {
        char status_line[64], auto_buf[64];
        struct nlr_row ui_r[3];
        const char *list_ptrs[3];
        z63_gyro_bg_t *bg = z63p_gyro_bg_get();
        int bg_on = (bg && __atomic_load_n(&bg->enabled, __ATOMIC_ACQUIRE)) ? 1 : 0;
        size_t sp = 0u;
        int32_t sel;

        if (!bg) {
#if Z63_UI_ZH
            (void)str_append(status_line, sizeof(status_line), 0u, "后台服务: 未加载 (需 Z63PAUTO)");
#else
            (void)str_append(status_line, sizeof(status_line), 0u, "BG Service: Not Loaded (Z63PAUTO)");
#endif
        } else if (__atomic_load_n(&bg->hook_err, __ATOMIC_ACQUIRE)) {
#if Z63_UI_ZH
            (void)str_append(status_line, sizeof(status_line), 0u, "后台服务: 挂钩失败 (洞区占用)");
#else
            (void)str_append(status_line, sizeof(status_line), 0u, "BG Service: Hook Error");
#endif
        } else if (__atomic_load_n(&bg->recording, __ATOMIC_ACQUIRE)) {
#if Z63_UI_ZH
            sp = str_append(status_line, sizeof(status_line), 0u, "后台录制中: ");
#else
            sp = str_append(status_line, sizeof(status_line), 0u, "BG REC: ");
#endif
            (void)str_append(status_line, sizeof(status_line), sp, bg->active_stem);
        } else {
            uint32_t clips = __atomic_load_n(&bg->clips_done, __ATOMIC_RELAXED);
            uint32_t rows  = __atomic_load_n(&bg->cur_rows, __ATOMIC_RELAXED);
            uint32_t werr  = __atomic_load_n(&bg->cur_werr, __ATOMIC_RELAXED);
            int in_dcim = __atomic_load_n(&bg->saved_in_dcim, __ATOMIC_ACQUIRE) ? 1 : 0;
#if Z63_UI_ZH
            sp = str_append(status_line, sizeof(status_line), 0u,
                            bg_on ? "后台待机: " : "后台关闭: ");
            sp = append_dec32(status_line, sizeof(status_line), sp, clips);
            sp = str_append(status_line, sizeof(status_line), sp, "段/");
            sp = append_dec32(status_line, sizeof(status_line), sp, rows);
            sp = str_append(status_line, sizeof(status_line), sp, "点");
            if (werr > 0u)
                (void)str_append(status_line, sizeof(status_line), sp, "[写错]");
            else if (in_dcim)
                (void)str_append(status_line, sizeof(status_line), sp, "[DCIM]");
#else
            sp = str_append(status_line, sizeof(status_line), 0u,
                            bg_on ? "BG Armed (" : "BG OFF (");
            sp = append_dec32(status_line, sizeof(status_line), sp, clips);
            sp = str_append(status_line, sizeof(status_line), sp, "c/");
            sp = append_dec32(status_line, sizeof(status_line), sp, rows);
            (void)str_append(status_line, sizeof(status_line), sp,
                             werr ? "r ERR)" : (in_dcim ? "r DCIM)" : "r)"));
#endif
        }

        ui_r[0].kind = NLR_ROW_TEXT; ui_r[0].flags = 0u;
        ui_r[0].label = status_line; ui_r[0].value = 0;
        list_ptrs[0] = status_line;

        ui_r[1].kind = NLR_ROW_SWITCH; ui_r[1].flags = bg_on ? NLR_ROW_ON : 0u;
        ui_r[1].label = l_auto;        ui_r[1].value = 0;
        format_prefixed_row(auto_buf, sizeof(auto_buf), bg ? bg_on : -1, l_auto);
        list_ptrs[1] = auto_buf;

        ui_r[2].kind = NLR_ROW_ENTRY;  ui_r[2].flags = 0u;
        ui_r[2].label = l_manual;      ui_r[2].value = 0;
        list_ptrs[2] = l_manual;

        sel = prompt_menu(api, plat, title, ui_r, list_ptrs, 3u, cursor);
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;
        if (sel < 0)
            return -1;
        cursor = (uint32_t)sel;
        if (sel == 1) {
            if (!bg) {
                show_bg_needext_diag(api, plat, l_needext);
            } else {
                z63p_gyro_bg_set_enabled(bg_on ? 0 : 1);
                save_live_cfg_snapshot(api, &plat->mem);
            }
        } else if (sel == 2) {
            (void)run_gyro_capture(api, plat);
        }
    }
}

static void show_w2_busy_diag(const struct nlr_api *api, const z63_platform_t *plat)
{
    uint64_t va;
    uint64_t first_va = 0ULL;
    uint64_t last_va = 0ULL;
    uint32_t first_val = 0u;
    uint32_t nz_cnt = 0u;
    char l1[24], l2[20], l3[20], fbuf[72];
    size_t p;

    if (plat->mem.read32) {
        for (va = Z63P_CAVE_LO; va < Z63P_CAVE_HI; va += 4u) {
            uint32_t w = plat->mem.read32(plat->mem.ctx, va);
            if (w != 0u) {
                if (nz_cnt == 0u) {
                    first_va = va;
                    first_val = w;
                }
                last_va = va;
                nz_cnt++;
            }
        }
    }

    p = append_hex32(l1, sizeof(l1), 0u, (uint32_t)first_va);
    p = str_append(l1, sizeof(l1), p, ":");
    (void)append_hex32(l1, sizeof(l1), p, first_val);

    p = str_append(l2, sizeof(l2), 0u, "End:");
    (void)append_hex32(l2, sizeof(l2), p, (uint32_t)last_va);

    p = str_append(l3, sizeof(l3), 0u, "Words:");
    (void)append_dec32(l3, sizeof(l3), p, nz_cnt);

    if (plat->fs_open && plat->fs_write && plat->fs_close) {
        int fd = plat->fs_open("W2BUSY.TXT", Z63_FS_WRITE);
        if (fd >= 0) {
            p = str_append(fbuf, sizeof(fbuf), 0u, "1st=");
            p = append_hex32(fbuf, sizeof(fbuf), p, (uint32_t)first_va);
            p = str_append(fbuf, sizeof(fbuf), p, " val=");
            p = append_hex32(fbuf, sizeof(fbuf), p, first_val);
            p = str_append(fbuf, sizeof(fbuf), p, " end=");
            p = append_hex32(fbuf, sizeof(fbuf), p, (uint32_t)last_va);
            p = str_append(fbuf, sizeof(fbuf), p, " cnt=");
            p = append_dec32(fbuf, sizeof(fbuf), p, nz_cnt);
            p = str_append(fbuf, sizeof(fbuf), p, "\n");
            plat->fs_write(fd, fbuf, (uint32_t)p);
            plat->fs_close(fd);
        }
    }

    if ((plat->caps & Z63_CAP_UI_LIST) != 0u && api->ui_list) {
        const char *rows[5];
        rows[0] = "Err(-3) W2 Busy";
        rows[1] = l1;
        rows[2] = l2;
        rows[3] = l3;
        rows[4] = "OK";
        (void)api->ui_list("Z63-Ultra", rows, 5u, 4u);
        return;
    }
    show_caution(api, plat, l1);
}

static void do_apply_z63patch(const struct nlr_api *api, z63_platform_t *plat,
                              const z63p_cfg_t *cfg, int stat_sel)
{
    z63p_status_t st;
    uint64_t bid = 0ULL;
    uint32_t cfg_before = 0u, cfg_after = 0u;
    int cfg_rc = 0;
    int rc;

    if ((cfg->feature_mask & Z63P_GRP_ALL_FEATURES) == 0u) {
        rc = Z63P_ERR_INVALID;
    } else {
        rc = z63p_nl_load_from_card(api, &plat->mem, &bid);
        if (rc == 0) {
            uint32_t f = (uint32_t)cfg->flags | Z63P_CTRL_FLAG_NO_CFX_OUT;
            cfg_rc = z63p_sanitize_settings_word(&plat->mem, 0, &cfg_before, &cfg_after);
            rc = z63p_request_arm(cfg->feature_mask, z63p_nl_read_cntpct(), f, &plat->mem);
        }
    }
    (void)z63p_query_status(&plat->mem, &st);
    z63p_nl_write_stat(api, "Z63STAT.TXT", stat_sel, rc, &st);
    if (rc < 0) {
        if (rc == Z63P_ERR_CAVE_IN_USE) {
            show_w2_busy_diag(api, plat);
        } else {
            char emsg[64];
            size_t p = 0u;
            uint32_t v = (uint32_t)(-rc);
            emsg[p++] = 'E'; emsg[p++] = 'r'; emsg[p++] = 'r'; emsg[p++] = '(';
            emsg[p++] = '-';
            if (v >= 10u)
                emsg[p++] = (char)('0' + ((v / 10u) % 10u));
            emsg[p++] = (char)('0' + (v % 10u));
            emsg[p++] = ')'; emsg[p++] = ':'; emsg[p++] = ' ';
            emsg[p] = '\0';
            str_append(emsg, sizeof(emsg), p, z63p_nl_error_text(rc));
            show_caution(api, plat, emsg);
        }
    } else if (cfg_rc == 1) {
        show_caution(api, plat, "Armed! Auto-fixed CFG padding. Exit to LV.");
    } else if (cfg_rc == Z63P_ERR_CFG_LOWBYTE) {
        show_caution(api, plat, "Armed! Warning: 0F0B low byte > 1 (see Diag)");
    } else {
        show_caution(api, plat, "Armed! Exit menu to Live View.");
    }
}

typedef struct ipu_nl_ctx {
    const struct nlr_api *api;
    int mtx_held;
} ipu_nl_ctx_t;

static uint32_t ipu_round_up_64(uint32_t n)
{
    return (n + 63u) & ~63u;
}

static uint64_t ipu_read_u64(void *ctx, uint64_t va)
{
    (void)ctx;
    return *(volatile const uint64_t *)(uintptr_t)va;
}

static uint32_t ipu_read_u32(void *ctx, uint64_t va)
{
    (void)ctx;
    return *(volatile const uint32_t *)(uintptr_t)va;
}

static void ipu_read_bytes(void *ctx, uint64_t va, void *dst, uint32_t len)
{
    const volatile uint8_t *s = (const volatile uint8_t *)(uintptr_t)va;
    uint8_t *d = (uint8_t *)dst;
    uint32_t i = 0u;
    (void)ctx;
    if ((va & 7ULL) == 0ULL && ((uintptr_t)d & 7u) == 0u) {
        for (; i + 8u <= len; i += 8u) {
            uint64_t v = *(const volatile uint64_t *)(const volatile void *)(s + i);
            *(uint64_t *)(void *)(d + i) = v;
        }
    }
    for (; i < len; i++)
        d[i] = s[i];
}

static void ipu_write_bytes(void *ctx, uint64_t va, const void *src, uint32_t len)
{
    volatile uint8_t *d = (volatile uint8_t *)(uintptr_t)va;
    const uint8_t *s = (const uint8_t *)src;
    uint32_t i = 0u;
    (void)ctx;
    if ((va & 7ULL) == 0ULL && ((uintptr_t)s & 7u) == 0u) {
        for (; i + 8u <= len; i += 8u) {
            uint64_t v = *(const uint64_t *)(const void *)(s + i);
            *(volatile uint64_t *)(volatile void *)(d + i) = v;
        }
    }
    for (; i < len; i++)
        d[i] = s[i];
}

static void ipu_dcache_clean(void *ctx, uint64_t va, uint32_t len)
{
    (void)ctx;
#if defined(__aarch64__)
    typedef void (*cache_fn_t)(void *, uint32_t);
    ((cache_fn_t)(uintptr_t)Z63_VA_CACHE_FLUSH)((void *)(uintptr_t)va, len);
#else
    (void)va;
    (void)len;
#endif
}

static int ipu_mtx_trylock(void *ctx)
{
    ipu_nl_ctx_t *ic = (ipu_nl_ctx_t *)ctx;
#if defined(__aarch64__)
    typedef int (*trylock_fn_t)(void *);
    uint32_t h = *(volatile const uint32_t *)(uintptr_t)Z63_VA_IPU_MTX_SVC;
    if (h == 0u) {
        if (ic)
            ic->mtx_held = 0;
        return 1;
    }
    if (((trylock_fn_t)(uintptr_t)Z63_VA_OS_MTX_TRYLOCK)((void *)(uintptr_t)Z63_VA_IPU_MTX_SVC) != 0) {
        if (ic)
            ic->mtx_held = 1;
        return 1;
    }
    return 0;
#else
    if (ic)
        ic->mtx_held = 0;
    return 1;
#endif
}

static void ipu_mtx_unlock(void *ctx)
{
    ipu_nl_ctx_t *ic = (ipu_nl_ctx_t *)ctx;
#if defined(__aarch64__)
    typedef void (*unlock_fn_t)(void *);
    if (ic && ic->mtx_held) {
        ic->mtx_held = 0;
        ((unlock_fn_t)(uintptr_t)Z63_VA_OS_MTX_UNLOCK)((void *)(uintptr_t)Z63_VA_IPU_MTX_SVC);
    }
#else
    (void)ic;
#endif
}

static void ipu_sleep_ms(void *ctx, uint32_t ms)
{
    const ipu_nl_ctx_t *ic = (const ipu_nl_ctx_t *)ctx;
    if (ic && ic->api && ic->api->sleep_ms)
        ic->api->sleep_ms(ms);
}

static int ipu_fs_open(void *ctx, const char *path)
{
    const ipu_nl_ctx_t *ic = (const ipu_nl_ctx_t *)ctx;
    if (!ic || !ic->api || !ic->api->fs_open)
        return -1;
    return ic->api->fs_open(path, NLR_OPEN_READ);
}

static int ipu_fs_seek_set(void *ctx, int fd, uint32_t off)
{
    const ipu_nl_ctx_t *ic = (const ipu_nl_ctx_t *)ctx;
    if (!ic || !ic->api || !ic->api->fs_seek)
        return -1;
    return ic->api->fs_seek(fd, (int64_t)off, NLR_SEEK_SET);
}

static int ipu_fs_read(void *ctx, int fd, void *buf, uint32_t len)
{
    const ipu_nl_ctx_t *ic = (const ipu_nl_ctx_t *)ctx;
    int n;
    if (!ic || !ic->api || !ic->api->fs_read || !buf || len == 0u)
        return -1;
#if defined(__aarch64__)
    {
        typedef void (*cache_fn_t)(void *, uint32_t);
        ((cache_fn_t)(uintptr_t)Z63_VA_DCACHE_INV)(buf, ipu_round_up_64(len));
    }
#endif
    n = ic->api->fs_read(fd, buf, len);
#if defined(__aarch64__)
    if (n > 0) {
        typedef void (*cache_fn_t)(void *, uint32_t);
        ((cache_fn_t)(uintptr_t)Z63_VA_CACHE_FLUSH)(buf, ipu_round_up_64((uint32_t)n));
    }
#endif
    return n;
}

static void ipu_fs_close(void *ctx, int fd)
{
    const ipu_nl_ctx_t *ic = (const ipu_nl_ctx_t *)ctx;
    if (ic && ic->api && ic->api->fs_close)
        (void)ic->api->fs_close(fd);
}

static void *ipu_alloc_tmp(void *ctx, uint32_t bytes)
{
    const ipu_nl_ctx_t *ic = (const ipu_nl_ctx_t *)ctx;
    if (!ic || !ic->api || !ic->api->mem_alloc)
        return 0;
    return ic->api->mem_alloc(bytes, 0u);
}

static void ipu_free_tmp(void *ctx, void *ptr)
{
    const ipu_nl_ctx_t *ic = (const ipu_nl_ctx_t *)ctx;
    if (ic && ic->api && ic->api->mem_free && ptr)
        ic->api->mem_free(ptr);
}

static void init_ipu_ops(const struct nlr_api *api, ipu_nl_ctx_t *ictx, z63_ipu_ops_t *ops)
{
    ictx->api = api;
    ictx->mtx_held = 0;

    ops->pool_base_ptr_va = Z63_VA_IPU_POOL_BASE_PTR;
    ops->desc_ptr_va      = Z63_VA_IPU_DESC_PTR;
    ops->load_cnt_va      = Z63_VA_IPU_LOAD_COUNT;
    ops->pool_lo          = Z63_IPU_POOL_LO;
    ops->pool_hi          = Z63_IPU_POOL_HI;
    ops->pool_bytes       = Z63_IPU_POOL_MAX_BYTES;
    ops->read_u64         = ipu_read_u64;
    ops->read_u32         = ipu_read_u32;
    ops->read_bytes       = ipu_read_bytes;
    ops->write_bytes      = ipu_write_bytes;
    ops->dcache_clean     = ipu_dcache_clean;
    ops->mtx_trylock      = ipu_mtx_trylock;
    ops->mtx_unlock       = ipu_mtx_unlock;
    ops->sleep_ms         = ipu_sleep_ms;
    ops->fs_open          = ipu_fs_open;
    ops->fs_seek_set      = ipu_fs_seek_set;
    ops->fs_read          = ipu_fs_read;
    ops->fs_close         = ipu_fs_close;
    ops->alloc_tmp        = ipu_alloc_tmp;
    ops->free_tmp         = ipu_free_tmp;
    ops->ctx              = ictx;
}

static int ipu_apply_named(const z63_ipu_ops_t *ops, z63_ipu_slot_t slot,
                           const char *primary_path, const char *fallback_path)
{
    int rc = z63_ipu_apply_file(ops, slot, primary_path);
    if (rc == Z63_IPU_ERR_IO && fallback_path)
        rc = z63_ipu_apply_file(ops, slot, fallback_path);
    return rc;
}

static void show_ipu_error(const struct nlr_api *api, const z63_platform_t *plat,
                           int rc, const char *missing_rel)
{
    char msg[64];
    if (rc == Z63_IPU_ERR_IO && missing_rel) {
#if Z63_UI_ZH
        size_t p = str_append(msg, sizeof(msg), 0u, "缺少 ");
#else
        size_t p = str_append(msg, sizeof(msg), 0u, "Missing ");
#endif
        (void)str_append(msg, sizeof(msg), p, missing_rel);
        show_caution(api, plat, msg);
        return;
    }
#if Z63_UI_ZH
    switch (rc) {
    case Z63_IPU_ERR_NOT_READY:
    case Z63_IPU_ERR_BAD_POOL:
        show_caution(api, plat, "IPU池未就绪(请先切回取景)");
        return;
    case Z63_IPU_ERR_BAD_HDR:
        show_caution(api, plat, "模型文件头无效或大小不符");
        return;
    case Z63_IPU_ERR_BAD_CRC:
    case Z63_IPU_ERR_SHORT_READ:
        show_caution(api, plat, "模型校验失败 (CRC或读取短缺)");
        return;
    case Z63_IPU_ERR_CMD_MISMATCH:
        show_caution(api, plat, "模型版本与 C2.01 不匹配");
        return;
    case Z63_IPU_ERR_BUSY:
        show_caution(api, plat, "IPU 忙碌，请稍后重试");
        return;
    default:
        show_caution(api, plat, "AI 模型加载失败");
        return;
    }
#else
    switch (rc) {
    case Z63_IPU_ERR_NOT_READY:
    case Z63_IPU_ERR_BAD_POOL:
        show_caution(api, plat, "IPU pool not ready (Exit to LV)");
        return;
    case Z63_IPU_ERR_BAD_HDR:
        show_caution(api, plat, "Invalid model header or size");
        return;
    case Z63_IPU_ERR_BAD_CRC:
    case Z63_IPU_ERR_SHORT_READ:
        show_caution(api, plat, "Model CRC or read verify failed");
        return;
    case Z63_IPU_ERR_CMD_MISMATCH:
        show_caution(api, plat, "Model mismatch for C2.01");
        return;
    case Z63_IPU_ERR_BUSY:
        show_caution(api, plat, "IPU busy; please retry");
        return;
    default:
        show_caution(api, plat, "AI model load failed");
        return;
    }
#endif
}

static const char *ipu_state_tag(int st, int is_bird)
{
#if Z63_UI_ZH
    if (st < 0)
        return "未知";
    if (st == Z63_IPU_STATE_STOCK)
        return "原厂";
    if (is_bird) {
        if (st == Z63_IPU_STATE_BIRD_V2) return "V2";
        if (st == Z63_IPU_STATE_BIRD_V3) return "V3";
    }
    if (st == Z63_IPU_STATE_OPT)
        return "优化";
    return "自定";
#else
    if (st < 0)
        return "??";
    if (st == Z63_IPU_STATE_STOCK)
        return "Stock";
    if (is_bird) {
        if (st == Z63_IPU_STATE_BIRD_V2) return "V2";
        if (st == Z63_IPU_STATE_BIRD_V3) return "V3";
    }
    if (st == Z63_IPU_STATE_OPT)
        return "Opt";
    return "Custom";
#endif
}

static void format_ipu_row_label(char *dst, size_t cap, const char *base,
                                 int st, int is_bird)
{
    size_t pos = str_append(dst, cap, 0u, base);
    pos = str_append(dst, cap, pos, " [");
    pos = str_append(dst, cap, pos, ipu_state_tag(st, is_bird));
    (void)str_append(dst, cap, pos, "]");
}

static int run_ipu_models_submenu(const struct nlr_api *api, z63_platform_t *plat)
{
    ipu_nl_ctx_t ictx;
    z63_ipu_ops_t ops;
    uint32_t cursor = 1u;

    init_ipu_ops(api, &ictx, &ops);

    for (;;) {
        z63p_status_t st;
        int states[Z63_IPU_SLOT_COUNT];
        int pool_ok = 1;
        uint32_t opt_cnt = 0u;
        char title[64];
        char status_line[64];
        char row_lbl[6][64];
        char list_buf[6][64];
        struct nlr_row ui_r[9];
        const char *list_ptrs[9];
        size_t pos;
        int32_t sel;

        (void)z63p_query_status(&plat->mem, &st);

        for (int s = 0; s < (int)Z63_IPU_SLOT_COUNT; s++) {
            states[s] = z63_ipu_detect_slot(&ops, (z63_ipu_slot_t)s, 0);
            if (states[s] < 0) {
                pool_ok = 0;
            } else if (states[s] != Z63_IPU_STATE_STOCK) {
                opt_cnt++;
            }
        }

        pos = 0u;
#if Z63_UI_ZH
        pos = str_append(title, sizeof(title), pos, "AI 主体识别模型 (");
#else
        pos = str_append(title, sizeof(title), pos, "AI Subject Models (");
#endif
        pos = append_dec32(title, sizeof(title), pos, opt_cnt);
        (void)str_append(title, sizeof(title), pos, "/5)");

        pos = 0u;
        if (pool_ok) {
#if Z63_UI_ZH
            pos = str_append(status_line, sizeof(status_line), pos, "IPU 池: 就绪 (已优化 ");
#else
            pos = str_append(status_line, sizeof(status_line), pos, "IPU Pool: Ready (Opt ");
#endif
            pos = append_dec32(status_line, sizeof(status_line), pos, opt_cnt);
            (void)str_append(status_line, sizeof(status_line), pos, "/5)");
        } else {
#if Z63_UI_ZH
            (void)str_append(status_line, sizeof(status_line), 0u, "IPU 池: 未就绪或池校验失败");
#else
            (void)str_append(status_line, sizeof(status_line), 0u, "IPU Pool: Not Ready / Invalid");
#endif
        }

        ui_r[0].kind = NLR_ROW_TEXT; ui_r[0].flags = 0u;
        ui_r[0].label = status_line; ui_r[0].value = 0;
        list_ptrs[0] = status_line;

        {
            const char *titles[4];
#if Z63_UI_ZH
            const char *lbl_b2  = "鸟类 V2 高召回 (744)";
            const char *lbl_b3  = "鸟类 V3 低误检 (744)";
            const char *lbl_all = "一键加载全部优化模型";
            const char *lbl_rst = "全部恢复原厂模型";
            titles[0] = "人物识别 (700)";
            titles[1] = "动物识别 (740)";
            titles[2] = "车辆识别 (750)";
            titles[3] = "飞机识别 (754)";
#else
            const char *lbl_b2  = "Bird V2 Hi-Recall (744)";
            const char *lbl_b3  = "Bird V3 Lo-FP (744)";
            const char *lbl_all = "Load All Optimized Models";
            const char *lbl_rst = "Restore All to Stock";
            titles[0] = "People (700)";
            titles[1] = "Animal (740)";
            titles[2] = "Vehicle (750)";
            titles[3] = "Airplane (754)";
#endif
            int on_p = (states[Z63_IPU_SLOT_PEOPLE] > Z63_IPU_STATE_STOCK) ? 1 : 0;
            int on_a = (states[Z63_IPU_SLOT_ANIMAL] > Z63_IPU_STATE_STOCK) ? 1 : 0;
            int on_b2 = (states[Z63_IPU_SLOT_BIRD] == Z63_IPU_STATE_BIRD_V2) ? 1 : 0;
            int on_b3 = (states[Z63_IPU_SLOT_BIRD] == Z63_IPU_STATE_BIRD_V3) ? 1 : 0;
            int on_v = (states[Z63_IPU_SLOT_VEHICLE] > Z63_IPU_STATE_STOCK) ? 1 : 0;
            int on_f = (states[Z63_IPU_SLOT_AIRPLANE] > Z63_IPU_STATE_STOCK) ? 1 : 0;

            format_ipu_row_label(row_lbl[0], sizeof(row_lbl[0]), titles[0], states[Z63_IPU_SLOT_PEOPLE], 0);
            ui_r[1].kind = NLR_ROW_SWITCH; ui_r[1].flags = on_p ? NLR_ROW_ON : 0u;
            ui_r[1].label = row_lbl[0];    ui_r[1].value = 0;
            format_prefixed_row(list_buf[0], sizeof(list_buf[0]), (states[Z63_IPU_SLOT_PEOPLE] < 0) ? -1 : on_p, row_lbl[0]);
            list_ptrs[1] = list_buf[0];

            format_ipu_row_label(row_lbl[1], sizeof(row_lbl[1]), titles[1], states[Z63_IPU_SLOT_ANIMAL], 0);
            ui_r[2].kind = NLR_ROW_SWITCH; ui_r[2].flags = on_a ? NLR_ROW_ON : 0u;
            ui_r[2].label = row_lbl[1];    ui_r[2].value = 0;
            format_prefixed_row(list_buf[1], sizeof(list_buf[1]), (states[Z63_IPU_SLOT_ANIMAL] < 0) ? -1 : on_a, row_lbl[1]);
            list_ptrs[2] = list_buf[1];

            str_append(row_lbl[2], sizeof(row_lbl[2]), 0u, lbl_b2);
            ui_r[3].kind = NLR_ROW_SWITCH; ui_r[3].flags = on_b2 ? NLR_ROW_ON : 0u;
            ui_r[3].label = row_lbl[2];    ui_r[3].value = 0;
            format_prefixed_row(list_buf[2], sizeof(list_buf[2]), (states[Z63_IPU_SLOT_BIRD] < 0) ? -1 : on_b2, row_lbl[2]);
            list_ptrs[3] = list_buf[2];

            str_append(row_lbl[3], sizeof(row_lbl[3]), 0u, lbl_b3);
            ui_r[4].kind = NLR_ROW_SWITCH; ui_r[4].flags = on_b3 ? NLR_ROW_ON : 0u;
            ui_r[4].label = row_lbl[3];    ui_r[4].value = 0;
            format_prefixed_row(list_buf[3], sizeof(list_buf[3]), (states[Z63_IPU_SLOT_BIRD] < 0) ? -1 : on_b3, row_lbl[3]);
            list_ptrs[4] = list_buf[3];

            format_ipu_row_label(row_lbl[4], sizeof(row_lbl[4]), titles[2], states[Z63_IPU_SLOT_VEHICLE], 0);
            ui_r[5].kind = NLR_ROW_SWITCH; ui_r[5].flags = on_v ? NLR_ROW_ON : 0u;
            ui_r[5].label = row_lbl[4];    ui_r[5].value = 0;
            format_prefixed_row(list_buf[4], sizeof(list_buf[4]), (states[Z63_IPU_SLOT_VEHICLE] < 0) ? -1 : on_v, row_lbl[4]);
            list_ptrs[5] = list_buf[4];

            format_ipu_row_label(row_lbl[5], sizeof(row_lbl[5]), titles[3], states[Z63_IPU_SLOT_AIRPLANE], 0);
            ui_r[6].kind = NLR_ROW_SWITCH; ui_r[6].flags = on_f ? NLR_ROW_ON : 0u;
            ui_r[6].label = row_lbl[5];    ui_r[6].value = 0;
            format_prefixed_row(list_buf[5], sizeof(list_buf[5]), (states[Z63_IPU_SLOT_AIRPLANE] < 0) ? -1 : on_f, row_lbl[5]);
            list_ptrs[6] = list_buf[5];

            ui_r[7].kind = NLR_ROW_ENTRY; ui_r[7].flags = 0u;
            ui_r[7].label = lbl_all;      ui_r[7].value = 0;
            list_ptrs[7] = lbl_all;

            ui_r[8].kind = NLR_ROW_ENTRY; ui_r[8].flags = 0u;
            ui_r[8].label = lbl_rst;      ui_r[8].value = 0;
            list_ptrs[8] = lbl_rst;
        }

        sel = prompt_menu(api, plat, title, ui_r, list_ptrs, 9u, cursor);
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;
        if (sel < 0)
            return -1;
        cursor = (uint32_t)sel;

        if (sel == 0) {
            continue;
        } else if (sel >= 1 && sel <= 6) {
            z63_ipu_slot_t slot;
            const char *pri = 0;
            const char *fb = 0;
            int turn_off = 0;
            int rc;

            if (sel == 1) {
                slot = Z63_IPU_SLOT_PEOPLE;
                pri = "MODELS/PCNNP700.BIN"; fb = "PCNNP700.BIN";
                turn_off = (states[slot] > Z63_IPU_STATE_STOCK);
            } else if (sel == 2) {
                slot = Z63_IPU_SLOT_ANIMAL;
                pri = "MODELS/PCNNP740.BIN"; fb = "PCNNP740.BIN";
                turn_off = (states[slot] > Z63_IPU_STATE_STOCK);
            } else if (sel == 3) {
                slot = Z63_IPU_SLOT_BIRD;
                pri = "MODELS/PCNNP744_V2.BIN"; fb = "PCNNP744_V2.BIN";
                turn_off = (states[slot] == Z63_IPU_STATE_BIRD_V2);
            } else if (sel == 4) {
                slot = Z63_IPU_SLOT_BIRD;
                pri = "MODELS/PCNNP744_V3.BIN"; fb = "PCNNP744_V3.BIN";
                turn_off = (states[slot] == Z63_IPU_STATE_BIRD_V3);
            } else if (sel == 5) {
                slot = Z63_IPU_SLOT_VEHICLE;
                pri = "MODELS/PCNNP750.BIN"; fb = "PCNNP750.BIN";
                turn_off = (states[slot] > Z63_IPU_STATE_STOCK);
            } else {
                slot = Z63_IPU_SLOT_AIRPLANE;
                pri = "MODELS/PCNNP754.BIN"; fb = "PCNNP754.BIN";
                turn_off = (states[slot] > Z63_IPU_STATE_STOCK);
            }

            rc = turn_off ? z63_ipu_restore_stock(&ops, slot)
                          : ipu_apply_named(&ops, slot, pri, fb);
            z63p_nl_write_stat(api, "Z63STAT.TXT", 27 + sel, rc, &st);
            if (rc < 0)
                show_ipu_error(api, plat, rc, pri);
        } else if (sel == 7) {
            const char *all_pri[Z63_IPU_SLOT_COUNT];
            const char *all_fb[Z63_IPU_SLOT_COUNT];
            uint32_t ok_cnt = 0u, miss_cnt = 0u;
            int first_err = 0;
            char msg[64];
            size_t mp = 0u;

            all_pri[0] = "MODELS/PCNNP700.BIN";    all_fb[0] = "PCNNP700.BIN";
            all_pri[1] = "MODELS/PCNNP740.BIN";    all_fb[1] = "PCNNP740.BIN";
            all_pri[2] = "MODELS/PCNNP744_V3.BIN"; all_fb[2] = "PCNNP744_V3.BIN";
            all_pri[3] = "MODELS/PCNNP750.BIN";    all_fb[3] = "PCNNP750.BIN";
            all_pri[4] = "MODELS/PCNNP754.BIN";    all_fb[4] = "PCNNP754.BIN";

            for (int s = 0; s < (int)Z63_IPU_SLOT_COUNT; s++) {
                int r = ipu_apply_named(&ops, (z63_ipu_slot_t)s, all_pri[s], all_fb[s]);
                if (r == Z63_IPU_ERR_IO && s == (int)Z63_IPU_SLOT_BIRD)
                    r = ipu_apply_named(&ops, Z63_IPU_SLOT_BIRD, "MODELS/PCNNP744_V2.BIN", "PCNNP744_V2.BIN");
                if (r == Z63_IPU_OK) {
                    ok_cnt++;
                } else if (r == Z63_IPU_ERR_IO) {
                    miss_cnt++;
                } else {
                    if (first_err == 0)
                        first_err = r;
                    if (r == Z63_IPU_ERR_NOT_READY || r == Z63_IPU_ERR_BAD_POOL)
                        break;
                }
            }
            z63p_nl_write_stat(api, "Z63STAT.TXT", 27 + sel, (first_err < 0) ? first_err : (int)ok_cnt, &st);
            if (first_err < 0) {
                show_ipu_error(api, plat, first_err, 0);
            } else {
#if Z63_UI_ZH
                mp = str_append(msg, sizeof(msg), mp, "已加载 ");
                mp = append_dec32(msg, sizeof(msg), mp, ok_cnt);
                mp = str_append(msg, sizeof(msg), mp, "/5 (缺失 ");
                mp = append_dec32(msg, sizeof(msg), mp, miss_cnt);
                (void)str_append(msg, sizeof(msg), mp, ")");
#else
                mp = str_append(msg, sizeof(msg), mp, "Loaded ");
                mp = append_dec32(msg, sizeof(msg), mp, ok_cnt);
                mp = str_append(msg, sizeof(msg), mp, "/5 (Miss ");
                mp = append_dec32(msg, sizeof(msg), mp, miss_cnt);
                (void)str_append(msg, sizeof(msg), mp, ")");
#endif
                show_caution(api, plat, msg);
            }
        } else if (sel == 8) {
            int r = z63_ipu_restore_all_stock(&ops);
            z63p_nl_write_stat(api, "Z63STAT.TXT", 27 + sel, r, &st);
            if (r < 0) {
                show_ipu_error(api, plat, r, 0);
            } else {
                char msg[64];
                size_t mp = 0u;
#if Z63_UI_ZH
                mp = str_append(msg, sizeof(msg), mp, "已恢复 ");
                mp = append_dec32(msg, sizeof(msg), mp, (uint32_t)r);
                (void)str_append(msg, sizeof(msg), mp, " 项为原厂模型");
#else
                mp = str_append(msg, sizeof(msg), mp, "Restored ");
                mp = append_dec32(msg, sizeof(msg), mp, (uint32_t)r);
                (void)str_append(msg, sizeof(msg), mp, " to stock");
#endif
                show_caution(api, plat, msg);
            }
        }
    }
}

static void do_disarm_all(const struct nlr_api *api, z63_platform_t *plat,
                          int stat_sel)
{
    z63p_status_t st;
    int r3d_state = z63_r3d_ne_detect_io(&plat->mem);
    int log_state = z63_log3g10_detect_io(&plat->mem);
    int nraw_state = z63_nraw_tier_detect_io(&plat->mem);
    int crop_state = z63_nraw_crop_detect_io(&plat->mem);
    int peak_state = z63_peaking_unlock_detect_io(&plat->mem);
    int qm_state = z63_quality_unlock_detect_io(&plat->mem);
    z63_osd_cfg_t osd_cur;
    int osd_state = z63_osd_overlay_detect_io(&plat->mem, &osd_cur);
    int live_rc = 0;
    int rc;

    if (nraw_state > 0) {
        int r = z63_nraw_tier_apply_io(&plat->mem, Z63_NRAW_TIER_STOCK);
        if (r < 0 && live_rc == 0)
            live_rc = r;
    }
    if (crop_state > 0) {
        int r = z63_nraw_crop_apply_io(&plat->mem, Z63_NRAW_CROP_STOCK);
        if (r < 0 && live_rc == 0)
            live_rc = r;
    }
    if (osd_state == 1) {
        z63_osd_cfg_t off_cfg = {Z63_OSD_FRAME_OFF, 0u, 0u};
        int r = z63_osd_overlay_apply_io(&plat->mem, &off_cfg);
        if (r < 0 && live_rc == 0)
            live_rc = r;
    }
    if (peak_state == 1) {
        int r = z63_peaking_unlock_apply_io(&plat->mem, 0);
        if (r < 0 && live_rc == 0)
            live_rc = r;
    }
    if (qm_state == 1 || qm_state == 2) {
        int r = z63_quality_unlock_apply_io(&plat->mem, 0);
        if (r < 0 && live_rc == 0)
            live_rc = r;
    }
    if (r3d_state == 1) {
        int r = z63_r3d_ne_apply_io(&plat->mem, 0);
        if (r < 0 && live_rc == 0)
            live_rc = r;
    }
    if (log_state == 1) {
        int r = z63_log3g10_apply_io(&plat->mem, 0);
        if (r < 0 && live_rc == 0)
            live_rc = r;
    }
    {
        ipu_nl_ctx_t ictx;
        z63_ipu_ops_t ipu_ops;
        int r;
        init_ipu_ops(api, &ictx, &ipu_ops);
        r = z63_ipu_restore_all_stock(&ipu_ops);
        if (r < 0 && live_rc == 0)
            live_rc = r;
    }
    rc = z63p_request_disarm(&plat->mem);
    {
        z63_gyro_bg_t *bg = z63p_gyro_bg_get();
        uint32_t waited = 0u;
        z63p_gyro_bg_set_enabled(0);
        while (bg && __atomic_load_n(&bg->hooks_installed, __ATOMIC_ACQUIRE) && waited < 1500u) {
            if (api && api->sleep_ms)
                api->sleep_ms(50u);
            waited += 50u;
        }
    }
    save_live_cfg_snapshot(api, &plat->mem);
    (void)z63p_query_status(&plat->mem, &st);
    z63p_nl_write_stat(api, "Z63STAT.TXT", stat_sel, (live_rc < 0) ? live_rc : rc, &st);

    if (rc < 0)
        show_caution(api, plat, z63p_nl_error_text(rc));
    else if (live_rc < 0)
        show_caution(api, plat, "Live patch restore failed");
    else if (rc == 1)
        show_caution(api, plat, "Disarming... Exit menu to View.");
    else
        show_caution(api, plat, "Restored to stock.");
}

static const char *nraw_tier_tag(int tier)
{
    switch (tier) {
    case Z63_NRAW_TIER_STOCK: return "Stock";
    case Z63_NRAW_TIER_40_25: return "40/25";
    case Z63_NRAW_TIER_50_25: return "50/25";
    case Z63_NRAW_TIER_60_30: return "60/30";
    case Z63_NRAW_TIER_70_30: return "70/30";
    case Z63_NRAW_TIER_25_15: return "25/15";
    default:                  return "??";
    }
}

static const char *nraw_tier_label(uint32_t i)
{
#if Z63_UI_ZH
    switch (i) {
    case 0u: return "原厂默认 (High 30 / Norm 15)";
    case 1u: return "40 / 25 扩展 (4.0x / 2.5x)";
    case 2u: return "50 / 25 扩展 (5.0x / 2.5x)";
    case 3u: return "60 / 30 扩展 [实验高码率]";
    case 4u: return "70 / 30 扩展 [实验高码率]";
    case 5u: return "25 / 15 紧凑 (2.5x / 1.5x)";
    default: return "??";
    }
#else
    switch (i) {
    case 0u: return "Stock Default (30 / 15)";
    case 1u: return "N-RAW 40 / 25 Tier (4.0x/2.5x)";
    case 2u: return "N-RAW 50 / 25 Tier (5.0x/2.5x)";
    case 3u: return "N-RAW 60 / 30 Tier [Exp]";
    case 4u: return "N-RAW 70 / 30 Tier [Exp]";
    case 5u: return "N-RAW 25 / 15 Tier (Compact)";
    default: return "??";
    }
#endif
}

static int run_nraw_tier_submenu(const struct nlr_api *api, z63_platform_t *plat)
{
    uint32_t cursor = 1u;
#if Z63_UI_ZH
    const char *l_err = "N-RAW 码率扩展校验失败";
#else
    const char *l_err = "N-RAW tier patch failed";
#endif

    for (;;) {
        char title[64];
        size_t pos = 0u;
        int cur = z63_nraw_tier_detect_io(&plat->mem);
        z63p_status_t st;
        struct nlr_row ui_r[7];
        char list_buf[6][64];
        const char *list_ptrs[7];
        const char *st_text;
        uint32_t i;
        int32_t sel;

        (void)z63p_query_status(&plat->mem, &st);
        st_text = z63p_nl_status_text(&st);

#if Z63_UI_ZH
        pos = str_append(title, sizeof(title), pos, "N-RAW 高码率 (配方B) [");
#else
        pos = str_append(title, sizeof(title), pos, "N-RAW Bitrate (Recipe B) [");
#endif
        pos = str_append(title, sizeof(title), pos, nraw_tier_tag(cur));
        str_append(title, sizeof(title), pos, "]");

        ui_r[0].kind = NLR_ROW_TEXT; ui_r[0].flags = 0u;
        ui_r[0].label = st_text;     ui_r[0].value = 0;
        list_ptrs[0] = st_text;

        for (i = 0u; i < 6u; i++) {
            const char *lbl = nraw_tier_label(i);
            int on = (cur == (int)i) ? 1 : 0;
            ui_r[1u + i].kind  = NLR_ROW_SWITCH;
            ui_r[1u + i].flags = on ? NLR_ROW_ON : 0u;
            ui_r[1u + i].label = lbl;
            ui_r[1u + i].value = 0;
            format_prefixed_row(list_buf[i], sizeof(list_buf[i]), on, lbl);
            list_ptrs[1u + i] = list_buf[i];
        }

        sel = prompt_menu(api, plat, title, ui_r, list_ptrs, 7u, cursor);
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;
        if (sel < 0)
            return -1;
        cursor = (uint32_t)sel;
        if (sel >= 1 && sel <= 6) {
            int rc = z63_nraw_tier_apply_io(&plat->mem, (z63_nraw_tier_mode_t)(sel - 1));
            z63p_nl_write_stat(api, "Z63STAT.TXT", 30 + sel, rc, &st);
            if (rc == 0)
                save_live_cfg_snapshot(api, &plat->mem);
            else
                show_caution(api, plat, l_err);
        }
    }
}

static const char *nraw_crop_tag(int crop)
{
    switch (crop) {
    case Z63_NRAW_CROP_STOCK: return "16:9";
    case Z63_NRAW_CROP_239:   return "2.39:1";
    case Z63_NRAW_CROP_185:   return "1.85:1";
    case Z63_NRAW_CROP_4_3:   return "4:3";
    case Z63_NRAW_CROP_1_1:   return "1:1";
    default:                  return "??";
    }
}

static const char *nraw_crop_label(uint32_t i)
{
#if Z63_UI_ZH
    switch (i) {
    case 0u: return "原厂全宽 16:9";
    case 1u: return "2.39:1 宽银幕数字裁切";
    case 2u: return "1.85:1 电影宽高比";
    case 3u: return "4:3 经典画幅裁切";
    case 4u: return "1:1 方形画幅裁切";
    default: return "??";
    }
#else
    switch (i) {
    case 0u: return "Stock 16:9 Framing";
    case 1u: return "2.39:1 Scope Digital Crop";
    case 2u: return "1.85:1 Cinema Flat Crop";
    case 3u: return "4:3 Classic Digital Crop";
    case 4u: return "1:1 Square Digital Crop";
    default: return "??";
    }
#endif
}

static int run_nraw_crop_submenu(const struct nlr_api *api, z63_platform_t *plat)
{
    uint32_t cursor = 1u;
#if Z63_UI_ZH
    const char *l_err = "N-RAW 裁切补丁校验失败";
#else
    const char *l_err = "N-RAW crop patch failed";
#endif

    for (;;) {
        char title[64];
        size_t pos = 0u;
        int cur = z63_nraw_crop_detect_io(&plat->mem);
        z63p_status_t st;
        struct nlr_row ui_r[6];
        char list_buf[5][64];
        const char *list_ptrs[6];
        const char *st_text;
        uint32_t i;
        int32_t sel;

        (void)z63p_query_status(&plat->mem, &st);
        st_text = z63p_nl_status_text(&st);

#if Z63_UI_ZH
        pos = str_append(title, sizeof(title), pos, "N-RAW 数字裁切 [");
#else
        pos = str_append(title, sizeof(title), pos, "N-RAW Digital Crop [");
#endif
        pos = str_append(title, sizeof(title), pos, nraw_crop_tag(cur));
        str_append(title, sizeof(title), pos, "]");

        ui_r[0].kind = NLR_ROW_TEXT; ui_r[0].flags = 0u;
        ui_r[0].label = st_text;     ui_r[0].value = 0;
        list_ptrs[0] = st_text;

        for (i = 0u; i < 5u; i++) {
            const char *lbl = nraw_crop_label(i);
            int on = (cur == (int)i) ? 1 : 0;
            ui_r[1u + i].kind  = NLR_ROW_SWITCH;
            ui_r[1u + i].flags = on ? NLR_ROW_ON : 0u;
            ui_r[1u + i].label = lbl;
            ui_r[1u + i].value = 0;
            format_prefixed_row(list_buf[i], sizeof(list_buf[i]), on, lbl);
            list_ptrs[1u + i] = list_buf[i];
        }

        sel = prompt_menu(api, plat, title, ui_r, list_ptrs, 6u, cursor);
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;
        if (sel < 0)
            return -1;
        cursor = (uint32_t)sel;
        if (sel >= 1 && sel <= 5) {
            int rc = z63_nraw_crop_apply_io(&plat->mem, (z63_nraw_crop_mode_t)(sel - 1));
            z63p_nl_write_stat(api, "Z63STAT.TXT", 40 + sel, rc, &st);
            if (rc == 0)
                save_live_cfg_snapshot(api, &plat->mem);
            else
                show_caution(api, plat, l_err);
        }
    }
}

static const char *osd_frame_tag(int state, const z63_osd_cfg_t *c)
{
    if (state < 0)
        return "??";
    if (!c)
        return "OFF";
    switch ((z63_osd_frame_t)c->frame_mode) {
    case Z63_OSD_FRAME_239:  return "2.39:1";
    case Z63_OSD_FRAME_185:  return "1.85:1";
    case Z63_OSD_FRAME_4_3:  return "4:3";
    case Z63_OSD_FRAME_1_1:  return "1:1";
    case Z63_OSD_FRAME_9_16: return "9:16";
    default:                 return c->crosshair ? "+" : "OFF";
    }
}

static const char *osd_frame_label(uint32_t i)
{
#if Z63_UI_ZH
    switch (i) {
    case 0u: return "关闭构图框线";
    case 1u: return "2.39:1 变形宽银幕框线";
    case 2u: return "1.85:1 电影宽幅框线";
    case 3u: return "4:3 经典比例框线";
    case 4u: return "1:1 方形比例框线";
    case 5u: return "9:16 竖屏参考框线";
    default: return "??";
    }
#else
    switch (i) {
    case 0u: return "Frame Lines OFF";
    case 1u: return "2.39:1 Scope Frame Lines";
    case 2u: return "1.85:1 Cinema Frame Lines";
    case 3u: return "4:3 Frame Lines";
    case 4u: return "1:1 Square Frame Lines";
    case 5u: return "9:16 Vertical Frame Guide";
    default: return "??";
    }
#endif
}

static int run_osd_frame_submenu(const struct nlr_api *api, z63_platform_t *plat)
{
    uint32_t cursor = 1u;
#if Z63_UI_ZH
    const char *l_cross = "中心十字准星叠加";
    const char *l_err   = "OSD 叠加补丁校验失败";
#else
    const char *l_cross = "Center Crosshair Overlay";
    const char *l_err   = "OSD overlay patch failed";
#endif

    for (;;) {
        char title[64];
        size_t pos = 0u;
        z63_osd_cfg_t osd = {0u, 0u, 0u};
        int state = z63_osd_overlay_detect_io(&plat->mem, &osd);
        z63p_status_t st;
        struct nlr_row ui_r[8];
        char list_buf[7][64];
        const char *list_ptrs[8];
        const char *st_text;
        uint32_t i;
        int32_t sel;

        (void)z63p_query_status(&plat->mem, &st);
        st_text = z63p_nl_status_text(&st);

#if Z63_UI_ZH
        pos = str_append(title, sizeof(title), pos, "实时构图框线 [");
#else
        pos = str_append(title, sizeof(title), pos, "LiveView Frame Lines [");
#endif
        pos = str_append(title, sizeof(title), pos, osd_frame_tag(state, &osd));
        str_append(title, sizeof(title), pos, "]");

        ui_r[0].kind = NLR_ROW_TEXT; ui_r[0].flags = 0u;
        ui_r[0].label = st_text;     ui_r[0].value = 0;
        list_ptrs[0] = st_text;

        for (i = 0u; i < 6u; i++) {
            const char *lbl = osd_frame_label(i);
            int on = (state >= 0 && osd.frame_mode == (uint8_t)i) ? 1 : 0;
            ui_r[1u + i].kind  = NLR_ROW_SWITCH;
            ui_r[1u + i].flags = on ? NLR_ROW_ON : 0u;
            ui_r[1u + i].label = lbl;
            ui_r[1u + i].value = 0;
            format_prefixed_row(list_buf[i], sizeof(list_buf[i]), on, lbl);
            list_ptrs[1u + i] = list_buf[i];
        }

        ui_r[7].kind  = NLR_ROW_SWITCH;
        ui_r[7].flags = (state >= 0 && osd.crosshair) ? NLR_ROW_ON : 0u;
        ui_r[7].label = l_cross;
        ui_r[7].value = 0;
        format_prefixed_row(list_buf[6], sizeof(list_buf[6]), (state >= 0 && osd.crosshair) ? 1 : 0, l_cross);
        list_ptrs[7] = list_buf[6];

        sel = prompt_menu(api, plat, title, ui_r, list_ptrs, 8u, cursor);
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;
        if (sel < 0)
            return -1;
        cursor = (uint32_t)sel;
        if (sel >= 1 && sel <= 7 && state >= 0) {
            int rc;
            if (sel <= 6)
                osd.frame_mode = (uint8_t)(sel - 1);
            else
                osd.crosshair = osd.crosshair ? 0u : 1u;
            rc = z63_osd_overlay_apply_io(&plat->mem, &osd);
            z63p_nl_write_stat(api, "Z63STAT.TXT", 50 + sel, rc, &st);
            if (rc == 0)
                save_live_cfg_snapshot(api, &plat->mem);
            else
                show_caution(api, plat, l_err);
        } else if (sel >= 1 && state < 0) {
            show_caution(api, plat, l_err);
        }
    }
}

static uint32_t native_get_setting(void *ctx, uint32_t key)
{
    (void)ctx;
#if defined(__aarch64__)
    typedef uint32_t (*get_fn_t)(uint32_t);
    return ((get_fn_t)(uintptr_t)Z63_VA_GET_SETTING)(key);
#else
    (void)key;
    return 0u;
#endif
}

static void native_set_setting(void *ctx, uint32_t key, uint32_t val)
{
    (void)ctx;
#if defined(__aarch64__)
    typedef void (*set_fn_t)(uint32_t, uint32_t);
    ((set_fn_t)(uintptr_t)Z63_VA_SET_SETTING)(key, val);
#else
    (void)key;
    (void)val;
#endif
}

static const char *wb_name(uint32_t wb)
{
#if Z63_UI_ZH
    switch (wb) {
    case 0u: return "Auto";
    case 1u: return "自然自动";
    case 2u: return "日光";
    case 3u: return "阴天";
    case 4u: return "阴影";
    case 5u: return "白炽灯";
    case 6u: return "荧光灯";
    case 7u: return "闪光灯";
    case 8u: return "色温K";
    case 9u: return "手动预设";
    default: return "?";
    }
#else
    switch (wb) {
    case 0u: return "Auto";
    case 1u: return "NatAuto";
    case 2u: return "Sun";
    case 3u: return "Cloudy";
    case 4u: return "Shade";
    case 5u: return "Incand";
    case 6u: return "Fluor";
    case 7u: return "Flash";
    case 8u: return "Kelvin";
    case 9u: return "Preset";
    default: return "?";
    }
#endif
}

static const char *preset_label(uint32_t idx)
{
#if Z63_UI_ZH
    switch (idx) {
    case 0u: return "轮换 Picture Control (0..3)";
    case 1u: return "轮换白平衡 WB 模式 (0..9)";
    case 2u: return "应用预设: 日光人像 (PC1/WB2)";
    case 3u: return "应用预设: 阴天柔和 (PC0/WB3)";
    case 4u: return "应用预设: 室内暖调 (PC2/WB5)";
    case 5u: return "应用预设: 手动色温 (PC3/WB8)";
    default: return "??";
    }
#else
    switch (idx) {
    case 0u: return "Cycle Picture Control (0..3)";
    case 1u: return "Cycle WB Mode (0..9)";
    case 2u: return "Preset: Portrait Day (PC1/WB2)";
    case 3u: return "Preset: Cloudy Soft (PC0/WB3)";
    case 4u: return "Preset: Tungsten Ind (PC2/WB5)";
    case 5u: return "Preset: Manual Kelvin (PC3/WB8)";
    default: return "??";
    }
#endif
}

static size_t append_u32(char *dst, size_t cap, size_t pos, uint32_t v)
{
    char tmp[12];
    uint32_t i = 0u;
    do {
        tmp[i++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v && i < (uint32_t)sizeof(tmp));
    while (i > 0u && pos + 1u < cap)
        dst[pos++] = tmp[--i];
    dst[pos] = '\0';
    return pos;
}

static int run_presets_submenu(const struct nlr_api *api, z63_platform_t *plat)
{
    uint32_t cursor = 1u;
    z63_setting_io_t sio;
    sio.get_setting = native_get_setting;
    sio.set_setting = native_set_setting;
    sio.ctx = 0;
#if Z63_UI_ZH
    const char *t_pre   = "拍摄预设快捷切换 (PC/WB)";
    const char *l_badfw = "C2.01 设置原语校验失败";
    const char *l_err   = "写入/回读预设失败";
#else
    const char *t_pre   = "Shooting Presets (PC / WB)";
    const char *l_badfw = "C2.01 setting thunk mismatch";
    const char *l_err   = "Preset apply/verify failed";
#endif

    if (z63_setting_verify_c201_io(&plat->mem) != 0) {
        show_caution(api, plat, l_badfw);
        return 0;
    }

    for (;;) {
        z63p_status_t st;
        z63_shoot_state_t ss = {0u, 0u, 0u};
        char hdr[64];
        size_t pos = 0u;
        struct nlr_row ui_r[7];
        const char *list_ptrs[7];
        uint32_t i;
        int32_t sel;

        (void)z63p_query_status(&plat->mem, &st);
        (void)z63_shoot_read_state(&sio, &ss);

        pos = str_append(hdr, sizeof(hdr), pos, "PC:");
        pos = append_u32(hdr, sizeof(hdr), pos, ss.picture_control);
        pos = str_append(hdr, sizeof(hdr), pos, " WB:");
        pos = str_append(hdr, sizeof(hdr), pos, wb_name(ss.wb_mode));
        pos = str_append(hdr, sizeof(hdr), pos, " Sub:");
        (void)append_u32(hdr, sizeof(hdr), pos, ss.wb_sub);

        ui_r[0].kind = NLR_ROW_TEXT; ui_r[0].flags = 0u;
        ui_r[0].label = hdr;         ui_r[0].value = 0;
        list_ptrs[0] = hdr;

        for (i = 0u; i < 6u; i++) {
            const char *lbl = preset_label(i);
            ui_r[1u + i].kind  = NLR_ROW_ENTRY;
            ui_r[1u + i].flags = 0u;
            ui_r[1u + i].label = lbl;
            ui_r[1u + i].value = 0;
            list_ptrs[1u + i] = lbl;
        }

        sel = prompt_menu(api, plat, t_pre, ui_r, list_ptrs, 7u, cursor);
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;
        if (sel < 0)
            return -1;
        cursor = (uint32_t)sel;
        if (sel >= 1 && sel <= 6) {
            int rc;
            if (sel == 1)
                rc = z63_shoot_set_pc(&sio, (ss.picture_control + 1u) & 3u);
            else if (sel == 2)
                rc = z63_shoot_set_wb_mode(&sio, (ss.wb_mode + 1u) % 10u);
            else
                rc = z63_shoot_apply_preset(&sio, (z63_shoot_preset_id_t)(sel - 3));
            z63p_nl_write_stat(api, "Z63STAT.TXT", 60 + sel, rc, &st);
            if (rc < 0)
                show_caution(api, plat, l_err);
        }
    }
}

enum {
    Z63_SUB_VIDEO = 0,
    Z63_SUB_COLOR = 1
};

static int run_cfg_group_submenu(const struct nlr_api *api, z63_platform_t *plat,
                                 z63p_cfg_t *cfg, const char *title,
                                 const z63p_menu_item_t *items, uint32_t item_count,
                                 int domain_kind, int stat_base)
{
    uint32_t cursor = 1u;
#if Z63_UI_ZH
    const char *l_r3d    = "R3D NE 直出 (.R3D) [即时]";
    const char *l_log3g  = "独立 H.265 Log3G10 [即时]";
    const char *l_fc     = "IRE 伪色监看 [即时]";
    const char *l_peak   = "峰值菜单解锁 [即时]";
    const char *l_apply  = "应用已选功能(装载激活)";
    const char *l_err_p  = "即时补丁前序校验失败";
#else
    const char *l_r3d    = "R3D NE Direct (.R3D) [Live]";
    const char *l_log3g  = "H.265 Log3G10 Curve [Live]";
    const char *l_fc     = "IRE False Color [Live]";
    const char *l_peak   = "Focus Peaking Unlock [Live]";
    const char *l_apply  = "Apply & Arm Selected";
    const char *l_err_p  = "Live patch pre-check failed";
#endif

    for (;;) {
        z63p_status_t st;
        struct nlr_row ui_r[10];
        char list_buf[9][64];
        const char *list_ptrs[10];
        const char *st_text;
        uint32_t idx = 1u;
        uint32_t row_r3d = 0u, row_nraw = 0u, row_crop = 0u;
        uint32_t row_log3g = 0u, row_frame = 0u, row_fc = 0u, row_peak = 0u, row_apply;
        int r3d_on = 0, log3g_on = 0, nraw_cur = 0, crop_cur = 0, peak_on = 0, osd_state = 0;
        z63_osd_cfg_t osd_cfg = {0u, 0u, 0u};
        uint32_t i;
        int32_t sel;

        (void)z63p_query_status(&plat->mem, &st);
        st_text = z63p_nl_status_text(&st);

        ui_r[0].kind = NLR_ROW_TEXT; ui_r[0].flags = 0u;
        ui_r[0].label = st_text;     ui_r[0].value = 0;
        list_ptrs[0] = st_text;

        for (i = 0u; i < item_count; i++) {
            int on = ((cfg->feature_mask & items[i].mask) == items[i].mask) ? 1 : 0;
            ui_r[idx].kind  = NLR_ROW_SWITCH;
            ui_r[idx].flags = on ? NLR_ROW_ON : 0u;
            ui_r[idx].label = items[i].label;
            ui_r[idx].value = 0;
            format_prefixed_row(list_buf[idx - 1u], sizeof(list_buf[0]), on, items[i].label);
            list_ptrs[idx] = list_buf[idx - 1u];
            idx++;
        }

        if (domain_kind == Z63_SUB_VIDEO) {
            size_t pos = 0u;
            r3d_on = z63_r3d_ne_detect_io(&plat->mem);
            nraw_cur = z63_nraw_tier_detect_io(&plat->mem);
            crop_cur = z63_nraw_crop_detect_io(&plat->mem);

            row_r3d = idx;
            ui_r[idx].kind  = NLR_ROW_SWITCH;
            ui_r[idx].flags = (r3d_on == 1) ? NLR_ROW_ON : 0u;
            ui_r[idx].label = l_r3d;
            ui_r[idx].value = 0;
            format_prefixed_row(list_buf[idx - 1u], sizeof(list_buf[0]), r3d_on, l_r3d);
            list_ptrs[idx] = list_buf[idx - 1u];
            idx++;

            row_nraw = idx;
#if Z63_UI_ZH
            pos = str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, "N-RAW 高码率扩展 [");
#else
            pos = str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, "N-RAW High Bitrate [");
#endif
            pos = str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, nraw_tier_tag(nraw_cur));
            str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, "] >");
            ui_r[idx].kind  = NLR_ROW_ENTRY;
            ui_r[idx].flags = 0u;
            ui_r[idx].label = list_buf[idx - 1u];
            ui_r[idx].value = 0;
            list_ptrs[idx] = list_buf[idx - 1u];
            idx++;

            row_crop = idx;
            pos = 0u;
#if Z63_UI_ZH
            pos = str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, "N-RAW 数字裁切 [");
#else
            pos = str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, "N-RAW Digital Crop [");
#endif
            pos = str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, nraw_crop_tag(crop_cur));
            str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, "] >");
            ui_r[idx].kind  = NLR_ROW_ENTRY;
            ui_r[idx].flags = 0u;
            ui_r[idx].label = list_buf[idx - 1u];
            ui_r[idx].value = 0;
            list_ptrs[idx] = list_buf[idx - 1u];
            idx++;
        } else if (domain_kind == Z63_SUB_COLOR) {
            size_t pos = 0u;
            log3g_on = z63_log3g10_detect_io(&plat->mem);
            osd_state = z63_osd_overlay_detect_io(&plat->mem, &osd_cfg);
            peak_on = z63_peaking_unlock_detect_io(&plat->mem);

            row_log3g = idx;
            ui_r[idx].kind  = NLR_ROW_SWITCH;
            ui_r[idx].flags = (log3g_on == 1) ? NLR_ROW_ON : 0u;
            ui_r[idx].label = l_log3g;
            ui_r[idx].value = 0;
            format_prefixed_row(list_buf[idx - 1u], sizeof(list_buf[0]), log3g_on, l_log3g);
            list_ptrs[idx] = list_buf[idx - 1u];
            idx++;

            row_frame = idx;
#if Z63_UI_ZH
            pos = str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, "实时构图框线 [");
#else
            pos = str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, "Frame Lines [");
#endif
            pos = str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, osd_frame_tag(osd_state, &osd_cfg));
            str_append(list_buf[idx - 1u], sizeof(list_buf[0]), pos, "] >");
            ui_r[idx].kind  = NLR_ROW_ENTRY;
            ui_r[idx].flags = 0u;
            ui_r[idx].label = list_buf[idx - 1u];
            ui_r[idx].value = 0;
            list_ptrs[idx] = list_buf[idx - 1u];
            idx++;

            row_fc = idx;
            {
                int fc_on = (osd_state < 0) ? -1 : (osd_cfg.false_color ? 1 : 0);
                ui_r[idx].kind  = NLR_ROW_SWITCH;
                ui_r[idx].flags = (fc_on == 1) ? NLR_ROW_ON : 0u;
                ui_r[idx].label = l_fc;
                ui_r[idx].value = 0;
                format_prefixed_row(list_buf[idx - 1u], sizeof(list_buf[0]), fc_on, l_fc);
                list_ptrs[idx] = list_buf[idx - 1u];
                idx++;
            }

            row_peak = idx;
            ui_r[idx].kind  = NLR_ROW_SWITCH;
            ui_r[idx].flags = (peak_on == 1) ? NLR_ROW_ON : 0u;
            ui_r[idx].label = l_peak;
            ui_r[idx].value = 0;
            format_prefixed_row(list_buf[idx - 1u], sizeof(list_buf[0]), peak_on, l_peak);
            list_ptrs[idx] = list_buf[idx - 1u];
            idx++;
        }

        row_apply = idx;
        ui_r[idx].kind = NLR_ROW_ENTRY; ui_r[idx].flags = 0u;
        ui_r[idx].label = l_apply;      ui_r[idx].value = 0;
        list_ptrs[idx] = l_apply;
        idx++;

        sel = prompt_menu(api, plat, title, ui_r, list_ptrs, idx, cursor);
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;
        if (sel < 0)
            return -1;

        cursor = (uint32_t)sel;
        if (sel == 0) {
            continue;
        } else if ((uint32_t)sel >= 1u && (uint32_t)sel <= item_count) {
            toggle_cfg_mask(api, &plat->mem, cfg, items[(uint32_t)sel - 1u].mask,
                            stat_base + sel);
        } else if (row_r3d && (uint32_t)sel == row_r3d) {
            int rc = z63_r3d_ne_apply_io(&plat->mem, (r3d_on == 1) ? 0 : 1);
            z63p_nl_write_stat(api, "Z63STAT.TXT", stat_base + sel, rc, &st);
            if (rc == 0)
                save_live_cfg_snapshot(api, &plat->mem);
            else
                show_caution(api, plat, l_err_p);
        } else if (row_nraw && (uint32_t)sel == row_nraw) {
            if (run_nraw_tier_submenu(api, plat) < 0)
                return -1;
        } else if (row_crop && (uint32_t)sel == row_crop) {
            if (run_nraw_crop_submenu(api, plat) < 0)
                return -1;
        } else if (row_log3g && (uint32_t)sel == row_log3g) {
            int rc = z63_log3g10_apply_io(&plat->mem, (log3g_on == 1) ? 0 : 1);
            z63p_nl_write_stat(api, "Z63STAT.TXT", stat_base + sel, rc, &st);
            if (rc == 0)
                save_live_cfg_snapshot(api, &plat->mem);
            else
                show_caution(api, plat, l_err_p);
        } else if (row_frame && (uint32_t)sel == row_frame) {
            if (run_osd_frame_submenu(api, plat) < 0)
                return -1;
        } else if (row_fc && (uint32_t)sel == row_fc) {
            int rc = -1;
            if (osd_state >= 0) {
                osd_cfg.false_color = osd_cfg.false_color ? 0u : 1u;
                rc = z63_osd_overlay_apply_io(&plat->mem, &osd_cfg);
            }
            z63p_nl_write_stat(api, "Z63STAT.TXT", stat_base + sel, rc, &st);
            if (rc == 0)
                save_live_cfg_snapshot(api, &plat->mem);
            else
                show_caution(api, plat, l_err_p);
        } else if (row_peak && (uint32_t)sel == row_peak) {
            int rc = z63_peaking_unlock_apply_io(&plat->mem, (peak_on == 1) ? 0 : 1);
            z63p_nl_write_stat(api, "Z63STAT.TXT", stat_base + sel, rc, &st);
            if (rc == 0)
                save_live_cfg_snapshot(api, &plat->mem);
            else
                show_caution(api, plat, l_err_p);
        } else if ((uint32_t)sel == row_apply) {
            do_apply_z63patch(api, plat, cfg, stat_base + sel);
        }
    }
}

static const char *diag_cfg_tag(const z63p_diag_t *d)
{
    if (!d)
        return "??";
    if (d->cfg_low_byte > 1u)
        return "BADLO";
    if (d->cfg_kind == Z63P_CFG_FOREIGN)
        return "FOREIGN";
    if (d->save_fatal != 0u)
        return "FATAL";
    if (d->cfg_kind == Z63P_CFG_V3)
        return "V3";
    if (d->cfg_kind == Z63P_CFG_V2)
        return "V2";
    if (d->cfg_kind == Z63P_CFG_LEGACY)
        return "LEGACY";
    return "EMPTY";
}

static size_t append_hex64(char *dst, size_t cap, size_t pos, uint64_t v)
{
    pos = append_hex32(dst, cap, pos, (uint32_t)(v >> 32));
    return append_hex32(dst, cap, pos, (uint32_t)(v & 0xFFFFFFFFULL));
}

static int write_diag_file(const struct nlr_api *api, const z63_platform_t *plat,
                           const z63p_cfg_t *cfg)
{
    z63p_diag_t d;
    uint32_t w_eef0 = 0u, w_eef4 = 0u, w_eef8 = 0u, w_eefc = 0u;
    char buf[512];
    size_t pos = 0u;
    int fd;

    if (!api || !plat || !api->fs_open || !api->fs_write || !api->fs_close)
        return -1;

    (void)z63p_read_diag(&plat->mem, &d);
    if (plat->mem.read32) {
        w_eef0 = plat->mem.read32(plat->mem.ctx, 0x0A03F0EEF0ULL);
        w_eef4 = plat->mem.read32(plat->mem.ctx, 0x0A03F0EEF4ULL);
        w_eef8 = plat->mem.read32(plat->mem.ctx, 0x0A03F0EEF8ULL);
        w_eefc = plat->mem.read32(plat->mem.ctx, 0x0A03F0EEFCULL);
    }

    pos = str_append(buf, sizeof(buf), pos, "rt=");
    pos = append_dec32(buf, sizeof(buf), pos, (uint32_t)d.st.runtime_state);
    pos = str_append(buf, sizeof(buf), pos, " hk=");
    pos = append_dec32(buf, sizeof(buf), pos, (uint32_t)d.st.hook_state);
    pos = str_append(buf, sizeof(buf), pos, " anc=");
    pos = append_dec32(buf, sizeof(buf), pos, (uint32_t)d.st.anchor_state);
    pos = str_append(buf, sizeof(buf), pos, "(r=");
    pos = append_dec32(buf, sizeof(buf), pos, (uint32_t)d.st.anchor_reason);
    pos = str_append(buf, sizeof(buf), pos, ") pg=");
    pos = append_dec32(buf, sizeof(buf), pos, (uint32_t)d.st.gate_phase);
    pos = str_append(buf, sizeof(buf), pos, " pok=");
    pos = append_dec32(buf, sizeof(buf), pos, (uint32_t)d.page_ok);
    pos = str_append(buf, sizeof(buf), pos, "\n");

    pos = str_append(buf, sizeof(buf), pos, "p=");
    pos = append_hex64(buf, sizeof(buf), pos, d.st.page_addr);
    pos = str_append(buf, sizeof(buf), pos, " bid=");
    pos = append_hex64(buf, sizeof(buf), pos, d.st.build_id);
    pos = str_append(buf, sizeof(buf), pos, "\n");

    pos = str_append(buf, sizeof(buf), pos, "req=");
    pos = append_hex16(buf, sizeof(buf), pos, (uint16_t)d.st.requested_mask);
    pos = str_append(buf, sizeof(buf), pos, " act=");
    pos = append_hex16(buf, sizeof(buf), pos, (uint16_t)d.st.active_mask);
    pos = str_append(buf, sizeof(buf), pos, " drp=");
    pos = append_hex16(buf, sizeof(buf), pos, (uint16_t)d.st.dropped_mask);
    pos = str_append(buf, sizeof(buf), pos, " brk=");
    pos = append_hex16(buf, sizeof(buf), pos, (uint16_t)d.st.broken_mask);
    pos = str_append(buf, sizeof(buf), pos, " flt=");
    pos = append_hex32(buf, sizeof(buf), pos, d.st.fault_bits);
    pos = str_append(buf, sizeof(buf), pos, "\n");

    pos = str_append(buf, sizeof(buf), pos, "cfg=");
    pos = append_hex32(buf, sizeof(buf), pos, d.cfg_word);
    pos = str_append(buf, sizeof(buf), pos, "(");
    pos = str_append(buf, sizeof(buf), pos, diag_cfg_tag(&d));
    pos = str_append(buf, sizeof(buf), pos, ") lo=");
    pos = append_dec32(buf, sizeof(buf), pos, (uint32_t)d.cfg_low_byte);
    pos = str_append(buf, sizeof(buf), pos, " f=");
    pos = append_hex32(buf, sizeof(buf), pos, w_eef0);
    pos = str_append(buf, sizeof(buf), pos, "/");
    pos = append_hex32(buf, sizeof(buf), pos, w_eef4);
    pos = str_append(buf, sizeof(buf), pos, "/");
    pos = append_hex32(buf, sizeof(buf), pos, w_eef8);
    pos = str_append(buf, sizeof(buf), pos, "/");
    pos = append_hex32(buf, sizeof(buf), pos, w_eefc);
    pos = str_append(buf, sizeof(buf), pos, "\n");

    pos = str_append(buf, sizeof(buf), pos, "sav: inf=");
    pos = append_dec32(buf, sizeof(buf), pos, d.save_inflight);
    pos = str_append(buf, sizeof(buf), pos, " seq=");
    pos = append_dec32(buf, sizeof(buf), pos, d.save_seq);
    pos = str_append(buf, sizeof(buf), pos, " res=");
    pos = append_dec32(buf, sizeof(buf), pos, d.save_res);
    pos = str_append(buf, sizeof(buf), pos, " err=");
    pos = append_dec32(buf, sizeof(buf), pos, d.save_err);
    pos = str_append(buf, sizeof(buf), pos, " fat=");
    pos = append_dec32(buf, sizeof(buf), pos, d.save_fatal);
    pos = str_append(buf, sizeof(buf), pos, " sk=");
    pos = append_dec32(buf, sizeof(buf), pos, (uint32_t)d.save_skip);
    pos = str_append(buf, sizeof(buf), pos, " bs=");
    pos = append_dec32(buf, sizeof(buf), pos, (uint32_t)d.save_busy);
    pos = str_append(buf, sizeof(buf), pos, "\n");

    pos = str_append(buf, sizeof(buf), pos, "g11: lat=");
    pos = append_hex32(buf, sizeof(buf), pos, d.g11_latch);
    pos = str_append(buf, sizeof(buf), pos, " lst=");
    pos = append_dec32(buf, sizeof(buf), pos, d.g11_last);
    pos = str_append(buf, sizeof(buf), pos, " flt=");
    pos = append_hex32(buf, sizeof(buf), pos, d.g11_fault);
    pos = str_append(buf, sizeof(buf), pos, " mk=");
    pos = append_dec32(buf, sizeof(buf), pos, d.g11_marks);
    pos = str_append(buf, sizeof(buf), pos, " fl=");
    pos = append_dec32(buf, sizeof(buf), pos, d.g11_fills);
    pos = str_append(buf, sizeof(buf), pos, " en=");
    pos = append_dec32(buf, sizeof(buf), pos, d.g11_ends);
    pos = str_append(buf, sizeof(buf), pos, " pv=");
    pos = append_dec32(buf, sizeof(buf), pos, d.g11_pvs);
    pos = str_append(buf, sizeof(buf), pos, "\n");

    pos = str_append(buf, sizeof(buf), pos, "cam: q=");
    pos = append_dec32(buf, sizeof(buf), pos, d.img_qual);
    pos = str_append(buf, sizeof(buf), pos, " rl=");
    pos = append_dec32(buf, sizeof(buf), pos, d.rel_mode);
    pos = str_append(buf, sizeof(buf), pos, " cfg_m=");
    pos = append_hex16(buf, sizeof(buf), pos, cfg ? (uint16_t)cfg->feature_mask : 0u);
    pos = str_append(buf, sizeof(buf), pos, " cfg_a=");
    pos = append_dec32(buf, sizeof(buf), pos, cfg ? (uint32_t)cfg->autoload : 0u);
    pos = str_append(buf, sizeof(buf), pos, "\n");

    fd = api->fs_open("Z63DIAG.TXT", NLR_OPEN_WRITE);
    if (fd < 0)
        return fd;
    {
        uint32_t done = 0u;
        while (done < (uint32_t)pos) {
            int w = api->fs_write(fd, buf + done, (uint32_t)pos - done);
            if (w <= 0) {
                api->fs_close(fd);
                return -1;
            }
            done += (uint32_t)w;
        }
    }
    api->fs_close(fd);
    return 0;
}

static int run_diag_submenu(const struct nlr_api *api, z63_platform_t *plat,
                            const z63p_cfg_t *cfg)
{
    uint32_t cursor = 5u;
#if Z63_UI_ZH
    const char *title   = "状态诊断与修复 (CFG/G11)";
    const char *l_fix   = "修复异常配置字 (清 CFG error)";
    const char *l_reset = "重置全部补丁设置 (清高3字节)";
    const char *l_dump  = "导出诊断报告 (Z63DIAG.TXT)";
#else
    const char *title   = "Status Diag & Fix (CFG/G11)";
    const char *l_fix   = "Fix CFG Error Padding";
    const char *l_reset = "Reset All Patch CFG";
    const char *l_dump  = "Export Report (Z63DIAG.TXT)";
#endif

    for (;;) {
        z63p_diag_t d;
        struct nlr_row ui_r[8];
        char row_buf[4][64];
        const char *list_ptrs[8];
        const char *st_text;
        size_t pos;
        int32_t sel;

        (void)z63p_read_diag(&plat->mem, &d);
        st_text = z63p_nl_status_text(&d.st);

        pos = 0u;
        pos = str_append(row_buf[0], sizeof(row_buf[0]), pos, "CFG:");
        pos = append_hex32(row_buf[0], sizeof(row_buf[0]), pos, d.cfg_word);
        pos = str_append(row_buf[0], sizeof(row_buf[0]), pos, " (");
        pos = str_append(row_buf[0], sizeof(row_buf[0]), pos, diag_cfg_tag(&d));
        str_append(row_buf[0], sizeof(row_buf[0]), pos, ")");

        pos = 0u;
        pos = str_append(row_buf[1], sizeof(row_buf[1]), pos, "SAV:q=");
        pos = append_dec32(row_buf[1], sizeof(row_buf[1]), pos, d.save_seq);
        pos = str_append(row_buf[1], sizeof(row_buf[1]), pos, " r=");
        pos = append_dec32(row_buf[1], sizeof(row_buf[1]), pos, d.save_res);
        pos = str_append(row_buf[1], sizeof(row_buf[1]), pos, " e=");
        pos = append_dec32(row_buf[1], sizeof(row_buf[1]), pos, d.save_err);
        pos = str_append(row_buf[1], sizeof(row_buf[1]), pos, " f=");
        pos = append_dec32(row_buf[1], sizeof(row_buf[1]), pos, d.save_fatal);
        pos = str_append(row_buf[1], sizeof(row_buf[1]), pos, " sk=");
        pos = append_dec32(row_buf[1], sizeof(row_buf[1]), pos, (uint32_t)d.save_skip);
        pos = str_append(row_buf[1], sizeof(row_buf[1]), pos, " bs=");
        (void)append_dec32(row_buf[1], sizeof(row_buf[1]), pos, (uint32_t)d.save_busy);

        pos = 0u;
        pos = str_append(row_buf[2], sizeof(row_buf[2]), pos, "GAT:p=");
        pos = append_dec32(row_buf[2], sizeof(row_buf[2]), pos, (uint32_t)d.st.gate_phase);
        pos = str_append(row_buf[2], sizeof(row_buf[2]), pos, " a=");
        pos = append_hex16(row_buf[2], sizeof(row_buf[2]), pos, (uint16_t)d.st.active_mask);
        pos = str_append(row_buf[2], sizeof(row_buf[2]), pos, " d=");
        pos = append_hex16(row_buf[2], sizeof(row_buf[2]), pos, (uint16_t)d.st.dropped_mask);
        pos = str_append(row_buf[2], sizeof(row_buf[2]), pos, " b=");
        (void)append_hex16(row_buf[2], sizeof(row_buf[2]), pos, (uint16_t)d.st.broken_mask);

        pos = 0u;
        pos = str_append(row_buf[3], sizeof(row_buf[3]), pos, "G11:m=");
        pos = append_dec32(row_buf[3], sizeof(row_buf[3]), pos, d.g11_marks);
        pos = str_append(row_buf[3], sizeof(row_buf[3]), pos, " f=");
        pos = append_dec32(row_buf[3], sizeof(row_buf[3]), pos, d.g11_fills);
        pos = str_append(row_buf[3], sizeof(row_buf[3]), pos, " e=");
        pos = append_dec32(row_buf[3], sizeof(row_buf[3]), pos, d.g11_ends);
        pos = str_append(row_buf[3], sizeof(row_buf[3]), pos, " fl=");
        pos = append_dec32(row_buf[3], sizeof(row_buf[3]), pos, d.g11_fault);
        pos = str_append(row_buf[3], sizeof(row_buf[3]), pos, " q=");
        pos = append_dec32(row_buf[3], sizeof(row_buf[3]), pos, d.img_qual);
        pos = str_append(row_buf[3], sizeof(row_buf[3]), pos, " rl=");
        (void)append_dec32(row_buf[3], sizeof(row_buf[3]), pos, d.rel_mode);

        ui_r[0].kind = NLR_ROW_TEXT; ui_r[0].flags = 0u;
        ui_r[0].label = st_text;     ui_r[0].value = 0;
        list_ptrs[0] = st_text;

        for (uint32_t i = 0u; i < 4u; i++) {
            ui_r[1u + i].kind  = NLR_ROW_TEXT;
            ui_r[1u + i].flags = 0u;
            ui_r[1u + i].label = row_buf[i];
            ui_r[1u + i].value = 0;
            list_ptrs[1u + i]  = row_buf[i];
        }

        ui_r[5].kind = NLR_ROW_ENTRY; ui_r[5].flags = 0u;
        ui_r[5].label = l_fix;        ui_r[5].value = 0;
        list_ptrs[5] = l_fix;

        ui_r[6].kind = NLR_ROW_ENTRY; ui_r[6].flags = 0u;
        ui_r[6].label = l_reset;      ui_r[6].value = 0;
        list_ptrs[6] = l_reset;

        ui_r[7].kind = NLR_ROW_ENTRY; ui_r[7].flags = 0u;
        ui_r[7].label = l_dump;       ui_r[7].value = 0;
        list_ptrs[7] = l_dump;

        sel = prompt_menu(api, plat, title, ui_r, list_ptrs, 8u, cursor);
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;
        if (sel < 0)
            return -1;
        cursor = (uint32_t)sel;
        if (sel < 5) {
            continue;
        } else if (sel == 5 || sel == 6) {
            int force = (sel == 6) ? 1 : 0;
            uint32_t before = 0u, after = 0u;
            int rc = z63p_sanitize_settings_word(&plat->mem, force, &before, &after);
            char msg[64];
            size_t mp = 0u;
            (void)write_diag_file(api, plat, cfg);
            if (rc == 1) {
                mp = str_append(msg, sizeof(msg), mp, force ? "Reset: " : "Fixed: ");
                mp = append_hex32(msg, sizeof(msg), mp, before);
                mp = str_append(msg, sizeof(msg), mp, " -> ");
                (void)append_hex32(msg, sizeof(msg), mp, after);
            } else if (rc == 0) {
                mp = str_append(msg, sizeof(msg), mp, "CFG OK: ");
                (void)append_hex32(msg, sizeof(msg), mp, after);
            } else if (rc == Z63P_ERR_CFG_LOWBYTE) {
                str_append(msg, sizeof(msg), 0u, "Err: 0F0B low byte > 1");
            } else {
                str_append(msg, sizeof(msg), 0u, force ? "Reset CFG failed" : "Fix CFG failed");
            }
            show_caution(api, plat, msg);
        } else if (sel == 7) {
            int wrc = write_diag_file(api, plat, cfg);
            show_caution(api, plat, wrc == 0 ? "Saved Z63DIAG.TXT" : "Save Z63DIAG.TXT failed");
        }
    }
}

static const char *quality_name(uint32_t q)
{
    switch (q) {
    case Z63_QUALITY_RAW_JPEG: return "RAW+JPEG";
    case Z63_QUALITY_RAW:      return "RAW";
    case Z63_QUALITY_JPEG:     return "JPEG";
    default:                   return "?";
    }
}

static int run_precap_submenu(const struct nlr_api *api, z63_platform_t *plat,
                              z63p_cfg_t *cfg)
{
    uint32_t cursor = 1u;
    z63_setting_io_t sio;
    sio.get_setting = native_get_setting;
    sio.set_setting = native_set_setting;
    sio.ctx = 0;
#if Z63_UI_ZH
    const char *title   = "连拍与 RAW 预拍摄";
    const char *l_g11   = "RAW 预拍摄落盘 (G11) [推荐]";
    const char *l_qpre  = "拍摄质量: ";
    const char *l_qsuf  = " (OK切换)";
    const char *l_qbad  = "C2.01 设置原语校验失败";
    const char *l_qerr  = "写入拍摄质量失败";
    const char *l_qunl  = "解锁 i菜单/全档画质 [即时]";
    const char *l_qunl_err = "画质菜单补丁前序校验失败";
    const char *l_apply = "应用已选功能(装载激活)";
#else
    const char *title   = "Burst & RAW PreCap";
    const char *l_g11   = "RAW PreCap NEF (G11) [Rec]";
    const char *l_qpre  = "Image Quality: ";
    const char *l_qsuf  = " (OK=cycle)";
    const char *l_qbad  = "C2.01 setting thunk mismatch";
    const char *l_qerr  = "Image quality write failed";
    const char *l_qunl  = "Unlock Quality & i-Menu [Live]";
    const char *l_qunl_err = "Quality menu patch pre-check failed";
    const char *l_apply = "Apply & Arm Selected";
#endif

    for (;;) {
        z63p_status_t st;
        struct nlr_row ui_r[5];
        char list_buf[3][64];
        const char *list_ptrs[5];
        const char *st_text;
        int g11_on = ((cfg->feature_mask & Z63P_GRP_PRECAPTURE) == Z63P_GRP_PRECAPTURE) ? 1 : 0;
        int qm_state = z63_quality_unlock_detect_io(&plat->mem);
        int qm_on = (qm_state == 1) ? 1 : 0;
        uint32_t qual = 0xFFu;
        size_t qpos = 0u;
        int32_t sel;

        (void)z63p_query_status(&plat->mem, &st);
        (void)z63_shoot_read_quality(&sio, &qual);
        st_text = z63p_nl_status_text(&st);

        ui_r[0].kind = NLR_ROW_TEXT;   ui_r[0].flags = 0u;
        ui_r[0].label = st_text;       ui_r[0].value = 0;
        list_ptrs[0] = st_text;

        ui_r[1].kind = NLR_ROW_SWITCH;
        ui_r[1].flags = g11_on ? NLR_ROW_ON : 0u;
        ui_r[1].label = l_g11;         ui_r[1].value = 0;
        format_prefixed_row(list_buf[0], sizeof(list_buf[0]), g11_on, l_g11);
        list_ptrs[1] = list_buf[0];

        qpos = str_append(list_buf[1], sizeof(list_buf[1]), qpos, l_qpre);
        qpos = str_append(list_buf[1], sizeof(list_buf[1]), qpos, quality_name(qual));
        (void)str_append(list_buf[1], sizeof(list_buf[1]), qpos, l_qsuf);
        ui_r[2].kind = NLR_ROW_ENTRY;  ui_r[2].flags = 0u;
        ui_r[2].label = list_buf[1];   ui_r[2].value = 0;
        list_ptrs[2] = list_buf[1];

        ui_r[3].kind = NLR_ROW_SWITCH;
        ui_r[3].flags = qm_on ? NLR_ROW_ON : 0u;
        ui_r[3].label = l_qunl;        ui_r[3].value = 0;
        format_prefixed_row(list_buf[2], sizeof(list_buf[2]), qm_on, l_qunl);
        list_ptrs[3] = list_buf[2];

        ui_r[4].kind = NLR_ROW_ENTRY;  ui_r[4].flags = 0u;
        ui_r[4].label = l_apply;       ui_r[4].value = 0;
        list_ptrs[4] = l_apply;

        sel = prompt_menu(api, plat, title, ui_r, list_ptrs, 5u, cursor);
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;
        if (sel < 0)
            return -1;

        cursor = (uint32_t)sel;
        if (sel == 0) {
            continue;
        } else if (sel == 1) {
            toggle_cfg_mask(api, &plat->mem, cfg, Z63P_GRP_PRECAPTURE, 21);
        } else if (sel == 2) {
            if (z63_setting_verify_c201_io(&plat->mem) != 0) {
                show_caution(api, plat, l_qbad);
            } else {
                int qrc = z63_shoot_set_quality(&sio, z63_shoot_next_quality(qual));
                z63p_nl_write_stat(api, "Z63STAT.TXT", 20 + sel, qrc, &st);
                if (qrc < 0)
                    show_caution(api, plat, l_qerr);
            }
        } else if (sel == 3) {
            int qurc = (qm_state < 0) ? qm_state : z63_quality_unlock_apply_io(&plat->mem, qm_on ? 0 : 1);
            z63p_nl_write_stat(api, "Z63STAT.TXT", 20 + sel, qurc, &st);
            if (qurc == 0) {
                save_live_cfg_snapshot(api, &plat->mem);
            } else {
                char msg[96];
                size_t p = str_append(msg, sizeof(msg), 0u, l_qunl_err);
                p = str_append(msg, sizeof(msg), p, " (");
                if (qurc < 0) {
                    p = str_append(msg, sizeof(msg), p, "-");
                    p = append_dec32(msg, sizeof(msg), p, (uint32_t)(-qurc));
                } else {
                    p = append_dec32(msg, sizeof(msg), p, (uint32_t)qurc);
                }
                (void)str_append(msg, sizeof(msg), p, ")");
                show_caution(api, plat, msg);
            }
        } else if (sel == 4) {
            do_apply_z63patch(api, plat, cfg, 26);
        }
    }
}

int32_t nlr_app_main(const struct nlr_api *api)
{
    z63_platform_t plat;
    z63p_cfg_t cfg;
    z63p_menu_item_t video_items[4];
    z63p_menu_item_t color_items[3];
    uint32_t cursor = 1u;

    if (api == 0 || api->abi < 5u)
        return 1;

    init_platform(api, &plat);

    if ((plat.caps & (Z63_CAP_UI_ROWS | Z63_CAP_UI_LIST)) == 0u)
        return run_gyro_capture(api, &plat);

#if Z63_UI_ZH
    auto_enable_zh_font(api);
#endif

    (void)z63p_nl_cfg_read(api, &cfg);

#if Z63_UI_ZH
    video_items[0].label = "ProRes 档位 (G4)";
    video_items[1].label = "H.265 码率档位 (G5)";
    video_items[2].label = "N-RAW 画质档位 (G6)";
    video_items[3].label = "OpenGate 3:2 (G10)";

    color_items[0].label = "变形宽屏+Log监看 (G7-9)";
    color_items[1].label = "N-Log 高感降噪 (G12)";
    color_items[2].label = "黑电平闪烁修复 (G13)";
#else
    video_items[0].label = "ProRes 422 Tiers (G4)";
    video_items[1].label = "H.265 Bitrate Tiers (G5)";
    video_items[2].label = "N-RAW Quality Tiers (G6)";
    video_items[3].label = "Open Gate 3:2 (G10)";

    color_items[0].label = "Desqueeze+Log+VA (G7-9)";
    color_items[1].label = "N-Log High ISO NR (G12)";
    color_items[2].label = "Black Level Flicker (G13)";
#endif

    video_items[0].mask = Z63P_GRP_PRORES;
    video_items[1].mask = Z63P_GRP_H265;
    video_items[2].mask = Z63P_GRP_NRAW;
    video_items[3].mask = Z63P_GRP_OPENGATE;

    color_items[0].mask = Z63P_GRP_DESQUEEZE | Z63P_GRP_LOG | Z63P_GRP_VIEWASSIST;
    color_items[1].mask = Z63P_GRP_NLOGNR;
    color_items[2].mask = Z63P_GRP_BLACKLEVEL;

    for (;;) {
        const char *title = "Z63-Ultra " Z63_FW_TAG;
        z63p_status_t st;
        struct nlr_row ui_r[11];
        char auto_buf[64];
        const char *list_ptrs[11];
        const char *st_text;
        int32_t sel;
#if Z63_UI_ZH
        const char *t_video  = "视频录制与编码";
        const char *t_color  = "Log、监看与画质修复";
        const char *l_video  = "视频录制与编码 >";
        const char *l_color  = "Log、监看与画质修复 >";
        const char *l_precap = "连拍与 RAW 预拍摄 >";
        const char *l_preset = "拍摄预设快捷切换 >";
        const char *l_ipu    = "AI 主体识别模型 >";
        const char *l_gcsv   = "陀螺仪+减震导出 (GCSV) >";
        const char *l_auto   = "开机自动激活已选 (Auto)";
        const char *l_apply  = "应用已选功能(装载激活)";
        const char *l_disarm = "安全关闭并恢复原厂";
        const char *l_diag   = "状态诊断与修复 (CFG/G11) >";
#else
        const char *t_video  = "Video Codec & Bitrate";
        const char *t_color  = "Log, View Assist & NR";
        const char *l_video  = "Video Codec & Bitrate >";
        const char *l_color  = "Log, View Assist & NR >";
        const char *l_precap = "Burst & RAW PreCap >";
        const char *l_preset = "Shooting Presets >";
        const char *l_ipu    = "AI Subject Models >";
        const char *l_gcsv   = "Gyro + IBIS Export (GCSV) >";
        const char *l_auto   = "Auto-Arm on Boot (Auto)";
        const char *l_apply  = "Apply & Arm Selected";
        const char *l_disarm = "Safe Disarm & Restore All";
        const char *l_diag   = "Status Diag & Fix (CFG/G11) >";
#endif

        (void)z63p_query_status(&plat.mem, &st);
        st_text = z63p_nl_status_text(&st);

        ui_r[0].kind = NLR_ROW_TEXT;   ui_r[0].flags = 0u;
        ui_r[0].label = st_text;       ui_r[0].value = 0;
        list_ptrs[0] = st_text;

        ui_r[1].kind = NLR_ROW_ENTRY;  ui_r[1].flags = 0u;
        ui_r[1].label = l_video;       ui_r[1].value = 0;
        list_ptrs[1] = l_video;

        ui_r[2].kind = NLR_ROW_ENTRY;  ui_r[2].flags = 0u;
        ui_r[2].label = l_color;       ui_r[2].value = 0;
        list_ptrs[2] = l_color;

        ui_r[3].kind = NLR_ROW_ENTRY;  ui_r[3].flags = 0u;
        ui_r[3].label = l_precap;      ui_r[3].value = 0;
        list_ptrs[3] = l_precap;

        ui_r[4].kind = NLR_ROW_ENTRY;  ui_r[4].flags = 0u;
        ui_r[4].label = l_preset;      ui_r[4].value = 0;
        list_ptrs[4] = l_preset;

        ui_r[5].kind = NLR_ROW_ENTRY;  ui_r[5].flags = 0u;
        ui_r[5].label = l_ipu;         ui_r[5].value = 0;
        list_ptrs[5] = l_ipu;

        ui_r[6].kind = NLR_ROW_ENTRY;  ui_r[6].flags = 0u;
        ui_r[6].label = l_gcsv;        ui_r[6].value = 0;
        list_ptrs[6] = l_gcsv;

        ui_r[7].kind = NLR_ROW_SWITCH;
        ui_r[7].flags = cfg.autoload ? NLR_ROW_ON : 0u;
        ui_r[7].label = l_auto;        ui_r[7].value = 0;
        format_prefixed_row(auto_buf, sizeof(auto_buf), cfg.autoload ? 1 : 0, l_auto);
        list_ptrs[7] = auto_buf;

        ui_r[8].kind = NLR_ROW_ENTRY;  ui_r[8].flags = 0u;
        ui_r[8].label = l_apply;       ui_r[8].value = 0;
        list_ptrs[8] = l_apply;

        ui_r[9].kind = NLR_ROW_ENTRY;  ui_r[9].flags = 0u;
        ui_r[9].label = l_disarm;      ui_r[9].value = 0;
        list_ptrs[9] = l_disarm;

        ui_r[10].kind = NLR_ROW_ENTRY; ui_r[10].flags = 0u;
        ui_r[10].label = l_diag;       ui_r[10].value = 0;
        list_ptrs[10] = l_diag;

        sel = prompt_menu(api, &plat, title, ui_r, list_ptrs, 11u, cursor);
        if (sel == -NLR_API_ENOSYS)
            return run_gyro_capture(api, &plat);
        if (sel < 0)
            return 3;
        if (sel == (int32_t)NLR_LIST_BACK)
            return 0;

        cursor = (uint32_t)sel;
        if (sel == 0) {
            continue;
        } else if (sel == 1) {
            if (run_cfg_group_submenu(api, &plat, &cfg, t_video, video_items, 4u,
                                      Z63_SUB_VIDEO, 10) < 0)
                return 3;
        } else if (sel == 2) {
            if (run_cfg_group_submenu(api, &plat, &cfg, t_color, color_items, 3u,
                                      Z63_SUB_COLOR, 15) < 0)
                return 3;
        } else if (sel == 3) {
            if (run_precap_submenu(api, &plat, &cfg) < 0)
                return 3;
        } else if (sel == 4) {
            if (run_presets_submenu(api, &plat) < 0)
                return 3;
        } else if (sel == 5) {
            if (run_ipu_models_submenu(api, &plat) < 0)
                return 3;
        } else if (sel == 6) {
            if (run_gyro_submenu(api, &plat) < 0)
                return 3;
        } else if (sel == 7) {
            int rc;
            cfg.autoload = cfg.autoload ? 0u : 1u;
            rc = z63p_nl_cfg_write(api, &cfg);
            if (cfg.autoload)
                save_live_cfg_snapshot(api, &plat.mem);
            z63p_nl_write_stat(api, "Z63STAT.TXT", sel, rc, &st);
        } else if (sel == 8) {
            do_apply_z63patch(api, &plat, &cfg, sel);
        } else if (sel == 9) {
            do_disarm_all(api, &plat, sel);
        } else if (sel == 10) {
            if (run_diag_submenu(api, &plat, &cfg) < 0)
                return 3;
        }
    }
}
