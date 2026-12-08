#ifndef NLR_Z63P_BRIDGE_H
#define NLR_Z63P_BRIDGE_H

#include "nlr.h"
#include "z63patch_c201.h"

#ifdef __cplusplus
extern "C" {
#endif

uint64_t z63p_nl_read_cntpct(void);
void     z63p_nl_init_io(const struct nlr_api *api, z63p_io_t *io);

int  z63p_nl_load_from_card(const struct nlr_api *api, const z63p_io_t *io, uint64_t *out_build_id);
int  z63p_nl_cfg_read(const struct nlr_api *api, z63p_cfg_t *cfg);
int  z63p_nl_cfg_write(const struct nlr_api *api, const z63p_cfg_t *cfg);

#define Z63P_LIVE_BIT_R3D_NE    (1u << 0)
#define Z63P_LIVE_BIT_LOG3G10   (1u << 1)
#define Z63P_LIVE_BIT_NRAW_TIER (1u << 2)
#define Z63P_LIVE_BIT_NRAW_CROP (1u << 3)
#define Z63P_LIVE_BIT_OSD       (1u << 4)
#define Z63P_LIVE_BIT_PEAKING   (1u << 5)
#define Z63P_LIVE_BIT_QUALITY   (1u << 6)

int  z63p_nl_live_cfg_read(const struct nlr_api *api, z63p_live_cfg_t *cfg);
int  z63p_nl_live_cfg_write(const struct nlr_api *api, const z63p_live_cfg_t *cfg);
void z63p_nl_live_capture(const z63p_io_t *io, z63p_live_cfg_t *out);
int  z63p_nl_live_apply(const z63p_io_t *io, const z63p_live_cfg_t *cfg,
                        uint32_t *out_applied, uint32_t *out_errors);
int  z63p_nl_font_enable(const struct nlr_api *api, int *out_rc);

const char *z63p_nl_status_text(const z63p_status_t *st);
const char *z63p_nl_error_text(int rc);
void        z63p_nl_write_stat(const struct nlr_api *api, const char *fname,
                               int sel, int rc, const z63p_status_t *st);

#ifdef __cplusplus
}
#endif

#endif /* NLR_Z63P_BRIDGE_H */
