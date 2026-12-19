#include "photo_tools.h"
#include "photo_roi.h"
#include "fenestra_gate.h"
#include "item51.h"
#include "port.h"

#define PHOTO_MENU_PREIMAGE_GET_WORD UINT32_C(0x14337cfb)
#define PHOTO_MENU_PREIMAGE_SET_WORD UINT32_C(0x14337dbf)
#define PHOTO_LEAF_GET_WORD UINT32_C(0xa9bf4ffe)
#define PHOTO_LEAF_SET_WORD UINT32_C(0xf81d0ffe)
#define PHOTO_UI_FIND_WORD UINT32_C(0xf940280a)
#define PHOTO_UI_SELECT_WORD UINT32_C(0xa9bd5ffe)
#define PHOTO_UI_STATE_WORD UINT32_C(0xd2996a08)
#define PHOTO_UI_ITEM_WORD UINT32_C(0xf81e0ffe)
#define PHOTO_UI_FOCUS_WORD UINT32_C(0xf81d0ffe)
#define PHOTO_UI_ENTER_WORD UINT32_C(0xf81e0ffe)

extern uint32_t fx_z63_photo_setting_get(uint32_t);
extern uint32_t fx_z63_photo_setting_set(uint32_t, uint32_t);

#if defined(__aarch64__)
static int photo_preimage_ok(void) {
    const volatile uint32_t *get = (const volatile uint32_t *)(uintptr_t)UINT64_C(0x403ffcd0);
    const volatile uint32_t *set = (const volatile uint32_t *)(uintptr_t)UINT64_C(0x403ffcd4);
    if (*get != PHOTO_MENU_PREIMAGE_GET_WORD ||
        *set != PHOTO_MENU_PREIMAGE_SET_WORD ||
        *(const volatile uint32_t *)(uintptr_t)UINT64_C(0x410df0bc) != PHOTO_LEAF_GET_WORD ||
        *(const volatile uint32_t *)(uintptr_t)UINT64_C(0x410df3d0) != PHOTO_LEAF_SET_WORD ||
        *(const volatile uint32_t *)(uintptr_t)UINT64_C(0x403c07b8) != PHOTO_UI_FIND_WORD ||
        *(const volatile uint32_t *)(uintptr_t)UINT64_C(0x403c2f78) != PHOTO_UI_SELECT_WORD ||
        *(const volatile uint32_t *)(uintptr_t)UINT64_C(0x403bf168) != PHOTO_UI_STATE_WORD ||
        *(const volatile uint32_t *)(uintptr_t)UINT64_C(0x403c0f8c) != PHOTO_UI_ITEM_WORD ||
        *(const volatile uint32_t *)(uintptr_t)UINT64_C(0x403c0ffc) != PHOTO_UI_FOCUS_WORD ||
        *(const volatile uint32_t *)(uintptr_t)UINT64_C(0x406087a0) != PHOTO_UI_ENTER_WORD)
        return 0;
    return 1;
}
#else
extern int fx_test_z63_photo_preimage_ok;
#define photo_preimage_ok() (fx_test_z63_photo_preimage_ok != 0)
#endif

uint32_t fx_z63_photo_tools_crop_422(uint32_t area, const uint8_t *src,
                                     uint64_t pitch, uint64_t capacity,
                                     uint8_t *dst, uint64_t dst_capacity) {
    const uint32_t w = FX_Z63_PHOTO_ROI_FX_L_W, h = FX_Z63_PHOTO_ROI_FX_L_H;
    FxZ63PhotoRoiPlane plane = {w, h, 1u, 1u, 2u, pitch, 0u, capacity};
    FxZ63PhotoRoiRect roi;
    FxZ63PhotoRoiArea ratio;
    if (area == FX_Z63_PHOTO_AREA_239) ratio = FX_Z63_PHOTO_ROI_AREA_239;
    else if (area == FX_Z63_PHOTO_AREA_6524) ratio = FX_Z63_PHOTO_ROI_AREA_6524;
    else return 0u;
    if (!fx_z63_photo_roi_area(ratio, w, h, &roi) ||
        !fx_z63_photo_roi_copy_plane(&roi, &plane, src, dst, w * 2u, dst_capacity))
        return 0u;
    return roi.h;
}

