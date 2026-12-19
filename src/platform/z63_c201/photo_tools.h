#ifndef FENESTRA_Z63_PHOTO_TOOLS_H
#define FENESTRA_Z63_PHOTO_TOOLS_H

#include "fenestra_platform.h"
#include <stdatomic.h>
#include <stdint.h>

#define FX_Z63_PHOTO_TOOLS_FEATURE "photo_tools"

/* C2.01 DSID keys, independently checked in the stock menu callbacks:
 *   0x07000501 ImageFrame  (0 FX, 1 DX, 4 16:9, 8 1:1; 2/3/6 fail-closed)
 *   0x07000593 ToneMode    (0 SDR, 1 HLG)
 * The Stock release-mode reader in sdk.c already uses 0x2026. */
#define FX_Z63_PHOTO_KEY_IMAGE_AREA UINT32_C(0x07000501)
#define FX_Z63_PHOTO_KEY_TONE_MODE  UINT32_C(0x07000593)
#define FX_Z63_PHOTO_KEY_RELEASE    UINT32_C(0x00002026)

/* Source: unmodified Nikon Z6III C2.01 eg.bi
 * (SHA-256 236bbd874e0942fd91fb54a99af456f4ebcc0fd966af930753c43efd1839fe87).
 * Still-capture combo/mode live at ctx+0x294 / ctx+0x2FC (0 = JPEG,
 * 1 = HEIF); HEIF uses DCF type 1 and container job 3. */
#define FX_Z63_PHOTO_SDR_MODE_JPEG    UINT32_C(0)
#define FX_Z63_PHOTO_SDR_MODE_HEIF    UINT32_C(1)
#define FX_Z63_PHOTO_DCF_TYPE_HEIF    UINT32_C(1)
#define FX_Z63_PHOTO_CONTAINER_HEIF   UINT32_C(3)
#define FX_Z63_PHOTO_CTX_COMBO_OFFSET 0x294u
#define FX_Z63_PHOTO_CTX_MODE_OFFSET  0x2FCu

enum {
    FX_Z63_PHOTO_AREA_FX = 0u,
    FX_Z63_PHOTO_AREA_DX = 1u,
    FX_Z63_PHOTO_AREA_43 = 2u,    /* retired: never written */
    FX_Z63_PHOTO_AREA_239 = 3u,   /* retired: never written */
    FX_Z63_PHOTO_AREA_169 = 4u,
    FX_Z63_PHOTO_AREA_6524 = 6u,  /* retired: never written */
    FX_Z63_PHOTO_AREA_11 = 8u,
};

struct FxZ63PortState;

typedef struct {
    _Atomic uint32_t lock;
    _Atomic uint32_t sdr_heif;
    _Atomic uint32_t image_area;
    _Atomic uint32_t raw_uncropped;
    _Atomic uint32_t stock_area;
    _Atomic uint32_t selected_custom;
} FxZ63PhotoTools;

void fx_z63_photo_tools_init(FxZ63PhotoTools *);
void fx_z63_photo_tools_arm(struct FxZ63PortState *);
FxResult fx_z63_photo_tools_rollback(struct FxZ63PortState *);
void fx_z63_photo_tools_reset(struct FxZ63PortState *);

int fx_z63_photo_tools_menu_allowed(const struct FxZ63PortState *);
int fx_z63_photo_tools_sdr_heif_wired(void);
int fx_z63_photo_tools_sdr_menu_allowed(const struct FxZ63PortState *);
int fx_z63_photo_tools_sdr_heif(const struct FxZ63PortState *);
int fx_z63_photo_tools_sdr_preimage_ok(void);
int fx_z63_photo_tools_sdr_route_ready(const struct FxZ63PortState *);
uint32_t fx_z63_photo_tools_sdr_effective_mode(const struct FxZ63PortState *,
                                               uint32_t stock_mode, uint32_t combo);
uint32_t fx_z63_photo_tools_sdr_chain_mode(const struct FxZ63PortState *,
                                           uint32_t stock_mode, uint32_t combo,
                                           uint32_t dcf_type,
                                           uint32_t container_job);
uint32_t fx_z63_photo_tools_sdr_apply_ctx(void *);
int fx_z63_photo_tools_raw_uncropped(const struct FxZ63PortState *);
uint32_t fx_z63_photo_tools_image_area(const struct FxZ63PortState *);
int fx_z63_photo_tools_ordinary_mode(const struct FxZ63PortState *);

FxResult fx_z63_photo_tools_select_sdr(struct FxZ63PortState *, int heif);
FxResult fx_z63_photo_tools_select_area(struct FxZ63PortState *, uint32_t area);
FxResult fx_z63_photo_tools_toggle_raw(struct FxZ63PortState *);
int fx_z63_photo_tools_sync_area(struct FxZ63PortState *, uint32_t *area);

#endif
