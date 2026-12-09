#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "../core/peaking_unlock/peaking_unlock.h"
#include "../core/quality_unlock/quality_unlock.h"
#include "../core/nraw_crop/nraw_crop.h"
#include "../core/nraw_codec_tiers/nraw_codec_tiers.h"
#include "../core/osd_overlay/osd_overlay.h"
#include "../core/shooting_presets/shooting_presets.h"
#include "../include/z63_fw_addrs.h"
#include "../include/z63_a64_emit.h"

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
} mock_fw_t;

static uint8_t *find_ptr(mock_fw_t *fw, uint64_t va, uint32_t len)
{
    uint32_t i;
    for (i = 0u; i < fw->nranges; i++) {
        uint64_t lo = fw->ranges[i].base;
        uint64_t hi = lo + fw->ranges[i].size;
        if (va >= lo && (va + len) <= hi)
            return fw->ranges[i].data + (va - lo);
    }
    return NULL;
}

static void add_range(mock_fw_t *fw, uint64_t base, uint32_t size)
{
    assert(fw->nranges < MAX_RANGES);
    assert(size <= sizeof(fw->ranges[0].data));
    fw->ranges[fw->nranges].base = base;
    fw->ranges[fw->nranges].size = size;
    memset(fw->ranges[fw->nranges].data, 0, size);
    fw->nranges++;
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

static uint32_t mock_read32(void *ctx, uint64_t va)
{
    mock_fw_t *fw = (mock_fw_t *)ctx;
    uint8_t *p = find_ptr(fw, va, 4u);
    assert(p != NULL);
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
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
    memcpy(p, bytes, len);
    fw->patch_block_calls++;
    return 0;
}

typedef struct mock_settings {
    uint32_t pc;
    uint32_t wb_mode;
    uint32_t wb_sub;
    uint32_t quality;
} mock_settings_t;

static uint32_t mock_get_setting(void *ctx, uint32_t key)
{
    const mock_settings_t *s = (const mock_settings_t *)ctx;
    if (key == Z63_KEY_PICTURE_CONTROL) return s->pc;
    if (key == Z63_KEY_WB_MODE)         return s->wb_mode;
    if (key == Z63_KEY_WB_SUB)          return s->wb_sub;
    if (key == Z63_KEY_IMAGE_QUALITY)   return s->quality;
    return 0xFFFFFFFFu;
}

static void mock_set_setting(void *ctx, uint32_t key, uint32_t val)
{
    mock_settings_t *s = (mock_settings_t *)ctx;
    if (key == Z63_KEY_PICTURE_CONTROL) s->pc = val;
    else if (key == Z63_KEY_WB_MODE)    s->wb_mode = val;
    else if (key == Z63_KEY_WB_SUB)     s->wb_sub = val;
    else if (key == Z63_KEY_IMAGE_QUALITY) s->quality = val;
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
    memset(&fw, 0, sizeof(fw));

    add_range(&fw, Z63_VA_NRAW_TIER_CAVE, Z63_NRAW_TIER_CAVE_SIZE);
    add_range(&fw, Z63_VA_NRAW_CROP_CAVE, Z63_NRAW_CROP_CAVE_SIZE);
    add_range(&fw, Z63_VA_OSD_OVERLAY_CAVE, Z63_OSD_CAVE_SIZE);
    add_range(&fw, Z63_VA_QUALITY_DISP_CAVE, Z63_QUALITY_DISP_CAVE_SIZE);

    write_u32_raw(&fw, Z63_VA_PEAKING_SHOW_W1,    0x2A1F03E1U);
    write_u32_raw(&fw, Z63_VA_PEAKING_EN_W1,      0x2A1F03E1U);
    write_u32_raw(&fw, Z63_VA_NRAW_ROW_STP,       0xA9002A69U);
    write_u32_raw(&fw, Z63_VA_NRAW_FACTOR_MOV,    0x52800049U);
    write_u32_raw(&fw, Z63_VA_NRAW_ROW_STR,       0xF9000A68U);
    write_u32_raw(&fw, Z63_VA_LV_DISP_SUBMIT_BL,  0x97F97AACU);
    write_u32_raw(&fw, Z63_VA_GET_SETTING,        0x14337CFBU);
    write_u32_raw(&fw, Z63_VA_SET_SETTING,        0x14337DBFU);
    /* Real C2.01 words: `bl 0x403BDD94` at the 20 UI / i-menu image-quality sites */
    write_u32_raw(&fw, Z63_VA_QMENU_GET,           0x97FAF3B3U);
    write_u32_raw(&fw, Z63_VA_QMENU_SET,           0x97FAE169U);
    write_u32_raw(&fw, Z63_VA_QMENU_ICON,          0x97FAFDAEU);
    write_u32_raw(&fw, Z63_VA_QMENU_EVT_A,         0x97FD11E6U);
    write_u32_raw(&fw, Z63_VA_QMENU_EVT_B,         0x97FC429EU);
    write_u32_raw(&fw, Z63_VA_QMENU_SUB_SEL,       0x97FD5334U);
    write_u32_raw(&fw, Z63_VA_QMENU_SUB_UPD,       0x97FD5303U);
    write_u32_raw(&fw, Z63_VA_QMENU_SUB_LIST,      0x97FD4402U);
    write_u32_raw(&fw, Z63_VA_QMENU_SUB_ITEM,      0x97FD2125U);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_OPEN,        0x97FC4DCCU);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_STRIP,       0x97FC1393U);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_SEL,         0x97FC0889U);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_COMMIT,      0x97FC0874U);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_SYNC,        0x97FC084CU);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_HINT,        0x97FC0354U);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_TEXT,        0x97FBFF54U);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_IDX,         0x97FBF98FU);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_DETAIL,      0x97FBF899U);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_STYLE,       0x97FBF6CAU);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_TILE_ICON,   0x97FB23D9U);
    write_u32_raw(&fw, Z63_VA_QMENU_ICON_READ,     0x97FC0580U);
    write_u32_raw(&fw, Z63_VA_VIEW_Q_READ_A,       0x97FC4741U);
    write_u32_raw(&fw, Z63_VA_VIEW_Q_READ_B,       0x97FC4705U);
    write_u32_raw(&fw, Z63_VA_UI_BATCH_GET_BL,     0x97FFC486U);

    /* 1. Peaking unlock (#16) */
    assert(z63_peaking_unlock_detect_io(&io) == 0);
    assert(z63_peaking_unlock_apply_io(&io, 1) == 0);
    assert(z63_peaking_unlock_detect_io(&io) == 1);
    fw.patch32_calls = 0u;
    assert(z63_peaking_unlock_apply_io(&io, 1) == 0);
    assert(fw.patch32_calls == 0u);
    assert(z63_peaking_unlock_apply_io(&io, 0) == 0);
    assert(z63_peaking_unlock_detect_io(&io) == 0);

    write_u32_raw(&fw, Z63_VA_PEAKING_SHOW_W1, 0xD503201FU);
    assert(z63_peaking_unlock_detect_io(&io) == -1);
    assert(z63_peaking_unlock_apply_io(&io, 1) == -1);
    write_u32_raw(&fw, Z63_VA_PEAKING_SHOW_W1, 0x2A1F03E1U);

    /* 1b. Image-quality menu & i-menu unlock (#18): 20 BL sites -> mov w0, wzr + 4 display BLs -> cave */
    assert(z63_quality_unlock_detect_io(&io) == 0);
    assert(z63_quality_unlock_apply_io(&io, 1) == 0);
    assert(z63_quality_unlock_detect_io(&io) == 1);
    assert(mock_read32(&fw, Z63_VA_QMENU_GET)          == 0x2A1F03E0U);
    assert(mock_read32(&fw, Z63_VA_QMENU_SET)          == 0x2A1F03E0U);
    assert(mock_read32(&fw, Z63_VA_QMENU_ICON)         == 0x2A1F03E0U);
    assert(mock_read32(&fw, Z63_VA_QMENU_EVT_A)        == 0x2A1F03E0U);
    assert(mock_read32(&fw, Z63_VA_QMENU_EVT_B)        == 0x2A1F03E0U);
    assert(mock_read32(&fw, Z63_VA_IMENU_Q_OPEN)       == 0x2A1F03E0U);
    assert(mock_read32(&fw, Z63_VA_IMENU_Q_STRIP)      == 0x2A1F03E0U);
    assert(mock_read32(&fw, Z63_VA_IMENU_Q_TILE_ICON)  == 0x2A1F03E0U);
    /* display fix: 0x403FFCD0 stays stock; 3 single BLs + 1 batch BL redirect to cave */
    assert(mock_read32(&fw, Z63_VA_GET_SETTING)          == 0x14337CFBU);
    assert(mock_read32(&fw, Z63_VA_QMENU_ICON_READ)      == a64_bl(Z63_VA_QMENU_ICON_READ, Z63_VA_QUALITY_DISP_CAVE));
    assert(mock_read32(&fw, Z63_VA_VIEW_Q_READ_A)        == a64_bl(Z63_VA_VIEW_Q_READ_A, Z63_VA_QUALITY_DISP_CAVE));
    assert(mock_read32(&fw, Z63_VA_VIEW_Q_READ_B)        == a64_bl(Z63_VA_VIEW_Q_READ_B, Z63_VA_QUALITY_DISP_CAVE));
    assert(mock_read32(&fw, Z63_VA_UI_BATCH_GET_BL)      == a64_bl(Z63_VA_UI_BATCH_GET_BL, Z63_VA_QUALITY_DISP_CAVE + 0x80ULL));
    assert(mock_read32(&fw, Z63_VA_QUALITY_DISP_CAVE)    == 0xD10083FFU);
    assert(mock_read32(&fw, Z63_VA_QUALITY_DISP_CAVE + 0x80u) == 0xD100C3FFU);
    assert(mock_read32(&fw, Z63_VA_QUALITY_DISP_CAVE + 0x17Cu) == 0u);
    fw.patch32_calls = 0u;
    assert(z63_quality_unlock_apply_io(&io, 1) == 0);
    assert(fw.patch32_calls == 0u);
    assert(z63_quality_unlock_apply_io(&io, 0) == 0);
    assert(z63_quality_unlock_detect_io(&io) == 0);
    assert(mock_read32(&fw, Z63_VA_QMENU_GET)          == 0x97FAF3B3U);
    assert(mock_read32(&fw, Z63_VA_QMENU_SET)          == 0x97FAE169U);
    assert(mock_read32(&fw, Z63_VA_QMENU_EVT_A)        == 0x97FD11E6U);
    assert(mock_read32(&fw, Z63_VA_QMENU_EVT_B)        == 0x97FC429EU);
    assert(mock_read32(&fw, Z63_VA_IMENU_Q_STRIP)      == 0x97FC1393U);
    assert(mock_read32(&fw, Z63_VA_IMENU_Q_TILE_ICON)  == 0x97FB23D9U);
    assert(mock_read32(&fw, Z63_VA_QMENU_ICON_READ)      == 0x97FC0580U);
    assert(mock_read32(&fw, Z63_VA_UI_BATCH_GET_BL)      == 0x97FFC486U);
    assert(mock_read32(&fw, Z63_VA_QUALITY_DISP_CAVE)    == 0u);
    /* legacy 20-site partial state (state == 2) upgrades cleanly to 1 and reverts cleanly to 0 */
    write_u32_raw(&fw, Z63_VA_IMENU_Q_STRIP, 0x2A1F03E0U);
    assert(z63_quality_unlock_detect_io(&io) == 2);
    assert(z63_quality_unlock_apply_io(&io, 1) == 0);
    assert(z63_quality_unlock_detect_io(&io) == 1);
    assert(z63_quality_unlock_apply_io(&io, 0) == 0);
    assert(z63_quality_unlock_detect_io(&io) == 0);
    /* foreign code in the cave -> refuse */
    write_u32_raw(&fw, Z63_VA_QUALITY_DISP_CAVE + 8u, 0xD503201FU);
    assert(z63_quality_unlock_detect_io(&io) == -1);
    assert(z63_quality_unlock_apply_io(&io, 1) == -1);
    write_u32_raw(&fw, Z63_VA_QUALITY_DISP_CAVE + 8u, 0u);
    assert(z63_quality_unlock_detect_io(&io) == 0);
    /* foreign word at any single site -> refuse, nothing written */
    write_u32_raw(&fw, Z63_VA_IMENU_Q_STRIP, 0xD503201FU);
    assert(z63_quality_unlock_detect_io(&io) == -1);
    fw.patch32_calls = 0u;
    assert(z63_quality_unlock_apply_io(&io, 1) == -1);
    assert(fw.patch32_calls == 0u);
    write_u32_raw(&fw, Z63_VA_IMENU_Q_STRIP, 0x97FC1393U);

    /* 2. N-RAW Crop (#14) composed seamlessly with N-RAW Bitrate Tier (#15) */
    assert(z63_nraw_crop_detect_io(&io) == Z63_NRAW_CROP_STOCK);
    assert(z63_nraw_tier_apply_io(&io, Z63_NRAW_TIER_40_25) == 0);
    assert(z63_nraw_crop_apply_io(&io, Z63_NRAW_CROP_239) == 0);
    assert(z63_nraw_crop_detect_io(&io) == Z63_NRAW_CROP_239);
    assert(z63_nraw_tier_detect_io(&io) == Z63_NRAW_TIER_40_25);

    assert(z63_nraw_crop_apply_io(&io, Z63_NRAW_CROP_4_3) == 0);
    assert(z63_nraw_crop_detect_io(&io) == Z63_NRAW_CROP_4_3);
    assert(z63_nraw_crop_apply_io(&io, Z63_NRAW_CROP_1_1) == 0);
    assert(z63_nraw_crop_detect_io(&io) == Z63_NRAW_CROP_1_1);
    assert(z63_nraw_tier_apply_io(&io, Z63_NRAW_TIER_STOCK) == 0);
    assert(z63_nraw_crop_detect_io(&io) == Z63_NRAW_CROP_1_1);
    assert(z63_nraw_crop_apply_io(&io, Z63_NRAW_CROP_STOCK) == 0);
    assert(z63_nraw_crop_detect_io(&io) == Z63_NRAW_CROP_STOCK);

    /* 3. OSD Overlay (#22): LUT check + multi-mode transitions + clean disarm */
    {
        uint8_t lut[256u * 4u];
        z63_osd_cfg_t cfg, read_cfg;
        z63_osd_build_ire_lut(lut);
        /* Spot check IRE color bands */
        assert(lut[10u * 4u + 1u] == 190u && lut[10u * 4u + 2u] == 170u);   /* <6% purple */
        assert(lut[114u * 4u + 1u] == 75u && lut[114u * 4u + 2u] == 65u);   /* 18% green */
        assert(lut[140u * 4u + 1u] == 135u && lut[140u * 4u + 2u] == 195u); /* skin pink */
        assert(lut[160u * 4u + 0u] == 160u && lut[160u * 4u + 1u] == 128u); /* desat neutral */
        assert(lut[235u * 4u + 1u] == 90u && lut[235u * 4u + 2u] == 240u);  /* clip red */

        assert(z63_osd_overlay_detect_io(&io, &read_cfg) == 0);
        cfg = (z63_osd_cfg_t){Z63_OSD_FRAME_239, 0u, 1u};
        assert(z63_osd_overlay_apply_io(&io, &cfg) == 0);
        assert(z63_osd_overlay_detect_io(&io, &read_cfg) == 1);
        assert(read_cfg.frame_mode == Z63_OSD_FRAME_239 && read_cfg.false_color == 0u && read_cfg.crosshair == 1u);

        cfg = (z63_osd_cfg_t){Z63_OSD_FRAME_9_16, 1u, 1u};
        assert(z63_osd_overlay_apply_io(&io, &cfg) == 0);
        assert(z63_osd_overlay_detect_io(&io, &read_cfg) == 1);
        assert(read_cfg.frame_mode == Z63_OSD_FRAME_9_16 && read_cfg.false_color == 1u && read_cfg.crosshair == 1u);

        /* Verify emitted BL targets: must call 0x40D322DC (x2) and IRE fn (x2), never DMA memset 0x40CAB55C */
        {
            uint32_t bl_flush_cnt = 0u;
            uint32_t bl_ire_cnt = 0u;
            uint32_t bl_dma_memset_cnt = 0u;
            uint32_t off;
            for (off = 0u; off < 0x700u; off += 4u) {
                uint32_t insn = mock_read32(&fw, Z63_VA_OSD_OVERLAY_CAVE + off);
                if ((insn >> 26) == 0x25u) {
                    int64_t imm26 = (int64_t)(insn & 0x03FFFFFFu);
                    uint64_t target;
                    if (imm26 & 0x02000000LL)
                        imm26 -= 0x04000000LL;
                    target = (uint64_t)((int64_t)(Z63_VA_OSD_OVERLAY_CAVE + off) + (imm26 * 4LL));
                    if (target == Z63_VA_CACHE_FLUSH)
                        bl_flush_cnt++;
                    else if (target == (Z63_VA_OSD_OVERLAY_CAVE + 0x700ULL))
                        bl_ire_cnt++;
                    else if (target == 0x40CAB55CULL)
                        bl_dma_memset_cnt++;
                }
            }
            assert(bl_flush_cnt == 2u);
            assert(bl_ire_cnt == 2u);
            assert(bl_dma_memset_cnt == 0u);
        }

        cfg = (z63_osd_cfg_t){Z63_OSD_FRAME_OFF, 0u, 0u};
        assert(z63_osd_overlay_apply_io(&io, &cfg) == 0);
        assert(z63_osd_overlay_detect_io(&io, &read_cfg) == 0);
        for (uint32_t off = 0u; off < Z63_OSD_CAVE_SIZE; off += 4u)
            assert(mock_read32(&fw, Z63_VA_OSD_OVERLAY_CAVE + off) == 0u);

        /* Uninitialized LPDDR noise while unhooked -> detect OFF, enable cleanly */
        for (uint32_t off = 0u; off < Z63_NRAW_CROP_CAVE_SIZE; off += 4u)
            write_u32_raw(&fw, Z63_VA_NRAW_CROP_CAVE + off, 0xFFEFFFF7U);
        for (uint32_t off = 0u; off < Z63_OSD_CAVE_SIZE; off += 4u)
            write_u32_raw(&fw, Z63_VA_OSD_OVERLAY_CAVE + off, 0xFFEFFFF7U);
        assert(z63_nraw_crop_detect_io(&io) == Z63_NRAW_CROP_STOCK);
        assert(z63_osd_overlay_detect_io(&io, &read_cfg) == 0);

        assert(z63_nraw_crop_apply_io(&io, Z63_NRAW_CROP_185) == 0);
        assert(z63_nraw_crop_detect_io(&io) == Z63_NRAW_CROP_185);
        cfg = (z63_osd_cfg_t){Z63_OSD_FRAME_185, 0u, 0u};
        assert(z63_osd_overlay_apply_io(&io, &cfg) == 0);
        assert(z63_osd_overlay_detect_io(&io, &read_cfg) == 1);

        /* Corrupt cave while hooked -> MUST reject, then restore and disarm cleanly */
        {
            uint32_t saved_crop = mock_read32(&fw, Z63_VA_NRAW_CROP_CAVE + 0x10u);
            uint32_t saved_osd  = mock_read32(&fw, Z63_VA_OSD_OVERLAY_CAVE + 0x10u);
            write_u32_raw(&fw, Z63_VA_NRAW_CROP_CAVE + 0x10u, 0xBAD00001U);
            write_u32_raw(&fw, Z63_VA_OSD_OVERLAY_CAVE + 0x10u, 0xBAD00001U);
            assert(z63_nraw_crop_detect_io(&io) == -1);
            assert(z63_nraw_crop_apply_io(&io, Z63_NRAW_CROP_4_3) == -1);
            assert(z63_osd_overlay_detect_io(&io, &read_cfg) == -1);
            assert(z63_osd_overlay_apply_io(&io, &cfg) == -1);
            write_u32_raw(&fw, Z63_VA_NRAW_CROP_CAVE + 0x10u, saved_crop);
            write_u32_raw(&fw, Z63_VA_OSD_OVERLAY_CAVE + 0x10u, saved_osd);
        }
        assert(z63_nraw_crop_apply_io(&io, Z63_NRAW_CROP_STOCK) == 0);
        cfg = (z63_osd_cfg_t){Z63_OSD_FRAME_OFF, 0u, 0u};
        assert(z63_osd_overlay_apply_io(&io, &cfg) == 0);
    }

    /* 4. Shooting presets (#17): C2.01 thunk precheck + set/read-back */
    {
        mock_settings_t st = {0u, 0u, 0u, 3u};
        z63_setting_io_t sio = {mock_get_setting, mock_set_setting, &st};
        z63_shoot_state_t got;

        assert(z63_setting_verify_c201_io(&io) == 0);
        write_u32_raw(&fw, Z63_VA_GET_SETTING, 0xD503201FU);
        assert(z63_setting_verify_c201_io(&io) == -1);
        write_u32_raw(&fw, Z63_VA_GET_SETTING, 0x14337CFBU);

        assert(z63_shoot_apply_preset(&sio, Z63_PRESET_TUNGSTEN_IND) == 0);
        assert(z63_shoot_read_state(&sio, &got) == 0);
        assert(got.picture_control == 2u && got.wb_mode == 5u && got.wb_sub == 0u);
        assert(z63_shoot_set_pc(&sio, 4u) == -1);
        assert(z63_shoot_set_wb_mode(&sio, 10u) == -1);
        assert(z63_shoot_set_wb_sub(&sio, 4u) == -1);

        /* Direct image-quality selection (RAW+JPEG=0, RAW=1, JPEG=3) */
        {
            uint32_t q = 99u;
            assert(z63_shoot_read_quality(&sio, &q) == 0 && q == Z63_QUALITY_JPEG);
            assert(z63_shoot_set_quality(&sio, Z63_QUALITY_RAW_JPEG) == 0);
            assert(z63_shoot_read_quality(&sio, &q) == 0 && q == Z63_QUALITY_RAW_JPEG);
            assert(z63_shoot_set_quality(&sio, Z63_QUALITY_RAW) == 0);
            assert(st.quality == Z63_QUALITY_RAW);
            assert(z63_shoot_set_quality(&sio, 2u) == -1);
            assert(z63_shoot_set_quality(&sio, 4u) == -1);
            assert(st.quality == Z63_QUALITY_RAW);
            assert(z63_shoot_next_quality(Z63_QUALITY_RAW_JPEG) == Z63_QUALITY_RAW);
            assert(z63_shoot_next_quality(Z63_QUALITY_RAW) == Z63_QUALITY_JPEG);
            assert(z63_shoot_next_quality(Z63_QUALITY_JPEG) == Z63_QUALITY_RAW_JPEG);
            assert(z63_shoot_next_quality(2u) == Z63_QUALITY_RAW_JPEG);
            assert(z63_shoot_read_quality(NULL, &q) == -1);
            assert(z63_shoot_read_quality(&sio, NULL) == -1);
        }
    }

    printf("test_p1_modules: all assertions passed.\n");
    return 0;
}
