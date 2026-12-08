#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "../core/ipu_models/ipu_models.h"
#include "../include/z63_fw_addrs.h"

#define MOCK_POOL_SIZE Z63_IPU_POOL_MAX_BYTES
#define MOCK_POOL_BASE 0x0A00200000ULL
#define MOCK_DESC_VA   (MOCK_POOL_BASE + 0x007E0000ULL)
#define MOCK_TBL_VA    (MOCK_POOL_BASE + 0x007E89D0ULL)
#define MOCK_PCNNP_OFF 0x00800000U
#define MOCK_ROM_BASE  0x42230000ULL
#define MOCK_ROM_END   0x42960000ULL
#define MOCK_ROM_SIZE  ((uint32_t)(MOCK_ROM_END - MOCK_ROM_BASE))

#define MAX_VFILES     8

typedef struct mock_file {
    char     path[64];
    uint8_t *data;
    uint32_t size;
    int      open;
    uint32_t pos;
} mock_file_t;

typedef struct mock_env {
    uint8_t    *pool;
    uint8_t    *rom;
    uint64_t    pool_base_reg;
    uint64_t    desc_ptr_reg;
    uint32_t    load_cnt_reg;

    mock_file_t files[MAX_VFILES];
    uint32_t    nfiles;

    int         busy_countdown;     /* >0 -> trylock returns 0 and decrements */
    int         force_lock_busy;    /* always 0 */
    int         fail_read_after;    /* >0 -> Pass 2 / exact reads fail on Nth fs_read */
    int         cap_chunk;          /* >0 -> cap single fs_read return size */
    int         deny_alloc;         /* !=0 -> alloc_tmp returns NULL (test 512B fallback) */

    uint32_t    read_calls;
    uint32_t    write_calls;
    uint32_t    clean_calls;
    uint32_t    lock_ok_calls;
    uint32_t    lock_try_calls;
    uint32_t    unlock_calls;
    uint32_t    sleep_calls;
    uint64_t    last_clean_va;
    uint32_t    last_clean_len;
    uint64_t    clean_min_lo;
    uint64_t    clean_max_hi;
} mock_env_t;

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void wr64(uint8_t *p, uint64_t v)
{
    wr32(p, (uint32_t)(v & 0xFFFFFFFFULL));
    wr32(p + 4, (uint32_t)(v >> 32));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

/* Compute 4 trailing bytes so CRC32(buf[0..len-4] || patch4) == target_crc. */
static void forge_crc32_tail(uint8_t *buf, uint32_t len, uint32_t target_crc)
{
    uint32_t mid = z63_ipu_crc32_update(0u, buf, len - 4u);
    uint32_t s_mid = mid ^ 0xFFFFFFFFu;
    uint32_t s = target_crc ^ 0xFFFFFFFFu;
    for (int bit = 0; bit < 32; bit++) {
        uint32_t msb = (s >> 31) & 1u;
        if (msb)
            s = ((s ^ 0xEDB88320u) << 1) | 1u;
        else
            s <<= 1;
    }
    wr32(buf + len - 4u, s_mid ^ s);
    assert(z63_ipu_crc32_update(0u, buf, len) == target_crc);
}

static uint8_t *map_ptr(mock_env_t *env, uint64_t va, uint32_t len, int write_ok)
{
    if (va >= MOCK_POOL_BASE && va <= MOCK_POOL_BASE + MOCK_POOL_SIZE &&
        len <= (MOCK_POOL_BASE + MOCK_POOL_SIZE) - va) {
        return env->pool + (va - MOCK_POOL_BASE);
    }
    if (!write_ok && va >= MOCK_ROM_BASE && va <= MOCK_ROM_END &&
        len <= MOCK_ROM_END - va) {
        return env->rom + (va - MOCK_ROM_BASE);
    }
    if (!write_ok && va == Z63_VA_IPU_POOL_BASE_PTR && len == 8u)
        return (uint8_t *)&env->pool_base_reg;
    if (!write_ok && va == Z63_VA_IPU_DESC_PTR && len == 8u)
        return (uint8_t *)&env->desc_ptr_reg;
    if (!write_ok && va == Z63_VA_IPU_LOAD_COUNT && len == 4u)
        return (uint8_t *)&env->load_cnt_reg;
    return NULL;
}

static uint64_t env_read_u64(void *ctx, uint64_t va)
{
    mock_env_t *env = (mock_env_t *)ctx;
    if (va == Z63_VA_IPU_POOL_BASE_PTR) return env->pool_base_reg;
    if (va == Z63_VA_IPU_DESC_PTR)      return env->desc_ptr_reg;
    uint8_t *p = map_ptr(env, va, 8u, 0);
    assert(p != NULL);
    return rd64(p);
}

static uint32_t env_read_u32(void *ctx, uint64_t va)
{
    mock_env_t *env = (mock_env_t *)ctx;
    if (va == Z63_VA_IPU_LOAD_COUNT) return env->load_cnt_reg;
    uint8_t *p = map_ptr(env, va, 4u, 0);
    assert(p != NULL);
    return rd32(p);
}

static void env_read_bytes(void *ctx, uint64_t va, void *dst, uint32_t len)
{
    mock_env_t *env = (mock_env_t *)ctx;
    uint8_t *p = map_ptr(env, va, len, 0);
    assert(p != NULL);
    memcpy(dst, p, len);
}

static void env_write_bytes(void *ctx, uint64_t va, const void *src, uint32_t len)
{
    mock_env_t *env = (mock_env_t *)ctx;
    uint8_t *p = map_ptr(env, va, len, 1);
    assert(p != NULL);
    memcpy(p, src, len);
    env->write_calls++;
}

static void env_dcache_clean(void *ctx, uint64_t va, uint32_t len)
{
    mock_env_t *env = (mock_env_t *)ctx;
    assert((va & 63ULL) == 0ULL);
    assert((len & 63u) == 0u);
    env->clean_calls++;
    env->last_clean_va = va;
    env->last_clean_len = len;
    if (env->clean_min_lo == 0ULL || va < env->clean_min_lo)
        env->clean_min_lo = va;
    if (va + len > env->clean_max_hi)
        env->clean_max_hi = va + len;
}

static int env_mtx_trylock(void *ctx)
{
    mock_env_t *env = (mock_env_t *)ctx;
    env->lock_try_calls++;
    if (env->force_lock_busy)
        return 0;
    if (env->busy_countdown > 0) {
        env->busy_countdown--;
        return 0;
    }
    env->lock_ok_calls++;
    return 1;
}

static void env_mtx_unlock(void *ctx)
{
    mock_env_t *env = (mock_env_t *)ctx;
    env->unlock_calls++;
}

static void env_sleep_ms(void *ctx, uint32_t ms)
{
    mock_env_t *env = (mock_env_t *)ctx;
    (void)ms;
    env->sleep_calls++;
}

static int env_fs_open(void *ctx, const char *path)
{
    mock_env_t *env = (mock_env_t *)ctx;
    for (uint32_t i = 0u; i < env->nfiles; i++) {
        if (strcmp(env->files[i].path, path) == 0) {
            env->files[i].open = 1;
            env->files[i].pos = 0u;
            return (int)i;
        }
    }
    return -1;
}

static int env_fs_seek_set(void *ctx, int fd, uint32_t off)
{
    mock_env_t *env = (mock_env_t *)ctx;
    if (fd < 0 || (uint32_t)fd >= env->nfiles || !env->files[fd].open)
        return -1;
    if (off > env->files[fd].size)
        return -1;
    env->files[fd].pos = off;
    return 0;
}

static int env_fs_read(void *ctx, int fd, void *buf, uint32_t len)
{
    mock_env_t *env = (mock_env_t *)ctx;
    assert(((uintptr_t)buf & 63u) == 0u);
    env->read_calls++;
    if (env->fail_read_after > 0) {
        env->fail_read_after--;
        if (env->fail_read_after == 0)
            return -5;
    }
    if (fd < 0 || (uint32_t)fd >= env->nfiles || !env->files[fd].open)
        return -1;
    mock_file_t *f = &env->files[fd];
    uint32_t avail = f->size - f->pos;
    if (avail == 0u)
        return 0;
    uint32_t take = (len < avail) ? len : avail;
    if (env->cap_chunk > 0 && (uint32_t)env->cap_chunk < take)
        take = (uint32_t)env->cap_chunk;
    memcpy(buf, f->data + f->pos, take);
    f->pos += take;
    return (int)take;
}

static void env_fs_close(void *ctx, int fd)
{
    mock_env_t *env = (mock_env_t *)ctx;
    if (fd >= 0 && (uint32_t)fd < env->nfiles)
        env->files[fd].open = 0;
}

static void *env_alloc_tmp(void *ctx, uint32_t bytes)
{
    mock_env_t *env = (mock_env_t *)ctx;
    if (env->deny_alloc)
        return NULL;
    return malloc(bytes);
}

static void env_free_tmp(void *ctx, void *ptr)
{
    (void)ctx;
    free(ptr);
}

static void init_env_ops(mock_env_t *env, z63_ipu_ops_t *ops)
{
    memset(ops, 0, sizeof(*ops));
    ops->pool_base_ptr_va = Z63_VA_IPU_POOL_BASE_PTR;
    ops->desc_ptr_va      = Z63_VA_IPU_DESC_PTR;
    ops->load_cnt_va      = Z63_VA_IPU_LOAD_COUNT;
    ops->pool_lo          = Z63_IPU_POOL_LO;
    ops->pool_hi          = Z63_IPU_POOL_HI;
    ops->pool_bytes       = MOCK_POOL_SIZE;
    ops->read_u64         = env_read_u64;
    ops->read_u32         = env_read_u32;
    ops->read_bytes       = env_read_bytes;
    ops->write_bytes      = env_write_bytes;
    ops->dcache_clean     = env_dcache_clean;
    ops->mtx_trylock      = env_mtx_trylock;
    ops->mtx_unlock       = env_mtx_unlock;
    ops->sleep_ms         = env_sleep_ms;
    ops->fs_open          = env_fs_open;
    ops->fs_seek_set      = env_fs_seek_set;
    ops->fs_read          = env_fs_read;
    ops->fs_close         = env_fs_close;
    ops->alloc_tmp        = env_alloc_tmp;
    ops->free_tmp         = env_free_tmp;
    ops->ctx              = env;
}

typedef struct slot_layout {
    uint32_t id;
    uint32_t pool_rel;
    uint32_t span;
    uint64_t rom_va;
    uint32_t hoff;
    uint32_t plen;
} slot_layout_t;

static const slot_layout_t k_layout[10] = {
    {  700u, 0x000000u, 0x140000u, Z63_VA_PCNNP_700,      0xF0u, 0x13D9ECu },
    {  710u, 0x140000u, 0x030000u, 0x423A0000ULL,         0x90u, 0x022FE4u },
    {  720u, 0x170000u, 0x050000u, 0x423D0000ULL,         0x90u, 0x03CD24u },
    {  740u, 0x1C0000u, 0x120000u, Z63_VA_PCNNP_740,      0xB0u, 0x11C944u },
    {  750u, 0x2E0000u, 0x120000u, Z63_VA_PCNNP_750,      0xB0u, 0x113E7Eu },
    {  760u, 0x400000u, 0x100000u, 0x42960000ULL,         0x90u, 0x0C5E3Au },
    { 1100u, 0x500000u, 0x030000u, 0x00000000ULL,         0x90u, 0x02053Cu },
    { 1104u, 0x530000u, 0x030000u, 0x00000000ULL,         0x90u, 0x022EA8u },
    {  744u, 0x560000u, 0x180000u, Z63_VA_PCNNP_744,      0xB0u, 0x178E2Eu },
    {  754u, 0x6E0000u, 0x180000u, Z63_VA_PCNNP_754,      0xB0u, 0x1781C6u },
};

static uint32_t expected_slot_rel(z63_ipu_slot_t slot)
{
    const z63_ipu_spec_t *spec = z63_ipu_get_spec(slot);
    for (int i = 0; i < 10; i++) {
        if (k_layout[i].id == spec->model_id)
            return k_layout[i].pool_rel;
    }
    return 0u;
}

static void setup_mock_env(mock_env_t *env)
{
    memset(env, 0, sizeof(*env));
    env->pool = (uint8_t *)calloc(1u, MOCK_POOL_SIZE);
    env->rom = (uint8_t *)calloc(1u, MOCK_ROM_SIZE);
    assert(env->pool != NULL && env->rom != NULL);

    env->pool_base_reg = MOCK_POOL_BASE;
    env->desc_ptr_reg  = MOCK_DESC_VA;
    env->load_cnt_reg  = Z63_IPU_MIN_LOAD_COUNT;

    uint8_t *desc = env->pool + (MOCK_DESC_VA - MOCK_POOL_BASE);
    wr64(desc + 0x78u, MOCK_TBL_VA);
    wr32(desc + 0x80u, MOCK_PCNNP_OFF);
    wr32(desc + 0x88u, 10u);

    uint8_t *tbl = env->pool + (MOCK_TBL_VA - MOCK_POOL_BASE);
    for (int i = 0; i < 10; i++) {
        wr32(tbl + i * 16 + 0x0u, k_layout[i].id);
        wr32(tbl + i * 16 + 0x4u, 0u);
        wr32(tbl + i * 16 + 0x8u, k_layout[i].pool_rel);
        wr32(tbl + i * 16 + 0xCu, k_layout[i].span);

        uint8_t *ram_slot = env->pool + MOCK_PCNNP_OFF + k_layout[i].pool_rel;
        memcpy(ram_slot, "PCNNP\0\0\0", 8u);
        wr32(ram_slot + 0x08u, 72u);
        wr32(ram_slot + 0x18u, k_layout[i].hoff);
        wr32(ram_slot + 0x20u, k_layout[i].plen);

        if (k_layout[i].rom_va >= MOCK_ROM_BASE &&
            k_layout[i].rom_va + k_layout[i].hoff + k_layout[i].plen <= MOCK_ROM_END) {
            uint8_t *rom_slot = env->rom + (k_layout[i].rom_va - MOCK_ROM_BASE);
            memcpy(rom_slot, "PCNNP\0\0\0", 8u);
            wr32(rom_slot + 0x08u, 72u);
            wr32(rom_slot + 0x18u, k_layout[i].hoff);
            wr32(rom_slot + 0x20u, k_layout[i].plen);

            uint8_t *rp = rom_slot + k_layout[i].hoff;
            for (uint32_t k = 0u; k < k_layout[i].plen; k++)
                rp[k] = (uint8_t)((k * 131u + k_layout[i].id) & 0xFFu);

            for (int s = 0; s < (int)Z63_IPU_SLOT_COUNT; s++) {
                const z63_ipu_spec_t *sp = z63_ipu_get_spec((z63_ipu_slot_t)s);
                if (sp->model_id == k_layout[i].id) {
                    forge_crc32_tail(rp, k_layout[i].plen, sp->stock_crc32);
                    break;
                }
            }
            memcpy(ram_slot + k_layout[i].hoff, rp, k_layout[i].plen);
        }
    }
}

static void teardown_mock_env(mock_env_t *env)
{
    for (uint32_t i = 0u; i < env->nfiles; i++)
        free(env->files[i].data);
    free(env->pool);
    free(env->rom);
}

static uint32_t add_z8m1_vfile(mock_env_t *env, const char *path,
                               z63_ipu_slot_t slot, uint32_t model_or_ver,
                               uint32_t target_payload_crc, uint8_t fill_seed)
{
    assert(env->nfiles < MAX_VFILES);
    const z63_ipu_spec_t *spec = z63_ipu_get_spec(slot);
    uint32_t total = Z63_IPU_Z8M1_HDR_BYTES + spec->plen;
    uint8_t *buf = (uint8_t *)calloc(1u, total);
    assert(buf != NULL);

    /* Copy stock first 16B command stream */
    const uint8_t *stock_cmd = env->rom + (spec->stock_va - MOCK_ROM_BASE) + spec->hoff;
    uint8_t *pay = buf + Z63_IPU_Z8M1_HDR_BYTES;
    memcpy(pay, stock_cmd, Z63_IPU_CMD_HEAD_BYTES);
    for (uint32_t k = Z63_IPU_CMD_HEAD_BYTES; k < spec->plen; k++)
        pay[k] = (uint8_t)((k * 29u + fill_seed) & 0xFFu);
    forge_crc32_tail(pay, spec->plen, target_payload_crc);

    uint32_t pcrc = z63_ipu_crc32_update(0u, pay, spec->plen);
    wr32(buf + 0x00u, Z63_IPU_Z8M1_MAGIC);
    wr32(buf + 0x04u, Z63_IPU_Z8M1_VERSION);
    wr32(buf + 0x08u, (uint32_t)slot);
    wr32(buf + 0x10u, spec->plen);
    wr32(buf + 0x14u, pcrc);
    wr32(buf + 0x1Cu, spec->hoff);
    wr32(buf + 0x20u, model_or_ver);
    wr32(buf + 0x3Cu, z63_ipu_crc32_update(0u, buf, 0x3Cu));

    uint32_t idx = env->nfiles++;
    snprintf(env->files[idx].path, sizeof(env->files[idx].path), "%s", path);
    env->files[idx].data = buf;
    env->files[idx].size = total;
    return idx;
}

static void build_real_hdr(uint8_t hdr[64], const uint32_t w[16])
{
    for (int i = 0; i < 16; i++)
        wr32(hdr + i * 4, w[i]);
}

static void test_z8m1_headers_and_crc32(void)
{
    /* Real 64B headers fetched from YCX81/expeed7-models */
    static const uint32_t hdr_700[16] = {
        0x314D385Au, 1u, 5u, 0u, 0x0013D9ECu, 0x6C6F51CDu, 0u, 0xF0u,
        0x2BCu, 0u, 0u, 0u, 0u, 0u, 0u, 0x0800A919u
    };
    static const uint32_t hdr_740[16] = {
        0x314D385Au, 1u, 6u, 0u, 0x0011C944u, 0xEE2F6617u, 0u, 0xB0u,
        0x2E4u, 0u, 0u, 0u, 0u, 0u, 0u, 0x8AC7D9F4u
    };
    static const uint32_t hdr_744_v2[16] = {
        0x314D385Au, 1u, 0u, 0u, 0x00178E2Eu, 0x4BAEC45Au, 0u, 0xB0u,
        2u, 0u, 0u, 0u, 0u, 0u, 0u, 0xA77D2219u
    };
    static const uint32_t hdr_744_v3[16] = {
        0x314D385Au, 1u, 0u, 0u, 0x00178E2Eu, 0x1EDAC0E6u, 0u, 0xB0u,
        3u, 0u, 0u, 0u, 0u, 0u, 0u, 0xDB9A7114u
    };
    static const uint32_t hdr_750[16] = {
        0x314D385Au, 1u, 7u, 0u, 0x00113E7Eu, 0x0EAAFA29u, 0u, 0xB0u,
        0x2EEu, 0u, 0u, 0u, 0u, 0u, 0u, 0x287B9F8Bu
    };
    static const uint32_t hdr_754[16] = {
        0x314D385Au, 1u, 4u, 0u, 0x001781C6u, 0xDC47CABDu, 0u, 0xB0u,
        0x2F2u, 0u, 0u, 0u, 0u, 0u, 0u, 0x23465407u
    };

    uint8_t h[64];
    z63_z8m1_hdr_t out;

    build_real_hdr(h, hdr_700);
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_PEOPLE), &out) == Z63_IPU_OK);
    assert(out.payload_crc32 == 0x6C6F51CDu && out.pcnnp_hoff == 0xF0u);

    build_real_hdr(h, hdr_740);
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_ANIMAL), &out) == Z63_IPU_OK);

    build_real_hdr(h, hdr_744_v2);
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_BIRD), &out) == Z63_IPU_OK);
    assert(out.model_id_or_ver == 2u);

    build_real_hdr(h, hdr_744_v3);
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_BIRD), &out) == Z63_IPU_OK);
    assert(out.model_id_or_ver == 3u);

    /* Reject mismatched slot */
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_PEOPLE), &out) == Z63_IPU_ERR_BAD_HDR);

    /* Future Bird v4 must be accepted cleanly */
    build_real_hdr(h, hdr_744_v3);
    wr32(h + 0x20u, 4u);
    wr32(h + 0x3Cu, z63_ipu_crc32_update(0u, h, 0x3Cu));
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_BIRD), &out) == Z63_IPU_OK);

    /* Bad header CRC / magic / version / id=0 for Bird */
    build_real_hdr(h, hdr_744_v3);
    h[10] ^= 1u;
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_BIRD), &out) == Z63_IPU_ERR_BAD_HDR);

    build_real_hdr(h, hdr_744_v3);
    wr32(h + 0x00u, 0x12345678u);
    wr32(h + 0x3Cu, z63_ipu_crc32_update(0u, h, 0x3Cu));
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_BIRD), &out) == Z63_IPU_ERR_BAD_HDR);

    build_real_hdr(h, hdr_750);
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_VEHICLE), &out) == Z63_IPU_OK);

    build_real_hdr(h, hdr_754);
    assert(z63_ipu_validate_z8m1_hdr(h, z63_ipu_get_spec(Z63_IPU_SLOT_AIRPLANE), &out) == Z63_IPU_OK);

    printf("  [OK] Z8M1 header & CRC32 real-vector checks\n");
}

