#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "../core/r3d_ne/r3d_ne.h"
#include "../core/h265_log3g10/h265_log3g10.h"
#include "../core/nraw_codec_tiers/nraw_codec_tiers.h"
#include "../include/z63_fw_addrs.h"

/* Sparse mock memory covering all C2.01 hook sites, source tables, and W2 caves. */
#define MAX_RANGES 64

typedef struct mem_range {
    uint64_t base;
    uint32_t size;
    uint8_t  data[0x1000];
} mem_range_t;

typedef struct mock_fw {
    mem_range_t ranges[MAX_RANGES];
    uint32_t    nranges;
    uint32_t    patch32_calls;
    uint32_t    patch_block_calls;
    uint32_t    r3d_cave_read32_calls;
    uint32_t    log3g10_cave_read32_calls;
    uint32_t    r3d_cave_reads_before_patch;
    uint32_t    log3g10_cave_reads_before_patch;
} mock_fw_t;

static void add_range(mock_fw_t *fw, uint64_t base, uint32_t size)
{
    assert(fw->nranges < MAX_RANGES);
    assert(size <= sizeof(fw->ranges[0].data));
    fw->ranges[fw->nranges].base = base;
    fw->ranges[fw->nranges].size = size;
    memset(fw->ranges[fw->nranges].data, 0, size);
    fw->nranges++;
}

static uint8_t *find_ptr(mock_fw_t *fw, uint64_t va, uint32_t access_len)
{
    uint32_t i;
    for (i = 0u; i < fw->nranges; i++) {
        uint64_t lo = fw->ranges[i].base;
        uint64_t hi = lo + fw->ranges[i].size;
        if (va >= lo && (va + access_len) <= hi)
            return fw->ranges[i].data + (va - lo);
    }
    return NULL;
}

