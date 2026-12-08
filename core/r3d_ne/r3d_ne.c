#include "r3d_ne.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"

#define R3D_CAVE_BASE   Z63_VA_R3D_CAVE
#define R3D_STUB_TENC   (R3D_CAVE_BASE + 0x000ULL)
#define R3D_STUB_APP1   (R3D_CAVE_BASE + 0x080ULL)
#define R3D_STUB_APP2   (R3D_CAVE_BASE + 0x0C0ULL)
#define R3D_STUB_APPD   (R3D_CAVE_BASE + 0x100ULL)
#define R3D_STUB_SVC    (R3D_CAVE_BASE + 0x140ULL)
#define R3D_STUB_TPL    (R3D_CAVE_BASE + 0x180ULL)
#define R3D_STUB_DCF    (R3D_CAVE_BASE + 0x1C0ULL)
#define R3D_STUB_CONT   (R3D_CAVE_BASE + 0x200ULL)
#define R3D_STUB_FOURCC (R3D_CAVE_BASE + 0x240ULL)
#define R3D_NR3D_TPL    (R3D_CAVE_BASE + 0x280ULL)
#define R3D_NAME_TBL    (R3D_CAVE_BASE + 0x300ULL)
#define R3D_STR_R3D_NE  (R3D_CAVE_BASE + 0x380ULL)
#define R3D_STR_R3D     (R3D_CAVE_BASE + 0x388ULL)
#define R3D_NR3D_DESC   (R3D_CAVE_BASE + 0x390ULL)

#define R3D_TOTAL_SLOTS 25u

