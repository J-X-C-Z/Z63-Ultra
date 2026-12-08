#include "nlr.h"
#include "z63_fw_addrs.h"
#include "gcsv.h"

static z63_gyro_ring_t g_ring;

typedef void (*evr_msg10_fn)(void *oscom, uint32_t mode, uint8_t *evr_obj);

NLR_HOOK_CONTINUE(orig_evr_msg10, Z63_VA_EVR_MSG10,
                  0xf81c0ffeU, 0xa9015ff8U, 0xa90257f6U, 0xa9034ff4U)

static const uint32_t k_evr_msg10_expect[4] = {
    0xf81c0ffeU, 0xa9015ff8U, 0xa90257f6U, 0xa9034ff4U
};

static inline uint64_t read_cntvct(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(v));
    return v;
}

static inline uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t rd_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint64_t rd_u64(const uint8_t *p)
{
    return (uint64_t)rd_u32(p) | ((uint64_t)rd_u32(p + 4) << 32);
}

static void evr_msg10_hook(void *oscom, uint32_t mode, uint8_t *evr_obj)
{
    z63_evr_sample_t s;
    int i;

    ((evr_msg10_fn)orig_evr_msg10)(oscom, mode, evr_obj);
    if (!evr_obj)
        return;

    s.ts_ticks = read_cntvct();
    s.evr_mode = rd_u16(evr_obj + 0x11D0);
    s.msg7_flags[0] = evr_obj[0x11D8];
    s.msg7_flags[1] = evr_obj[0x11D9];
    s.param32 = rd_u32(evr_obj + 0x1200);
    s.param64 = rd_u64(evr_obj + 0x1208);
    for (i = 0; i < 6; i++) {
        s.v[i] = (int16_t)rd_u16(evr_obj + 0x1210 + (size_t)i * 2u);
    }
    z63_gyro_ring_push(&g_ring, &s);
}

static void flush_ring(const struct nlr_api *api, int fd_gcsv, int fd_ibis)
{
    char line[192];
    z63_evr_sample_t s;
    while (z63_gyro_ring_pop(&g_ring, &s) > 0) {
        int n1 = z63_gcsv_format_sample(line, sizeof(line), &s);
        if (fd_gcsv >= 0 && n1 > 0)
            api->fs_write(fd_gcsv, line, (uint32_t)n1);
        int n2 = z63_ibis_format_sample(line, sizeof(line), &s);
        if (fd_ibis >= 0 && n2 > 0)
            api->fs_write(fd_ibis, line, (uint32_t)n2);
    }
}

int32_t nlr_app_main(const struct nlr_api *api)
{
    char hdr[256];
    int fd_gcsv = -1, fd_ibis = -1;
    int32_t timer_id = -1;
    int rc;

    if (api == 0 || api->abi < 7u)
        return 1;

    z63_gyro_ring_init(&g_ring);

    fd_gcsv = api->fs_open("Z63ULTRA.GCSV", NLR_OPEN_WRITE);
    if (fd_gcsv >= 0) {
        int nh = z63_gcsv_format_header(hdr, sizeof(hdr));
        if (nh > 0) api->fs_write(fd_gcsv, hdr, (uint32_t)nh);
    }

    fd_ibis = api->fs_open("Z63IBIS.CSV", NLR_OPEN_WRITE);
    if (fd_ibis >= 0) {
        int ni = z63_ibis_format_header(hdr, sizeof(hdr));
        if (ni > 0) api->fs_write(fd_ibis, hdr, (uint32_t)ni);
    }

    rc = api->code_hook((void *)(uintptr_t)Z63_VA_EVR_MSG10, k_evr_msg10_expect, (void *)evr_msg10_hook);
    if (rc < 0) {
        if (api->log) api->log("z63ultra: hook fail %d", rc);
        if (fd_gcsv >= 0) api->fs_close(fd_gcsv);
        if (fd_ibis >= 0) api->fs_close(fd_ibis);
        return 2;
    }

    api->ui_draw_text(0, 0, "Z63-Ultra Gyro+IBIS (" Z63_FW_TAG ") REC - MENU/OK stop");
    api->ui_present();

    timer_id = api->timer_start(200u, 1u);
    for (;;) {
        struct nlr_event ev;
        if (api->queue_wait(&ev, 250u) == 0) {
            if (ev.type == NLR_EV_CONTROL && ev.value == 1 &&
                (ev.code == NLR_CTL_MENU || ev.code == NLR_CTL_OK)) {
                break;
            }
        }
        flush_ring(api, fd_gcsv, fd_ibis);
    }

    if (timer_id >= 0)
        api->timer_stop(timer_id);
    api->code_unhook((void *)(uintptr_t)Z63_VA_EVR_MSG10);
    flush_ring(api, fd_gcsv, fd_ibis);

    if (fd_gcsv >= 0) api->fs_close(fd_gcsv);
    if (fd_ibis >= 0) api->fs_close(fd_ibis);
    return 0;
}