static uint32_t mock_read32(void *ctx, uint64_t va)
{
    mock_fw_t *fw = (mock_fw_t *)ctx;
    uint8_t *p = find_ptr(fw, va, 4u);
    assert(p != NULL);
    if ((va + 4ULL) > Z63_VA_R3D_CAVE && va < (Z63_VA_R3D_CAVE + 0x1000ULL))
        fw->r3d_cave_read32_calls++;
    if ((va + 4ULL) > Z63_VA_LOG3G10_CAVE && va < (Z63_VA_LOG3G10_CAVE + 0x1000ULL))
        fw->log3g10_cave_read32_calls++;
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void ensure_page(mock_fw_t *fw, uint64_t va)
{
    uint64_t page = va & ~0xFFFULL;
    uint32_t i;
    for (i = 0u; i < fw->nranges; i++) {
        if (fw->ranges[i].base == page)
            return;
    }
    add_range(fw, page, 0x1000u);
}

static void write_u32_raw(mock_fw_t *fw, uint64_t va, uint32_t v)
{
    uint8_t *p;
    ensure_page(fw, va);
    p = find_ptr(fw, va, 4u);
    assert(p != NULL);
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static int32_t mock_patch32(void *ctx, uint64_t va, uint32_t insn)
{
    mock_fw_t *fw = (mock_fw_t *)ctx;
    uint8_t *p = find_ptr(fw, va, 4u);
    assert(p != NULL);
    p[0] = (uint8_t)(insn & 0xFFu);
    p[1] = (uint8_t)((insn >> 8) & 0xFFu);
    p[2] = (uint8_t)((insn >> 16) & 0xFFu);
    p[3] = (uint8_t)((insn >> 24) & 0xFFu);
    fw->patch32_calls++;
    return 0;
}

static int32_t mock_patch_block(void *ctx, uint64_t va, const void *bytes, uint32_t len)
{
    mock_fw_t *fw = (mock_fw_t *)ctx;
    uint8_t *p = find_ptr(fw, va, len);
    assert(p != NULL);
    if ((va + (uint64_t)len) > Z63_VA_R3D_CAVE && va < (Z63_VA_R3D_CAVE + 0x1000ULL) &&
        fw->r3d_cave_reads_before_patch == UINT32_MAX) {
        fw->r3d_cave_reads_before_patch = fw->r3d_cave_read32_calls;
    }
    if ((va + (uint64_t)len) > Z63_VA_LOG3G10_CAVE && va < (Z63_VA_LOG3G10_CAVE + 0x1000ULL) &&
        fw->log3g10_cave_reads_before_patch == UINT32_MAX) {
        fw->log3g10_cave_reads_before_patch = fw->log3g10_cave_read32_calls;
    }
    memcpy(p, bytes, len);
    fw->patch_block_calls++;
    return 0;
}

/* Fill a 4-byte aligned virtual address range in mock memory with a repeated 32-bit word. */
static void fill_u32_range(mock_fw_t *fw, uint64_t base, uint32_t size, uint32_t val)
{
    assert((size & 3u) == 0u);
    for (uint32_t i = 0u; i < size; i += 4u)
        write_u32_raw(fw, base + i, val);
}

/* Assert that every 32-bit word in a W2 cave range has been cleared to zero. */
static void assert_range_zero(mock_fw_t *fw, uint64_t base, uint32_t size)
{
    assert((size & 3u) == 0u);
    for (uint32_t i = 0u; i < size; i += 4u)
        assert(mock_read32(fw, base + i) == 0u);
}

typedef int (*tier2_detect_fn)(const z63_mem_io_t *io);
typedef int (*tier2_apply_fn)(const z63_mem_io_t *io, int enable);

/* Verify hooked cave tamper rejects detect/apply, then cleanly restores and zeroes cave. */
static void verify_cave_tamper_and_disarm(mock_fw_t *fw,
                                          const z63_mem_io_t *io,
                                          uint64_t cave_base,
                                          uint32_t cave_size,
                                          tier2_detect_fn detect_fn,
                                          tier2_apply_fn apply_fn)
{
    uint64_t target_va = cave_base + 0x10u;
    uint32_t saved = mock_read32(fw, target_va);

    assert(saved != 0xBAD00001U);
    write_u32_raw(fw, target_va, 0xBAD00001U);
    assert(detect_fn(io) == -1);
    assert(apply_fn(io, 0) == -1);
    assert(apply_fn(io, 1) == -1);

    write_u32_raw(fw, target_va, saved);
    assert(apply_fn(io, 0) == 0);
    assert(detect_fn(io) == 0);
    assert_range_zero(fw, cave_base, cave_size);
}

static void init_stock_c201_mock(mock_fw_t *fw)
{
    uint8_t *p;
    memset(fw, 0, sizeof(*fw));
    fw->r3d_cave_reads_before_patch = UINT32_MAX;
    fw->log3g10_cave_reads_before_patch = UINT32_MAX;

    /* W2 Caves (full 4 KiB pages for R3D NE & Log3G10, zeroed in stock) */
    add_range(fw, Z63_VA_R3D_CAVE, 0x1000u);
    add_range(fw, Z63_VA_LOG3G10_CAVE, 0x1000u);
    add_range(fw, Z63_VA_NRAW_TIER_CAVE, Z63_NRAW_TIER_CAVE_SIZE);

    /* Read-only tables referenced by caves */
    add_range(fw, Z63_VA_R3D_TEMPLATE_NRAW, 0x80u);
    p = find_ptr(fw, Z63_VA_R3D_TEMPLATE_NRAW, 0x56u);
    memcpy(p + 4, "NRAW", 4u);

    add_range(fw, Z63_VA_R3D_NAME_TABLE, 0x80u);
    p = find_ptr(fw, Z63_VA_R3D_NAME_TABLE, 7u * 16u);
    for (uint32_t i = 0u; i < 7u; i++) {
        p[i * 16u] = (uint8_t)i;
        p[i * 16u + 8u] = 0xAAu;
    }

    add_range(fw, Z63_VA_LOG3G10_TPL_NLOG, 0x120u);
    p = find_ptr(fw, Z63_VA_LOG3G10_TPL_NLOG, 0x110u);
    p[0] = 0x01u;
    p[1] = 0x80u;
    memcpy(p + 8, "N-LOG", 6u);

    /* Exact C2.01 stock words (auto-allocates 4 KiB mock pages) */
    write_u32_raw(fw, Z63_VA_R3D_NAME_PTR_BLK + 0u,  0xD2940C15U);
    write_u32_raw(fw, Z63_VA_R3D_NAME_PTR_BLK + 8u,  0xF2A88115U);
    write_u32_raw(fw, Z63_VA_R3D_NAME_PTR_BLK + 16u, 0xF2C00015U);
    write_u32_raw(fw, Z63_VA_R3D_NAME_PTR_BLK + 24u, 0xF2E00015U);
    write_u32_raw(fw, Z63_VA_R3D_NAME_COUNT,        0x528000E1U);
    write_u32_raw(fw, Z63_VA_R3D_MENU_COND,         0x7100091FU);
    write_u32_raw(fw, Z63_VA_R3D_SETTER_CMP1,       0x7100181FU);
    write_u32_raw(fw, Z63_VA_R3D_SETTER_CMP2,       0x71001C1FU);
    write_u32_raw(fw, Z63_VA_R3D_TENC_ENTRY,        0xF9452C08U);
    write_u32_raw(fw, Z63_VA_R3D_APP1_BOUND,        0x71001ADFU);
    write_u32_raw(fw, Z63_VA_R3D_APP1_LDR,          0xB876D908U);
    write_u32_raw(fw, Z63_VA_R3D_APP2_BOUND,        0x71001D1FU);
    write_u32_raw(fw, Z63_VA_R3D_APP2_LDR,          0xB8687939U);
    write_u32_raw(fw, Z63_VA_R3D_APPD_BOUND,        0x7100191FU);
    write_u32_raw(fw, Z63_VA_R3D_APPD_LDRB,         0x3868692BU);
    write_u32_raw(fw, Z63_VA_R3D_SVC_PATCH,         0x350015C8U);
    write_u32_raw(fw, Z63_VA_R3D_WRITER_GATE,       0x7100093FU);
    write_u32_raw(fw, Z63_VA_R3D_WRITER_TPL_BLK + 0u,  0xD282B201U);
    write_u32_raw(fw, Z63_VA_R3D_WRITER_TPL_BLK + 4u,  0xF2A856E1U);
    write_u32_raw(fw, Z63_VA_R3D_WRITER_TPL_BLK + 8u,  0xF2C00001U);
    write_u32_raw(fw, Z63_VA_R3D_WRITER_TPL_BLK + 12u, 0xF2E00001U);
    write_u32_raw(fw, Z63_VA_R3D_CONT_BOUND,        0x7100111FU);
    write_u32_raw(fw, Z63_VA_R3D_CONT_LDRB,         0x3868692BU);
    write_u32_raw(fw, Z63_VA_R3D_DCF_ENTRY,         0x7100301FU);
    write_u32_raw(fw, Z63_VA_R3D_FOURCC_BEQ,        0x54000220U);

    write_u32_raw(fw, Z63_VA_LOG3G10_TONE_SITE + 0u, 0x7100091FU);
    write_u32_raw(fw, Z63_VA_LOG3G10_TONE_SITE + 4u, 0x9A890179U);
    write_u32_raw(fw, Z63_VA_LOG3G10_MAP_ENTRY,      0x12003C08U);
    write_u32_raw(fw, Z63_VA_LOG3G10_TPL_SITE + 0u,  0x7107D41FU);
    write_u32_raw(fw, Z63_VA_LOG3G10_TPL_SITE + 4u,  0x540000A1U);
    write_u32_raw(fw, Z63_VA_LOG3G10_E4084_ENTRY,    0x12003C08U);
    write_u32_raw(fw, Z63_VA_LOG3G10_E2BE8_ENTRY,    0x12003C08U);
    write_u32_raw(fw, Z63_VA_LOG3G10_CURVE_ENTRY,    0xA9BD5FFEU);
    write_u32_raw(fw, Z63_VA_LOG3G10_COLR_LEN,       0xB40000E0U);
    write_u32_raw(fw, Z63_VA_LOG3G10_COLR_PAY,       0xF81E0FFEU);

    write_u32_raw(fw, Z63_VA_NRAW_FACTOR_MOV,        0x52800049U);
    write_u32_raw(fw, Z63_VA_NRAW_ROW_STR,           0xF9000A68U);
}

int main(void)
{
    mock_fw_t fw;
    z63_mem_io_t io = {
        .read16      = NULL,
        .write16     = NULL,
        .read32      = mock_read32,
        .patch32     = mock_patch32,
        .patch_block = mock_patch_block,
        .read64      = NULL,
        .write64     = NULL,
        .ctx         = &fw
    };
    const uint8_t *p;

    init_stock_c201_mock(&fw);

    /* 1. R3D NE full cycle */
    assert(z63_r3d_ne_detect_io(&io) == 0);
    assert(z63_r3d_ne_apply_io(&io, 1) == 0);
    assert(z63_r3d_ne_detect_io(&io) == 1);
    p = find_ptr(&fw, Z63_VA_R3D_CAVE, Z63_R3D_CAVE_SIZE);
    {
        uint32_t off;
        int seen_def3 = 0, seen_svc_nraw = 0, seen_svc_skip = 0, seen_fourcc_nraw = 0;
        for (off = 0u; off < 0x280u; off += 4u) {
            uint32_t insn = (uint32_t)p[off] | ((uint32_t)p[off + 1u] << 8) |
                            ((uint32_t)p[off + 2u] << 16) | ((uint32_t)p[off + 3u] << 24);
            uint64_t pc = Z63_VA_R3D_CAVE + off;
            /* 19-bit conditional branches (b.cond / cbz / cbnz): target MUST stay inside cave */
            if ((insn & 0xFF000000U) == 0x54000000U || (insn & 0x7E000000U) == 0x34000000U) {
                int64_t imm19 = (int64_t)((insn >> 5) & 0x7FFFFU);
                uint64_t tgt;
                if (imm19 & 0x40000LL)
                    imm19 -= 0x80000LL;
                tgt = (uint64_t)((int64_t)pc + imm19 * 4LL);
                assert(tgt >= Z63_VA_R3D_CAVE && tgt < (Z63_VA_R3D_CAVE + 0x280ULL));
            } else if ((insn & 0xFC000000U) == 0x14000000U) {
                int64_t imm26 = (int64_t)(insn & 0x03FFFFFFU);
                uint64_t tgt;
                if (imm26 & 0x02000000LL)
                    imm26 -= 0x04000000LL;
                tgt = (uint64_t)((int64_t)pc + imm26 * 4LL);
                if (tgt == Z63_VA_R3D_TENC_DEF3) seen_def3++;
                else if (tgt == Z63_VA_R3D_SVC_NRAW) seen_svc_nraw++;
                else if (tgt == Z63_VA_R3D_SVC_SKIP) seen_svc_skip++;
                else if (tgt == Z63_VA_R3D_FOURCC_NRAW) seen_fourcc_nraw++;
            }
        }
        assert(seen_def3 == 1 && seen_svc_nraw == 1 && seen_svc_skip == 1 && seen_fourcc_nraw == 1);
    }
    assert(memcmp(p + 0x284u, "NR3D", 4u) == 0);
    assert(memcmp(p + 0x380u, "R3D NE\0", 7u) == 0);
    assert(memcmp(p + 0x388u, "R3D\0", 4u) == 0);
    /* Idempotent re-apply */
    fw.patch32_calls = 0;
    fw.patch_block_calls = 0;
    assert(z63_r3d_ne_apply_io(&io, 1) == 0);
    assert(fw.patch32_calls == 0u && fw.patch_block_calls == 0u);

    /* 2. H.265 Log3G10 simultaneous activation + cave checks */
    assert(z63_log3g10_detect_io(&io) == 0);
    assert(z63_log3g10_apply_io(&io, 1) == 0);
    assert(z63_log3g10_detect_io(&io) == 1);
    p = find_ptr(&fw, Z63_VA_LOG3G10_CAVE, Z63_LOG3G10_CAVE_SIZE);
    assert(p[0x400u] == 0x03u && p[0x401u] == 0x80u);
    assert(memcmp(p + 0x408u, "RWGLOG3G10\0", 11u) == 0);
    assert(((uint16_t)p[0x600u] | ((uint16_t)p[0x601u] << 8)) == 3000u);
    assert(((uint16_t)p[0x600u + 114u * 2u] | ((uint16_t)p[0x600u + 114u * 2u + 1u] << 8)) == 14008u);
    assert(((uint16_t)p[0x600u + 228u * 2u] | ((uint16_t)p[0x600u + 228u * 2u + 1u] << 8)) == 16169u);

    /* 3. N-RAW codec tiers composed alongside R3D NE + Log3G10 */
    assert(z63_nraw_tier_detect_io(&io) == Z63_NRAW_TIER_STOCK);
    assert(z63_nraw_tier_apply_io(&io, Z63_NRAW_TIER_40_25) == 0);
    assert(z63_nraw_tier_detect_io(&io) == Z63_NRAW_TIER_40_25);
    assert(z63_nraw_tier_apply_io(&io, Z63_NRAW_TIER_70_30) == 0);
    assert(z63_nraw_tier_detect_io(&io) == Z63_NRAW_TIER_70_30);
    assert(z63_nraw_tier_apply_io(&io, Z63_NRAW_TIER_25_15) == 0);
    assert(z63_nraw_tier_detect_io(&io) == Z63_NRAW_TIER_25_15);

    /* R3D NE + Log3G10 still healthy with N-RAW tiers active */
    assert(z63_r3d_ne_detect_io(&io) == 1);
    assert(z63_log3g10_detect_io(&io) == 1);

    /* 4. Independent clean disarm in reverse/mixed order */
    assert(z63_nraw_tier_apply_io(&io, Z63_NRAW_TIER_STOCK) == 0);
    assert(z63_nraw_tier_detect_io(&io) == Z63_NRAW_TIER_STOCK);
    assert(z63_r3d_ne_detect_io(&io) == 1);

    assert(z63_r3d_ne_apply_io(&io, 0) == 0);
    assert(z63_r3d_ne_detect_io(&io) == 0);
    assert(z63_log3g10_detect_io(&io) == 1);

    assert(z63_log3g10_apply_io(&io, 0) == 0);
    assert(z63_log3g10_detect_io(&io) == 0);

    /* Verify all 3 caves zeroed back */
    assert_range_zero(&fw, Z63_VA_R3D_CAVE, Z63_R3D_CAVE_SIZE);
    assert_range_zero(&fw, Z63_VA_LOG3G10_CAVE, Z63_LOG3G10_CAVE_SIZE);
    assert_range_zero(&fw, Z63_VA_NRAW_TIER_CAVE, Z63_NRAW_TIER_CAVE_SIZE);

    /* 5. Uninitialized LPDDR W2 cave fill (0xFFEFFFF7, full 0x1000 pages) while unhooked:
     *    detect MUST report OFF, and apply(1) MUST NOT read W2 caves before patch_block. */
    fill_u32_range(&fw, Z63_VA_R3D_CAVE, 0x1000u, 0xFFEFFFF7U);
    fill_u32_range(&fw, Z63_VA_LOG3G10_CAVE, 0x1000u, 0xFFEFFFF7U);
    fill_u32_range(&fw, Z63_VA_NRAW_TIER_CAVE, Z63_NRAW_TIER_CAVE_SIZE, 0xFFEFFFF7U);
    assert(z63_r3d_ne_detect_io(&io) == 0);
    assert(z63_log3g10_detect_io(&io) == 0);
    assert(z63_nraw_tier_detect_io(&io) == Z63_NRAW_TIER_STOCK);

    fw.r3d_cave_read32_calls = 0u;
    fw.log3g10_cave_read32_calls = 0u;
    fw.r3d_cave_reads_before_patch = UINT32_MAX;
    fw.log3g10_cave_reads_before_patch = UINT32_MAX;
    fw.patch_block_calls = 0u;
    assert(z63_r3d_ne_apply_io(&io, 1) == 0);
    assert(fw.patch_block_calls == 1u);
    assert(fw.r3d_cave_reads_before_patch == 0u);
    assert(fw.r3d_cave_read32_calls == 0u);
    assert(z63_log3g10_apply_io(&io, 1) == 0);
    assert(fw.patch_block_calls == 2u);
    assert(fw.log3g10_cave_reads_before_patch == 0u);
    assert(fw.log3g10_cave_read32_calls == 0u);
    assert(fw.r3d_cave_read32_calls == 0u);
    assert(z63_nraw_tier_apply_io(&io, Z63_NRAW_TIER_50_25) == 0);
    assert(z63_r3d_ne_detect_io(&io) == 1);
    assert(z63_log3g10_detect_io(&io) == 1);
    assert(z63_nraw_tier_detect_io(&io) == Z63_NRAW_TIER_50_25);

    /* 6. Corrupt cave while hooked -> MUST reject detect & apply, restore word and disarm cleanly */
    verify_cave_tamper_and_disarm(&fw, &io, Z63_VA_R3D_CAVE, Z63_R3D_CAVE_SIZE,
                                  z63_r3d_ne_detect_io, z63_r3d_ne_apply_io);
    verify_cave_tamper_and_disarm(&fw, &io, Z63_VA_LOG3G10_CAVE, Z63_LOG3G10_CAVE_SIZE,
                                  z63_log3g10_detect_io, z63_log3g10_apply_io);
    assert(z63_nraw_tier_apply_io(&io, Z63_NRAW_TIER_STOCK) == 0);
    assert(z63_nraw_tier_detect_io(&io) == Z63_NRAW_TIER_STOCK);
    assert_range_zero(&fw, Z63_VA_NRAW_TIER_CAVE, Z63_NRAW_TIER_CAVE_SIZE);

    /* 7. Foreign hook protection */
    write_u32_raw(&fw, Z63_VA_NRAW_ROW_STR, 0xD503201FU);
    assert(z63_nraw_tier_detect_io(&io) == -1);
    assert(z63_nraw_tier_apply_io(&io, Z63_NRAW_TIER_50_25) == -1);

    printf("test_tier2_modules: all assertions passed.\n");
    return 0;
}
