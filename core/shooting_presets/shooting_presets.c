#include "shooting_presets.h"
#include "z63_fw_addrs.h"

int z63_setting_verify_c201_io(const z63_mem_io_t *io)
{
    uint32_t w_get, w_set;
    if (!io || !io->read32)
        return -1;
    w_get = io->read32(io->ctx, Z63_VA_GET_SETTING);
    w_set = io->read32(io->ctx, Z63_VA_SET_SETTING);
    /* 0x403FFCD0: b #0x410df0bc (0x14337CFB); 0x403FFCD4: b #0x410df3d0 (0x14337DBF) */
    if (w_get != 0x14337CFBU || w_set != 0x14337DBFU)
        return -1;
    return 0;
}

static int write_and_verify(const z63_setting_io_t *sio, uint32_t key, uint32_t val)
{
    uint32_t rb;
    if (!sio || !sio->get_setting || !sio->set_setting)
        return -1;
    sio->set_setting(sio->ctx, key, val);
    rb = sio->get_setting(sio->ctx, key);
    return (rb == val) ? 0 : -1;
}

int z63_shoot_read_state(const z63_setting_io_t *sio, z63_shoot_state_t *out)
{
    if (!sio || !sio->get_setting || !out)
        return -1;
    out->picture_control = sio->get_setting(sio->ctx, Z63_KEY_PICTURE_CONTROL);
    out->wb_mode         = sio->get_setting(sio->ctx, Z63_KEY_WB_MODE);
    out->wb_sub          = sio->get_setting(sio->ctx, Z63_KEY_WB_SUB);
    return 0;
}

int z63_shoot_set_pc(const z63_setting_io_t *sio, uint32_t pc_val)
{
    if (pc_val > 3u)
        return -1;
    return write_and_verify(sio, Z63_KEY_PICTURE_CONTROL, pc_val);
}

int z63_shoot_set_wb_mode(const z63_setting_io_t *sio, uint32_t wb_mode)
{
    if (wb_mode > 9u)
        return -1;
    return write_and_verify(sio, Z63_KEY_WB_MODE, wb_mode);
}

int z63_shoot_set_wb_sub(const z63_setting_io_t *sio, uint32_t wb_sub)
{
    if (wb_sub > 3u)
        return -1;
    return write_and_verify(sio, Z63_KEY_WB_SUB, wb_sub);
}

int z63_shoot_read_quality(const z63_setting_io_t *sio, uint32_t *out)
{
    if (!sio || !sio->get_setting || !out)
        return -1;
    *out = sio->get_setting(sio->ctx, Z63_KEY_IMAGE_QUALITY);
    return 0;
}

int z63_shoot_set_quality(const z63_setting_io_t *sio, uint32_t quality)
{
    if (quality != Z63_QUALITY_RAW_JPEG && quality != Z63_QUALITY_RAW &&
        quality != Z63_QUALITY_JPEG)
        return -1;
    return write_and_verify(sio, Z63_KEY_IMAGE_QUALITY, quality);
}

uint32_t z63_shoot_next_quality(uint32_t cur)
{
    if (cur == Z63_QUALITY_RAW_JPEG)
        return Z63_QUALITY_RAW;
    if (cur == Z63_QUALITY_RAW)
        return Z63_QUALITY_JPEG;
    return Z63_QUALITY_RAW_JPEG;
}

int z63_shoot_apply_preset(const z63_setting_io_t *sio, z63_shoot_preset_id_t preset)
{
    uint32_t pc, wb, sub;
    switch (preset) {
    case Z63_PRESET_PORTRAIT_DAY: pc = 1u; wb = 2u; sub = 0u; break;
    case Z63_PRESET_CLOUDY_SOFT:  pc = 0u; wb = 3u; sub = 1u; break;
    case Z63_PRESET_TUNGSTEN_IND: pc = 2u; wb = 5u; sub = 0u; break;
    case Z63_PRESET_MANUAL_KELV:  pc = 3u; wb = 8u; sub = 0u; break;
    default: return -1;
    }
    if (z63_shoot_set_pc(sio, pc) != 0)
        return -1;
    if (z63_shoot_set_wb_mode(sio, wb) != 0)
        return -1;
    if (z63_shoot_set_wb_sub(sio, sub) != 0)
        return -1;
    return 0;
}
