#include "zh_font_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASSERT_TRUE(cond)                                                      \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            return 1;                                                          \
        }                                                                      \
    } while (0)

struct test_env {
    uint64_t stock_ptrs[Z63_FONT_TABLE_ENTRIES];
    uint32_t stock_sizes[Z63_FONT_TABLE_ENTRIES];
    uint64_t ptrs_slot;
    uint64_t sizes_slot;
    struct z63_font_cache cache;

    const uint8_t *file_data;
    uint32_t file_len;
    uint32_t file_pos;
    int fd_open;
    uint32_t open_count;
    uint32_t short_read_cap;

    uint32_t alloc_count;
    uint32_t free_count;
    void *last_raw_alloc;

    uint32_t inv_pre_count;
    uint32_t inv_post_count;
    uint32_t clean_count;
    uint32_t barrier_count;
    int clean_before_publish;
    int sizes_before_ptrs;
    void *last_pre_addr;
    uint32_t last_pre_len;
    uint32_t pre_post_mismatch;
};

static struct test_env *g_barrier_env = NULL;

/* DMA bounce-buffer tracking (test 8). */
static uint8_t *g_dma_raw = NULL;
static uint32_t g_dma_bytes = 0u;
static uint32_t g_dma_alloc_count = 0u;
static uint32_t g_dma_free_count = 0u;
static uint32_t g_dma_outside_inv = 0u;
static uint32_t g_dma_freed_at_clean = 0u;

static void *mock_alloc_dma(void *ctx, uint32_t bytes)
{
    (void)ctx;
    g_dma_raw = (uint8_t *)malloc(bytes);
    if (g_dma_raw) {
        memset(g_dma_raw, 0xEE, bytes);
        g_dma_bytes = bytes;
        g_dma_alloc_count++;
    }
    return g_dma_raw;
}

static void mock_free_dma(void *ctx, void *ptr)
{
    (void)ctx;
    if (ptr == g_dma_raw) {
        free(g_dma_raw);
        g_dma_free_count++;
    }
}

static int mock_open(void *ctx, const char *path)
{
    struct test_env *e = (struct test_env *)ctx;
    (void)path;
    if (e->fd_open) {
        return -1;
    }
    e->fd_open = 1;
    e->file_pos = 0u;
    e->open_count++;
    return 7;
}

static int64_t mock_seek_end(void *ctx, int fd)
{
    struct test_env *e = (struct test_env *)ctx;
    if (fd != 7 || !e->fd_open) {
        return -1;
    }
    e->file_pos = e->file_len;
    return (int64_t)e->file_len;
}

static int mock_seek_set(void *ctx, int fd, uint32_t off)
{
    struct test_env *e = (struct test_env *)ctx;
    if (fd != 7 || !e->fd_open || off > e->file_len) {
        return -1;
    }
    e->file_pos = off;
    return 0;
}

static int mock_read(void *ctx, int fd, void *buf, uint32_t len)
{
    struct test_env *e = (struct test_env *)ctx;
    if (fd != 7 || !e->fd_open || e->file_pos >= e->file_len) {
        return -1;
    }
    uint32_t rem = e->file_len - e->file_pos;
    uint32_t n = len < rem ? len : rem;
    if (e->short_read_cap && n > e->short_read_cap) {
        n = e->short_read_cap;
    }
    memcpy(buf, e->file_data + e->file_pos, n);
    e->file_pos += n;
    return (int)n;
}

static void mock_close(void *ctx, int fd)
{
    struct test_env *e = (struct test_env *)ctx;
    if (fd == 7) {
        e->fd_open = 0;
    }
}

static void *mock_alloc(void *ctx, uint32_t bytes)
{
    struct test_env *e = (struct test_env *)ctx;
    void *p = malloc(bytes);
    if (p) {
        memset(p, 0xCC, bytes);
        e->alloc_count++;
        e->last_raw_alloc = p;
    }
    return p;
}

static void mock_free(void *ctx, void *ptr)
{
    struct test_env *e = (struct test_env *)ctx;
    if (ptr) {
        free(ptr);
        e->free_count++;
    }
}

static void mock_inv_pre(void *addr, uint32_t len)
{
    struct test_env *e = g_barrier_env;
    e->inv_pre_count++;
    e->last_pre_addr = addr;
    e->last_pre_len = len;
    if (g_dma_alloc_count > g_dma_free_count && g_dma_raw) {
        uint8_t *a = (uint8_t *)addr;
        if (a < g_dma_raw || a + len > g_dma_raw + g_dma_bytes + 64u) {
            g_dma_outside_inv++;
        }
    }
}

