#include "nlr.h"
#include "zh_font_loader.h"

/* Nikon Z6III C2.01 hardware addresses (verified against NLoader 2.01.toml
 * and the C2.01 firmware disassembly). */
#define Z63_C201_DCACHE_INV_PRE     0x40D32254ULL
#define Z63_C201_DCACHE_INV_POST    0x40D322DCULL
#define Z63_C201_DCACHE_CLEAN       0x40D322DCULL

/* The camera's own GUI/HIF heap (a separate 10 MiB pool, not NLoader's
 * program pool 0x0A04EE71E0): gui_malloc(size) -> ptr, gui_free(ptr).
 * Keeping the font here leaves NLoader's pool untouched, so Z63-Ultra can
 * still get its own region afterwards. */
#define Z63_C201_GUI_MALLOC_ADDR    0x40200BCCULL
#define Z63_C201_GUI_FREE_ADDR      0x40200C1CULL

typedef void *(*z63_c201_gui_malloc_fn)(uint32_t size);
typedef void (*z63_c201_gui_free_fn)(void *ptr);

struct nlb_font_ctx {
    const struct nlr_api *api;
};

/* Persistent font block: survives this program's exit (the firmware font
 * cache keeps pointing into it). */
static void *nlb_alloc_persist(void *ctx, uint32_t bytes)
{
    (void)ctx;
    if (!bytes) {
        return NULL;
    }
    z63_c201_gui_malloc_fn fw_alloc =
        (z63_c201_gui_malloc_fn)(uintptr_t)Z63_C201_GUI_MALLOC_ADDR;
    return fw_alloc(bytes);
}

static void nlb_free_persist(void *ctx, void *ptr)
{
    (void)ctx;
    if (!ptr) {
        return;
    }
    z63_c201_gui_free_fn fw_free =
        (z63_c201_gui_free_fn)(uintptr_t)Z63_C201_GUI_FREE_ADDR;
    fw_free(ptr);
}

/* Short-lived DMA bounce buffer from the loader's own API; freed again
 * before the font tables are published. */
static void *nlb_alloc_dma_tmp(void *ctx, uint32_t bytes)
{
    struct nlb_font_ctx *fc = (struct nlb_font_ctx *)ctx;
    return fc->api->mem_alloc(bytes, 0u);
}

static void nlb_free_dma_tmp(void *ctx, void *ptr)
{
    struct nlb_font_ctx *fc = (struct nlb_font_ctx *)ctx;
    fc->api->mem_free(ptr);
}


static int nlb_fs_open(void *ctx, const char *path)
{
    struct nlb_font_ctx *fc = (struct nlb_font_ctx *)ctx;
    return fc->api->fs_open(path, NLR_OPEN_READ);
}

static int64_t nlb_fs_seek_end(void *ctx, int fd)
{
    struct nlb_font_ctx *fc = (struct nlb_font_ctx *)ctx;
    return (int64_t)fc->api->fs_seek(fd, 0, NLR_SEEK_END);
}

static int nlb_fs_seek_set(void *ctx, int fd, uint32_t off)
{
    struct nlb_font_ctx *fc = (struct nlb_font_ctx *)ctx;
    return fc->api->fs_seek(fd, (int64_t)off, NLR_SEEK_SET);
}

static int nlb_fs_read(void *ctx, int fd, void *buf, uint32_t len)
{
    struct nlb_font_ctx *fc = (struct nlb_font_ctx *)ctx;
    return fc->api->fs_read(fd, buf, len);
}

static void nlb_fs_close(void *ctx, int fd)
{
    struct nlb_font_ctx *fc = (struct nlb_font_ctx *)ctx;
    (void)fc->api->fs_close(fd);
}

static void nlb_mem_barrier(void)
{
    __asm__ volatile("dmb ishst" ::: "memory");
}

static void fmt_status_line(char *dst, const struct z63_font_status_info *st)
{
    /* Strictly <= 40 bytes (well inside NLR_LIST_TEXT_MAX = 50). */
    const char *prefix = st->active ? "Status: ZH_CN ON (Cache "
                                    : "Status: Stock (Cache ";
    uint32_t pos = 0u;
    while (prefix[pos] != '\0') {
        dst[pos] = prefix[pos];
        pos++;
    }
    uint32_t c = st->cache_count > 99u ? 99u : st->cache_count;
    if (c >= 10u) {
        dst[pos++] = (char)('0' + (c / 10u));
    }
    dst[pos++] = (char)('0' + (c % 10u));
    const char *suffix = "/24)";
    for (uint32_t i = 0u; suffix[i] != '\0'; i++) {
        dst[pos++] = suffix[i];
    }
    dst[pos] = '\0';
}