static void test_pool_resolution_guards(void)
{
    mock_env_t env;
    z63_ipu_ops_t ops;
    uint64_t slot_va = 0ULL;

    setup_mock_env(&env);
    init_env_ops(&env, &ops);

    for (int s = 0; s < (int)Z63_IPU_SLOT_COUNT; s++) {
        assert(z63_ipu_resolve_slot(&ops, (z63_ipu_slot_t)s, &slot_va) == Z63_IPU_OK);
        assert(slot_va == MOCK_POOL_BASE + MOCK_PCNNP_OFF + expected_slot_rel((z63_ipu_slot_t)s));
    }

    env.load_cnt_reg = 14u;
    assert(z63_ipu_resolve_slot(&ops, Z63_IPU_SLOT_PEOPLE, &slot_va) == Z63_IPU_ERR_NOT_READY);
    env.load_cnt_reg = 15u;

    env.pool_base_reg = MOCK_POOL_BASE + 0x100u; /* unaligned */
    assert(z63_ipu_resolve_slot(&ops, Z63_IPU_SLOT_PEOPLE, &slot_va) == Z63_IPU_ERR_BAD_POOL);
    env.pool_base_reg = MOCK_POOL_BASE;

    uint8_t *desc = env.pool + (MOCK_DESC_VA - MOCK_POOL_BASE);
    wr32(desc + 0x88u, 9u); /* too few entries */
    assert(z63_ipu_resolve_slot(&ops, Z63_IPU_SLOT_PEOPLE, &slot_va) == Z63_IPU_ERR_BAD_POOL);
    wr32(desc + 0x88u, 10u);

    uint8_t *ram744 = env.pool + MOCK_PCNNP_OFF + expected_slot_rel(Z63_IPU_SLOT_BIRD);
    ram744[0] = 'X';
    assert(z63_ipu_resolve_slot(&ops, Z63_IPU_SLOT_BIRD, &slot_va) == Z63_IPU_ERR_BAD_POOL);
    ram744[0] = 'P';
    assert(z63_ipu_resolve_slot(&ops, Z63_IPU_SLOT_BIRD, &slot_va) == Z63_IPU_OK);

    teardown_mock_env(&env);
    printf("  [OK] Pool bounds & descriptor guards\n");
}

