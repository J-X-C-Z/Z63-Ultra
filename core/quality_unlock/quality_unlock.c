#include "quality_unlock.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"

#define QUALITY_GATE_SLOTS  20u
#define QUALITY_DISP_SINGLE 3u
#define QUALITY_SLOT_COUNT  24u /* 20 UI HSFC-gate sites + 3 single-key UI 0x2403 BLs + 1 batch UI BL */
#define INSN_MOV_W0_WZR     0x2A1F03E0U

#define QUALITY_DISP_SINGLE_VA (Z63_VA_QUALITY_DISP_CAVE + 0x000ULL)
#define QUALITY_DISP_BATCH_VA  (Z63_VA_QUALITY_DISP_CAVE + 0x080ULL)

#define QUALITY_KEY_EFF_Q     0x2403u     /* effective quality enum (3 = RAW, 5..7 = JPEG) */
#define QUALITY_KEY_MENU_TYPE 0x06000502u /* 0 = RAW+JPEG, 1 = RAW, 3 = JPEG */
#define QUALITY_EFF_Q_RAW     3u
#define BATCH_SCAN_MAX        8u          /* 0x2403 is at index 3 (i-menu) or 4 (LiveView/Info) */

static void fill_quality_slots(z63_a64_word_slot_t s[QUALITY_SLOT_COUNT])
{
    static const uint64_t gate_sites[QUALITY_GATE_SLOTS] = {
        Z63_VA_QMENU_GET,         Z63_VA_QMENU_SET,       Z63_VA_QMENU_ICON,
        Z63_VA_QMENU_EVT_A,       Z63_VA_QMENU_EVT_B,
        Z63_VA_QMENU_SUB_SEL,     Z63_VA_QMENU_SUB_UPD,   Z63_VA_QMENU_SUB_LIST,
        Z63_VA_QMENU_SUB_ITEM,
        Z63_VA_IMENU_Q_OPEN,      Z63_VA_IMENU_Q_STRIP,
        Z63_VA_IMENU_Q_SEL,       Z63_VA_IMENU_Q_COMMIT,  Z63_VA_IMENU_Q_SYNC,
        Z63_VA_IMENU_Q_HINT,      Z63_VA_IMENU_Q_TEXT,    Z63_VA_IMENU_Q_IDX,
        Z63_VA_IMENU_Q_DETAIL,    Z63_VA_IMENU_Q_STYLE,   Z63_VA_IMENU_Q_TILE_ICON
    };
    static const uint64_t disp_single_sites[QUALITY_DISP_SINGLE] = {
        Z63_VA_QMENU_ICON_READ,
        Z63_VA_VIEW_Q_READ_A,
        Z63_VA_VIEW_Q_READ_B
    };
    uint32_t i;

    for (i = 0u; i < QUALITY_GATE_SLOTS; i++) {
        s[i].va     = gate_sites[i];
        s[i].stock  = a64_bl(gate_sites[i], Z63_VA_HSFC_PRED_FN);
        s[i].target = INSN_MOV_W0_WZR;
    }
    for (i = 0u; i < QUALITY_DISP_SINGLE; i++) {
        uint64_t va = disp_single_sites[i];
        s[QUALITY_GATE_SLOTS + i].va     = va;
        s[QUALITY_GATE_SLOTS + i].stock  = a64_bl(va, Z63_VA_GET_SETTING);
        s[QUALITY_GATE_SLOTS + i].target = a64_bl(va, QUALITY_DISP_SINGLE_VA);
    }
    s[QUALITY_GATE_SLOTS + QUALITY_DISP_SINGLE].va     = Z63_VA_UI_BATCH_GET_BL;
    s[QUALITY_GATE_SLOTS + QUALITY_DISP_SINGLE].stock  = a64_bl(Z63_VA_UI_BATCH_GET_BL, Z63_VA_BATCH_GET_FN);
    s[QUALITY_GATE_SLOTS + QUALITY_DISP_SINGLE].target = a64_bl(Z63_VA_UI_BATCH_GET_BL, QUALITY_DISP_BATCH_VA);
}

/*
 * Emit `if (HSFC_pred() && prop_get(0x06000502) == 1)` check.
 * Patches `b_fail_a` (cbz) and `b_fail_b` (b.ne) slots on failure; falls through on match.
 */