static int stock_area(uint32_t area) {
    return area == FX_Z63_PHOTO_AREA_FX || area == FX_Z63_PHOTO_AREA_DX ||
        area == FX_Z63_PHOTO_AREA_169 || area == FX_Z63_PHOTO_AREA_11;
}

static int retired_area(uint32_t area) {
    return area == FX_Z63_PHOTO_AREA_43 || area == FX_Z63_PHOTO_AREA_239 ||
        area == FX_Z63_PHOTO_AREA_6524;
}

static uint32_t stored_stock(FxZ63PhotoTools *photo) {
    uint32_t stock = atomic_load_explicit(&photo->stock_area, memory_order_acquire);
    return stock_area(stock) ? stock : FX_Z63_PHOTO_AREA_FX;
}

static int photo_take(FxZ63PhotoTools *photo) {
    if (!photo) return 0;
    for (uint32_t spin = 0u; spin < 64u; ++spin) {
        uint32_t expected = 0u;
        if (atomic_compare_exchange_weak_explicit(&photo->lock, &expected, 1u,
                                                  memory_order_acquire, memory_order_relaxed))
            return 1;
    }
    return 0;
}

static void photo_give(FxZ63PhotoTools *photo) {
    atomic_store_explicit(&photo->lock, 0u, memory_order_release);
}

void fx_z63_photo_tools_init(FxZ63PhotoTools *photo) {
    if (!photo) return;
    atomic_init(&photo->lock, 0u);
    atomic_init(&photo->sdr_heif, 0u);
    atomic_init(&photo->image_area, FX_Z63_PHOTO_AREA_FX);
    atomic_init(&photo->raw_uncropped, 0u);
    atomic_init(&photo->stock_area, FX_Z63_PHOTO_AREA_FX);
    atomic_init(&photo->selected_custom, 0u);
    atomic_init(&photo->routeb_evidence, 0u);
}

static int photo_admitted(const FxZ63PortState *port) {
    return port && fx_z63_item51_master(&port->item51) &&
        fx_z63_fenestra_feature_allowed(port, FX_Z63_PHOTO_TOOLS_FEATURE);
}

int fx_z63_photo_tools_menu_allowed(const FxZ63PortState *port) {
    return photo_admitted(port);
}

int fx_z63_photo_tools_sdr_heif(const FxZ63PortState *port) {
    return port && photo_admitted(port) &&
        atomic_load_explicit(&port->photo.sdr_heif, memory_order_acquire) != 0u;
}

int fx_z63_photo_tools_raw_uncropped(const FxZ63PortState *port) {
    return port && photo_admitted(port) &&
        atomic_load_explicit(&port->photo.raw_uncropped, memory_order_acquire) != 0u;
}

uint32_t fx_z63_photo_tools_image_area(const FxZ63PortState *port) {
    if (!port || !photo_admitted(port)) return FX_Z63_PHOTO_AREA_FX;
    uint32_t area = atomic_load_explicit(&port->photo.image_area, memory_order_acquire);
    return stock_area(area) ? area : FX_Z63_PHOTO_AREA_FX;
}

static int ordinary_photo_mode(void) {
    return fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_RELEASE) <= 2u;
}

static int photo_common_selectable(FxZ63PortState *port) {
    return photo_admitted(port) && !fx_z63_item51_record_busy() && photo_preimage_ok();
}

static int photo_selectable(FxZ63PortState *port) {
    return photo_common_selectable(port) && ordinary_photo_mode();
}

static void sync_state(FxZ63PhotoTools *photo, uint32_t area) {
    if (!stock_area(area)) area = stored_stock(photo);
    atomic_store_explicit(&photo->image_area, area, memory_order_release);
    atomic_store_explicit(&photo->selected_custom, 0u, memory_order_release);
    atomic_store_explicit(&photo->stock_area, area, memory_order_release);
}

