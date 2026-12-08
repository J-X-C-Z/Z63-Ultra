/*
 * Z63PAUTO.NLB — resident resource extension (ABI 5..9) for Z6III C2.01.
 *
 * Strictly zero writable static data and zero heap allocations
 * (NLoader grants one 2 MiB region per extension without .data/.bss).
 * Non-fatal conditions return 0 so NLoader's startup marker is never held.
 */
#include "nlr_z63p_bridge.h"
#include "nlr_gyro_bg.h"

#define AUTO_LOG_PATH "APPS/Z63PAUTO.LOG"

typedef struct log_buf {
    char s[128];
    uint32_t n;
} log_buf_t;

static void lb_init(log_buf_t *b)
{
    b->n = 0u;
    b->s[0] = '\0';
}

static void lb_put(log_buf_t *b, const char *txt)
{
    while (txt && *txt && b->n + 1u < (uint32_t)sizeof(b->s))
        b->s[b->n++] = *txt++;
    b->s[b->n] = '\0';
}

static void lb_put_int(log_buf_t *b, int32_t v)
{
    char tmp[16];
    uint32_t i = 0u, u;
    if (v < 0) {
        lb_put(b, "-");
        u = (uint32_t)(-v);
    } else {
        u = (uint32_t)v;
    }
    do {
        tmp[i++] = (char)('0' + (u % 10u));
        u /= 10u;
    } while (u && i < (uint32_t)sizeof(tmp));
    while (i > 0u && b->n + 1u < (uint32_t)sizeof(b->s))
        b->s[b->n++] = tmp[--i];
    b->s[b->n] = '\0';
}

static void lb_put_hex32(log_buf_t *b, uint32_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    int shift;
    lb_put(b, "0x");
    for (shift = 28; shift >= 0; shift -= 4) {
        if (b->n + 1u < (uint32_t)sizeof(b->s))
            b->s[b->n++] = hex[(v >> shift) & 0xFu];
    }
    b->s[b->n] = '\0';
}

static int32_t auto_finish(const struct nlr_api *api, const log_buf_t *b)
{
    if (api->log)
        api->log("%s", b->s);
    if (api->fs_open && api->fs_write && api->fs_close) {
        int fd = api->fs_open(AUTO_LOG_PATH, NLR_OPEN_WRITE);
        if (fd >= 0) {
            uint32_t done = 0u;
            while (done < b->n) {
                int w = api->fs_write(fd, b->s + done, b->n - done);
                if (w <= 0)
                    break;
                done += (uint32_t)w;
            }
            api->fs_write(fd, "\n", 1u);
            api->fs_close(fd);
        }
    }
    return 0;
}

int32_t nlr_extension_init(const struct nlr_api *api)
{
    log_buf_t lb;
    z63p_cfg_t cfg;
    z63p_live_cfg_t live;
    z63p_io_t io;
    uint64_t bid = 0ULL;
    uint32_t live_app = 0u, live_err = 0u;
    int font_rc = 0, cfg_rc, live_rc, rc;

    lb_init(&lb);
    lb_put(&lb, "z63pauto: ");

    if (!api || api->abi < 5u || !api->code_patch || !api->fs_open || !api->fs_read || !api->fs_close)
        return 0;

    z63p_nl_init_io(api, &io);

    /*
     * Allocate resident gyro state & start worker BEFORE font_enable so it takes
     * from a clean heap prior to ZH_CN.HIF's 32 KiB DMA alloc/free on Z6III's
     * LIFO free list, then flip enable once cfgs are read.
     */
    {
        int32_t gbg_detail = 0;
        int grc = z63p_gyro_bg_init_and_start(api, &io, 0, &gbg_detail);

        (void)z63p_nl_font_enable(api, &font_rc);
        lb_put(&lb, "font=");
        lb_put_int(&lb, font_rc);

        cfg_rc = z63p_nl_cfg_read(api, &cfg);
        live_rc = z63p_nl_live_cfg_read(api, &live);

        {
            int enable_gyro = (!(cfg_rc == 0 && !cfg.autoload) &&
                               live_rc == 0 && live.gyro_auto) ? 1 : 0;
            if (grc == 0)
                z63p_gyro_bg_set_enabled(enable_gyro);
            lb_put(&lb, " gbg=");
            lb_put_int(&lb, grc == 0 ? enable_gyro : grc);
            if (grc != 0 && gbg_detail != 0) {
                lb_put(&lb, "(");
                lb_put_int(&lb, gbg_detail);
                lb_put(&lb, ")");
            }
        }
    }

    if (cfg_rc == 0 && !cfg.autoload) {
        lb_put(&lb, " off");
        return auto_finish(api, &lb);
    }

    if (live_rc == 0 && z63p_live_cfg_has_any(&live)) {
        (void)z63p_nl_live_apply(&io, &live, &live_app, &live_err);
        lb_put(&lb, " live=");
        lb_put_hex32(&lb, live_app);
        if (live_err) {
            lb_put(&lb, "/e=");
            lb_put_hex32(&lb, live_err);
        }
    }

    if (cfg_rc != 0) {
        lb_put(&lb, " no cfg");
        return auto_finish(api, &lb);
    }
    if ((cfg.feature_mask & Z63P_GRP_ALL_FEATURES) == 0u) {
        lb_put(&lb, " empty mask");
        return auto_finish(api, &lb);
    }

    rc = z63p_nl_load_from_card(api, &io, &bid);
    if (rc != 0 && rc != Z63P_ERR_BUSY_LIVE) {
        lb_put(&lb, " load err=");
        lb_put_int(&lb, rc);
        return auto_finish(api, &lb);
    }

    (void)z63p_sanitize_settings_word(&io, 0, 0, 0);

    rc = z63p_request_arm(cfg.feature_mask, z63p_nl_read_cntpct(),
                          (uint32_t)cfg.flags | Z63P_CTRL_FLAG_NO_CFX_OUT, &io);
    if (rc == Z63P_ERR_BUSY_LIVE) {
        lb_put(&lb, " already_live");
        return auto_finish(api, &lb);
    }
    if (rc != 0) {
        lb_put(&lb, " arm err=");
        lb_put_int(&lb, rc);
        return auto_finish(api, &lb);
    }

    lb_put(&lb, " armed mask=");
    lb_put_hex32(&lb, cfg.feature_mask);
    return auto_finish(api, &lb);
}