static void emit_hsfc_raw_guard(a64_buf_t *b, uint32_t *b_fail_a, uint32_t *b_fail_b)
{
    a64_emit_bl(b, Z63_VA_HSFC_PRED_FN);
    a64_emit(b, a64_and_w_mask1(0u, 0u));
    *b_fail_a = a64_emit(b, 0u); /* cbz w0, fail */
    a64_emit(b, a64_movz(0u, QUALITY_KEY_MENU_TYPE & 0xFFFFu, 0u, 0u));
    a64_emit(b, a64_movk(0u, QUALITY_KEY_MENU_TYPE >> 16, 16u, 0u));
    a64_emit_bl(b, Z63_VA_GET_SETTING);
    a64_emit(b, a64_cmp_imm(0u, 1u));
    *b_fail_b = a64_emit(b, 0u); /* b.ne fail */
}

static void build_cave(uint8_t cave[Z63_QUALITY_DISP_CAVE_SIZE])
{
    uint32_t w_single[0x80u / 4u];
    uint32_t w_batch[0x100u / 4u];
    a64_buf_t b;
    uint32_t i, b_no_hsfc, b_not_raw;
    uint32_t b_null_k, b_null_v, b_zero_n, b_done;
    uint64_t loop_va;

    for (i = 0u; i < Z63_QUALITY_DISP_CAVE_SIZE; i++)
        cave[i] = 0u;

    /*
     * 1) cave_single @ +0x000: called via `bl` from QMENU_ICON / view helpers with w0 = 0x2403.
     *    If HSFC && 0x06000502 == 1 -> return 3 (RAW); else tail-call stock prop_get(w0).
     */
    a64_init_buf(&b, w_single, QUALITY_DISP_SINGLE_VA);
    a64_emit(&b, a64_sub_imm(31u, 31u, 0x20u, 1u));
    a64_emit(&b, a64_stp_off(29u, 30u, 31u, 0));
    a64_emit(&b, a64_str_w(0u, 31u, 0x10u));
    emit_hsfc_raw_guard(&b, &b_no_hsfc, &b_not_raw);
    a64_emit(&b, a64_movz(0u, QUALITY_EFF_Q_RAW, 0u, 0u));
    a64_emit(&b, a64_ldp_off(29u, 30u, 31u, 0));
    a64_emit(&b, a64_add_imm(31u, 31u, 0x20u, 1u));
    a64_emit(&b, Z63_A64_RET);
    /* fallback: */
    a64_patch_cbzw_here(&b, b_no_hsfc, 0u);
    a64_patch_bcond_here(&b, b_not_raw, Z63_CC_NE);
    a64_emit(&b, a64_ldr_w(0u, 31u, 0x10u));
    a64_emit(&b, a64_ldp_off(29u, 30u, 31u, 0));
    a64_emit(&b, a64_add_imm(31u, 31u, 0x20u, 1u));
    a64_emit_b(&b, Z63_VA_GET_SETTING);
    a64_flush_buf(&b, cave, 0x000u);

    /*
     * 2) cave_batch @ +0x080: called via `bl` from 0x406E8978 (only via 0x4040A8F8:
     *    LiveView / Info / i-menu view shadow refreshers). Args: x0 = keys, x1 = vals, w2 = count.
     *    Calls stock 0x406D9B90 first; if HSFC && 0x06000502 == 1, replaces 0x2403 slot with 3.
     */
    a64_init_buf(&b, w_batch, QUALITY_DISP_BATCH_VA);
    a64_emit(&b, a64_sub_imm(31u, 31u, 0x30u, 1u));
    a64_emit(&b, a64_stp_off(29u, 30u, 31u, 0));
    a64_emit(&b, a64_stp_off(19u, 20u, 31u, 0x10));
    a64_emit(&b, a64_stp_off(21u, 22u, 31u, 0x20));
    a64_emit(&b, a64_mov_reg(19u, 0u, 1u)); /* x19 = keys */
    a64_emit(&b, a64_mov_reg(20u, 1u, 1u)); /* x20 = vals */
    a64_emit(&b, a64_mov_reg(21u, 2u, 0u)); /* w21 = count */
    a64_emit_bl(&b, Z63_VA_BATCH_GET_FN);
    a64_emit(&b, a64_mov_reg(22u, 0u, 0u)); /* w22 = stock ret */
    b_null_k = a64_emit(&b, 0u);          /* cbz x19, done */
    b_null_v = a64_emit(&b, 0u);          /* cbz x20, done */
    a64_emit(&b, a64_movz(9u, BATCH_SCAN_MAX, 0u, 0u));
    a64_emit(&b, a64_cmp_imm(21u, BATCH_SCAN_MAX));
    a64_emit(&b, a64_csel(21u, 21u, 9u, Z63_CC_CC)); /* w21 = min(count, 8) */
    b_zero_n = a64_emit(&b, 0u);          /* cbz w21, done */
    emit_hsfc_raw_guard(&b, &b_no_hsfc, &b_not_raw);
    a64_emit(&b, a64_movz(8u, QUALITY_KEY_EFF_Q, 0u, 0u));
    a64_emit(&b, a64_movz(10u, QUALITY_EFF_Q_RAW, 0u, 0u));
    loop_va = a64_pc(&b);
    a64_emit(&b, a64_ldr_w(11u, 19u, 0u));
    a64_emit(&b, a64_cmp_reg(11u, 8u));
    b_done = a64_emit(&b, 0u);            /* b.ne next */
    a64_emit(&b, a64_str_w(10u, 20u, 0u));
    /* fall into done via b if matched, else next: */
    {
        uint32_t b_hit = a64_emit(&b, 0u); /* b done */
        a64_patch_bcond_here(&b, b_done, Z63_CC_NE);
        a64_emit(&b, a64_add_imm(19u, 19u, 4u, 1u));
        a64_emit(&b, a64_add_imm(20u, 20u, 4u, 1u));
        a64_emit(&b, a64_sub_imm(21u, 21u, 1u, 0u));
        a64_emit(&b, a64_cbnzw(21u, a64_pc(&b), loop_va));
        a64_patch_b_here(&b, b_hit);
    }
    /* done: */
    a64_patch_cbzx_here(&b, b_null_k, 19u);
    a64_patch_cbzx_here(&b, b_null_v, 20u);
    a64_patch_cbzw_here(&b, b_zero_n, 21u);
    a64_patch_cbzw_here(&b, b_no_hsfc, 0u);
    a64_patch_bcond_here(&b, b_not_raw, Z63_CC_NE);
    a64_emit(&b, a64_mov_reg(0u, 22u, 0u));
    a64_emit(&b, a64_ldp_off(21u, 22u, 31u, 0x20));
    a64_emit(&b, a64_ldp_off(19u, 20u, 31u, 0x10));
    a64_emit(&b, a64_ldp_off(29u, 30u, 31u, 0));
    a64_emit(&b, a64_add_imm(31u, 31u, 0x30u, 1u));
    a64_emit(&b, Z63_A64_RET);
    a64_flush_buf(&b, cave, 0x080u);
}

