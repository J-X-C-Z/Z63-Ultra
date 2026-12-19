#ifndef FENESTRA_Z63_PHOTO_TOOLS_H
#define FENESTRA_Z63_PHOTO_TOOLS_H

#include "fenestra_platform.h"
#include "photo_roi.h"
#include <stdatomic.h>
#include <stdint.h>

#define FX_Z63_PHOTO_TOOLS_FEATURE "photo_tools"

/* Route B is deliberately absent from production builds until the read-only
 * camera trace proves all three consumers. */
#ifndef FX_Z63_ROUTE_B_PRODUCTION
#define FX_Z63_ROUTE_B_PRODUCTION 0
#endif

enum {
    FX_Z63_ROUTE_B_JPEG = 0u,
    FX_Z63_ROUTE_B_HEIF = 1u,
    FX_Z63_ROUTE_B_EVIDENCE_QUEUE = 1u << 0,
    FX_Z63_ROUTE_B_EVIDENCE_LIVEVIEW = 1u << 1,
    FX_Z63_ROUTE_B_EVIDENCE_AF = 1u << 2,
};

/* C2.01 DSID keys, independently checked in the stock menu callbacks:
 *   0x07000501 ImageFrame  (0 FX, 1 DX, 4 16:9, 8 1:1; 2/3/6 fail-closed)
 *   0x07000593 ToneMode    (0 SDR, 1 HLG)
 * The Stock release-mode reader in sdk.c already uses 0x2026. */
#define FX_Z63_PHOTO_KEY_IMAGE_AREA UINT32_C(0x07000501)
#define FX_Z63_PHOTO_KEY_TONE_MODE  UINT32_C(0x07000593)
#define FX_Z63_PHOTO_KEY_RELEASE    UINT32_C(0x00002026)

enum {
    FX_Z63_PHOTO_AREA_FX = 0u,
    FX_Z63_PHOTO_AREA_DX = 1u,
    FX_Z63_PHOTO_AREA_43 = 2u,    /* retired: never written */
    FX_Z63_PHOTO_AREA_239 = 3u,   /* retired: never written */
    FX_Z63_PHOTO_AREA_169 = 4u,
    FX_Z63_PHOTO_AREA_6524 = 6u,  /* retired: never written */
    FX_Z63_PHOTO_AREA_11 = 8u,
};

/* FX L packed 8-bit 4:2:2 only. Returns tight output height or zero for stock.
 * The selector is private and must never be written to ImageFrame. */
uint32_t fx_z63_photo_tools_crop_422(uint32_t area, const uint8_t *src,
                                     uint64_t pitch, uint64_t capacity,
                                     uint8_t *dst, uint64_t dst_capacity);

struct FxZ63PortState;

typedef struct {
    _Atomic uint32_t lock;
    _Atomic uint32_t sdr_heif;
    _Atomic uint32_t image_area;
    _Atomic uint32_t raw_uncropped;
    _Atomic uint32_t stock_area;
    _Atomic uint32_t selected_custom;
    _Atomic uint32_t routeb_evidence;
} FxZ63PhotoTools;

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
} FxZ63RouteBView;

typedef struct {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
} FxZ63RouteBAfBox;

void fx_z63_photo_tools_init(FxZ63PhotoTools *);
void fx_z63_photo_tools_arm(struct FxZ63PortState *);
FxResult fx_z63_photo_tools_rollback(struct FxZ63PortState *);
void fx_z63_photo_tools_reset(struct FxZ63PortState *);

int fx_z63_photo_tools_menu_allowed(const struct FxZ63PortState *);
int fx_z63_photo_tools_sdr_heif(const struct FxZ63PortState *);
int fx_z63_photo_tools_raw_uncropped(const struct FxZ63PortState *);
uint32_t fx_z63_photo_tools_image_area(const struct FxZ63PortState *);

FxResult fx_z63_photo_tools_select_sdr(struct FxZ63PortState *, int heif);
FxResult fx_z63_photo_tools_select_area(struct FxZ63PortState *, uint32_t area);
FxResult fx_z63_photo_tools_toggle_raw(struct FxZ63PortState *);
int fx_z63_photo_tools_sync_area(struct FxZ63PortState *, uint32_t *area);

/* Called only at the private, format-specific queue boundary. A zero return
 * means the caller must submit the original stock buffer unchanged. */
int fx_z63_photo_tools_routeb_crop(const struct FxZ63PortState *, uint32_t format,
                                   const uint8_t *src,
                                   const FxZ63PhotoRoiPlane *plane,
                                   uint8_t *dst, uint64_t dst_pitch,
                                   uint64_t dst_capacity,
                                   FxZ63PhotoRoiRect *out_roi);
int fx_z63_photo_tools_routeb_liveview(const struct FxZ63PortState *,
                                       uint32_t view_w, uint32_t view_h,
                                       FxZ63RouteBView *out);
int fx_z63_photo_tools_routeb_af(const struct FxZ63PortState *,
                                 const FxZ63PhotoRoiRect *stock_af,
                                 uint32_t cx, uint32_t cy, uint32_t radius,
                                 FxZ63RouteBAfBox *out);
int fx_z63_photo_tools_routeb_observe(struct FxZ63PortState *, uint32_t evidence);
int fx_z63_photo_tools_routeb_active(const struct FxZ63PortState *);

#endif