static FxResult write_stock_only(uint32_t stock) {
    if (!stock_area(stock)) stock = FX_Z63_PHOTO_AREA_FX;
    if (fx_z63_photo_setting_set(FX_Z63_PHOTO_KEY_IMAGE_AREA, stock) == 1u &&
        fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_IMAGE_AREA) == stock)
        return FX_OK;
    return FX_INTEGRITY;
}

void fx_z63_photo_tools_arm(FxZ63PortState *port) {
    if (!port) return;
    FxZ63PhotoTools *photo = &port->photo;
    if (!photo_take(photo)) return;
    uint32_t area = stored_stock(photo);
    if (photo_preimage_ok()) {
        uint32_t persisted = fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_IMAGE_AREA);
        if (stock_area(persisted))
            area = persisted;
        else
            (void)write_stock_only(area);
    }
    atomic_store_explicit(&photo->sdr_heif, 0u, memory_order_release);
    atomic_store_explicit(&photo->raw_uncropped, 0u, memory_order_release);
    sync_state(photo, area);
    photo_give(photo);
}

void fx_z63_photo_tools_reset(FxZ63PortState *port) {
    if (!port) return;
    FxZ63PhotoTools *photo = &port->photo;
    atomic_store_explicit(&photo->sdr_heif, 0u, memory_order_release);
    atomic_store_explicit(&photo->image_area, FX_Z63_PHOTO_AREA_FX, memory_order_release);
    atomic_store_explicit(&photo->raw_uncropped, 0u, memory_order_release);
    atomic_store_explicit(&photo->stock_area, FX_Z63_PHOTO_AREA_FX, memory_order_release);
    atomic_store_explicit(&photo->selected_custom, 0u, memory_order_release);
    atomic_store_explicit(&photo->routeb_evidence, 0u, memory_order_release);
}

static FxResult write_verify_area(uint32_t expected, uint32_t value) {
    uint32_t readback = expected;
    if (fx_z63_photo_setting_set(FX_Z63_PHOTO_KEY_IMAGE_AREA, value) == 1u) {
        readback = fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_IMAGE_AREA);
        if (readback == value) return FX_OK;
    }
    (void)fx_z63_photo_setting_set(FX_Z63_PHOTO_KEY_IMAGE_AREA, expected);
    return FX_INTEGRITY;
}

FxResult fx_z63_photo_tools_rollback(FxZ63PortState *port) {
    if (!port) return FX_ARGUMENT;
    if (!atomic_load_explicit(&port->fenestra_booted, memory_order_acquire)) {
        fx_z63_photo_tools_reset(port);
        return FX_OK;
    }
    if (!photo_preimage_ok()) {
        fx_z63_photo_tools_reset(port);
        return FX_INTEGRITY;
    }
    FxZ63PhotoTools *photo = &port->photo;
    if (!photo_take(photo)) return FX_BUSY;
    uint32_t current = fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_IMAGE_AREA);
    uint32_t stock = stored_stock(photo);
    FxResult result = FX_OK;
    if (!stock_area(current)) {
        result = write_stock_only(stock);
    } else {
        stock = current;
    }
    atomic_store_explicit(&photo->sdr_heif, 0u, memory_order_release);
    atomic_store_explicit(&photo->raw_uncropped, 0u, memory_order_release);
    atomic_store_explicit(&photo->stock_area, stock, memory_order_release);
    atomic_store_explicit(&photo->image_area, stock, memory_order_release);
    atomic_store_explicit(&photo->selected_custom, 0u, memory_order_release);
    atomic_store_explicit(&photo->routeb_evidence, 0u, memory_order_release);
    photo_give(photo);
    return result;
}

