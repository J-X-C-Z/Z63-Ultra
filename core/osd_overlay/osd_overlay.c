#include "osd_overlay.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"

#define OSD_CAVE_BASE   Z63_VA_OSD_OVERLAY_CAVE
#define OSD_STUB_VA     (OSD_CAVE_BASE + 0x000ULL)
#define OSD_IRE_FN_VA   (OSD_CAVE_BASE + 0x700ULL)
#define OSD_LUT_VA      (OSD_CAVE_BASE + 0x800ULL)
#define OSD_META_VA     (OSD_CAVE_BASE + 0xFF0ULL)
#define OSD_META_MAGIC  0x5644534FU /* "OSDV" */
#define OSD_LUMA_WHITE  0xEBu

static void emit_ire_stop(a64_buf_t *b, uint8_t yo, uint8_t uo, uint8_t vo)
{
    uint32_t lo16 = ((uint32_t)uo << 8) | (uint32_t)yo;
    uint32_t hi16 = (uint32_t)vo;
    a64_emit(b, a64_movz(0u, lo16, 0u, 0u));
    a64_emit(b, a64_movk(0u, hi16, 16u, 0u));
    a64_emit(b, 0xD65F03C0U); /* ret */
}

/*
 * Pure I-cache IRE classifier (w0 = y 0..255 -> w0 = 0|V|U|Y).
 * Avoids any D-cache read from W2 (where NLoader only invalidates I-cache after alias writes).
 */
static void build_ire_fn(uint8_t cave[Z63_OSD_CAVE_SIZE])
{
    uint32_t w[64];
    a64_buf_t b;
    uint32_t b_gt28, b_gt42, b_gt65, b_lt224, b_lt205, b_lt108, b_gt120, b_lt134, b_gt148;

    a64_init_buf(&b, w, OSD_IRE_FN_VA);
    a64_emit(&b, a64_cmp_imm(0u, 28u));
    b_gt28 = a64_emit(&b, 0u);
    emit_ire_stop(&b, 36u, 190u, 170u);

    a64_patch_bcond_here(&b, b_gt28, Z63_CC_HI);
    a64_emit(&b, a64_cmp_imm(0u, 42u));
    b_gt42 = a64_emit(&b, 0u);
    emit_ire_stop(&b, 52u, 230u, 105u);

    a64_patch_bcond_here(&b, b_gt42, Z63_CC_HI);
    a64_emit(&b, a64_cmp_imm(0u, 65u));
    b_gt65 = a64_emit(&b, 0u);
    emit_ire_stop(&b, 115u, 175u, 45u);

    a64_patch_bcond_here(&b, b_gt65, Z63_CC_HI);
    a64_emit(&b, a64_cmp_imm(0u, 224u));
    b_lt224 = a64_emit(&b, 0u);
    emit_ire_stop(&b, 120u, 90u, 240u);

    a64_patch_bcond_here(&b, b_lt224, Z63_CC_CC);
    a64_emit(&b, a64_cmp_imm(0u, 205u));
    b_lt205 = a64_emit(&b, 0u);
    emit_ire_stop(&b, 210u, 30u, 145u);

    a64_patch_bcond_here(&b, b_lt205, Z63_CC_CC);
    a64_emit(&b, a64_cmp_imm(0u, 108u));
    b_lt108 = a64_emit(&b, 0u);
    a64_emit(&b, a64_cmp_imm(0u, 120u));
    b_gt120 = a64_emit(&b, 0u);
    emit_ire_stop(&b, 135u, 75u, 65u);

    a64_patch_bcond_here(&b, b_gt120, Z63_CC_HI);
    a64_emit(&b, a64_cmp_imm(0u, 134u));
    b_lt134 = a64_emit(&b, 0u);
    a64_emit(&b, a64_cmp_imm(0u, 148u));
    b_gt148 = a64_emit(&b, 0u);
    emit_ire_stop(&b, 165u, 135u, 195u);

    /* default: (y, 128, 128) */
    a64_patch_bcond_here(&b, b_lt108, Z63_CC_CC);
    a64_patch_bcond_here(&b, b_lt134, Z63_CC_CC);
    a64_patch_bcond_here(&b, b_gt148, Z63_CC_HI);
    a64_emit(&b, a64_movz(1u, 0x8000u, 0u, 0u));
    a64_emit(&b, a64_movk(1u, 0x0080u, 16u, 0u));
    a64_emit(&b, a64_orr_reg(0u, 1u, 0u, 0u));
    a64_emit(&b, 0xD65F03C0U); /* ret */
    a64_flush_buf(&b, cave, 0x700u);
}