/* 0 = stock, 1 = unlocked, 2 = clean mixed/partial (upgradeable & revertible), -1 = foreign / invalid */
static int inspect(const z63_mem_io_t *io, z63_a64_word_slot_t slots[QUALITY_SLOT_COUNT],
                   uint8_t cave[Z63_QUALITY_DISP_CAVE_SIZE], int *cave_all_e)
{
    int state, all_z = 0, all_e = 0;

    fill_quality_slots(slots);
    build_cave(cave);
    state = z63_a64_inspect_slots(io, slots, QUALITY_SLOT_COUNT);
    if (state < 0)
        return -1;
    if (z63_a64_range_matches_zero_or_bytes(io, Z63_VA_QUALITY_DISP_CAVE, cave,
                                            Z63_QUALITY_DISP_CAVE_SIZE, &all_z, &all_e) != 0)
        return -1;
    if (!all_z && !all_e)
        return -1;              /* foreign code in our cave */
    if (state == 1 && !all_e)
        return -1;              /* display hooks active against an empty cave */
    *cave_all_e = all_e;
    return state;
}

int z63_quality_unlock_detect_io(const z63_mem_io_t *io)
{
    z63_a64_word_slot_t slots[QUALITY_SLOT_COUNT];
    uint8_t cave[Z63_QUALITY_DISP_CAVE_SIZE];
    int all_e = 0;

    if (!io || !io->read32)
        return -1;
    return inspect(io, slots, cave, &all_e);
}

int z63_quality_unlock_apply_io(const z63_mem_io_t *io, int enable)
{
    z63_a64_word_slot_t slots[QUALITY_SLOT_COUNT];
    uint8_t cave[Z63_QUALITY_DISP_CAVE_SIZE];
    int state, all_e = 0, rc;

    if (!io || !io->read32 || !io->patch32 || !io->patch_block)
        return -1;
    state = inspect(io, slots, cave, &all_e);
    if (state < 0)
        return -1;
    if (enable) {
        if (!all_e) {           /* cave first, hooks last */
            rc = (int)io->patch_block(io->ctx, Z63_VA_QUALITY_DISP_CAVE, cave,
                                      Z63_QUALITY_DISP_CAVE_SIZE);
            if (rc != 0)
                return rc;
        }
        return z63_a64_write_slots(io, slots, QUALITY_SLOT_COUNT, 1);
    }
    rc = z63_a64_write_slots(io, slots, QUALITY_SLOT_COUNT, 0);
    if (rc != 0)
        return rc;
    return z63_a64_zero_range(io, Z63_VA_QUALITY_DISP_CAVE, Z63_QUALITY_DISP_CAVE_SIZE);
}