FxResult fx_z63_photo_tools_select_sdr(FxZ63PortState *port, int heif) {
    if (!port) return FX_ARGUMENT;
    if (!photo_common_selectable(port) || (heif && !ordinary_photo_mode()))
        return FX_CAPABILITY;
    FxZ63PhotoTools *photo = &port->photo;
    if (!photo_take(photo)) return FX_BUSY;
    uint32_t tone = fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_TONE_MODE);
    FxResult result = FX_OK;
    if (tone != 0u) {
        uint32_t readback = tone;
        if (fx_z63_photo_setting_set(FX_Z63_PHOTO_KEY_TONE_MODE, 0u) != 1u ||
            (readback = fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_TONE_MODE)) != 0u) {
            (void)fx_z63_photo_setting_set(FX_Z63_PHOTO_KEY_TONE_MODE, tone);
            result = FX_INTEGRITY;
        }
    }
    if (result == FX_OK)
        atomic_store_explicit(&photo->sdr_heif, heif ? 1u : 0u, memory_order_release);
    photo_give(photo);
    return result;
}

FxResult fx_z63_photo_tools_select_area(FxZ63PortState *port, uint32_t area) {
    if (!port) return FX_ARGUMENT;
    if (retired_area(area)) return FX_CAPABILITY;
    if (!stock_area(area)) return FX_ARGUMENT;
    if (!photo_common_selectable(port)) return FX_CAPABILITY;
    FxZ63PhotoTools *photo = &port->photo;
    if (!photo_take(photo)) return FX_BUSY;
    uint32_t current = fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_IMAGE_AREA);
    uint32_t expected = stock_area(current) ? current : FX_Z63_PHOTO_AREA_FX;
    FxResult result = FX_OK;
    if (current != area) result = write_verify_area(expected, area);
    if (result == FX_OK) {
        atomic_store_explicit(&photo->stock_area, area, memory_order_release);
        atomic_store_explicit(&photo->image_area, area, memory_order_release);
        atomic_store_explicit(&photo->selected_custom, 0u, memory_order_release);
    }
    photo_give(photo);
    return result;
}

FxResult fx_z63_photo_tools_toggle_raw(FxZ63PortState *port) {
    if (!port) return FX_ARGUMENT;
    if (!photo_selectable(port)) return FX_CAPABILITY;
    FxZ63PhotoTools *photo = &port->photo;
    if (!photo_take(photo)) return FX_BUSY;
    uint32_t value = atomic_load_explicit(&photo->raw_uncropped, memory_order_acquire);
    atomic_store_explicit(&photo->raw_uncropped, value ? 0u : 1u, memory_order_release);
    photo_give(photo);
    return FX_OK;
}

int fx_z63_photo_tools_sync_area(FxZ63PortState *port, uint32_t *area) {
    if (!port || !area || !photo_preimage_ok()) return 0;
    uint32_t value = fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_IMAGE_AREA);
    FxZ63PhotoTools *photo = &port->photo;
    if (!photo_take(photo)) return 0;
    FxResult result = FX_OK;
    if (!stock_area(value)) {
        value = stored_stock(photo);
        result = write_stock_only(value);
    }
    sync_state(photo, value);
    photo_give(photo);
    *area = value;
    return result == FX_OK ? 1 : 0;
}

static int routeb_ready(const FxZ63PortState *port) {
#if FX_Z63_ROUTE_B_PRODUCTION
    if (!port || !photo_admitted(port) || !photo_preimage_ok()) return 0;
    return (atomic_load_explicit(&port->photo.routeb_evidence,
                                 memory_order_acquire) &
            (FX_Z63_ROUTE_B_EVIDENCE_QUEUE | FX_Z63_ROUTE_B_EVIDENCE_LIVEVIEW |
             FX_Z63_ROUTE_B_EVIDENCE_AF)) ==
           (FX_Z63_ROUTE_B_EVIDENCE_QUEUE | FX_Z63_ROUTE_B_EVIDENCE_LIVEVIEW |
            FX_Z63_ROUTE_B_EVIDENCE_AF);
#else
    (void)port;
    return 0;
#endif
}

int fx_z63_photo_tools_routeb_active(const FxZ63PortState *port) {
    return routeb_ready(port) &&
           (fx_z63_photo_tools_image_area(port) == FX_Z63_PHOTO_AREA_239 ||
            fx_z63_photo_tools_image_area(port) == FX_Z63_PHOTO_AREA_6524);
}