static void show_msg(const struct nlr_api *api, const char *msg)
{
    if (api->abi >= 6u && api->ui_caution) {
        int32_t rc = api->ui_caution(msg, NLR_CAUTION_OK);
        if (rc != -NLR_API_ENOSYS) {
            return;
        }
    }
    if (api->ui_list) {
        const char *rows[5];
        rows[0] = msg;
        rows[1] = "";
        rows[2] = "OK";
        rows[3] = "";
        rows[4] = "";
        (void)api->ui_list("ZH Font Loader", rows, 5u, 2u);
    }
}

static void show_cn_test(const struct nlr_api *api)
{
    if (api->abi >= 6u && api->ui_caution) {
        int32_t rc = api->ui_caution("陀螺仪抖档厂银\n帧噪锐眸炫功能菜单",
                                     NLR_CAUTION_OK);
        if (rc != -NLR_API_ENOSYS) {
            return;
        }
    }
    if (api->ui_list) {
        const char *test_rows[5];
        test_rows[0] = "\xe9\x99\x80\xe8\x9e\xba\xe4\xbb\xaa \xe6\x8a\x96\xe5\x8a\xa8 \xe6\xa1\xa3\xe4\xbd\x8d \xe5\x8e\x82\xe9\x93\xb6";
        test_rows[1] = "\xe5\xb8\xa7\xe7\x8e\x87 \xe9\x99\x8d\xe5\x99\xaa \xe9\x94\x90\xe5\xba\xa6 \xe7\x9c\xb8\xe7\x82\xab";
        test_rows[2] = "\xe5\x8a\x9f\xe8\x83\xbd \xe8\x8f\x9c\xe5\x8d\x95 \xe8\xae\xbe\xe7\xbd\xae \xe7\xa1\xae\xe8\xae\xa4";
        test_rows[3] = "";
        test_rows[4] = "OK / Back";
        (void)api->ui_list("CN Font Test", test_rows, 5u, 4u);
    }
}

static const char *status_message(int rc)
{
    switch (rc) {
    case Z63_FONT_OK:
        return "ZH_CN.HIF enabled cleanly.";
    case Z63_FONT_OK_ALREADY_ACTIVE:
        return "ZH_CN.HIF is already active.";
    case Z63_FONT_OK_REUSED_CACHE:
        return "ZH_CN.HIF re-enabled (cached).";
    case Z63_FONT_ERR_CACHE_FULL:
        return "Font cache full (>=23/24), reboot.";
    case Z63_FONT_ERR_OPEN:
        return "Cannot open FONTS/ZH_CN.HIF on card.";
    case Z63_FONT_ERR_SIZE:
        return "FONTS/ZH_CN.HIF size invalid (>4MB).";
    case Z63_FONT_ERR_ALLOC:
        return "Persistent heap allocation failed.";
    case Z63_FONT_ERR_READ:
        return "Failed reading FONTS/ZH_CN.HIF.";
    case Z63_FONT_ERR_FORMAT:
        return "Invalid HIF header/table format.";
    case Z63_FONT_ERR_NOT_ACTIVE:
        return "Stock font is already active.";
    default:
        return "Font operation failed.";
    }
}

