#include "nraw_codec_tiers.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"

#define NRAW_TIER_CAVE_BASE Z63_VA_NRAW_TIER_CAVE
#define NRAW_STUB_FACTOR    (NRAW_TIER_CAVE_BASE + 0x000ULL)
#define NRAW_STUB_BPS       (NRAW_TIER_CAVE_BASE + 0x040ULL)
#define NRAW_META_VA        (NRAW_TIER_CAVE_BASE + 0x3F0ULL)
#define NRAW_META_MAGIC     0x5457524EU /* "NRWT" */

typedef struct tier_spec {
    uint8_t high_idx;
    uint8_t norm_idx;
    uint8_t high_factor;
    uint8_t norm_factor;
} tier_spec_t;

/* Nikon TENC factor table @ 0x4550153C: [10,20,30,40,50,60,70,15,25] */
static int spec_for_mode(z63_nraw_tier_mode_t mode, tier_spec_t *out)
{
    switch (mode) {
    case Z63_NRAW_TIER_STOCK:
        *out = (tier_spec_t){2u, 7u, 30u, 15u};
        return 0;
    case Z63_NRAW_TIER_40_25:
        *out = (tier_spec_t){3u, 8u, 40u, 25u};
        return 0;
    case Z63_NRAW_TIER_50_25:
        *out = (tier_spec_t){4u, 8u, 50u, 25u};
        return 0;
    case Z63_NRAW_TIER_60_30:
        *out = (tier_spec_t){5u, 2u, 60u, 30u};
        return 0;
    case Z63_NRAW_TIER_70_30:
        *out = (tier_spec_t){6u, 2u, 70u, 30u};
        return 0;
    case Z63_NRAW_TIER_25_15:
        *out = (tier_spec_t){8u, 7u, 25u, 15u};
        return 0;
    default:
        return -1;
    }
}