static void test_apply_detect_restore_roundtrip(void)
{
    mock_env_t env;
    z63_ipu_ops_t ops;
    setup_mock_env(&env);
    init_env_ops(&env, &ops);

    uint32_t crc = 0u;
    for (int s = 0; s < (int)Z63_IPU_SLOT_COUNT; s++) {
        assert(z63_ipu_detect_slot(&ops, (z63_ipu_slot_t)s, &crc) == Z63_IPU_STATE_STOCK);
        assert(crc == z63_ipu_get_spec((z63_ipu_slot_t)s)->stock_crc32);
    }

    uint32_t fi_700 = add_z8m1_vfile(&env, "MODELS/PCNNP700.BIN", Z63_IPU_SLOT_PEOPLE,
                                     700u, z63_ipu_get_spec(Z63_IPU_SLOT_PEOPLE)->opt_crc32, 0x11u);
    uint32_t fi_740 = add_z8m1_vfile(&env, "MODELS/PCNNP740.BIN", Z63_IPU_SLOT_ANIMAL,
                                     740u, z63_ipu_get_spec(Z63_IPU_SLOT_ANIMAL)->opt_crc32, 0x22u);
    uint32_t fi_744_v2 = add_z8m1_vfile(&env, "MODELS/PCNNP744_V2.BIN", Z63_IPU_SLOT_BIRD,
                                        2u, z63_ipu_get_spec(Z63_IPU_SLOT_BIRD)->opt_crc32, 0x33u);
    uint32_t fi_744_v3 = add_z8m1_vfile(&env, "MODELS/PCNNP744_V3.BIN", Z63_IPU_SLOT_BIRD,
                                        3u, z63_ipu_get_spec(Z63_IPU_SLOT_BIRD)->alt_crc32, 0x44u);
    uint32_t fi_750 = add_z8m1_vfile(&env, "MODELS/PCNNP750.BIN", Z63_IPU_SLOT_VEHICLE,
                                     750u, z63_ipu_get_spec(Z63_IPU_SLOT_VEHICLE)->opt_crc32, 0x55u);
    uint32_t fi_754 = add_z8m1_vfile(&env, "MODELS/PCNNP754.BIN", Z63_IPU_SLOT_AIRPLANE,
                                     754u, z63_ipu_get_spec(Z63_IPU_SLOT_AIRPLANE)->opt_crc32, 0x66u);
    uint32_t fi_v4 = add_z8m1_vfile(&env, "MODELS/PCNNP744_V4.BIN", Z63_IPU_SLOT_BIRD,
                                    4u, 0xCAFEBABEu, 0x77u);

    /* Apply all 5 slots (including unaligned plen for 744/750/754 + 744 V2->V3 swap) */
    const struct {
        z63_ipu_slot_t slot;
        uint32_t file_idx;
        int exp_state;
    } seq[] = {
        { Z63_IPU_SLOT_PEOPLE,   fi_700,    Z63_IPU_STATE_OPT },
        { Z63_IPU_SLOT_ANIMAL,   fi_740,    Z63_IPU_STATE_OPT },
        { Z63_IPU_SLOT_BIRD,     fi_744_v2, Z63_IPU_STATE_BIRD_V2 },
        { Z63_IPU_SLOT_VEHICLE,  fi_750,    Z63_IPU_STATE_OPT },
        { Z63_IPU_SLOT_AIRPLANE, fi_754,    Z63_IPU_STATE_OPT },
        { Z63_IPU_SLOT_BIRD,     fi_744_v3, Z63_IPU_STATE_BIRD_V3 },
    };

    for (size_t i = 0u; i < sizeof(seq) / sizeof(seq[0]); i++) {
        const z63_ipu_spec_t *sp = z63_ipu_get_spec(seq[i].slot);
        uint64_t slot_va = 0ULL;
        assert(z63_ipu_resolve_slot(&ops, seq[i].slot, &slot_va) == Z63_IPU_OK);
        uint64_t pay_va = slot_va + sp->hoff;

        env.clean_calls = 0u;
        assert(z63_ipu_apply_file(&ops, seq[i].slot, env.files[seq[i].file_idx].path) == Z63_IPU_OK);
        assert(env.lock_ok_calls == env.unlock_calls);
        assert(env.clean_calls == 1u);
        assert(env.last_clean_va <= pay_va);
        assert(env.last_clean_va + env.last_clean_len >= pay_va + sp->plen);

        const uint8_t *slot_pay = env.pool + (pay_va - MOCK_POOL_BASE);
        const uint8_t *file_pay = env.files[seq[i].file_idx].data + Z63_IPU_Z8M1_HDR_BYTES;
        assert(memcmp(slot_pay, file_pay, sp->plen) == 0);
        assert(z63_ipu_detect_slot(&ops, seq[i].slot, 0) == seq[i].exp_state);
    }

    /* Custom CRC detection (Bird v4) + stack fallback & tiny unaligned read chunks (<64B) */
    env.deny_alloc = 1;
    env.cap_chunk = 37;
    assert(z63_ipu_apply_file(&ops, Z63_IPU_SLOT_BIRD, env.files[fi_v4].path) == Z63_IPU_OK);
    assert(z63_ipu_detect_slot(&ops, Z63_IPU_SLOT_BIRD, &crc) == Z63_IPU_STATE_CUSTOM);
    assert(crc == 0xCAFEBABEu);
    env.deny_alloc = 0;
    env.cap_chunk = 0;

    /* Restore single slot then restore all remaining */
    assert(z63_ipu_restore_stock(&ops, Z63_IPU_SLOT_PEOPLE) == Z63_IPU_OK);
    assert(z63_ipu_detect_slot(&ops, Z63_IPU_SLOT_PEOPLE, 0) == Z63_IPU_STATE_STOCK);

    int restored = z63_ipu_restore_all_stock(&ops);
    assert(restored == 4);
    assert(z63_ipu_restore_all_stock(&ops) == 0);

    for (int s = 0; s < (int)Z63_IPU_SLOT_COUNT; s++) {
        const z63_ipu_spec_t *sp = z63_ipu_get_spec((z63_ipu_slot_t)s);
        const uint8_t *ram_pay = env.pool + MOCK_PCNNP_OFF + expected_slot_rel((z63_ipu_slot_t)s) + sp->hoff;
        const uint8_t *rom_pay = env.rom + (sp->stock_va - MOCK_ROM_BASE) + sp->hoff;
        assert(memcmp(ram_pay, rom_pay, sp->plen) == 0);
        assert(z63_ipu_detect_slot(&ops, (z63_ipu_slot_t)s, 0) == Z63_IPU_STATE_STOCK);
    }

    teardown_mock_env(&env);
    printf("  [OK] Full apply / detect / restore roundtrip (stack fallback + unaligned plen)\n");
}