int32_t nlr_app_main(const struct nlr_api *api)
{
    if (!api || !api->fs_open || !api->fs_seek || !api->fs_read || !api->fs_close) {
        return 1;
    }

    struct nlb_font_ctx fctx = { .api = api };
    struct z63_font_ops ops = {
        .ptrs_slot = (volatile uint64_t *)(uintptr_t)Z63_C201_FONT_PTRS_SLOT,
        .sizes_slot = (volatile uint64_t *)(uintptr_t)Z63_C201_FONT_SIZES_SLOT,
        .stock_ptrs_va = Z63_C201_STOCK_FONT_PTRS,
        .stock_sizes_va = Z63_C201_STOCK_FONT_SIZES,
        .cache = (volatile const struct z63_font_cache *)(uintptr_t)Z63_C201_FONT_CACHE_BASE,
        .fs_open = nlb_fs_open,
        .fs_seek_end = nlb_fs_seek_end,
        .fs_seek_set = nlb_fs_seek_set,
        .fs_read = nlb_fs_read,
        .fs_close = nlb_fs_close,
        .alloc_persist = nlb_alloc_persist,
        .free_persist = nlb_free_persist,
        .dcache_inv_pre = (void (*)(void *, uint32_t))(uintptr_t)Z63_C201_DCACHE_INV_PRE,
        .dcache_inv_post = (void (*)(void *, uint32_t))(uintptr_t)Z63_C201_DCACHE_INV_POST,
        .dcache_clean = (void (*)(void *, uint32_t))(uintptr_t)Z63_C201_DCACHE_CLEAN,
        .mem_barrier = nlb_mem_barrier,
        .ctx = &fctx
    };

    if (api->mem_alloc && api->mem_free) {
        ops.alloc_dma_tmp = nlb_alloc_dma_tmp;
        ops.free_dma_tmp = nlb_free_dma_tmp;
    }

    if (api->log) {
        api->log("zhfont: start active=%d\n", z63_font_is_active(&ops));
    }

    if (!z63_font_is_active(&ops)) {
        int auto_rc = z63_font_enable(&ops, Z63_FONT_DEFAULT_PATH);
        if (api->log) {
            api->log("zhfont: auto enable rc=%d\n", auto_rc);
        }
    }

    uint32_t selected = 1u;
    for (;;) {
        struct z63_font_status_info st;
        (void)z63_font_query(&ops, &st);

        char status_row[48];
        fmt_status_line(status_row, &st);

        const char *enable_label =
            st.active ? "Enable ZH_CN.HIF [Active]" : "Enable ZH_CN.HIF";
        int32_t pick = -NLR_API_ENOSYS;
        if (api->abi >= 6u && api->ui_rows) {
            struct nlr_row rows[5];
            rows[0] = (struct nlr_row){
                .kind = NLR_ROW_TEXT,
                .flags = 0u,
                .label = status_row,
                .value = 0
            };
            rows[1] = (struct nlr_row){
                .kind = NLR_ROW_ENTRY,
                .flags = 0u,
                .label = enable_label,
                .value = 0
            };
            rows[2] = (struct nlr_row){
                .kind = NLR_ROW_ENTRY,
                .flags = 0u,
                .label = "Restore Stock Font",
                .value = 0
            };
            rows[3] = (struct nlr_row){
                .kind = NLR_ROW_ENTRY,
                .flags = 0u,
                .label = "Test CN Chars",
                .value = 0
            };
            rows[4] = (struct nlr_row){
                .kind = NLR_ROW_ENTRY,
                .flags = 0u,
                .label = "Exit",
                .value = 0
            };
            pick = api->ui_rows("ZH Font Loader", rows, 5u, selected);
        }
        if (pick == -NLR_API_ENOSYS && api->ui_list) {
            const char *rows[5];
            rows[0] = status_row;
            rows[1] = enable_label;
            rows[2] = "Restore Stock Font";
            rows[3] = "Test CN Chars";
            rows[4] = "Exit";
            pick = api->ui_list("ZH Font Loader", rows, 5u, selected);
        }
        if (pick == -NLR_API_ENOSYS && !api->ui_list &&
            !(api->abi >= 6u && api->ui_rows)) {
            /* Headless fallback: enable once cleanly and exit. */
            (void)z63_font_enable(&ops, Z63_FONT_DEFAULT_PATH);
            break;
        }

        if (pick == 0) {
            selected = 1u;
            continue;
        }
        if (pick < 0 || pick == NLR_LIST_BACK || pick == 4) {
            break;
        }
        selected = (uint32_t)pick;

        if (pick == 1) {
            int rc = z63_font_enable(&ops, Z63_FONT_DEFAULT_PATH);
            if (api->log) {
                api->log("zhfont: enable rc=%d\n", rc);
            }
            show_msg(api, status_message(rc));
        } else if (pick == 2) {
            int rc = z63_font_restore_stock(&ops);
            if (api->log) {
                api->log("zhfont: restore rc=%d\n", rc);
            }
            show_msg(api, rc == Z63_FONT_OK ? "Restored stock font cleanly." : status_message(rc));
        } else if (pick == 3) {
            show_cn_test(api);
        }
    }
    return 0;
}
