#include "nraw_crop.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"

#define NRAW_CROP_BASE  Z63_VA_NRAW_CROP_CAVE
#define NRAW_CROP_STUB  (NRAW_CROP_BASE + 0x000ULL)
#define NRAW_CROP_META  (NRAW_CROP_BASE + 0x3F0ULL)
#define NRAW_CROP_MAGIC 0x5052434EU /* "NCRP" */

static int ratio_for_mode(z63_nraw_crop_mode_t mode, uint32_t *out_num, uint32_t *out_den)
{
    switch (mode) {
    case Z63_NRAW_CROP_STOCK: *out_num = 16u;  *out_den = 9u;   return 0;
    case Z63_NRAW_CROP_239:   *out_num = 239u; *out_den = 100u; return 0;
    case Z63_NRAW_CROP_185:   *out_num = 185u; *out_den = 100u; return 0;
    case Z63_NRAW_CROP_4_3:   *out_num = 4u;   *out_den = 3u;   return 0;
    case Z63_NRAW_CROP_1_1:   *out_num = 1u;   *out_den = 1u;   return 0;
    default:                  return -1;
    }
}

static void wr32_le(uint8_t *dst, uint32_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void fill_slots(z63_a64_word_slot_t s[1])
{
    /* 0x40D22258: stock stp x9, x10, [x19] (0xA9002A69) -> branch to STUB */
    s[0] = (z63_a64_word_slot_t){
        Z63_VA_NRAW_ROW_STP,
        0xA9002A69U,
        a64_b(Z63_VA_NRAW_ROW_STP, NRAW_CROP_STUB)
    };
}

static void build_cave(z63_nraw_crop_mode_t mode, uint32_t num, uint32_t den,
                       uint8_t cave[Z63_NRAW_CROP_CAVE_SIZE])
{
    uint32_t w[64];
    a64_buf_t b;
    uint32_t i;
    uint32_t b_skip_bps, b_skip_w, b_skip_h, b_vert, b_pack;
    uint32_t b_skip_nw, b_skip_nh;

    for (i = 0u; i < Z63_NRAW_CROP_CAVE_SIZE; i++)
        cave[i] = 0u;

    /*
     * Entry from 0x40D22258:
     *   Preserve x8 (stock bps), x10 (fps_den|flags), x19 (out_row), x9[63:32] (fps_num).
     *   Scratch allowed: x11..x15.
     */
    a64_init_buf(&b, w, NRAW_CROP_STUB);
    b_skip_bps = a64_emit(&b, 0u);                     /* cbz x8, emit_row */
    a64_emit(&b, a64_and_w_u16(11u, 9u));              /* w11 = stock_w */
    a64_emit(&b, a64_lsr_imm(12u, 9u, 16u, 0u));       /* w12 = stock_h */
    a64_emit(&b, a64_cmp_imm(11u, 64u));
    b_skip_w = a64_emit(&b, 0u);                       /* b.cc emit_row */
    a64_emit(&b, a64_cmp_imm(12u, 64u));
    b_skip_h = a64_emit(&b, 0u);                       /* b.cc emit_row */

    a64_emit(&b, a64_movz(13u, den, 0u, 0u));
    a64_emit(&b, a64_movz(14u, num, 0u, 0u));
    a64_emit(&b, a64_mul(13u, 11u, 13u, 1u));          /* x13 = stock_w * den */
    a64_emit(&b, a64_mul(14u, 12u, 14u, 1u));          /* x14 = stock_h * num */
    a64_emit(&b, a64_cmp_x_reg(13u, 14u));
    b_vert = a64_emit(&b, 0u);                         /* b.gt vert_fit */

    /* horiz_fit (width stays max 16-aligned, height cropped) */
    a64_emit(&b, a64_and_w_align16(11u, 11u));         /* new_w = stock_w & ~15 */
    a64_emit(&b, a64_movz(14u, den, 0u, 0u));
    a64_emit(&b, a64_movz(15u, num, 0u, 0u));
    a64_emit(&b, a64_mul(14u, 11u, 14u, 1u));
    a64_emit(&b, a64_udiv(14u, 14u, 15u, 1u));
    a64_emit(&b, a64_and_w_align16(14u, 14u));         /* cand_h */
    a64_emit(&b, a64_and_w_align16(15u, 12u));         /* max_h */
    a64_emit(&b, a64_cmp_reg(14u, 15u));
    a64_emit(&b, a64_csel(12u, 15u, 14u, Z63_CC_HI)); /* new_h = min(cand_h, max_h) */
    b_pack = a64_emit(&b, 0u);                         /* b pack_wh */

    /* vert_fit (height stays max 16-aligned, width cropped) */
    a64_patch_bcond_here(&b, b_vert, Z63_CC_GT);
    a64_emit(&b, a64_and_w_align16(12u, 12u));         /* new_h = stock_h & ~15 */
    a64_emit(&b, a64_movz(14u, num, 0u, 0u));
    a64_emit(&b, a64_movz(15u, den, 0u, 0u));
    a64_emit(&b, a64_mul(14u, 12u, 14u, 1u));
    a64_emit(&b, a64_udiv(14u, 14u, 15u, 1u));
    a64_emit(&b, a64_and_w_align16(14u, 14u));         /* cand_w */
    a64_emit(&b, a64_and_w_align16(15u, 11u));         /* max_w */
    a64_emit(&b, a64_cmp_reg(14u, 15u));
    a64_emit(&b, a64_csel(11u, 15u, 14u, Z63_CC_HI)); /* new_w = min(cand_w, max_w) */

    /* pack_wh */
    a64_patch_b_here(&b, b_pack);
    a64_emit(&b, a64_cmp_imm(11u, 64u));
    b_skip_nw = a64_emit(&b, 0u);
    a64_emit(&b, a64_cmp_imm(12u, 64u));
    b_skip_nh = a64_emit(&b, 0u);

    a64_emit(&b, a64_lsr_imm(15u, 9u, 32u, 1u));       /* x15 = fps_num */
    a64_emit(&b, a64_lsl_imm(15u, 15u, 32u, 1u));      /* x15 = fps_num << 32 */
    a64_emit(&b, a64_lsl_imm(12u, 12u, 16u, 0u));      /* x12 = new_h << 16 */
    a64_emit(&b, a64_orr_reg(15u, 15u, 11u, 1u));
    a64_emit(&b, a64_orr_reg(9u, 15u, 12u, 1u));

    /* emit_row */
    a64_patch_cbzx_here(&b, b_skip_bps, 8u);
    a64_patch_bcond_here(&b, b_skip_w, Z63_CC_CC);
    a64_patch_bcond_here(&b, b_skip_h, Z63_CC_CC);
    a64_patch_bcond_here(&b, b_skip_nw, Z63_CC_CC);
    a64_patch_bcond_here(&b, b_skip_nh, Z63_CC_CC);
    a64_emit(&b, 0xA9002A69U);                         /* stp x9, x10, [x19] */
    a64_emit_b(&b, Z63_VA_NRAW_ROW_STR);               /* chains cleanly into nraw_codec_tiers */
    a64_flush_buf(&b, cave, 0x000u);

    /* Metadata tag @ +0x3F0 */
    wr32_le(cave + 0x3F0u, NRAW_CROP_MAGIC);
    wr32_le(cave + 0x3F4u, (uint32_t)mode);
    wr32_le(cave + 0x3F8u, num);
    wr32_le(cave + 0x3FCu, den);
}

int z63_nraw_crop_detect_io(const z63_mem_io_t *io)
{
    z63_a64_word_slot_t slots[1];
    int state;
    uint32_t magic, mode_val, num, den;
    uint8_t cave[Z63_NRAW_CROP_CAVE_SIZE];
    int all_e = 0;

    if (!io || !io->read32)
        return -1;
    fill_slots(slots);
    state = z63_a64_inspect_slots(io, slots, 1u);
    if (state < 0)
        return -1;

    if (state == 0)
        return (int)Z63_NRAW_CROP_STOCK;

    magic = io->read32(io->ctx, NRAW_CROP_META);
    mode_val = io->read32(io->ctx, NRAW_CROP_META + 4u);
    if (magic != NRAW_CROP_MAGIC || mode_val == 0u || mode_val > (uint32_t)Z63_NRAW_CROP_1_1)
        return -1;
    if (ratio_for_mode((z63_nraw_crop_mode_t)mode_val, &num, &den) != 0)
        return -1;
    build_cave((z63_nraw_crop_mode_t)mode_val, num, den, cave);
    if (z63_a64_range_matches_zero_or_bytes(io, NRAW_CROP_BASE, cave,
                                            Z63_NRAW_CROP_CAVE_SIZE, NULL, &all_e) != 0)
        return -1;
    return all_e ? (int)mode_val : -1;
}

int z63_nraw_crop_apply_io(const z63_mem_io_t *io, z63_nraw_crop_mode_t mode)
{
    z63_a64_word_slot_t slots[1];
    uint32_t num, den;
    uint8_t cave[Z63_NRAW_CROP_CAVE_SIZE];
    int cur;
    int32_t rc;

    if (!io || !io->read32 || !io->patch32 || !io->patch_block)
        return -1;
    if (ratio_for_mode(mode, &num, &den) != 0)
        return -1;

    fill_slots(slots);
    cur = z63_nraw_crop_detect_io(io);
    if (cur < 0)
        return -1;
    if (cur == (int)mode)
        return 0;

    if (mode == Z63_NRAW_CROP_STOCK) {
        int wr = z63_a64_write_slots(io, slots, 1u, 0);
        if (wr != 0)
            return wr;
        return z63_a64_zero_range(io, NRAW_CROP_BASE, Z63_NRAW_CROP_CAVE_SIZE);
    }

    build_cave(mode, num, den, cave);
    if (cur != (int)Z63_NRAW_CROP_STOCK) {
        int wr = z63_a64_write_slots(io, slots, 1u, 0);
        if (wr != 0)
            return wr;
    }

    rc = io->patch_block(io->ctx, NRAW_CROP_BASE, cave, Z63_NRAW_CROP_CAVE_SIZE);
    if (rc != 0)
        return (int)rc;
    return z63_a64_write_slots(io, slots, 1u, 1);
}