static void test_atomicity_rollback_and_mutex(void)
{
    mock_env_t env;
    z63_ipu_ops_t ops;
    setup_mock_env(&env);
    init_env_ops(&env, &ops);

    const z63_ipu_spec_t *sp744 = z63_ipu_get_spec(Z63_IPU_SLOT_BIRD);
    uint8_t *ram_pay = env.pool + MOCK_PCNNP_OFF + expected_slot_rel(Z63_IPU_SLOT_BIRD) + sp744->hoff;
    const uint8_t *rom_pay = env.rom + (sp744->stock_va - MOCK_ROM_BASE) + sp744->hoff;

    /* 1. Missing file */
    assert(z63_ipu_apply_file(&ops, Z63_IPU_SLOT_BIRD, "MODELS/NO_SUCH.BIN") == Z63_IPU_ERR_IO);
    assert(env.write_calls == 0u);

    /* 2. Bad payload CRC */
    uint32_t f_crc = add_z8m1_vfile(&env, "MODELS/BAD_CRC.BIN", Z63_IPU_SLOT_BIRD,
                                    3u, sp744->alt_crc32, 0x19u);
    env.files[f_crc].data[1000] ^= 0x5Au;
    assert(z63_ipu_apply_file(&ops, Z63_IPU_SLOT_BIRD, "MODELS/BAD_CRC.BIN") == Z63_IPU_ERR_BAD_CRC);
    assert(env.write_calls == 0u);

    /* 3. Cmd16 mismatch */
    uint32_t f_cmd = add_z8m1_vfile(&env, "MODELS/BAD_CMD.BIN", Z63_IPU_SLOT_BIRD,
                                    3u, sp744->alt_crc32, 0x19u);
    env.files[f_cmd].data[Z63_IPU_Z8M1_HDR_BYTES + 4u] ^= 0xFFu;
    forge_crc32_tail(env.files[f_cmd].data + Z63_IPU_Z8M1_HDR_BYTES, sp744->plen, sp744->alt_crc32);
    assert(z63_ipu_apply_file(&ops, Z63_IPU_SLOT_BIRD, "MODELS/BAD_CMD.BIN") == Z63_IPU_ERR_CMD_MISMATCH);
    assert(env.write_calls == 0u);

    /* 4. Truncated & oversized */
    uint32_t f_good = add_z8m1_vfile(&env, "MODELS/GOOD.BIN", Z63_IPU_SLOT_BIRD,
                                     3u, sp744->alt_crc32, 0x88u);
    env.files[f_good].size -= 10u;
    assert(z63_ipu_apply_file(&ops, Z63_IPU_SLOT_BIRD, "MODELS/GOOD.BIN") == Z63_IPU_ERR_SHORT_READ);
    assert(env.write_calls == 0u);
    env.files[f_good].size += 10u;

    uint8_t *grown = (uint8_t *)realloc(env.files[f_good].data, env.files[f_good].size + 4u);
    assert(grown != NULL);
    env.files[f_good].data = grown;
    env.files[f_good].size += 1u;
    assert(z63_ipu_apply_file(&ops, Z63_IPU_SLOT_BIRD, "MODELS/GOOD.BIN") == Z63_IPU_ERR_BAD_HDR);
    assert(env.write_calls == 0u);
    env.files[f_good].size -= 1u;

    /* 5. Pass 2 read failure triggers automatic rollback to ROM stock */
    uint32_t expected_pass1_reads = 1u + (sp744->plen + Z63_IPU_DMA_BUF_BYTES - 1u) / Z63_IPU_DMA_BUF_BYTES + 1u;
    env.read_calls = 0u;
    env.fail_read_after = (int)expected_pass1_reads + 5; /* fail mid Pass 2! */
    assert(z63_ipu_apply_file(&ops, Z63_IPU_SLOT_BIRD, "MODELS/GOOD.BIN") == Z63_IPU_ERR_SHORT_READ);
    assert(env.write_calls > 0u);
    assert(env.lock_ok_calls == env.unlock_calls);
    assert(env.clean_calls >= 1u);
    assert(memcmp(ram_pay, rom_pay, sp744->plen) == 0);
    env.fail_read_after = 0;

    /* 6. Mutex continuously busy -> Z63_IPU_ERR_BUSY, zero RAM writes */
    env.write_calls = 0u;
    env.sleep_calls = 0u;
    env.force_lock_busy = 1;
    assert(z63_ipu_apply_file(&ops, Z63_IPU_SLOT_BIRD, "MODELS/GOOD.BIN") == Z63_IPU_ERR_BUSY);
    assert(env.write_calls == 0u);
    assert(env.sleep_calls == Z63_IPU_LOCK_RETRIES);
    assert(env.lock_ok_calls == env.unlock_calls);
    env.force_lock_busy = 0;

    /* 7. Mutex transient busy (3 retries) succeeds cleanly */
    env.busy_countdown = 3;
    assert(z63_ipu_apply_file(&ops, Z63_IPU_SLOT_BIRD, "MODELS/GOOD.BIN") == Z63_IPU_OK);
    assert(env.lock_ok_calls == env.unlock_calls);
    assert(z63_ipu_detect_slot(&ops, Z63_IPU_SLOT_BIRD, 0) == Z63_IPU_STATE_BIRD_V3);

    teardown_mock_env(&env);
    printf("  [OK] Pass-1 guard, Pass-2 rollback, mutex busy & retry checks\n");
}