static void wr32_le(uint8_t *dst, uint32_t v)
{
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void wr64_le(uint8_t *dst, uint64_t v)
{
    wr32_le(dst, (uint32_t)(v & 0xFFFFFFFFULL));
    wr32_le(dst + 4u, (uint32_t)((v >> 32) & 0xFFFFFFFFULL));
}

static void fill_r3d_slots(z63_a64_word_slot_t s[R3D_TOTAL_SLOTS])
{
    uint32_t ptr_words[4];
    a64_buf_t pb;
    a64_init_buf(&pb, ptr_words, 0ULL);
    a64_buf_mov64(&pb, 21u, R3D_NAME_TBL);

    s[0]  = (z63_a64_word_slot_t){Z63_VA_R3D_NAME_PTR_BLK + 0u,  0xD2940C15U, ptr_words[0]};
    s[1]  = (z63_a64_word_slot_t){Z63_VA_R3D_NAME_PTR_BLK + 8u,  0xF2A88115U, ptr_words[1]};
    s[2]  = (z63_a64_word_slot_t){Z63_VA_R3D_NAME_PTR_BLK + 16u, 0xF2C00015U, ptr_words[2]};
    s[3]  = (z63_a64_word_slot_t){Z63_VA_R3D_NAME_PTR_BLK + 24u, 0xF2E00015U, ptr_words[3]};
    s[4]  = (z63_a64_word_slot_t){Z63_VA_R3D_NAME_COUNT,        0x528000E1U, a64_movz(1u, 8u, 0u, 0u)};

    s[5]  = (z63_a64_word_slot_t){Z63_VA_R3D_MENU_COND,         0x7100091FU, a64_cmp_imm(8u, 3u)};
    s[6]  = (z63_a64_word_slot_t){Z63_VA_R3D_SETTER_CMP1,       0x7100181FU, a64_cmp_imm(0u, 7u)};
    s[7]  = (z63_a64_word_slot_t){Z63_VA_R3D_SETTER_CMP2,       0x71001C1FU, a64_cmp_imm(0u, 8u)};

    s[8]  = (z63_a64_word_slot_t){Z63_VA_R3D_TENC_ENTRY,        0xF9452C08U, a64_b(Z63_VA_R3D_TENC_ENTRY, R3D_STUB_TENC)};

    s[9]  = (z63_a64_word_slot_t){Z63_VA_R3D_APP1_BOUND,        0x71001ADFU, a64_cmp_imm(22u, 7u)};
    s[10] = (z63_a64_word_slot_t){Z63_VA_R3D_APP1_LDR,          0xB876D908U, a64_b(Z63_VA_R3D_APP1_LDR, R3D_STUB_APP1)};
    s[11] = (z63_a64_word_slot_t){Z63_VA_R3D_APP2_BOUND,        0x71001D1FU, a64_cmp_imm(8u, 8u)};
    s[12] = (z63_a64_word_slot_t){Z63_VA_R3D_APP2_LDR,          0xB8687939U, a64_b(Z63_VA_R3D_APP2_LDR, R3D_STUB_APP2)};
    s[13] = (z63_a64_word_slot_t){Z63_VA_R3D_APPD_BOUND,        0x7100191FU, a64_cmp_imm(8u, 7u)};
    s[14] = (z63_a64_word_slot_t){Z63_VA_R3D_APPD_LDRB,         0x3868692BU, a64_b(Z63_VA_R3D_APPD_LDRB, R3D_STUB_APPD)};

    s[15] = (z63_a64_word_slot_t){Z63_VA_R3D_SVC_PATCH,         0x350015C8U, a64_b(Z63_VA_R3D_SVC_PATCH, R3D_STUB_SVC)};

    s[16] = (z63_a64_word_slot_t){Z63_VA_R3D_WRITER_GATE,       0x7100093FU, a64_cmp_imm(9u, 3u)};
    s[17] = (z63_a64_word_slot_t){Z63_VA_R3D_WRITER_TPL_BLK,    0xD282B201U, a64_b(Z63_VA_R3D_WRITER_TPL_BLK, R3D_STUB_TPL)};
    s[18] = (z63_a64_word_slot_t){Z63_VA_R3D_WRITER_TPL_BLK + 4u,  0xF2A856E1U, Z63_A64_NOP};
    s[19] = (z63_a64_word_slot_t){Z63_VA_R3D_WRITER_TPL_BLK + 8u,  0xF2C00001U, Z63_A64_NOP};
    s[20] = (z63_a64_word_slot_t){Z63_VA_R3D_WRITER_TPL_BLK + 12u, 0xF2E00001U, Z63_A64_NOP};

    s[21] = (z63_a64_word_slot_t){Z63_VA_R3D_CONT_BOUND,  0x7100111FU, a64_cmp_imm(8u, 5u)};
    s[22] = (z63_a64_word_slot_t){Z63_VA_R3D_CONT_LDRB,   0x3868692BU, a64_b(Z63_VA_R3D_CONT_LDRB, R3D_STUB_CONT)};
    s[23] = (z63_a64_word_slot_t){Z63_VA_R3D_DCF_ENTRY,   0x7100301FU, a64_b(Z63_VA_R3D_DCF_ENTRY, R3D_STUB_DCF)};
    s[24] = (z63_a64_word_slot_t){Z63_VA_R3D_FOURCC_BEQ,  0x54000220U, a64_b(Z63_VA_R3D_FOURCC_BEQ, R3D_STUB_FOURCC)};
}

static int build_r3d_cave_image(const z63_mem_io_t *io, uint8_t cave[Z63_R3D_CAVE_SIZE])
{
    uint32_t w[32];
    a64_buf_t b;
    uint8_t nraw_tpl[0x56];
    uint8_t name_tbl[7u * 16u];
    uint32_t i;

    for (i = 0u; i < Z63_R3D_CAVE_SIZE; i++)
        cave[i] = 0u;

    /* Read stock 0x56-byte NRAW sample template and validate "NRAW" magic */
    if (z63_a64_read_bytes(io, Z63_VA_R3D_TEMPLATE_NRAW, nraw_tpl, (uint32_t)sizeof(nraw_tpl)) != 0)
        return -1;
    if (nraw_tpl[4] != 'N' || nraw_tpl[5] != 'R' || nraw_tpl[6] != 'A' || nraw_tpl[7] != 'W')
        return -1;
    nraw_tpl[6] = '3';
    nraw_tpl[7] = 'D';
    for (i = 0u; i < (uint32_t)sizeof(nraw_tpl); i++)
        cave[0x280u + i] = nraw_tpl[i];

    /* Read stock 7-entry MovieFileType name table + append entry 7 ("R3D NE") */
    if (z63_a64_read_bytes(io, Z63_VA_R3D_NAME_TABLE, name_tbl, (uint32_t)sizeof(name_tbl)) != 0)
        return -1;
    for (i = 0u; i < (uint32_t)sizeof(name_tbl); i++)
        cave[0x300u + i] = name_tbl[i];
    wr32_le(cave + 0x370u, 7u);
    wr32_le(cave + 0x374u, 0u);
    wr64_le(cave + 0x378u, R3D_STR_R3D_NE);

    /* Static strings and NR3D desc {5, 2} */
    cave[0x380] = 'R'; cave[0x381] = '3'; cave[0x382] = 'D';
    cave[0x383] = ' '; cave[0x384] = 'N'; cave[0x385] = 'E'; cave[0x386] = '\0';
    cave[0x388] = 'R'; cave[0x389] = '3'; cave[0x38A] = 'D'; cave[0x38B] = '\0';
    wr32_le(cave + 0x390u, 5u);
    wr32_le(cave + 0x394u, 2u);

    /* STUB_TENC @ +0x000: fmt 7 -> 2; fmt 6 -> resume 0x40E99374; else 3 */
    {
        uint32_t br_not7, br_is6;
        a64_init_buf(&b, w, R3D_STUB_TENC);
        a64_emit(&b, a64_ldr_x(8u, 0u, 0xA58u));
        a64_emit(&b, a64_ldr_w(9u, 8u, 0x3A4u));
        a64_emit(&b, a64_cmp_imm(9u, 7u));
        br_not7 = a64_emit(&b, 0u);
        a64_emit(&b, a64_movz(0u, 2u, 0u, 0u));
        a64_emit(&b, Z63_A64_RET);
        a64_patch_bcond_here(&b, br_not7, Z63_CC_NE);
        a64_emit(&b, a64_cmp_imm(9u, 6u));
        br_is6 = a64_emit(&b, 0u);
        a64_emit_b(&b, Z63_VA_R3D_TENC_DEF3);
        a64_patch_bcond_here(&b, br_is6, Z63_CC_EQ);
        a64_emit_b(&b, Z63_VA_R3D_TENC_NRAW_CONT);
        a64_flush_buf(&b, cave, 0x000u);
    }

    /* STUB_APP1 @ +0x080 */
    {
        uint32_t br_stk;
        a64_init_buf(&b, w, R3D_STUB_APP1);
        a64_emit(&b, a64_cmp_imm(22u, 7u));
        br_stk = a64_emit(&b, 0u);
        a64_emit(&b, a64_movz(8u, 13u, 0u, 0u));
        a64_emit_b(&b, Z63_VA_R3D_APP1_BACK);
        a64_patch_bcond_here(&b, br_stk, Z63_CC_NE);
        a64_emit(&b, 0xB876D908U);
        a64_emit_b(&b, Z63_VA_R3D_APP1_BACK);
        a64_flush_buf(&b, cave, 0x080u);
    }

    /* STUB_APP2 @ +0x0C0 */
    {
        uint32_t br_stk;
        a64_init_buf(&b, w, R3D_STUB_APP2);
        a64_emit(&b, a64_cmp_imm(8u, 7u));
        br_stk = a64_emit(&b, 0u);
        a64_emit(&b, a64_movz(25u, 13u, 0u, 0u));
        a64_emit_b(&b, Z63_VA_R3D_APP2_BACK);
        a64_patch_bcond_here(&b, br_stk, Z63_CC_NE);
        a64_emit(&b, 0xB8687939U);
        a64_emit_b(&b, Z63_VA_R3D_APP2_BACK);
        a64_flush_buf(&b, cave, 0x0C0u);
    }

    /* STUB_APPD @ +0x100 */
    {
        uint32_t br_stk;
        a64_init_buf(&b, w, R3D_STUB_APPD);
        a64_emit(&b, a64_cmp_imm(8u, 7u));
        br_stk = a64_emit(&b, 0u);
        a64_emit(&b, a64_movz(11u, 1u, 0u, 0u));
        a64_emit_b(&b, Z63_VA_R3D_APPD_BACK);
        a64_patch_bcond_here(&b, br_stk, Z63_CC_NE);
        a64_emit(&b, 0x3868692BU);
        a64_emit_b(&b, Z63_VA_R3D_APPD_BACK);
        a64_flush_buf(&b, cave, 0x100u);
    }

    /* STUB_SVC @ +0x140 */
    {
        uint32_t br_not3, br_zero;
        a64_init_buf(&b, w, R3D_STUB_SVC);
        a64_emit(&b, a64_cmp_imm(8u, 3u));
        br_not3 = a64_emit(&b, 0u);
        a64_emit_b(&b, Z63_VA_R3D_SVC_NRAW);
        a64_patch_bcond_here(&b, br_not3, Z63_CC_NE);
        br_zero = a64_emit(&b, 0u);
        a64_emit_b(&b, Z63_VA_R3D_SVC_SKIP);
        a64_patch_cbzw_here(&b, br_zero, 8u);
        a64_emit_b(&b, Z63_VA_R3D_SVC_TYPE0);
        a64_flush_buf(&b, cave, 0x140u);
    }

    /* STUB_TPL @ +0x180 */
    {
        uint32_t br_stk;
        a64_init_buf(&b, w, R3D_STUB_TPL);
        a64_emit(&b, a64_ldr_w(8u, 19u, 0u));
        a64_emit(&b, a64_cmp_imm(8u, 3u));
        br_stk = a64_emit(&b, 0u);
        a64_buf_mov64(&b, 1u, R3D_NR3D_TPL);
        a64_emit_b(&b, Z63_VA_R3D_WRITER_JOIN);
        a64_patch_bcond_here(&b, br_stk, Z63_CC_NE);
        a64_buf_mov64(&b, 1u, Z63_VA_R3D_TEMPLATE_NRAW);
        a64_emit_b(&b, Z63_VA_R3D_WRITER_JOIN);
        a64_flush_buf(&b, cave, 0x180u);
    }

    /* STUB_DCF @ +0x1C0 */
    {
        uint32_t br_chk, br_null;
        a64_init_buf(&b, w, R3D_STUB_DCF);
        a64_emit(&b, a64_cmp_imm(0u, 13u));
        br_chk = a64_emit(&b, 0u);
        a64_buf_mov64(&b, 0u, R3D_STR_R3D);
        a64_emit(&b, Z63_A64_RET);
        a64_patch_bcond_here(&b, br_chk, Z63_CC_NE);
        a64_emit(&b, a64_cmp_imm(0u, 12u));
        br_null = a64_emit(&b, 0u);
        a64_emit_b(&b, Z63_VA_R3D_DCF_REJOIN);
        a64_patch_bcond_here(&b, br_null, Z63_CC_HI);
        a64_emit(&b, a64_movz(0u, 0u, 0u, 1u));
        a64_emit(&b, Z63_A64_RET);
        a64_flush_buf(&b, cave, 0x1C0u);
    }

    /* STUB_CONT @ +0x200 */
    {
        uint32_t br_stk;
        a64_init_buf(&b, w, R3D_STUB_CONT);
        a64_emit(&b, a64_cmp_imm(8u, 5u));
        br_stk = a64_emit(&b, 0u);
        a64_emit(&b, a64_movz(11u, 0x17u, 0u, 0u));
        a64_emit_b(&b, Z63_VA_R3D_CONT_BACK);
        a64_patch_bcond_here(&b, br_stk, Z63_CC_NE);
        a64_emit(&b, 0x3868692BU);
        a64_emit_b(&b, Z63_VA_R3D_CONT_BACK);
        a64_flush_buf(&b, cave, 0x200u);
    }

    /* STUB_FOURCC @ +0x240 */
    {
        uint32_t br_not_nraw, br_nr3d;
        a64_init_buf(&b, w, R3D_STUB_FOURCC);
        a64_emit(&b, a64_movz(8u, 0x4157u, 0u, 0u));
        a64_emit(&b, a64_movk(8u, 0x4E52u, 16u, 0u));
        a64_emit(&b, a64_cmp_reg(0u, 8u));
        br_not_nraw = a64_emit(&b, 0u);
        a64_emit_b(&b, Z63_VA_R3D_FOURCC_NRAW);
        a64_patch_bcond_here(&b, br_not_nraw, Z63_CC_NE);
        a64_emit(&b, a64_movz(8u, 0x524Eu, 0u, 0u));
        a64_emit(&b, a64_movk(8u, 0x4433u, 16u, 0u));
        a64_emit(&b, a64_cmp_reg(0u, 8u));
        br_nr3d = a64_emit(&b, 0u);
        a64_emit_b(&b, Z63_VA_R3D_FOURCC_NEXT);
        a64_patch_bcond_here(&b, br_nr3d, Z63_CC_EQ);
        a64_buf_mov64(&b, 8u, R3D_NR3D_DESC);
        a64_emit_b(&b, Z63_VA_R3D_FOURCC_JOIN);
        a64_flush_buf(&b, cave, 0x240u);
    }

    return 0;
}

int z63_r3d_ne_detect_io(const z63_mem_io_t *io)
{
    z63_a64_word_slot_t slots[R3D_TOTAL_SLOTS];
    uint8_t cave[Z63_R3D_CAVE_SIZE];
    int slot_state;
    int all_e = 0;

    if (!io || !io->read32)
        return -1;
    fill_r3d_slots(slots);
    slot_state = z63_a64_inspect_slots(io, slots, R3D_TOTAL_SLOTS);
    if (slot_state < 0 || slot_state == 2)
        return -1;
    if (slot_state == 0)
        return 0;
    if (build_r3d_cave_image(io, cave) != 0)
        return -1;
    if (z63_a64_range_matches_zero_or_bytes(io, R3D_CAVE_BASE, cave, Z63_R3D_CAVE_SIZE,
                                            NULL, &all_e) != 0)
        return -1;

    return all_e ? 1 : -1;
}

int z63_r3d_ne_apply_io(const z63_mem_io_t *io, int enable)
{
    z63_a64_word_slot_t slots[R3D_TOTAL_SLOTS];
    uint8_t cave[Z63_R3D_CAVE_SIZE];
    int slot_state;
    int all_e = 0;
    int32_t rc;

    if (!io || !io->read32 || !io->patch32 || !io->patch_block)
        return -1;

    fill_r3d_slots(slots);
    slot_state = z63_a64_inspect_slots(io, slots, R3D_TOTAL_SLOTS);
    if (slot_state < 0 || slot_state == 2)
        return -1;
    if (!enable && slot_state == 0)
        return 0;
    if (build_r3d_cave_image(io, cave) != 0)
        return -1;
    if (slot_state == 1) {
        if (z63_a64_range_matches_zero_or_bytes(io, R3D_CAVE_BASE, cave, Z63_R3D_CAVE_SIZE,
                                                NULL, &all_e) != 0)
            return -1;
        if (!all_e)
            return -1;
    }

    if (enable) {
        if (slot_state == 0) {
            rc = io->patch_block(io->ctx, R3D_CAVE_BASE, cave, Z63_R3D_CAVE_SIZE);
            if (rc != 0)
                return (int)rc;
        }
        return z63_a64_write_slots(io, slots, R3D_TOTAL_SLOTS, 1);
    } else {
        int wr = z63_a64_write_slots(io, slots, R3D_TOTAL_SLOTS, 0);
        if (wr != 0)
            return wr;
        return z63_a64_zero_range(io, R3D_CAVE_BASE, Z63_R3D_CAVE_SIZE);
    }
}
