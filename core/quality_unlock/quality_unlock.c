#include "quality_unlock.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"

#define QUALITY_SLOT_COUNT 21u /* 20 UI HSFC-gate sites + 1 getter-veneer hook */
#define QUALITY_GATE_SLOTS 20u
#define INSN_MOV_W0_WZR    0x2A1F03E0U

#define QUALITY_KEY_EFF_Q     0x2403u     /* effective quality enum (3 = RAW, 5..7 = JPEG) */
#define QUALITY_KEY_MENU_TYPE 0x06000502u /* 0 = RAW+JPEG, 1 = RAW, 3 = JPEG */
#define QUALITY_EFF_Q_RAW     3u

static void fill_quality_slots(z63_a64_word_slot_t s[QUALITY_SLOT_COUNT])
{
    static const uint64_t sites[QUALITY_GATE_SLOTS] = {
        Z63_VA_QMENU_GET,         Z63_VA_QMENU_SET,       Z63_VA_QMENU_ICON,
        Z63_VA_QMENU_EVT_A,       Z63_VA_QMENU_EVT_B,
        Z63_VA_QMENU_SUB_SEL,     Z63_VA_QMENU_SUB_UPD,   Z63_VA_QMENU_SUB_LIST,
        Z63_VA_QMENU_SUB_ITEM,
        Z63_VA_IMENU_Q_OPEN,      Z63_VA_IMENU_Q_STRIP,
        Z63_VA_IMENU_Q_SEL,       Z63_VA_IMENU_Q_COMMIT,  Z63_VA_IMENU_Q_SYNC,
        Z63_VA_IMENU_Q_HINT,      Z63_VA_IMENU_Q_TEXT,    Z63_VA_IMENU_Q_IDX,
        Z63_VA_IMENU_Q_DETAIL,    Z63_VA_IMENU_Q_STYLE,   Z63_VA_IMENU_Q_TILE_ICON
    };
    uint32_t i;
    for (i = 0u; i < QUALITY_GATE_SLOTS; i++) {
        s[i].va     = sites[i];
        s[i].stock  = a64_bl(sites[i], Z63_VA_HSFC_PRED_FN);
        s[i].target = INSN_MOV_W0_WZR;
    }
    /* UI getter veneer: stock `b 0x410DF0BC` -> `b cave` */
    s[QUALITY_GATE_SLOTS].va     = Z63_VA_GET_SETTING;
    s[QUALITY_GATE_SLOTS].stock  = a64_b(Z63_VA_GET_SETTING, Z63_VA_GET_SETTING_IMPL);
    s[QUALITY_GATE_SLOTS].target = a64_b(Z63_VA_GET_SETTING, Z63_VA_QUALITY_DISP_CAVE);
}

/*
 * Cave entry = UI prop_get(w0 = key). Scratch: x16 only; x0..x3, x29, x30 saved around the calls.
 *   if (key != 0x2403)                          -> stock getter (tail call, no frame)
 *   if (!HSFC_pred() || get(0x06000502) != 1)   -> stock getter with original args
 *   else return 3                               -> RAW icon / label
 */
static void build_cave(uint8_t cave[Z63_QUALITY_DISP_CAVE_SIZE])
{
    uint32_t w[Z63_QUALITY_DISP_CAVE_SIZE / 4u];
    a64_buf_t b;
    uint32_t i, b_not_key, b_no_hsfc, b_not_raw;

    for (i = 0u; i < Z63_QUALITY_DISP_CAVE_SIZE; i++)
        cave[i] = 0u;

    a64_init_buf(&b, w, Z63_VA_QUALITY_DISP_CAVE);
    a64_emit(&b, a64_movz(16u, QUALITY_KEY_EFF_Q, 0u, 0u));    /* w16 = 0x2403 */
    a64_emit(&b, a64_cmp_reg(0u, 16u));
    b_not_key = a64_emit(&b, 0u);                              /* b.ne stock */
    a64_emit(&b, a64_sub_imm(31u, 31u, 0x30u, 1u));            /* sub sp, sp, #0x30 */
    a64_emit(&b, a64_stp_off(29u, 30u, 31u, 0));
    a64_emit(&b, a64_stp_off(0u, 1u, 31u, 0x10));
    a64_emit(&b, a64_stp_off(2u, 3u, 31u, 0x20));
    a64_emit_bl(&b, Z63_VA_HSFC_PRED_FN);
    a64_emit(&b, a64_and_w_mask1(0u, 0u));
    b_no_hsfc = a64_emit(&b, 0u);                              /* cbz w0, restore */
    a64_emit(&b, a64_movz(0u, QUALITY_KEY_MENU_TYPE & 0xFFFFu, 0u, 0u));
    a64_emit(&b, a64_movk(0u, QUALITY_KEY_MENU_TYPE >> 16, 16u, 0u));
    a64_emit_bl(&b, Z63_VA_GET_SETTING_IMPL);
    a64_emit(&b, a64_cmp_imm(0u, 1u));
    b_not_raw = a64_emit(&b, 0u);                              /* b.ne restore */
    a64_emit(&b, a64_movz(0u, QUALITY_EFF_Q_RAW, 0u, 0u));     /* w0 = 3 */
    a64_emit(&b, a64_ldp_off(29u, 30u, 31u, 0));
    a64_emit(&b, a64_add_imm(31u, 31u, 0x30u, 1u));
    a64_emit(&b, Z63_A64_RET);

    /* restore: original x0..x3 / frame, then fall into the stock tail call */
    a64_patch_cbzw_here(&b, b_no_hsfc, 0u);
    a64_patch_bcond_here(&b, b_not_raw, Z63_CC_NE);
    a64_emit(&b, a64_ldp_off(0u, 1u, 31u, 0x10));
    a64_emit(&b, a64_ldp_off(2u, 3u, 31u, 0x20));
    a64_emit(&b, a64_ldp_off(29u, 30u, 31u, 0));
    a64_emit(&b, a64_add_imm(31u, 31u, 0x30u, 1u));
    /* stock: */
    a64_patch_bcond_here(&b, b_not_key, Z63_CC_NE);
    a64_emit_b(&b, Z63_VA_GET_SETTING_IMPL);
    a64_flush_buf(&b, cave, 0x000u);
}

/* 0 = stock, 1 = unlocked, -1 = foreign words / invalid io. *cave_all_e: cave already holds our code */
static int inspect(const z63_mem_io_t *io, z63_a64_word_slot_t slots[QUALITY_SLOT_COUNT],
                   uint8_t cave[Z63_QUALITY_DISP_CAVE_SIZE], int *cave_all_e)
{
    int state, all_z = 0, all_e = 0;

    fill_quality_slots(slots);
    build_cave(cave);
    state = z63_a64_inspect_slots(io, slots, QUALITY_SLOT_COUNT);
    if (state != 0 && state != 1)
        return -1;
    if (z63_a64_range_matches_zero_or_bytes(io, Z63_VA_QUALITY_DISP_CAVE, cave,
                                            Z63_QUALITY_DISP_CAVE_SIZE, &all_z, &all_e) != 0)
        return -1;
    if (!all_z && !all_e)
        return -1;              /* foreign code in our cave */
    if (state == 1 && !all_e)
        return -1;              /* hook points at an empty / foreign cave */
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
        if (!all_e) {           /* cave first, hook last */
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