int fx_z63_photo_tools_routeb_observe(FxZ63PortState *port, uint32_t evidence) {
    if (!port || (evidence & ~(FX_Z63_ROUTE_B_EVIDENCE_QUEUE |
                               FX_Z63_ROUTE_B_EVIDENCE_LIVEVIEW |
                               FX_Z63_ROUTE_B_EVIDENCE_AF)))
        return 0;
    /* This is a volatile observation only. It never writes camera state. */
    atomic_store_explicit(&port->photo.routeb_evidence, evidence,
                          memory_order_release);
    return 1;
}

int fx_z63_photo_tools_routeb_crop(const FxZ63PortState *port, uint32_t format,
                                   const uint8_t *src,
                                   const FxZ63PhotoRoiPlane *plane,
                                   uint8_t *dst, uint64_t dst_pitch,
                                   uint64_t dst_capacity, FxZ63PhotoRoiRect *out_roi) {
    FxZ63PhotoRoiRect roi;
    FxZ63PhotoRoiArea ratio;
    uint32_t area;
    if (!routeb_ready(port) || (format != FX_Z63_ROUTE_B_JPEG &&
                                format != FX_Z63_ROUTE_B_HEIF) ||
        !src || !plane || !dst || !out_roi)
        return 0;
    area = fx_z63_photo_tools_image_area(port);
    if (area == FX_Z63_PHOTO_AREA_239) ratio = FX_Z63_PHOTO_ROI_AREA_239;
    else if (area == FX_Z63_PHOTO_AREA_6524) ratio = FX_Z63_PHOTO_ROI_AREA_6524;
    else return 0;
    if (!fx_z63_photo_roi_area(ratio, plane->full_w, plane->full_h, &roi) ||
        !fx_z63_photo_roi_copy_plane(&roi, plane, src, dst, dst_pitch,
                                     dst_capacity))
        return 0;
    *out_roi = roi;
    return 1;
}

int fx_z63_photo_tools_routeb_liveview(const FxZ63PortState *port,
                                       uint32_t view_w, uint32_t view_h,
                                       FxZ63RouteBView *out) {
    FxZ63PhotoRoiRect roi;
    uint32_t area;
    if (!out || !routeb_ready(port) || view_w == 0u || view_h == 0u) return 0;
    area = fx_z63_photo_tools_image_area(port);
    if (area == FX_Z63_PHOTO_AREA_239)
        area = FX_Z63_PHOTO_ROI_AREA_239;
    else if (area == FX_Z63_PHOTO_AREA_6524)
        area = FX_Z63_PHOTO_ROI_AREA_6524;
    else return 0;
    if (!fx_z63_photo_roi_area((FxZ63PhotoRoiArea)area,
                               FX_Z63_PHOTO_ROI_FX_L_W,
                               FX_Z63_PHOTO_ROI_FX_L_H, &roi)) return 0;
    out->width = roi.w;
    out->height = roi.h;
    out->stride = view_w;
    return 1;
}

int fx_z63_photo_tools_routeb_af(const FxZ63PortState *port,
                                 const FxZ63PhotoRoiRect *stock_af,
                                 uint32_t cx, uint32_t cy, uint32_t radius,
                                 FxZ63RouteBAfBox *out) {
    FxZ63PhotoRoiRect roi, box;
    uint32_t area;
    if (!out || !stock_af || !routeb_ready(port)) return 0;
    area = fx_z63_photo_tools_image_area(port);
    if (area == FX_Z63_PHOTO_AREA_239)
        area = FX_Z63_PHOTO_ROI_AREA_239;
    else if (area == FX_Z63_PHOTO_AREA_6524)
        area = FX_Z63_PHOTO_ROI_AREA_6524;
    else return 0;
    if (!fx_z63_photo_roi_area((FxZ63PhotoRoiArea)area,
                               FX_Z63_PHOTO_ROI_FX_L_W,
                               FX_Z63_PHOTO_ROI_FX_L_H, &roi) ||
        !fx_z63_photo_roi_af_box(&roi, stock_af, cx, cy, radius, &box)) return 0;
    out->x = box.x; out->y = box.y; out->w = box.w; out->h = box.h;
    return 1;
}