static void mock_inv_post(void *addr, uint32_t len)
{
    struct test_env *e = g_barrier_env;
    e->inv_post_count++;
    if (addr != e->last_pre_addr || len != e->last_pre_len) {
        e->pre_post_mismatch++;
    }
}

static void mock_clean(void *addr, uint32_t len)
{
    struct test_env *e = g_barrier_env;
    (void)addr;
    (void)len;
    e->clean_count++;
    if (e->ptrs_slot == (uint64_t)(uintptr_t)e->stock_ptrs) {
        e->clean_before_publish = 1;
    }
    g_dma_freed_at_clean = g_dma_free_count;
}

static void mock_barrier(void)
{
    struct test_env *e = g_barrier_env;
    e->barrier_count++;
    if (e->sizes_slot != (uint64_t)(uintptr_t)e->stock_sizes &&
        e->ptrs_slot == (uint64_t)(uintptr_t)e->stock_ptrs) {
        e->sizes_before_ptrs = 1;
    }
}

static void init_env(struct test_env *e, const uint8_t *file_data,
                     uint32_t file_len, struct z63_font_ops *ops)
{
    memset(e, 0, sizeof(*e));
    for (uint32_t i = 0; i < Z63_FONT_TABLE_ENTRIES; i++) {
        e->stock_ptrs[i] = 0x42C00000ULL + ((uint64_t)i * 0x1000ULL);
        e->stock_sizes[i] = 0x10000u + i * 16u;
    }
    e->ptrs_slot = (uint64_t)(uintptr_t)e->stock_ptrs;
    e->sizes_slot = (uint64_t)(uintptr_t)e->stock_sizes;
    e->cache.count = 1u;
    e->cache.entries[0].handle = 0x20001000ULL;
    e->cache.entries[0].fid = Z63_FONT_FID_ZH_CN;
    e->cache.entries[0].font_ptr = e->stock_ptrs[Z63_FONT_FID_ZH_CN];
    e->cache.entries[0].font_size = e->stock_sizes[Z63_FONT_FID_ZH_CN];

    e->file_data = file_data;
    e->file_len = file_len;
    e->short_read_cap = 777u;

    g_barrier_env = e;

    memset(ops, 0, sizeof(*ops));
    ops->ptrs_slot = &e->ptrs_slot;
    ops->sizes_slot = &e->sizes_slot;
    ops->stock_ptrs_va = (uint64_t)(uintptr_t)e->stock_ptrs;
    ops->stock_sizes_va = (uint64_t)(uintptr_t)e->stock_sizes;
    ops->cache = &e->cache;
    ops->fs_open = mock_open;
    ops->fs_seek_end = mock_seek_end;
    ops->fs_seek_set = mock_seek_set;
    ops->fs_read = mock_read;
    ops->fs_close = mock_close;
    ops->alloc_persist = mock_alloc;
    ops->free_persist = mock_free;
    ops->dcache_inv_pre = mock_inv_pre;
    ops->dcache_inv_post = mock_inv_post;
    ops->dcache_clean = mock_clean;
    ops->mem_barrier = mock_barrier;
    ops->ctx = e;
}

static uint8_t *read_host_file(const char *path, uint32_t *out_len)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) {
        fclose(f);
        return NULL;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *out_len = (uint32_t)sz;
    return buf;
}