static int cfg_valid(const z63_osd_cfg_t *c)
{
    if (!c)
        return 0;
    if (c->frame_mode > (uint8_t)Z63_OSD_FRAME_9_16)
        return 0;
    if (c->false_color > 1u || c->crosshair > 1u)
        return 0;
    return 1;
}

static int cfg_any_enabled(const z63_osd_cfg_t *c)
{
    return (c->frame_mode != 0u || c->false_color != 0u || c->crosshair != 0u) ? 1 : 0;
}

static void frame_ratio(uint8_t frame_mode, uint32_t *num, uint32_t *den)
{
    switch ((z63_osd_frame_t)frame_mode) {
    case Z63_OSD_FRAME_239:  *num = 239u; *den = 100u; break;
    case Z63_OSD_FRAME_185:  *num = 185u; *den = 100u; break;
    case Z63_OSD_FRAME_4_3:  *num = 4u;   *den = 3u;   break;
    case Z63_OSD_FRAME_1_1:  *num = 1u;   *den = 1u;   break;
    case Z63_OSD_FRAME_9_16: *num = 9u;   *den = 16u;  break;
    default:                 *num = 16u;  *den = 9u;   break;
    }
}

void z63_osd_build_ire_lut(uint8_t lut_bytes[256u * 4u])
{
    uint32_t y;
    for (y = 0u; y < 256u; y++) {
        uint8_t yo = (uint8_t)y;
        uint8_t uo = 128u;
        uint8_t vo = 128u;
        if (y <= 28u) {
            yo = 36u; uo = 190u; vo = 170u;       /* < 6% IRE: Purple */
        } else if (y <= 42u) {
            yo = 52u; uo = 230u; vo = 105u;       /* 6..12% IRE: Blue */
        } else if (y <= 65u) {
            yo = 115u; uo = 175u; vo = 45u;       /* 13..22% IRE: Cyan */
        } else if (y >= 108u && y <= 120u) {
            yo = 135u; uo = 75u; vo = 65u;        /* 40..46% IRE: 18% gray Green */
        } else if (y >= 134u && y <= 148u) {
            yo = 165u; uo = 135u; vo = 195u;      /* 52..58% IRE: Skin Pink */
        } else if (y >= 205u && y <= 223u) {
            yo = 210u; uo = 30u; vo = 145u;       /* 83..92% IRE: Highlight Yellow */
        } else if (y >= 224u) {
            yo = 120u; uo = 90u; vo = 240u;       /* >= 93% IRE: Clip Red */
        }
        lut_bytes[y * 4u + 0u] = yo;
        lut_bytes[y * 4u + 1u] = uo;
        lut_bytes[y * 4u + 2u] = vo;
        lut_bytes[y * 4u + 3u] = 0u;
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
    /* 0x40E7AA14: stock bl #0x40cd94c4 (0x97F97AAC) -> bl OSD_STUB_VA */
    s[0] = (z63_a64_word_slot_t){
        Z63_VA_LV_DISP_SUBMIT_BL,
        0x97F97AACU,
        a64_bl(Z63_VA_LV_DISP_SUBMIT_BL, OSD_STUB_VA)
    };
}

static void build_cave(const z63_osd_cfg_t *cfg, uint8_t cave[Z63_OSD_CAVE_SIZE])
{
    uint32_t w[512];
    a64_buf_t b;
    uint32_t i;
    uint32_t b_pass[10];
    uint32_t npass = 0u;
    uint32_t fnum = 16u, fden = 9u;
    uint32_t b_skip_uv;

    for (i = 0u; i < Z63_OSD_CAVE_SIZE; i++)
        cave[i] = 0u;

    frame_ratio(cfg->frame_mode, &fnum, &fden);

    /*
     * Entry stub @ +0x000 (0x416F4000):
     *   Save x29,x30, x0..x5 (ADisplayDriver args), x19..x28 on 0x90-byte stack frame.
     *   On any invalid geometry / non-8bit mode / out-of-RAM pointer, fall straight
     *   through to restoring regs and tail-calling stock 0x40CD94C4 without touching RAM.
     */
    a64_init_buf(&b, w, OSD_STUB_VA);
    a64_emit(&b, a64_sub_imm(31u, 31u, 0x90u, 1u));
    a64_emit(&b, a64_stp_off(29u, 30u, 31u, 0x00));
    a64_emit(&b, a64_stp_off(0u, 1u, 31u, 0x10));
    a64_emit(&b, a64_stp_off(2u, 3u, 31u, 0x20));
    a64_emit(&b, a64_stp_off(4u, 5u, 31u, 0x30));
    a64_emit(&b, a64_stp_off(19u, 20u, 31u, 0x40));
    a64_emit(&b, a64_stp_off(21u, 22u, 31u, 0x50));
    a64_emit(&b, a64_stp_off(23u, 24u, 31u, 0x60));
    a64_emit(&b, a64_stp_off(25u, 26u, 31u, 0x70));
    a64_emit(&b, a64_stp_off(27u, 28u, 31u, 0x80));

    /* Pre-flight surface checks on desc (x1) */
    b_pass[npass++] = a64_emit(&b, 0u);                  /* cbz x1, pass */
    a64_emit(&b, a64_ldr_w(8u, 1u, 0x0Cu));              /* pack_mode (0=8bit) */
    b_pass[npass++] = a64_emit(&b, 0u);                  /* cbnz w8, pass */
    a64_emit(&b, a64_ldrh(19u, 1u, 0x14u));              /* w19 = src_w */
    a64_emit(&b, a64_ldrh(20u, 1u, 0x16u));              /* w20 = src_h */
    a64_emit(&b, a64_ldrh(21u, 1u, 0x10u));              /* w21 = y_stride */
    a64_emit(&b, a64_ldrh(22u, 1u, 0x12u));              /* w22 = uv_stride */
    a64_emit(&b, a64_cmp_imm(19u, 160u));
    b_pass[npass++] = a64_emit(&b, 0u);                  /* b.cc pass */
    a64_emit(&b, a64_cmp_imm(20u, 120u));
    b_pass[npass++] = a64_emit(&b, 0u);                  /* b.cc pass */
    a64_emit(&b, a64_movz(8u, 4096u, 0u, 0u));
    a64_emit(&b, a64_cmp_reg(19u, 8u));
    b_pass[npass++] = a64_emit(&b, 0u);                  /* b.hi pass */
    a64_emit(&b, a64_movz(8u, 2160u, 0u, 0u));
    a64_emit(&b, a64_cmp_reg(20u, 8u));
    b_pass[npass++] = a64_emit(&b, 0u);                  /* b.hi pass */
    a64_emit(&b, a64_cmp_reg(21u, 19u));
    b_pass[npass++] = a64_emit(&b, 0u);                  /* b.cc pass */
    a64_emit(&b, a64_movz(8u, 8192u, 0u, 0u));
    a64_emit(&b, a64_cmp_reg(21u, 8u));
    b_pass[npass++] = a64_emit(&b, 0u);                  /* b.hi pass */
    a64_emit(&b, a64_ldr_x(23u, 1u, 0x20u));             /* x23 = y_plane */
    a64_emit(&b, a64_ldr_x(24u, 1u, 0x28u));             /* x24 = uv_plane */
    {
        uint32_t b_yok;
        a64_emit(&b, a64_lsr_imm(8u, 23u, 30u, 1u));
        a64_emit(&b, a64_cmp_x_imm(8u, 0x28u));          /* 0x0A00000000..0x0A3FFFFFFF */
        b_yok = a64_emit(&b, 0u);                        /* b.eq y_ok */
        a64_emit(&b, a64_sub_imm(8u, 8u, 0x21u, 1u));    /* 0x0840000000..0x08BFFFFFFF */
        a64_emit(&b, a64_cmp_x_imm(8u, 1u));
        b_pass[npass++] = a64_emit(&b, 0u);              /* b.hi pass */
        a64_patch_bcond_here(&b, b_yok, Z63_CC_EQ);
    }
    a64_emit(&b, a64_ldr_w(25u, 1u, 0x30u));             /* w25 = fmt (0=NV12, 4=NV16) */
    a64_emit(&b, a64_movz(27u, 0u, 0u, 0u));             /* w27 = dirty_y flag */

    /* ---- 1. IRE False Color ---- */
    if (cfg->false_color) {
        uint32_t br_skip_fc[5];
        uint32_t nfc = 0u;
        uint32_t b_uv16, b_uvdone;
        uint64_t fc_row_va, fc_col_va;

        {
            uint32_t b_uvok;
            a64_emit(&b, a64_lsr_imm(8u, 24u, 30u, 1u));
            a64_emit(&b, a64_cmp_x_imm(8u, 0x28u));      /* 0x0A00000000..0x0A3FFFFFFF */
            b_uvok = a64_emit(&b, 0u);                   /* b.eq uv_ok */
            a64_emit(&b, a64_sub_imm(8u, 8u, 0x21u, 1u));/* 0x0840000000..0x08BFFFFFFF */
            a64_emit(&b, a64_cmp_x_imm(8u, 1u));
            br_skip_fc[nfc++] = a64_emit(&b, 0u);        /* b.hi skip_fc */
            a64_patch_bcond_here(&b, b_uvok, Z63_CC_EQ);
        }
        a64_emit(&b, a64_cmp_reg(22u, 19u));
        br_skip_fc[nfc++] = a64_emit(&b, 0u);            /* b.cc skip_fc */
        a64_emit(&b, a64_movz(8u, 8192u, 0u, 0u));
        a64_emit(&b, a64_cmp_reg(22u, 8u));
        br_skip_fc[nfc++] = a64_emit(&b, 0u);            /* b.hi skip_fc */
        a64_emit(&b, a64_cmp_imm(25u, 0u));
        b_uv16 = a64_emit(&b, 0u);                      /* b.eq fc_start (nv12) */
        a64_emit(&b, a64_cmp_imm(25u, 4u));
        br_skip_fc[nfc++] = a64_emit(&b, 0u);            /* b.ne skip_fc */
        a64_patch_bcond_here(&b, b_uv16, Z63_CC_EQ);

        a64_emit(&b, a64_movz(27u, 1u, 0u, 0u));         /* mark y dirty */
        a64_emit(&b, a64_lsr_imm(8u, 19u, 1u, 0u));      /* w28 = w_even = (src_w >> 1) << 1 */
        a64_emit(&b, a64_lsl_imm(28u, 8u, 1u, 0u));
        br_skip_fc[nfc++] = a64_emit(&b, 0u);            /* cbz w28, skip_fc */
        a64_emit(&b, a64_movz(8u, 0u, 0u, 0u));          /* w8 = row y = 0 */

        fc_row_va = a64_pc(&b);
        a64_emit(&b, a64_mul(9u, 8u, 21u, 1u));          /* x9 = y * y_stride */
        a64_emit(&b, a64_add_reg(9u, 23u, 9u, 1u));      /* x9 = &y_plane[y * y_stride] */

        /* uv row index in w10: if w25 == 4 -> y, else y >> 1 */
        a64_emit(&b, a64_lsr_imm(10u, 8u, 1u, 0u));
        a64_emit(&b, a64_cmp_imm(25u, 4u));
        a64_emit(&b, a64_csel(10u, 8u, 10u, Z63_CC_EQ));
        a64_emit(&b, a64_mul(10u, 10u, 22u, 1u));
        a64_emit(&b, a64_add_reg(10u, 24u, 10u, 1u));    /* x10 = &uv_plane[uv_row * uv_stride] */

        /* write UV when fmt==4 (nv16) or (y & 1)==0 (nv12 even lines) */
        a64_emit(&b, a64_and_w_mask1(11u, 8u));
        a64_emit(&b, a64_cmp_imm(25u, 4u));
        a64_emit(&b, a64_csel(11u, 31u, 11u, Z63_CC_EQ)); /* w11 = 0 iff write UV */

        a64_emit(&b, a64_movz(12u, 0u, 0u, 0u));         /* x12 = col x = 0 */
        fc_col_va = a64_pc(&b);
        a64_emit(&b, a64_ldrb_reg(0u, 9u, 12u));         /* w0 = Y[x] */
        a64_emit_bl(&b, OSD_IRE_FN_VA);
        a64_emit(&b, a64_mov_reg(13u, 0u, 0u));          /* w13 = ire(Y0) = 0|V|U|Y */
        a64_emit(&b, a64_add_imm(14u, 12u, 1u, 0u));
        a64_emit(&b, a64_ldrb_reg(0u, 9u, 14u));         /* w0 = Y[x+1] */
        a64_emit_bl(&b, OSD_IRE_FN_VA);
        a64_emit(&b, a64_mov_reg(15u, 0u, 0u));          /* w15 = ire(Y1) */

        a64_emit(&b, a64_strb_reg(13u, 9u, 12u));
        a64_emit(&b, a64_strb_reg(15u, 9u, 14u));

        b_skip_uv = a64_emit(&b, 0u);                    /* cbnz w11, fc_next_col */
        a64_emit(&b, a64_lsr_imm(15u, 13u, 8u, 0u));     /* U */
        a64_emit(&b, a64_strb_reg(15u, 10u, 12u));
        a64_emit(&b, a64_lsr_imm(15u, 13u, 16u, 0u));    /* V */
        a64_emit(&b, a64_strb_reg(15u, 10u, 14u));
        a64_patch_cbnzw_here(&b, b_skip_uv, 11u);

        a64_emit(&b, a64_add_imm(12u, 12u, 2u, 0u));
        a64_emit(&b, a64_cmp_reg(12u, 28u));
        a64_emit_bcond(&b, Z63_CC_CC, fc_col_va);

        a64_emit(&b, a64_add_imm(8u, 8u, 1u, 0u));
        a64_emit(&b, a64_cmp_reg(8u, 20u));
        a64_emit_bcond(&b, Z63_CC_CC, fc_row_va);

        /* Flush UV buffer D-cache (clean + invalidate via C2.01 0x40D322DC(addr, len)) */
        a64_emit(&b, a64_lsr_imm(9u, 20u, 1u, 0u));      /* uv_rows = src_h >> 1 */
        a64_emit(&b, a64_cmp_imm(25u, 4u));
        a64_emit(&b, a64_csel(9u, 20u, 9u, Z63_CC_EQ));
        a64_emit(&b, a64_mov_reg(0u, 24u, 1u));          /* x0 = uv_plane */
        a64_emit(&b, a64_mul(1u, 9u, 22u, 0u));          /* w1 = uv_rows * uv_stride */
        a64_emit_bl(&b, Z63_VA_CACHE_FLUSH);

        b_uvdone = a64_emit(&b, 0u);
        a64_patch_bcond_here(&b, br_skip_fc[0], Z63_CC_HI);
        a64_patch_bcond_here(&b, br_skip_fc[1], Z63_CC_CC);
        a64_patch_bcond_here(&b, br_skip_fc[2], Z63_CC_HI);
        a64_patch_bcond_here(&b, br_skip_fc[3], Z63_CC_NE);
        a64_patch_cbzw_here(&b, br_skip_fc[4], 28u);
        a64_patch_b_here(&b, b_uvdone);
    }

    /* ---- 2. Frame Lines Guide ---- */
    if (cfg->frame_mode != 0u) {
        uint32_t b_vert, b_got_box, b_skip_box1, b_skip_box2;
        uint64_t hl_x_va, vl_y_va;

        /* Compute centered rect (w8=x0, w9=y0, w10=x1, w11=y1) */
        a64_emit(&b, a64_movz(12u, fden, 0u, 0u));
        a64_emit(&b, a64_movz(13u, fnum, 0u, 0u));
        a64_emit(&b, a64_mul(12u, 19u, 12u, 1u));        /* src_w * fden */
        a64_emit(&b, a64_mul(13u, 20u, 13u, 1u));        /* src_h * fnum */
        a64_emit(&b, a64_cmp_x_reg(12u, 13u));
        b_vert = a64_emit(&b, 0u);                       /* b.gt box_vert */

        /* box_horiz: bw = (src_w & ~1), bh = ((bw * fden / fnum) & ~1) */
        a64_emit(&b, a64_lsr_imm(14u, 19u, 1u, 0u));
        a64_emit(&b, a64_lsl_imm(14u, 14u, 1u, 0u));     /* bw in w14 */
        a64_emit(&b, a64_movz(15u, fden, 0u, 0u));
        a64_emit(&b, a64_movz(26u, fnum, 0u, 0u));
        a64_emit(&b, a64_mul(15u, 14u, 15u, 1u));
        a64_emit(&b, a64_udiv(15u, 15u, 26u, 1u));
        a64_emit(&b, a64_lsr_imm(15u, 15u, 1u, 0u));
        a64_emit(&b, a64_lsl_imm(15u, 15u, 1u, 0u));     /* bh in w15 */
        a64_emit(&b, a64_cmp_reg(15u, 20u));
        a64_emit(&b, a64_csel(15u, 20u, 15u, Z63_CC_HI));
        b_got_box = a64_emit(&b, 0u);

        /* box_vert: bh = (src_h & ~1), bw = ((bh * fnum / fden) & ~1) */
        a64_patch_bcond_here(&b, b_vert, Z63_CC_GT);
        a64_emit(&b, a64_lsr_imm(15u, 20u, 1u, 0u));
        a64_emit(&b, a64_lsl_imm(15u, 15u, 1u, 0u));     /* bh in w15 */
        a64_emit(&b, a64_movz(14u, fnum, 0u, 0u));
        a64_emit(&b, a64_movz(26u, fden, 0u, 0u));
        a64_emit(&b, a64_mul(14u, 15u, 14u, 1u));
        a64_emit(&b, a64_udiv(14u, 14u, 26u, 1u));
        a64_emit(&b, a64_lsr_imm(14u, 14u, 1u, 0u));
        a64_emit(&b, a64_lsl_imm(14u, 14u, 1u, 0u));     /* bw in w14 */
        a64_emit(&b, a64_cmp_reg(14u, 19u));
        a64_emit(&b, a64_csel(14u, 19u, 14u, Z63_CC_HI));

        /* Compute x0, y0, x1, y1 */
        a64_patch_b_here(&b, b_got_box);
        a64_emit(&b, a64_cmp_imm(14u, 16u));
        b_skip_box1 = a64_emit(&b, 0u);                  /* b.cc skip_box */
        a64_emit(&b, a64_cmp_imm(15u, 16u));
        b_skip_box2 = a64_emit(&b, 0u);                  /* b.cc skip_box */

        a64_emit(&b, a64_sub_reg(8u, 19u, 14u, 0u));
        a64_emit(&b, a64_lsr_imm(8u, 8u, 2u, 0u));
        a64_emit(&b, a64_lsl_imm(8u, 8u, 1u, 0u));       /* w8 = x0 (even) */
        a64_emit(&b, a64_add_reg(10u, 8u, 14u, 0u));     /* w10 = x1 */

        a64_emit(&b, a64_sub_reg(9u, 20u, 15u, 0u));
        a64_emit(&b, a64_lsr_imm(9u, 9u, 2u, 0u));
        a64_emit(&b, a64_lsl_imm(9u, 9u, 1u, 0u));       /* w9 = y0 (even) */
        a64_emit(&b, a64_add_reg(11u, 9u, 15u, 0u));     /* w11 = y1 */

        /* Top 2 rows (y0, y0+1) and Bottom 2 rows (y1-2, y1-1) pointers in x12, x13 */
        a64_emit(&b, a64_mul(12u, 9u, 21u, 1u));
        a64_emit(&b, a64_add_reg(12u, 23u, 12u, 1u));    /* &y[y0] */
        a64_emit(&b, a64_sub_imm(13u, 11u, 2u, 0u));
        a64_emit(&b, a64_mul(13u, 13u, 21u, 1u));
        a64_emit(&b, a64_add_reg(13u, 23u, 13u, 1u));    /* &y[y1 - 2] */
        a64_emit(&b, a64_add_reg(26u, 12u, 21u, 1u));    /* &y[y0 + 1] */
        a64_emit(&b, a64_add_reg(28u, 13u, 21u, 1u));    /* &y[y1 - 1] */

        a64_emit(&b, a64_movz(14u, OSD_LUMA_WHITE, 0u, 0u));
        a64_emit(&b, a64_mov_reg(15u, 8u, 0u));          /* x = x0 */
        hl_x_va = a64_pc(&b);
        a64_emit(&b, a64_strb_reg(14u, 12u, 15u));
        a64_emit(&b, a64_strb_reg(14u, 26u, 15u));
        a64_emit(&b, a64_strb_reg(14u, 13u, 15u));
        a64_emit(&b, a64_strb_reg(14u, 28u, 15u));
        a64_emit(&b, a64_add_imm(15u, 15u, 1u, 0u));
        a64_emit(&b, a64_cmp_reg(15u, 10u));
        a64_emit_bcond(&b, Z63_CC_CC, hl_x_va);

        /* Left 2 cols (x0, x0+1) and Right 2 cols (x1-2, x1-1) across y = y0..y1-1 */
        a64_emit(&b, a64_add_imm(26u, 8u, 1u, 0u));      /* x0 + 1 */
        a64_emit(&b, a64_sub_imm(28u, 10u, 2u, 0u));     /* x1 - 2 */
        a64_emit(&b, a64_sub_imm(13u, 10u, 1u, 0u));     /* x1 - 1 */
        a64_emit(&b, a64_mov_reg(15u, 9u, 0u));          /* y = y0 */
        vl_y_va = a64_pc(&b);
        a64_emit(&b, a64_mul(12u, 15u, 21u, 1u));
        a64_emit(&b, a64_add_reg(12u, 23u, 12u, 1u));    /* &y[row] */
        a64_emit(&b, a64_strb_reg(14u, 12u, 8u));
        a64_emit(&b, a64_strb_reg(14u, 12u, 26u));
        a64_emit(&b, a64_strb_reg(14u, 12u, 28u));
        a64_emit(&b, a64_strb_reg(14u, 12u, 13u));
        a64_emit(&b, a64_add_imm(15u, 15u, 1u, 0u));
        a64_emit(&b, a64_cmp_reg(15u, 11u));
        a64_emit_bcond(&b, Z63_CC_CC, vl_y_va);

        a64_emit(&b, a64_movz(27u, 1u, 0u, 0u));         /* mark y dirty */
        a64_patch_bcond_here(&b, b_skip_box1, Z63_CC_CC);
        a64_patch_bcond_here(&b, b_skip_box2, Z63_CC_CC);
    }

    /* ---- 3. Center Crosshair (+/-12 px) ---- */
    if (cfg->crosshair) {
        uint64_t ch_x_va, ch_y_va;
        a64_emit(&b, a64_lsr_imm(8u, 19u, 1u, 0u));      /* cx */
        a64_emit(&b, a64_lsr_imm(9u, 20u, 1u, 0u));      /* cy */
        a64_emit(&b, a64_movz(14u, OSD_LUMA_WHITE, 0u, 0u));

        /* Horizontal line at cy: x = cx-12 .. cx+12 */
        a64_emit(&b, a64_mul(12u, 9u, 21u, 1u));
        a64_emit(&b, a64_add_reg(12u, 23u, 12u, 1u));
        a64_emit(&b, a64_sub_imm(10u, 8u, 12u, 0u));
        a64_emit(&b, a64_add_imm(11u, 8u, 13u, 0u));
        ch_x_va = a64_pc(&b);
        a64_emit(&b, a64_strb_reg(14u, 12u, 10u));
        a64_emit(&b, a64_add_imm(10u, 10u, 1u, 0u));
        a64_emit(&b, a64_cmp_reg(10u, 11u));
        a64_emit_bcond(&b, Z63_CC_CC, ch_x_va);

        /* Vertical line at cx: y = cy-12 .. cy+12 */
        a64_emit(&b, a64_sub_imm(10u, 9u, 12u, 0u));
        a64_emit(&b, a64_add_imm(11u, 9u, 13u, 0u));
        ch_y_va = a64_pc(&b);
        a64_emit(&b, a64_mul(12u, 10u, 21u, 1u));
        a64_emit(&b, a64_add_reg(12u, 23u, 12u, 1u));
        a64_emit(&b, a64_strb_reg(14u, 12u, 8u));
        a64_emit(&b, a64_add_imm(10u, 10u, 1u, 0u));
        a64_emit(&b, a64_cmp_reg(10u, 11u));
        a64_emit_bcond(&b, Z63_CC_CC, ch_y_va);

        a64_emit(&b, a64_movz(27u, 1u, 0u, 0u));         /* mark y dirty */
    }

    /* Flush y_plane D-cache (clean + invalidate via C2.01 0x40D322DC(addr, len)) */
    {
        uint32_t b_noflush = a64_emit(&b, 0u);
        a64_emit(&b, a64_mov_reg(0u, 23u, 1u));          /* x0 = y_plane */
        a64_emit(&b, a64_mul(1u, 20u, 21u, 0u));         /* w1 = src_h * y_stride */
        a64_emit_bl(&b, Z63_VA_CACHE_FLUSH);
        a64_patch_cbzw_here(&b, b_noflush, 27u);
    }

    /* pass_through: patch all early bailouts here */
    a64_patch_cbzx_here(&b, b_pass[0], 1u);
    a64_patch_cbnzw_here(&b, b_pass[1], 8u);
    a64_patch_bcond_here(&b, b_pass[2], Z63_CC_CC);
    a64_patch_bcond_here(&b, b_pass[3], Z63_CC_CC);
    a64_patch_bcond_here(&b, b_pass[4], Z63_CC_HI);
    a64_patch_bcond_here(&b, b_pass[5], Z63_CC_HI);
    a64_patch_bcond_here(&b, b_pass[6], Z63_CC_CC);
    a64_patch_bcond_here(&b, b_pass[7], Z63_CC_HI);
    a64_patch_bcond_here(&b, b_pass[8], Z63_CC_HI);

    a64_emit(&b, a64_ldp_off(27u, 28u, 31u, 0x80));
    a64_emit(&b, a64_ldp_off(25u, 26u, 31u, 0x70));
    a64_emit(&b, a64_ldp_off(23u, 24u, 31u, 0x60));
    a64_emit(&b, a64_ldp_off(21u, 22u, 31u, 0x50));
    a64_emit(&b, a64_ldp_off(19u, 20u, 31u, 0x40));
    a64_emit(&b, a64_ldp_off(4u, 5u, 31u, 0x30));
    a64_emit(&b, a64_ldp_off(2u, 3u, 31u, 0x20));
    a64_emit(&b, a64_ldp_off(0u, 1u, 31u, 0x10));
    a64_emit(&b, a64_ldp_off(29u, 30u, 31u, 0x00));
    a64_emit(&b, a64_add_imm(31u, 31u, 0x90u, 1u));
    a64_emit_b(&b, Z63_VA_DISP_DRV_SUBMIT);
    a64_flush_buf(&b, cave, 0x000u);

    /* Pure I-cache IRE classifier @ +0x700 */
    build_ire_fn(cave);

    /* LUT @ +0x800 (kept for host test inspection) */
    z63_osd_build_ire_lut(cave + 0x800u);

    /* Metadata @ +0xFF0 */
    wr32_le(cave + 0xFF0u, OSD_META_MAGIC);
    cave[0xFF4u] = cfg->frame_mode;
    cave[0xFF5u] = cfg->false_color;
    cave[0xFF6u] = cfg->crosshair;
    cave[0xFF7u] = 0u;
    wr32_le(cave + 0xFF8u, fnum);
    wr32_le(cave + 0xFFCu, fden);
}

int z63_osd_overlay_detect_io(const z63_mem_io_t *io, z63_osd_cfg_t *out_cfg)
{
    z63_a64_word_slot_t slots[1];
    int state;
    uint32_t magic, packed;
    z63_osd_cfg_t cand;
    uint8_t cave[Z63_OSD_CAVE_SIZE];
    int all_e = 0;

    if (!io || !io->read32)
        return -1;
    fill_slots(slots);
    state = z63_a64_inspect_slots(io, slots, 1u);
    if (state < 0)
        return -1;

    if (state == 0) {
        if (out_cfg) {
            out_cfg->frame_mode = 0u;
            out_cfg->false_color = 0u;
            out_cfg->crosshair = 0u;
        }
        return 0;
    }

    magic = io->read32(io->ctx, OSD_META_VA);
    packed = io->read32(io->ctx, OSD_META_VA + 4u);
    cand.frame_mode  = (uint8_t)(packed & 0xFFu);
    cand.false_color = (uint8_t)((packed >> 8) & 0xFFu);
    cand.crosshair   = (uint8_t)((packed >> 16) & 0xFFu);

    if (magic != OSD_META_MAGIC || !cfg_valid(&cand) || !cfg_any_enabled(&cand))
        return -1;
    build_cave(&cand, cave);
    if (z63_a64_range_matches_zero_or_bytes(io, OSD_CAVE_BASE, cave, Z63_OSD_CAVE_SIZE,
                                            NULL, &all_e) != 0)
        return -1;
    if (!all_e)
        return -1;
    if (out_cfg)
        *out_cfg = cand;
    return 1;
}

int z63_osd_overlay_apply_io(const z63_mem_io_t *io, const z63_osd_cfg_t *cfg)
{
    z63_a64_word_slot_t slots[1];
    z63_osd_cfg_t cur_cfg;
    uint8_t cave[Z63_OSD_CAVE_SIZE];
    int cur;
    int32_t rc;

    if (!io || !io->read32 || !io->patch32 || !io->patch_block || !cfg_valid(cfg))
        return -1;

    fill_slots(slots);
    cur = z63_osd_overlay_detect_io(io, &cur_cfg);
    if (cur < 0)
        return -1;

    if (!cfg_any_enabled(cfg)) {
        if (cur == 0)
            return 0;
        if (z63_a64_write_slots(io, slots, 1u, 0) != 0)
            return -1;
        return z63_a64_zero_range(io, OSD_CAVE_BASE, Z63_OSD_CAVE_SIZE);
    }

    if (cur == 1 &&
        cur_cfg.frame_mode == cfg->frame_mode &&
        cur_cfg.false_color == cfg->false_color &&
        cur_cfg.crosshair == cfg->crosshair) {
        return 0;
    }

    build_cave(cfg, cave);
    if (cur != 0) {
        int wr = z63_a64_write_slots(io, slots, 1u, 0);
        if (wr != 0)
            return wr;
    }

    rc = io->patch_block(io->ctx, OSD_CAVE_BASE, cave, Z63_OSD_CAVE_SIZE);
    if (rc != 0)
        return (int)rc;
    return z63_a64_write_slots(io, slots, 1u, 1);
}