static void wr32_le(uint8_t *dst, uint32_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void fill_slots(z63_a64_word_slot_t s[2])
{
    s[0] = (z63_a64_word_slot_t){
        Z63_VA_NRAW_FACTOR_MOV,
        0x52800049U, /* mov w9, #2 */
        a64_b(Z63_VA_NRAW_FACTOR_MOV, NRAW_STUB_FACTOR)
    };
    s[1] = (z63_a64_word_slot_t){
        Z63_VA_NRAW_ROW_STR,
        0xF9000A68U, /* str x8, [x19, #0x10] */
        a64_b(Z63_VA_NRAW_ROW_STR, NRAW_STUB_BPS)
    };
}

static void build_cave(z63_nraw_tier_mode_t mode, const tier_spec_t *sp,
                       uint8_t cave[Z63_NRAW_TIER_CAVE_SIZE])
{
    uint32_t w[48];
    a64_buf_t b;
    uint32_t i;
    uint32_t br_hi, b_calc, b_done1, b_done2;

    for (i = 0u; i < Z63_NRAW_TIER_CAVE_SIZE; i++)
        cave[i] = 0u;

    /* STUB_FACTOR @ +0x000: w8 == 1 -> high_idx, else norm_idx */
    a64_init_buf(&b, w, NRAW_STUB_FACTOR);
    a64_emit(&b, a64_movz(9u, sp->high_idx, 0u, 0u));
    a64_emit(&b, a64_cmp_imm(8u, 1u));
    a64_emit(&b, a64_movz(8u, sp->norm_idx, 0u, 0u));
    a64_emit(&b, a64_csel(0u, 9u, 8u, Z63_CC_EQ));
    a64_emit(&b, Z63_A64_RET);
    a64_flush_buf(&b, cave, 0x000u);

    /*
     * STUB_BPS @ +0x040:
     *   Entry from 0x40D2225C (nraw_row_copy):
     *     [sp, #0xC] = row idx (0..45)
     *     x19        = out_row (w/h/fn/fd/flags already stored)
     *     x8         = stock bps (0 if unused slot)
     */
    a64_init_buf(&b, w, NRAW_STUB_BPS);
    b_done1 = a64_emit(&b, 0u);                         /* cbz x8, done */
    a64_emit(&b, a64_ldr_w(9u, 31u, 0xCu));             /* ldr w9, [sp, #0xc] */
    a64_emit(&b, a64_cmp_imm(9u, 23u));
    br_hi = a64_emit(&b, 0u);                           /* b.cc high_path (idx < 23) */
    a64_emit(&b, a64_sub_imm(10u, 9u, 23u, 0u));        /* h_idx = idx - 23 */
    a64_emit(&b, a64_mov_reg(11u, 9u, 0u));             /* n_idx = idx */
    a64_emit(&b, a64_movz(12u, sp->norm_factor, 0u, 0u));
    b_calc = a64_emit(&b, 0u);                          /* b calc_bps */

    a64_patch_bcond_here(&b, br_hi, Z63_CC_CC);
    a64_emit(&b, a64_mov_reg(10u, 9u, 0u));             /* h_idx = idx */
    a64_emit(&b, a64_add_imm(11u, 9u, 23u, 0u));        /* n_idx = idx + 23 */
    a64_emit(&b, a64_movz(12u, sp->high_factor, 0u, 0u));

    a64_patch_b_here(&b, b_calc);
    a64_buf_mov64(&b, 13u, Z63_VA_NRAW_ROW_TABLE);
    a64_emit(&b, a64_movz(14u, 24u, 0u, 0u));
    a64_emit(&b, a64_mul(10u, 10u, 14u, 1u));
    a64_emit(&b, a64_mul(11u, 11u, 14u, 1u));
    a64_emit(&b, a64_add_reg(10u, 13u, 10u, 1u));
    a64_emit(&b, a64_add_reg(11u, 13u, 11u, 1u));
    a64_emit(&b, a64_ldr_x(10u, 10u, 0x10u));           /* high_bps */
    a64_emit(&b, a64_ldr_x(11u, 11u, 0x10u));           /* norm_bps */
    a64_emit(&b, 0xEB0B015FU);                          /* cmp x10, x11 */
    b_done2 = a64_emit(&b, 0u);                         /* b.cc done */
    a64_emit(&b, a64_sub_reg(14u, 10u, 11u, 1u));       /* delta15 = high_bps - norm_bps */
    a64_emit(&b, a64_sub_imm(12u, 12u, 15u, 0u));       /* factor - 15 */
    a64_emit(&b, a64_mul(14u, 14u, 12u, 1u));           /* delta15 * (factor - 15) */
    a64_emit(&b, a64_movz(15u, 15u, 0u, 1u));
    a64_emit(&b, a64_udiv(14u, 14u, 15u, 1u));
    a64_emit(&b, a64_add_reg(8u, 11u, 14u, 1u));        /* bps = norm_bps + scaled_delta */

    a64_patch_cbzx_here(&b, b_done1, 8u);
    a64_patch_bcond_here(&b, b_done2, Z63_CC_CC);
    a64_emit(&b, a64_str_x(8u, 19u, 0x10u));
    a64_emit_b(&b, Z63_VA_NRAW_ROW_EPILOG);
    a64_flush_buf(&b, cave, 0x040u);

    /* Metadata tag @ +0x3F0 */
    wr32_le(cave + 0x3F0u, NRAW_META_MAGIC);
    wr32_le(cave + 0x3F4u, (uint32_t)mode);
    cave[0x3F8u] = sp->high_factor;
    cave[0x3F9u] = sp->norm_factor;
    cave[0x3FAu] = sp->high_idx;
    cave[0x3FBu] = sp->norm_idx;
}

int z63_nraw_tier_detect_io(const z63_mem_io_t *io)
{
    z63_a64_word_slot_t slots[2];
    int slot_state;
    uint32_t magic, mode_val;
    tier_spec_t sp;
    uint8_t cave[Z63_NRAW_TIER_CAVE_SIZE];
    int all_e = 0;

    if (!io || !io->read32)
        return -1;
    fill_slots(slots);
    slot_state = z63_a64_inspect_slots(io, slots, 2u);
    if (slot_state < 0 || slot_state == 2)
        return -1;

    if (slot_state == 0)
        return (int)Z63_NRAW_TIER_STOCK;

    magic = io->read32(io->ctx, NRAW_META_VA);
    mode_val = io->read32(io->ctx, NRAW_META_VA + 4u);
    if (magic != NRAW_META_MAGIC || mode_val == 0u || mode_val > (uint32_t)Z63_NRAW_TIER_25_15)
        return -1;
    if (spec_for_mode((z63_nraw_tier_mode_t)mode_val, &sp) != 0)
        return -1;
    build_cave((z63_nraw_tier_mode_t)mode_val, &sp, cave);
    if (z63_a64_range_matches_zero_or_bytes(io, NRAW_TIER_CAVE_BASE, cave,
                                            Z63_NRAW_TIER_CAVE_SIZE, NULL, &all_e) != 0)
        return -1;
    return all_e ? (int)mode_val : -1;
}

int z63_nraw_tier_apply_io(const z63_mem_io_t *io, z63_nraw_tier_mode_t mode)
{
    z63_a64_word_slot_t slots[2];
    tier_spec_t sp;
    uint8_t cave[Z63_NRAW_TIER_CAVE_SIZE];
    int cur;
    int32_t rc;

    if (!io || !io->read32 || !io->patch32 || !io->patch_block)
        return -1;
    if (spec_for_mode(mode, &sp) != 0)
        return -1;

    fill_slots(slots);
    cur = z63_nraw_tier_detect_io(io);
    if (cur < 0)
        return -1;
    if (cur == (int)mode)
        return 0;

    if (mode == Z63_NRAW_TIER_STOCK) {
        int wr = z63_a64_write_slots(io, slots, 2u, 0);
        if (wr != 0)
            return wr;
        return z63_a64_zero_range(io, NRAW_TIER_CAVE_BASE, Z63_NRAW_TIER_CAVE_SIZE);
    }

    build_cave(mode, &sp, cave);
    if (cur != (int)Z63_NRAW_TIER_STOCK) {
        /* Switching live mode cleanly: disarm hooks to stock first before rewriting W2 stubs */
        int wr = z63_a64_write_slots(io, slots, 2u, 0);
        if (wr != 0)
            return wr;
    }

    rc = io->patch_block(io->ctx, NRAW_TIER_CAVE_BASE, cave, Z63_NRAW_TIER_CAVE_SIZE);
    if (rc != 0)
        return (int)rc;
    return z63_a64_write_slots(io, slots, 2u, 1);
}