static uint8_t *load_host_file(const char *path, uint32_t *out_sz)
{
    FILE *fp = fopen(path, "rb");
    assert(fp != NULL);
    fseek(fp, 0, SEEK_END);
    long sz = ftell(fp);
    assert(sz > 0);
    fseek(fp, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    assert(buf != NULL);
    size_t nr = fread(buf, 1u, (size_t)sz, fp);
    fclose(fp);
    assert(nr == (size_t)sz);
    *out_sz = (uint32_t)sz;
    return buf;
}

static void run_real_firmware_e2e(const char *eg_path, const char *models_dir)
{
    mock_env_t env;
    z63_ipu_ops_t ops;
    uint32_t fw_sz = 0u;
    uint8_t *fw = load_host_file(eg_path, &fw_sz);
    const uint64_t BASE = 0x40160000ULL;

    printf("=== Running Real Firmware + Models E2E Check ===\n");
    memset(&env, 0, sizeof(env));
    env.pool = (uint8_t *)calloc(1u, MOCK_POOL_SIZE);
    env.rom  = (uint8_t *)calloc(1u, MOCK_ROM_SIZE);
    assert(env.pool != NULL && env.rom != NULL);
    memcpy(env.rom, fw + (MOCK_ROM_BASE - BASE), MOCK_ROM_SIZE);
    free(fw);

    env.pool_base_reg = MOCK_POOL_BASE;
    env.desc_ptr_reg  = MOCK_DESC_VA;
    env.load_cnt_reg  = Z63_IPU_MIN_LOAD_COUNT;

    uint8_t *desc = env.pool + (MOCK_DESC_VA - MOCK_POOL_BASE);
    wr64(desc + 0x78u, MOCK_TBL_VA);
    wr32(desc + 0x80u, MOCK_PCNNP_OFF);
    wr32(desc + 0x88u, 10u);

    uint8_t *tbl = env.pool + (MOCK_TBL_VA - MOCK_POOL_BASE);
    for (int i = 0; i < 10; i++) {
        wr32(tbl + i * 16 + 0x0u, k_layout[i].id);
        wr32(tbl + i * 16 + 0x4u, 0u);
        wr32(tbl + i * 16 + 0x8u, k_layout[i].pool_rel);
        wr32(tbl + i * 16 + 0xCu, k_layout[i].span);
        if (k_layout[i].rom_va >= MOCK_ROM_BASE &&
            k_layout[i].rom_va + k_layout[i].hoff + k_layout[i].plen <= MOCK_ROM_END) {
            const uint8_t *src = env.rom + (k_layout[i].rom_va - MOCK_ROM_BASE);
            memcpy(env.pool + MOCK_PCNNP_OFF + k_layout[i].pool_rel,
                   src, k_layout[i].hoff + k_layout[i].plen);
        } else {
            uint8_t *ram_slot = env.pool + MOCK_PCNNP_OFF + k_layout[i].pool_rel;
            memcpy(ram_slot, "PCNNP\0\0\0", 8u);
            wr32(ram_slot + 0x08u, 72u);
            wr32(ram_slot + 0x18u, k_layout[i].hoff);
            wr32(ram_slot + 0x20u, k_layout[i].plen);
        }
    }

    init_env_ops(&env, &ops);
    for (int s = 0; s < (int)Z63_IPU_SLOT_COUNT; s++)
        assert(z63_ipu_detect_slot(&ops, (z63_ipu_slot_t)s, 0) == Z63_IPU_STATE_STOCK);

    const struct {
        z63_ipu_slot_t slot;
        const char *fname;
        int exp_state;
    } real_bins[] = {
        { Z63_IPU_SLOT_PEOPLE,   "PCNNP700.BIN",    Z63_IPU_STATE_OPT },
        { Z63_IPU_SLOT_ANIMAL,   "PCNNP740.BIN",    Z63_IPU_STATE_OPT },
        { Z63_IPU_SLOT_BIRD,     "PCNNP744_V2.BIN", Z63_IPU_STATE_BIRD_V2 },
        { Z63_IPU_SLOT_BIRD,     "PCNNP744_V3.BIN", Z63_IPU_STATE_BIRD_V3 },
        { Z63_IPU_SLOT_VEHICLE,  "PCNNP750.BIN",    Z63_IPU_STATE_OPT },
        { Z63_IPU_SLOT_AIRPLANE, "PCNNP754.BIN",    Z63_IPU_STATE_OPT },
    };

    for (size_t i = 0u; i < sizeof(real_bins) / sizeof(real_bins[0]); i++) {
        char fpath[512];
        snprintf(fpath, sizeof(fpath), "%s/%s", models_dir, real_bins[i].fname);
        uint32_t fsz = 0u;
        uint8_t *fdata = load_host_file(fpath, &fsz);
        uint32_t fi = env.nfiles++;
        snprintf(env.files[fi].path, sizeof(env.files[fi].path), "%s", real_bins[i].fname);
        env.files[fi].data = fdata;
        env.files[fi].size = fsz;

        int rc = z63_ipu_apply_file(&ops, real_bins[i].slot, real_bins[i].fname);
        assert(rc == Z63_IPU_OK);
        uint32_t dcrc = 0u;
        int st = z63_ipu_detect_slot(&ops, real_bins[i].slot, &dcrc);
        assert(st == real_bins[i].exp_state);
        printf("  [OK] %s -> state=%d crc32=0x%08X\n", real_bins[i].fname, st, dcrc);
    }

    assert(z63_ipu_restore_all_stock(&ops) == 5);
    for (int s = 0; s < (int)Z63_IPU_SLOT_COUNT; s++)
        assert(z63_ipu_detect_slot(&ops, (z63_ipu_slot_t)s, 0) == Z63_IPU_STATE_STOCK);

    teardown_mock_env(&env);
    printf("=== Real Firmware + Models E2E PASSED ===\n");
}

int main(int argc, char **argv)
{
    printf("=== Z63-Ultra IPU Models Tests ===\n");
    test_z8m1_headers_and_crc32();
    test_pool_resolution_guards();
    test_apply_detect_restore_roundtrip();
    test_atomicity_rollback_and_mutex();
    if (argc >= 3)
        run_real_firmware_e2e(argv[1], argv[2]);
    printf("ALL IPU MODEL TESTS PASSED.\n");
    return 0;
}