static int test_validate_hif(const uint8_t *real_hif, uint32_t real_len)
{
    ASSERT_TRUE(z63_font_validate_hif(real_hif, real_len) == Z63_FONT_OK);
    ASSERT_TRUE(z63_font_validate_hif(NULL, real_len) == Z63_FONT_ERR_FORMAT);
    ASSERT_TRUE(z63_font_validate_hif(real_hif, 51u) == Z63_FONT_ERR_FORMAT);

    uint8_t *bad = (uint8_t *)malloc(real_len);
    ASSERT_TRUE(bad != NULL);

    /* Corrupt magic */
    memcpy(bad, real_hif, real_len);
    bad[0] = 'X';
    ASSERT_TRUE(z63_font_validate_hif(bad, real_len) == Z63_FONT_ERR_FORMAT);

    /* Out-of-order loca/glyf offsets */
    memcpy(bad, real_hif, real_len);
    bad[0x2C] = 0x20u;
    bad[0x2D] = 0u;
    bad[0x2E] = 0u;
    bad[0x2F] = 0u;
    ASSERT_TRUE(z63_font_validate_hif(bad, real_len) == Z63_FONT_ERR_FORMAT);

    /* cmap num_ranges < 2 */
    memcpy(bad, real_hif, real_len);
    uint32_t cmap_off = (uint32_t)bad[0x28] | ((uint32_t)bad[0x29] << 8) |
                        ((uint32_t)bad[0x2A] << 16) | ((uint32_t)bad[0x2B] << 24);
    bad[cmap_off] = 1u;
    bad[cmap_off + 1u] = 0u;
    ASSERT_TRUE(z63_font_validate_hif(bad, real_len) == Z63_FONT_ERR_FORMAT);

    free(bad);
    return 0;
}

int main(int argc, char **argv)
{
    const char *hif_path = argc > 1 ? argv[1] : "out/fonts/ZH_CN.HIF";
    uint32_t hif_len = 0u;
    uint8_t *hif_data = read_host_file(hif_path, &hif_len);
    ASSERT_TRUE(hif_data != NULL);

    /* 1. Validate positive & negative HIF headers */
    ASSERT_TRUE(test_validate_hif(hif_data, hif_len) == 0);
    printf("PASS [1/7] validate_hif positive & malformed rejections\n");

    /* 2. First enable with 777B short reads */
    struct test_env env;
    struct z63_font_ops ops;
    init_env(&env, hif_data, hif_len, &ops);

    ASSERT_TRUE(z63_font_is_active(&ops) == 0);
    ASSERT_TRUE(z63_font_enable(&ops, Z63_FONT_DEFAULT_PATH) == Z63_FONT_OK);
    ASSERT_TRUE(z63_font_is_active(&ops) == 1);

    uint32_t expected_chunks =
        (hif_len + Z63_FONT_READ_CHUNK - 1u) / Z63_FONT_READ_CHUNK;
    ASSERT_TRUE(env.alloc_count == 1u);
    ASSERT_TRUE(env.free_count == 0u);
    ASSERT_TRUE(env.fd_open == 0);
    ASSERT_TRUE(env.inv_pre_count == expected_chunks);
    ASSERT_TRUE(env.inv_post_count == expected_chunks);
    ASSERT_TRUE(env.pre_post_mismatch == 0u);
    ASSERT_TRUE(env.clean_before_publish == 1);
    ASSERT_TRUE(env.sizes_before_ptrs == 1);

    const uint64_t *active_ptrs = (const uint64_t *)(uintptr_t)env.ptrs_slot;
    const uint32_t *active_sizes = (const uint32_t *)(uintptr_t)env.sizes_slot;
    ASSERT_TRUE((active_ptrs[Z63_FONT_FID_ZH_CN] & 63ULL) == 0ULL);
    ASSERT_TRUE(active_sizes[Z63_FONT_FID_ZH_CN] == hif_len);
    ASSERT_TRUE(memcmp((const void *)(uintptr_t)active_ptrs[Z63_FONT_FID_ZH_CN],
                       hif_data, hif_len) == 0);
    for (uint32_t i = 0; i < Z63_FONT_TABLE_ENTRIES; i++) {
        if (i != Z63_FONT_FID_ZH_CN) {
            ASSERT_TRUE(active_ptrs[i] == env.stock_ptrs[i]);
            ASSERT_TRUE(active_sizes[i] == env.stock_sizes[i]);
        }
    }
    printf("PASS [2/7] first enable + 777B short-read cache/barrier verification\n");

    /* 3. Re-enable while active -> already active, 0 new allocs */
    ASSERT_TRUE(z63_font_enable(&ops, Z63_FONT_DEFAULT_PATH) ==
                Z63_FONT_OK_ALREADY_ACTIVE);
    ASSERT_TRUE(env.alloc_count == 1u);
    printf("PASS [3/7] re-enable while active returns ALREADY_ACTIVE\n");

    /* 4. Simulate firmware cache retention in entries[1], then restore -> no free */
    env.cache.entries[1].handle = 0x20002000ULL;
    env.cache.entries[1].fid = Z63_FONT_FID_ZH_CN;
    env.cache.entries[1].font_ptr = active_ptrs[Z63_FONT_FID_ZH_CN];
    env.cache.entries[1].font_size = active_sizes[Z63_FONT_FID_ZH_CN];
    env.cache.count = 2u;

    ASSERT_TRUE(z63_font_restore_stock(&ops) == Z63_FONT_OK);
    ASSERT_TRUE(z63_font_is_active(&ops) == 0);
    ASSERT_TRUE(env.ptrs_slot == (uint64_t)(uintptr_t)env.stock_ptrs);
    ASSERT_TRUE(env.sizes_slot == (uint64_t)(uintptr_t)env.stock_sizes);
    ASSERT_TRUE(env.free_count == 0u);
    printf("PASS [4/7] cached restore keeps allocation alive (no UAF)\n");

    /* 5. Re-enable after cached restore -> REUSED_CACHE, 0 alloc, 0 file opens */
    uint32_t opens_before = env.open_count;
    ASSERT_TRUE(z63_font_enable(&ops, Z63_FONT_DEFAULT_PATH) ==
                Z63_FONT_OK_REUSED_CACHE);
    ASSERT_TRUE(z63_font_is_active(&ops) == 1);
    ASSERT_TRUE(env.alloc_count == 1u);
    ASSERT_TRUE(env.open_count == opens_before);
    printf("PASS [5/7] enable reuses resident cached block cleanly\n");

    /* 6. Uncached restore frees raw_alloc */
    env.cache.count = 1u;
    memset(&env.cache.entries[1], 0, sizeof(env.cache.entries[1]));
    ASSERT_TRUE(z63_font_restore_stock(&ops) == Z63_FONT_OK);
    ASSERT_TRUE(z63_font_is_active(&ops) == 0);
    ASSERT_TRUE(env.free_count == 1u);
    ASSERT_TRUE(z63_font_restore_stock(&ops) == Z63_FONT_ERR_NOT_ACTIVE);
    printf("PASS [6/7] uncached restore frees persistent block once\n");

    /* 7. Cache-full safety check (count == 23) */
    init_env(&env, hif_data, hif_len, &ops);
    env.cache.count = Z63_FONT_CACHE_SAFE_LIMIT;
    ASSERT_TRUE(z63_font_enable(&ops, Z63_FONT_DEFAULT_PATH) ==
                Z63_FONT_ERR_CACHE_FULL);
    ASSERT_TRUE(z63_font_is_active(&ops) == 0);
    printf("PASS [7/7] cache count >= 23 returns CACHE_FULL safely\n");

    /* 8. Optional DMA bounce buffer: fs_read lands in a temp buffer that is
     *    freed before the tables are published. */
    init_env(&env, hif_data, hif_len, &ops);
    ops.alloc_dma_tmp = mock_alloc_dma;
    ops.free_dma_tmp = mock_free_dma;
    g_dma_alloc_count = g_dma_free_count = g_dma_outside_inv = 0u;
    g_dma_freed_at_clean = 0u;
    ASSERT_TRUE(z63_font_enable(&ops, Z63_FONT_DEFAULT_PATH) == Z63_FONT_OK);
    ASSERT_TRUE(g_dma_alloc_count == 1u && g_dma_free_count == 1u);
    ASSERT_TRUE(g_dma_outside_inv == 0u);
    ASSERT_TRUE(g_dma_freed_at_clean == 1u);
    ASSERT_TRUE(env.inv_pre_count == expected_chunks);
    ASSERT_TRUE(env.inv_post_count == expected_chunks);
    ASSERT_TRUE(env.pre_post_mismatch == 0u);
    ASSERT_TRUE(env.alloc_count == 1u && env.free_count == 0u);
    {
        const uint64_t *p8 = (const uint64_t *)(uintptr_t)env.ptrs_slot;
        const uint32_t *s8 = (const uint32_t *)(uintptr_t)env.sizes_slot;
        ASSERT_TRUE(s8[Z63_FONT_FID_ZH_CN] == hif_len);
        ASSERT_TRUE(memcmp((const void *)(uintptr_t)p8[Z63_FONT_FID_ZH_CN],
                           hif_data, hif_len) == 0);
    }
    printf("PASS [8/8] DMA bounce buffer path (alloc/free once, bytes identical)\n");

    free(hif_data);
    printf("ALL 8 HOST UNIT TESTS PASSED!\n");
    return 0;
}
