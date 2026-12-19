#include "../src/platform/z63_c201/port.h"
#include "../src/platform/z63_c201/photo_menu.h"
#include "../src/platform/z63_c201/photo_roi.h"
#include "../src/platform/z63_c201/photo_tools.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static FxZ63PortState host_port;
static FxZ63RecordSession host_record;
static int feature_allowed;
uint32_t fx_test_z63_movie_state;
int fx_test_z63_photo_preimage_ok = 1;
int fx_test_z63_photo_routeb_preimages_ok = 1;

static uint32_t setting_area, setting_tone, setting_release = 0u;
static int allow_write = 1;
static int mismatch_area_readback;
static int mismatch_after_area_write;
static uint32_t mismatch_value;
static uint32_t setting_writes;

#if FX_Z63_ROUTE_B_PRODUCTION
static void *routeb_live_alloc;
static uint32_t routeb_alloc_calls, routeb_free_calls;
static int routeb_alloc_fail;
static uint8_t routeb_pool[26u * 1024u * 1024u];
static uint64_t stock_jpeg_calls, stock_heif_calls, stock_lv_calls, stock_af_calls;
static uint64_t stock_jpeg_req_d, stock_jpeg_req_f;
static uint64_t stock_heif_req_d;
static uint64_t stock_jpeg_result;
static uint32_t stock_lv_w, stock_lv_h;
static int32_t stock_af_corners[4];
static int stock_af_write;

uint64_t fx_z63_photo_routeb_stock_jpeg(uint64_t channel, uint64_t request) {
    (void)channel;
    ++stock_jpeg_calls;
    const uint8_t *req = (const uint8_t *)(uintptr_t)request;
    memcpy(&stock_jpeg_req_d, req + 8u, sizeof(stock_jpeg_req_d));
    memcpy(&stock_jpeg_req_f, req + 16u, sizeof(stock_jpeg_req_f));
    return stock_jpeg_result;
}

uint64_t fx_z63_photo_routeb_stock_heif(uint64_t request, uint64_t callback) {
    (void)callback;
    ++stock_heif_calls;
    memcpy(&stock_heif_req_d, (const void *)(uintptr_t)request,
           sizeof(stock_heif_req_d));
    return 0u;
}

uint32_t fx_z63_photo_routeb_stock_lv(uint64_t session, uint64_t out) {
    (void)session;
    ++stock_lv_calls;
    uint16_t w = (uint16_t)stock_lv_w, h = (uint16_t)stock_lv_h;
    memcpy((uint8_t *)(uintptr_t)out + 0x10u, &w, sizeof(w));
    memcpy((uint8_t *)(uintptr_t)out + 0x12u, &h, sizeof(h));
    return 1u;
}

uint64_t fx_z63_photo_routeb_stock_af(uint64_t a0, uint64_t a1, uint64_t a2,
                                      uint64_t a3, uint64_t x4) {
    (void)a0; (void)a1; (void)a3; (void)x4;
    ++stock_af_calls;
    if (a2 && stock_af_write)
        memcpy((void *)(uintptr_t)a2, stock_af_corners,
               sizeof(stock_af_corners));
    return 0u;
}

void *fx_z63_photo_routeb_alloc(uint32_t bytes, uint32_t pool) {
    (void)pool;
    ++routeb_alloc_calls;
    if (routeb_alloc_fail || routeb_live_alloc ||
        bytes > sizeof(routeb_pool))
        return 0;
    routeb_live_alloc = routeb_pool;
    return routeb_live_alloc;
}

void fx_z63_photo_routeb_release(void *memory) {
    ++routeb_free_calls;
    if (memory && memory == routeb_live_alloc) routeb_live_alloc = 0;
}
#endif

FxZ63PortState *fx_z63_port_state(void) { return &host_port; }
FxZ63RecordSession *fx_z63_record_session_state(void) { return &host_record; }

int fx_z63_fenestra_feature_allowed(const FxZ63PortState *port, const char *id) {
    return port && id && strcmp(id, FX_Z63_PHOTO_TOOLS_FEATURE) == 0 && feature_allowed;
}

uint32_t fx_z63_photo_setting_get(uint32_t key) {
    if (key == FX_Z63_PHOTO_KEY_IMAGE_AREA) {
        if (mismatch_area_readback) {
            mismatch_area_readback = 0;
            return mismatch_value;
        }
        return setting_area;
    }
    if (key == FX_Z63_PHOTO_KEY_TONE_MODE) return setting_tone;
    if (key == FX_Z63_PHOTO_KEY_RELEASE) return setting_release;
    return 0u;
}

uint32_t fx_z63_photo_setting_set(uint32_t key, uint32_t value) {
    ++setting_writes;
    if (!allow_write) return 0u;
    if (key == FX_Z63_PHOTO_KEY_IMAGE_AREA) {
        assert(value == FX_Z63_PHOTO_AREA_FX || value == FX_Z63_PHOTO_AREA_DX ||
               value == FX_Z63_PHOTO_AREA_169 || value == FX_Z63_PHOTO_AREA_11);
        setting_area = value;
        if (mismatch_after_area_write) {
            mismatch_after_area_write = 0;
            mismatch_area_readback = 1;
        }
    }
    else if (key == FX_Z63_PHOTO_KEY_TONE_MODE) setting_tone = value;
    else return 0u;
    return 1u;
}

static int ui_stock_enter_calls;

uint32_t fx_z63_photo_ui_stock_enter(FxNativePage *page) {
    (void)page;
    ++ui_stock_enter_calls;
    return 1u;
}

static void init_port(void) {
    memset(&host_port, 0, sizeof(host_port));
    memset(&host_record, 0, sizeof(host_record));
    fx_test_z63_movie_state = 0u;
    fx_z63_item51_init(&host_port.item51);
    fx_z63_photo_tools_init(&host_port.photo);
    atomic_store_explicit(&host_port.item51.master, FX_Z63_MASTER_ON, memory_order_release);
    atomic_store_explicit(&host_port.fenestra_booted, 1u, memory_order_release);
    feature_allowed = 1;
    fx_test_z63_photo_preimage_ok = 1;
    setting_area = setting_tone = setting_release = 0u;
    allow_write = 1;
    mismatch_area_readback = 0;
    mismatch_after_area_write = 0;
    setting_writes = 0u;
    ui_stock_enter_calls = 0;
    fx_test_z63_photo_routeb_preimages_ok = 1;
#if FX_Z63_ROUTE_B_PRODUCTION
    routeb_live_alloc = 0;
    routeb_alloc_calls = routeb_free_calls = 0u;
    routeb_alloc_fail = 0;
    stock_jpeg_calls = stock_heif_calls = stock_lv_calls = stock_af_calls = 0u;
    stock_jpeg_req_d = stock_jpeg_req_f = stock_heif_req_d = 0u;
    stock_jpeg_result = 0u;
    stock_lv_w = 1600u;
    stock_lv_h = 1066u;
    memset(stock_af_corners, 0, sizeof(stock_af_corners));
    stock_af_write = 1;
#endif
}

static void test_photo_tools_state(void) {
    FxZ63PortState *p = &host_port;
    init_port();
    setting_tone = 1u;
    assert(fx_z63_photo_tools_menu_allowed(p));
    assert(fx_z63_photo_tools_select_sdr(p, 1) == FX_OK);
    assert(setting_tone == 0u && fx_z63_photo_tools_sdr_heif(p));
    assert(fx_z63_photo_tools_select_sdr(p, 0) == FX_OK);
    assert(!fx_z63_photo_tools_sdr_heif(p));

    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_FX) == FX_OK);
    assert(setting_area == FX_Z63_PHOTO_AREA_FX);
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_DX) == FX_OK);
    assert(setting_area == FX_Z63_PHOTO_AREA_DX);
    assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_DX);
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_11) == FX_OK);
    assert(setting_area == FX_Z63_PHOTO_AREA_11);
    assert(!atomic_load_explicit(&p->photo.selected_custom, memory_order_acquire));
    assert(atomic_load_explicit(&p->photo.stock_area, memory_order_acquire) ==
           FX_Z63_PHOTO_AREA_11);
    assert(fx_z63_photo_tools_toggle_raw(p) == FX_OK);
    assert(fx_z63_photo_tools_raw_uncropped(p));
    assert(fx_z63_photo_tools_select_sdr(p, 1) == FX_OK);
    assert(fx_z63_photo_tools_rollback(p) == FX_OK);
    assert(setting_area == FX_Z63_PHOTO_AREA_11);
    assert(!fx_z63_photo_tools_raw_uncropped(p));
    assert(!fx_z63_photo_tools_sdr_heif(p));
    assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_11);

    const uint32_t retired[3] = {
        FX_Z63_PHOTO_AREA_43, FX_Z63_PHOTO_AREA_239, FX_Z63_PHOTO_AREA_6524
    };
    for (uint32_t i = 0u; i < 3u; ++i) {
        init_port();
        assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_11) == FX_OK);
        setting_writes = 0u;
        assert(fx_z63_photo_tools_select_area(p, retired[i]) == FX_CAPABILITY);
        assert(setting_writes == 0u);
        assert(setting_area == FX_Z63_PHOTO_AREA_11);
        assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_11);
    }

    init_port();
    mismatch_after_area_write = 1;
    mismatch_value = FX_Z63_PHOTO_AREA_DX;
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_11) == FX_INTEGRITY);
    assert(setting_area == FX_Z63_PHOTO_AREA_FX);
    assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_FX);

    init_port();
    setting_release = 3u;
    setting_tone = 1u;
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_11) == FX_OK);
    assert(setting_area == FX_Z63_PHOTO_AREA_11);
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_43) == FX_CAPABILITY);
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_239) == FX_CAPABILITY);
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_6524) == FX_CAPABILITY);
    assert(fx_z63_photo_tools_toggle_raw(p) == FX_CAPABILITY);
    assert(fx_z63_photo_tools_select_sdr(p, 1) == FX_CAPABILITY);
    assert(fx_z63_photo_tools_select_sdr(p, 0) == FX_OK);
    assert(setting_tone == 0u);

    init_port();
    atomic_store_explicit(&host_record.phase, FX_Z63_RECORD_ACTIVE, memory_order_release);
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_11) == FX_CAPABILITY);
    atomic_store_explicit(&host_record.phase, FX_Z63_RECORD_IDLE, memory_order_release);
    feature_allowed = 0;
    assert(!fx_z63_photo_tools_menu_allowed(p));
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_11) == FX_CAPABILITY);
    assert(fx_z63_photo_tools_toggle_raw(p) == FX_CAPABILITY);
    assert(setting_writes == 0u);
    feature_allowed = 1;
    fx_test_z63_photo_preimage_ok = 0;
    assert(fx_z63_photo_tools_select_area(p, FX_Z63_PHOTO_AREA_11) == FX_CAPABILITY);
    assert(fx_z63_photo_tools_rollback(p) == FX_INTEGRITY);
    assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_FX);

    init_port();
    atomic_store_explicit(&p->fenestra_booted, 0u, memory_order_release);
    setting_area = FX_Z63_PHOTO_AREA_239;
    setting_writes = 0u;
    assert(fx_z63_photo_tools_rollback(p) == FX_OK);
    assert(setting_writes == 0u);
    assert(setting_area == FX_Z63_PHOTO_AREA_239);

    for (uint32_t i = 0u; i < 3u; ++i) {
        init_port();
        setting_area = retired[i];
        setting_writes = 0u;
        assert(fx_z63_photo_tools_rollback(p) == FX_OK);
        assert(setting_writes == 1u);
        assert(setting_area == FX_Z63_PHOTO_AREA_FX);
        assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_FX);
        assert(!atomic_load_explicit(&p->photo.selected_custom, memory_order_acquire));

        init_port();
        setting_area = retired[i];
        setting_writes = 0u;
        fx_z63_photo_tools_arm(p);
        assert(setting_writes == 1u);
        assert(setting_area == FX_Z63_PHOTO_AREA_FX);
        assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_FX);

        init_port();
        setting_area = retired[i];
        setting_writes = 0u;
        uint32_t area = retired[i];
        assert(fx_z63_photo_tools_sync_area(p, &area) == 1);
        assert(setting_writes == 1u);
        assert(area == FX_Z63_PHOTO_AREA_FX);
        assert(setting_area == FX_Z63_PHOTO_AREA_FX);
        assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_FX);
    }

    init_port();
    atomic_store_explicit(&p->photo.stock_area, FX_Z63_PHOTO_AREA_11, memory_order_release);
    setting_area = FX_Z63_PHOTO_AREA_239;
    assert(fx_z63_photo_tools_rollback(p) == FX_OK);
    assert(setting_area == FX_Z63_PHOTO_AREA_11);
    assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_11);

    init_port();
    setting_area = FX_Z63_PHOTO_AREA_DX;
    setting_writes = 0u;
    fx_z63_photo_tools_arm(p);
    assert(setting_writes == 0u);
    assert(setting_area == FX_Z63_PHOTO_AREA_DX);
    assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_DX);

    init_port();
    setting_area = FX_Z63_PHOTO_AREA_239;
    allow_write = 0;
    setting_writes = 0u;
    assert(fx_z63_photo_tools_rollback(p) == FX_INTEGRITY);
    assert(setting_writes == 1u);
    assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_FX);
}

static void test_image_area_layout(void) {
    FxNativePage page;
    FxNativeDescriptor desc;
    FxNativeRow rows[3];
    uintptr_t events[3];
    FxNativeEvent alert[FX_Z63_PHOTO_HANDLER_EVENTS];
    FxNativeEvent stored[FX_Z63_PHOTO_HANDLER_EVENTS];
    FxZ63PhotoImageAreaMenu out;
    memset(&page, 0, sizeof(page));
    memset(&desc, 0, sizeof(desc));
    memset(rows, 0, sizeof(rows));
    memset(events, 0, sizeof(events));
    memset(alert, 0, sizeof(alert));
    memset(&out, 0, sizeof(out));
    page.identity = UINT32_C(0x002b0002);
    page.descriptor = (uintptr_t)&desc;
    desc.flags = UINT32_C(0x80001000);
    desc.rows = (uintptr_t)rows;
    desc.events = (uintptr_t)events;
    desc.count = 2u;
    rows[0].word[6] = 0x2a27u;
    rows[1].word[0] = 1785u;
    rows[1].word[6] = 0x2d89u;
    rows[1].word[4] = UINT32_C(0x20901005);
    events[0] = (uintptr_t)alert;
    events[1] = (uintptr_t)alert;
    alert[5].event = 0x2b3u;
    alert[5].callback = 0x1234u;
    alert[5].next = 0x712u;
    alert[6].event = 0x2b8u;
    alert[10].event = 0x2dbu;
    memcpy(stored, alert, sizeof(stored));
    assert(fx_z63_photo_image_area_layout(&out, &page, &desc, rows, events, alert,
                                          NULL, 3317u, FX_Z63_PHOTO_RAW_ROW_ID) == FX_OK);
    assert(out.descriptor.count == 2u);
    assert(out.rows[0].word[6] == 0x2a27u && out.rows[1].word[6] == 0x2d89u);
    assert(out.rows[2].word[0] == 0u);
    assert(out.events[0] == events[0] && out.events[1] == events[1]);
    assert(memcmp(alert, stored, sizeof(stored)) == 0);
    assert(fx_z63_photo_image_area_layout(&out, &page, &desc, rows, events, alert,
                                          NULL, 0u, FX_Z63_PHOTO_RAW_ROW_ID) == FX_OK);
}

static void test_area_layout(void) {
    FxNativePage page;
    FxNativeDescriptor desc;
    FxNativeRow rows[5];
    uintptr_t events[5];
    FxNativeEvent handlers[5][FX_Z63_PHOTO_HANDLER_EVENTS];
    uintptr_t callbacks[5] = {1u, 2u, 3u, 4u, 5u};
    FxZ63PhotoAreaMenu out;
    memset(&page, 0, sizeof(page));
    memset(&desc, 0, sizeof(desc));
    memset(rows, 0, sizeof(rows));
    memset(events, 0, sizeof(events));
    memset(handlers, 0, sizeof(handlers));
    memset(&out, 0, sizeof(out));
    page.identity = UINT32_C(0x002c0002);
    page.descriptor = (uintptr_t)&desc;
    page.callbacks = (uintptr_t)callbacks;
    desc.flags = UINT32_C(0x80001008);
    desc.rows = (uintptr_t)rows;
    desc.events = (uintptr_t)events;
    desc.count = 5u;
    const uint32_t ids[5] = {0x2c5bu, 0x2a28u, 0x2c59u, 0x2c5au, 0x2ccfu};
    for (uint32_t i = 0u; i < 5u; ++i) {
        rows[i].word[6] = ids[i];
        events[i] = (uintptr_t)handlers[i];
        handlers[i][5].event = 0x2b3u;
        handlers[i][5].next = 0x714u;
        handlers[i][6].event = 0x2b8u;
        handlers[i][10].event = 0x2dbu;
        handlers[i][12].event = 0x2abu;
    }
    rows[2].word[0] = 1096u;
    rows[2].word[4] = UINT32_C(0x101000);
    assert(fx_z63_photo_area_layout(&out, &page, &desc, rows, events, &handlers[0][0],
                                    callbacks, 3317u, 3318u, 3319u) == FX_OK);
    assert(out.descriptor.count == 5u);
    assert(out.page.callbacks == (uintptr_t)callbacks);
    assert(out.rows[2].word[0] == 1096u);
    assert(out.rows[2].word[4] == UINT32_C(0x101000));
    assert(out.rows[2].word[6] == 0x2c59u);
    assert(out.rows[5].word[0] == 0u && out.rows[6].word[0] == 0u);
    for (uint32_t i = 0u; i < 5u; ++i) {
        assert(memcmp(&out.rows[i], &rows[i], sizeof(rows[i])) == 0);
        assert(out.events[i] == events[i]);
    }
    assert(fx_z63_photo_area_item(FX_Z63_PHOTO_AREA_FX) == 0x2c5bu);
    assert(fx_z63_photo_area_item(FX_Z63_PHOTO_AREA_DX) == 0x2a28u);
    assert(fx_z63_photo_area_item(FX_Z63_PHOTO_AREA_169) == 0x2ccfu);
    assert(fx_z63_photo_area_item(FX_Z63_PHOTO_AREA_11) == 0x2c5au);
    assert(fx_z63_photo_area_item(FX_Z63_PHOTO_AREA_43) == 0x2c5bu);
    assert(fx_z63_photo_area_item(FX_Z63_PHOTO_AREA_239) == 0x2c5bu);
    assert(fx_z63_photo_area_item(FX_Z63_PHOTO_AREA_6524) == 0x2c5bu);

    init_port();
    uint32_t (*enter)(void *) = (uint32_t (*)(void *))fx_z63_photo_area_enter;
    assert(enter(&page) == 1u);
    assert(ui_stock_enter_calls == 1);

    init_port();
    setting_area = FX_Z63_PHOTO_AREA_239;
    setting_writes = 0u;
    assert(enter(&page) == 1u);
    assert(setting_writes == 1u);
    assert(setting_area == FX_Z63_PHOTO_AREA_FX);
    assert(ui_stock_enter_calls == 1);
}

static void test_tone_layout(void) {
    FxNativePage page;
    FxNativeDescriptor desc;
    FxNativeRow rows[2];
    uintptr_t events[2];
    FxNativeEvent handlers[FX_Z63_PHOTO_HANDLER_EVENTS];
    FxNativeEvent second[FX_Z63_PHOTO_HANDLER_EVENTS];
    FxZ63PhotoToneMenu out;
    memset(&page, 0, sizeof(page));
    memset(&desc, 0, sizeof(desc));
    memset(rows, 0, sizeof(rows));
    memset(events, 0, sizeof(events));
    memset(handlers, 0, sizeof(handlers));
    memset(second, 0, sizeof(second));
    memset(&out, 0, sizeof(out));
    page.identity = UINT32_C(0x002d0002);
    page.descriptor = (uintptr_t)&desc;
    desc.flags = UINT32_C(0x80001008);
    desc.rows = (uintptr_t)rows;
    desc.events = (uintptr_t)events;
    desc.count = 2u;
    rows[0].word[6] = 0x2e18u;
    rows[1].word[6] = 0x2e19u;
    events[0] = (uintptr_t)handlers;
    events[1] = (uintptr_t)second;
    handlers[0].event = 0x2abu;
    handlers[5].event = 0x2b3u;
    handlers[5].callback = 0x55u;
    handlers[5].next = 0x713u;
    handlers[6].event = 0x2b8u;
    handlers[10].event = 0x2dbu;
    assert(fx_z63_photo_tone_layout(&out, &page, &desc, rows, events, handlers,
                                    3313u, FX_Z63_PHOTO_SDR_PAGE) == FX_OK);
    assert(out.rows[0].word[0] == 0u && out.rows[0].word[6] == 0x2e18u);
    assert(out.rows[1].word[0] == 0u && out.rows[1].word[6] == 0x2e19u);
    assert(out.events[0] == events[0]);
    assert(out.events[1] == (uintptr_t)second);
    assert(out.handlers[0][5].callback == 0u);
    init_port();
    assert(fx_z63_photo_sdr_open(NULL) == 1u);
    feature_allowed = 0;
    assert(fx_z63_photo_sdr_open(NULL) == 0u);
}

static void test_photo_roi_baseline(void) {
    FxZ63PhotoRoiRect rect;
    assert(fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_FX,
                                 FX_Z63_PHOTO_ROI_FX_L_W, FX_Z63_PHOTO_ROI_FX_L_H,
                                 &rect));
    assert(rect.x == 0u && rect.y == 0u && rect.w == 6048u && rect.h == 4032u);
    assert(fx_z63_photo_roi_in_bounds(6048u, 4032u, &rect));
    assert(fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_DX, 3984u, 2656u, &rect));
    assert(rect.x == 0u && rect.y == 0u && rect.w == 3984u && rect.h == 2656u);
    assert(fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_169, 6048u, 3400u, &rect));
    assert(rect.x == 0u && rect.y == 0u && rect.w == 6048u && rect.h == 3400u);
    assert(fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_11, 4032u, 4032u, &rect));
    assert(rect.x == 0u && rect.y == 0u && rect.w == 4032u && rect.h == 4032u);

    assert(!fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_FX, 0u, 4032u, &rect));
    assert(!fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_FX, 6048u, 0u, &rect));
    assert(!fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_FX, 6048u, 4032u, NULL));
    assert(!fx_z63_photo_roi_area((FxZ63PhotoRoiArea)99, 6048u, 4032u, &rect));

    rect.x = 0u;
    rect.y = 0u;
    rect.w = UINT32_MAX;
    rect.h = UINT32_MAX;
    assert(fx_z63_photo_roi_in_bounds(UINT32_MAX, UINT32_MAX, &rect));
    rect.x = 1u;
    assert(!fx_z63_photo_roi_in_bounds(UINT32_MAX, UINT32_MAX, &rect));
    rect.x = UINT32_MAX - 1u;
    rect.w = 1u;
    rect.h = 1u;
    rect.y = UINT32_MAX - 1u;
    assert(fx_z63_photo_roi_in_bounds(UINT32_MAX, UINT32_MAX, &rect));
    rect.w = 2u;
    assert(!fx_z63_photo_roi_in_bounds(UINT32_MAX, UINT32_MAX, &rect));
}

static void test_photo_roi_crops(void) {
    FxZ63PhotoRoiRect rect;
    FxZ63PhotoRoiRect bad;
    FxZ63PhotoRoiRect wrap;
    uint64_t lhs;
    uint64_t rhs;

    assert(fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_239,
                                 FX_Z63_PHOTO_ROI_FX_L_W, FX_Z63_PHOTO_ROI_FX_L_H,
                                 &rect));
    assert(rect.x == 0u && rect.y == 752u && rect.w == 6048u && rect.h == 2528u);
    assert(rect.y + rect.h == 3280u);
    assert(rect.y * 2u + rect.h == 4032u);
    assert(fx_z63_photo_roi_aligned(&rect, FX_Z63_PHOTO_ROI_ALIGN));
    assert(fx_z63_photo_roi_valid(6048u, 4032u, &rect, 239u, 100u, 8u));
    assert(!fx_z63_photo_roi_valid(6048u, 4032u, &rect, 65u, 24u, 8u));
    lhs = (uint64_t)rect.w * UINT64_C(100);
    rhs = (uint64_t)rect.h * UINT64_C(239);
    assert(lhs >= rhs && lhs - rhs < UINT64_C(8) * UINT64_C(239));
    assert(rect.x + FX_Z63_PHOTO_ROI_FX_BASE_X == 8u);
    assert(rect.y + FX_Z63_PHOTO_ROI_FX_BASE_Y == 756u);

    assert(fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_6524,
                                 FX_Z63_PHOTO_ROI_FX_L_W, FX_Z63_PHOTO_ROI_FX_L_H,
                                 &rect));
    assert(rect.x == 0u && rect.y == 900u && rect.w == 6048u && rect.h == 2232u);
    assert(rect.y + rect.h == 3132u);
    assert(rect.y * 2u + rect.h == 4032u);
    assert((rect.h % 8u) == 0u && (rect.h % 16u) != 0u);
    assert(fx_z63_photo_roi_valid(6048u, 4032u, &rect, 65u, 24u, 8u));
    assert(!fx_z63_photo_roi_valid(6048u, 4032u, &rect, 239u, 100u, 8u));
    lhs = (uint64_t)rect.w * UINT64_C(24);
    rhs = (uint64_t)rect.h * UINT64_C(65);
    assert(lhs >= rhs && lhs - rhs < UINT64_C(8) * UINT64_C(65));
    assert(rect.x + FX_Z63_PHOTO_ROI_FX_BASE_X == 8u);
    assert(rect.y + FX_Z63_PHOTO_ROI_FX_BASE_Y == 904u);

    assert(!fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_239, 3984u, 2656u, &rect));
    assert(!fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_239, 6048u, 3400u, &rect));
    assert(!fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_6524, 4032u, 4032u, &rect));

    assert(fx_z63_photo_roi_fit(1000u, 200u, 239u, 100u, 8u, &rect));
    assert(rect.x == 264u && rect.y == 0u && rect.w == 472u && rect.h == 200u);
    assert(fx_z63_photo_roi_valid(1000u, 200u, &rect, 239u, 100u, 8u));

    assert(!fx_z63_photo_roi_fit(0u, 4032u, 239u, 100u, 8u, &rect));
    assert(!fx_z63_photo_roi_fit(6048u, 4032u, 0u, 100u, 8u, &rect));
    assert(!fx_z63_photo_roi_fit(6048u, 4032u, 239u, 0u, 8u, &rect));
    assert(!fx_z63_photo_roi_fit(6048u, 4032u, 239u, 100u, 0u, &rect));
    assert(!fx_z63_photo_roi_fit(6048u, 4032u, 239u, 100u, 1u, &rect));
    assert(!fx_z63_photo_roi_fit(6048u, 4032u, 239u, 100u, 3u, &rect));
    assert(!fx_z63_photo_roi_fit(4u, 4u, 239u, 100u, 8u, &rect));
    assert(!fx_z63_photo_roi_fit(UINT32_MAX, UINT32_MAX, UINT32_MAX, 1u, 8u, &rect));
    assert(!fx_z63_photo_roi_fit(6048u, 4032u, 239u, 100u, 8u, NULL));

    bad.x = 1u;
    bad.y = 752u;
    bad.w = 6048u;
    bad.h = 2528u;
    assert(!fx_z63_photo_roi_aligned(&bad, 8u));
    bad.x = 0u;
    bad.w = 6046u;
    assert(!fx_z63_photo_roi_aligned(&bad, 8u));
    bad.w = 6048u;
    bad.h = 2526u;
    assert(!fx_z63_photo_roi_aligned(&bad, 8u));
    bad.h = 2528u;
    assert(!fx_z63_photo_roi_aligned(&bad, 3u));
    assert(!fx_z63_photo_roi_aligned(NULL, 8u));

    wrap.x = 0u;
    wrap.y = 0u;
    wrap.w = 100000u;
    wrap.h = 50000u;
    assert(fx_z63_photo_roi_ratio_ok(&wrap, 100000u, 50000u, 2u));
    wrap.h = 50001u;
    assert(!fx_z63_photo_roi_ratio_ok(&wrap, 100000u, 50000u, 2u));
    wrap.h = 57050u;
    assert(!fx_z63_photo_roi_ratio_ok(&wrap, 100000u, 100000u, 2u));
    assert(!fx_z63_photo_roi_ratio_ok(&wrap, 0u, 100000u, 2u));
    assert(!fx_z63_photo_roi_ratio_ok(&wrap, 100000u, 0u, 2u));
    assert(!fx_z63_photo_roi_ratio_ok(&wrap, 100000u, 100000u, 0u));
}

static void test_photo_roi_mapping(void) {
    FxZ63PhotoRoiRect roi;
    FxZ63PhotoRoiRect roi6524;
    FxZ63PhotoRoiRect view;
    FxZ63PhotoRoiRect inner;
    FxZ63PhotoRoiRect box;
    FxZ63PhotoRoiRect stock_af;
    uint32_t sx;
    uint32_t sy;
    uint32_t u;
    uint32_t v;

    assert(fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_239,
                                 FX_Z63_PHOTO_ROI_FX_L_W, FX_Z63_PHOTO_ROI_FX_L_H,
                                 &roi));
    assert(fx_z63_photo_roi_area(FX_Z63_PHOTO_ROI_AREA_6524,
                                 FX_Z63_PHOTO_ROI_FX_L_W, FX_Z63_PHOTO_ROI_FX_L_H,
                                 &roi6524));
    view.x = 100u;
    view.y = 50u;
    view.w = 1024u;
    view.h = 682u;

    assert(fx_z63_photo_roi_view_to_source(&roi, &view, 100u, 50u, &sx, &sy));
    assert(sx == 0u && sy == 752u);
    assert(fx_z63_photo_roi_view_to_source(&roi, &view, 1123u, 731u, &sx, &sy));
    assert(sx >= roi.x && sx < roi.x + roi.w && sy >= roi.y && sy < roi.y + roi.h);
    assert(fx_z63_photo_roi_source_to_view(&roi, &view, sx, sy, &u, &v));
    assert(u >= view.x && u < view.x + view.w && v >= view.y && v < view.y + view.h);
    assert(1123u - u <= 1u && 731u - v <= 1u);

    sx = UINT32_C(0xdeadbeef);
    sy = UINT32_C(0xdeadbeef);
    assert(!fx_z63_photo_roi_view_to_source(&roi, &view, 99u, 50u, &sx, &sy));
    assert(!fx_z63_photo_roi_view_to_source(&roi, &view, 100u, 49u, &sx, &sy));
    assert(!fx_z63_photo_roi_view_to_source(&roi, &view, 1124u, 50u, &sx, &sy));
    assert(!fx_z63_photo_roi_view_to_source(&roi, &view, 100u, 732u, &sx, &sy));
    assert(sx == UINT32_C(0xdeadbeef) && sy == UINT32_C(0xdeadbeef));

    assert(!fx_z63_photo_roi_source_to_view(&roi, &view, 0u, 751u, &u, &v));
    assert(!fx_z63_photo_roi_source_to_view(&roi, &view, 0u, 3280u, &u, &v));
    assert(fx_z63_photo_roi_source_to_view(&roi, &view, 0u, 752u, &u, &v));
    assert(u == 100u && v == 50u);
    assert(fx_z63_photo_roi_source_to_view(&roi, &view, 6047u, 3279u, &u, &v));
    assert(u == 1123u && v == 731u);

    for (uint32_t k = 0u; k < 2u; ++k) {
        FxZ63PhotoRoiRect *cur = k == 0u ? &roi : &roi6524;
        for (uint32_t dv = 0u; dv < view.h; dv += 37u) {
            for (uint32_t du = 0u; du < view.w; du += 41u) {
                u = view.x + du;
                v = view.y + dv;
                assert(fx_z63_photo_roi_view_to_source(cur, &view, u, v, &sx, &sy));
                assert(fx_z63_photo_roi_source_to_view(cur, &view, sx, sy, &u, &v));
                assert(u <= view.x + du && view.x + du - u <= 1u);
                assert(v <= view.y + dv && view.y + dv - v <= 1u);
            }
        }
    }

    stock_af.x = 0u;
    stock_af.y = 0u;
    stock_af.w = 6048u;
    stock_af.h = 4032u;
    assert(fx_z63_photo_roi_af_inner(&roi, &stock_af, 64u, &inner));
    assert(inner.x == 64u && inner.y == 816u && inner.w == 5920u && inner.h == 2400u);
    assert(fx_z63_photo_roi_af_box(&roi, &stock_af, 64u, 816u, 64u, &box));
    assert(box.x == 0u && box.y == 752u && box.w == 129u && box.h == 129u);
    assert(fx_z63_photo_roi_source_to_view(&roi, &view, 64u, 816u, &u, &v));
    assert(u == 110u && v == 67u);
    assert(fx_z63_photo_roi_view_to_source(&roi, &view, u, v, &sx, &sy));
    assert(sx >= box.x && sx < box.x + box.w && sy >= box.y && sy < box.y + box.h);
    assert(fx_z63_photo_roi_af_box(&roi, &stock_af, 5983u, 3215u, 64u, &box));
    assert(box.x == 5919u && box.y == 3151u && box.w == 129u && box.h == 129u);
    assert(box.x + box.w == 6048u && box.y + box.h == 3280u);
    assert(!fx_z63_photo_roi_af_box(&roi, &stock_af, 63u, 816u, 64u, &box));
    assert(!fx_z63_photo_roi_af_box(&roi, &stock_af, 5984u, 3215u, 64u, &box));
    assert(!fx_z63_photo_roi_af_box(&roi, &stock_af, 3024u, 751u, 64u, &box));

    stock_af.x = 500u;
    stock_af.y = 100u;
    stock_af.w = 6000u;
    stock_af.h = 4000u;
    assert(fx_z63_photo_roi_af_inner(&roi, &stock_af, 64u, &inner));
    assert(inner.x == 564u && inner.y == 816u && inner.w == 5420u && inner.h == 2400u);
    assert(fx_z63_photo_roi_af_box(&roi, &stock_af, 564u, 816u, 64u, &box));
    assert(box.x == 500u && box.y == 752u && box.w == 129u && box.h == 129u);
    assert(fx_z63_photo_roi_af_box(&roi, &stock_af, 5983u, 3215u, 64u, &box));
    assert(box.x + box.w == 6048u && box.y + box.h == 3280u);

    assert(!fx_z63_photo_roi_af_inner(&roi, &stock_af, UINT32_MAX, &inner));
    assert(!fx_z63_photo_roi_af_box(&roi, &stock_af, 0u, 0u, UINT32_MAX, &box));
    assert(!fx_z63_photo_roi_af_inner(NULL, &stock_af, 64u, &inner));
    assert(!fx_z63_photo_roi_af_inner(&roi, &stock_af, 64u, NULL));
}

static void test_photo_roi_planes(void) {
    FxZ63PhotoRoiRect roi;
    FxZ63PhotoRoiRect bad;
    FxZ63PhotoRoiPlane plane;
    FxZ63PhotoRoiSpan span;
    uint64_t first;
    uint64_t end;

    roi.x = 0u;
    roi.y = 752u;
    roi.w = 6048u;
    roi.h = 2528u;

    plane.full_w = 6048u;
    plane.full_h = 4032u;
    plane.hsub = 1u;
    plane.vsub = 1u;
    plane.bytes_per_sample = 1u;
    plane.pitch = 6080u;
    plane.offset = 0u;
    first = UINT64_C(752) * UINT64_C(6080);
    end = first + UINT64_C(2527) * UINT64_C(6080) + UINT64_C(6048);
    plane.capacity = end;
    assert(fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    assert(span.first == first && span.end == end && span.row_bytes == 6048u);
    plane.capacity = end - 1u;
    assert(!fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    plane.capacity = end;
    plane.pitch = 6047u;
    assert(!fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    plane.pitch = 6048u;
    assert(fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    assert(span.first == UINT64_C(752) * UINT64_C(6048));

    plane.hsub = 2u;
    plane.vsub = 2u;
    plane.pitch = 3040u;
    plane.offset = UINT64_C(123456);
    first = UINT64_C(123456) + UINT64_C(376) * UINT64_C(3040);
    end = first + UINT64_C(1263) * UINT64_C(3040) + UINT64_C(3024);
    plane.capacity = end;
    assert(fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    assert(span.first == first && span.end == end && span.row_bytes == 3024u);
    plane.capacity = end - 1u;
    assert(!fx_z63_photo_roi_plane_span(&roi, &plane, &span));

    plane.capacity = UINT64_MAX;
    bad = roi;
    bad.x = 1u;
    assert(!fx_z63_photo_roi_plane_span(&bad, &plane, &span));
    bad = roi;
    bad.w = 6047u;
    assert(!fx_z63_photo_roi_plane_span(&bad, &plane, &span));
    bad = roi;
    bad.y = 753u;
    assert(!fx_z63_photo_roi_plane_span(&bad, &plane, &span));
    bad = roi;
    bad.h = 2527u;
    assert(!fx_z63_photo_roi_plane_span(&bad, &plane, &span));

    plane.vsub = 1u;
    bad = roi;
    bad.y = 753u;
    bad.h = 2527u;
    first = UINT64_C(123456) + UINT64_C(753) * UINT64_C(3040);
    end = first + UINT64_C(2526) * UINT64_C(3040) + UINT64_C(3024);
    plane.capacity = end;
    assert(fx_z63_photo_roi_plane_span(&bad, &plane, &span));
    assert(span.first == first && span.end == end);
    plane.capacity = UINT64_MAX;
    bad.x = 1u;
    assert(!fx_z63_photo_roi_plane_span(&bad, &plane, &span));
    bad.x = 0u;
    bad.w = 6047u;
    assert(!fx_z63_photo_roi_plane_span(&bad, &plane, &span));

    plane.hsub = 1u;
    plane.vsub = 1u;
    plane.pitch = UINT64_MAX;
    plane.offset = 0u;
    plane.capacity = UINT64_MAX;
    assert(!fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    plane.pitch = 6080u;
    plane.offset = UINT64_MAX - 10u;
    assert(!fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    plane.offset = 0u;
    plane.full_w = 6049u;
    plane.hsub = 2u;
    assert(!fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    plane.full_w = 6048u;
    plane.hsub = 3u;
    assert(!fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    plane.hsub = 1u;
    plane.bytes_per_sample = 3u;
    assert(!fx_z63_photo_roi_plane_span(&roi, &plane, &span));
    plane.bytes_per_sample = 1u;
    assert(!fx_z63_photo_roi_plane_span(NULL, &plane, &span));
    assert(!fx_z63_photo_roi_plane_span(&roi, &plane, NULL));
}

static void test_photo_roi_copy(void);

static void test_route_b_frame(void) {
    enum { row = 6048 * 2, pitch = row + 16 };
    static uint8_t src[4032 * pitch], dst[2528 * row + 1];
    const uint32_t areas[] = {FX_Z63_PHOTO_AREA_239, FX_Z63_PHOTO_AREA_6524};
    const uint32_t top[] = {752, 900}, height[] = {2528, 2232};
    for (unsigned y = 0; y < 4032; ++y) {
        memset(src + y * pitch, y & 255, row);
        src[y * pitch] = (uint8_t)(y >> 8);
    }
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t n = height[i] * row;
        memset(dst, 0xee, sizeof(dst));
        assert(!fx_z63_photo_tools_crop_422(areas[i], src, pitch, sizeof(src), dst, n - 1));
        assert(!fx_z63_photo_tools_crop_422(areas[i], src, pitch, sizeof(src), src + 1, n));
        assert(!fx_z63_photo_tools_crop_422(FX_Z63_PHOTO_AREA_169, src, pitch, sizeof(src), dst, n));
        assert(dst[0] == 0xee && src[1] == 0);
        assert(fx_z63_photo_tools_crop_422(areas[i], src, pitch, sizeof(src), dst, n) == height[i]);
        for (unsigned y = 0; y < height[i]; ++y)
            assert(!memcmp(dst + y * row, src + (top[i] + y) * pitch, row));
        assert(dst[n] == 0xee);
    }
}

#if FX_Z63_ROUTE_B_PRODUCTION
#define ROUTE_B_STRIDE_MAX 9088u
static uint8_t routeb_src[4032u * ROUTE_B_STRIDE_MAX];
static int routeb_src_ready;
static uint8_t routeb_fake_k[0x800];
static uint8_t routeb_fake_p[0x100];
static uint8_t routeb_fake_f[0x100];
static uint8_t routeb_fake_c[0x2600];
static uint8_t routeb_fake_s[0x400];

static void rb_put16(void *base, size_t off, uint16_t v) {
    memcpy((uint8_t *)base + off, &v, sizeof(v));
}

static void rb_put32(void *base, size_t off, uint32_t v) {
    memcpy((uint8_t *)base + off, &v, sizeof(v));
}

static void rb_put64(void *base, size_t off, uint64_t v) {
    memcpy((uint8_t *)base + off, &v, sizeof(v));
}

static uint16_t rb_get16(const void *base, size_t off) {
    uint16_t v = 0u;
    memcpy(&v, (const uint8_t *)base + off, sizeof(v));
    return v;
}

#if FX_Z63_ROUTE_B_PRODUCTION
static uint32_t rb_get32(const void *base, size_t off) {
    uint32_t v = 0u;
    memcpy(&v, (const uint8_t *)base + off, sizeof(v));
    return v;
}

static uint64_t rb_get64(const void *base, size_t off) {
    uint64_t v = 0u;
    memcpy(&v, (const uint8_t *)base + off, sizeof(v));
    return v;
}
#endif

static void routeb_fill_src(void) {
    if (routeb_src_ready) return;
    for (size_t i = 0u; i < sizeof(routeb_src); i += 4096u)
        routeb_src[i] = (uint8_t)((i >> 12) ^ (i >> 20) ^ 0x5au);
    for (size_t i = 1u; i < sizeof(routeb_src); ++i)
        routeb_src[i] = (uint8_t)(routeb_src[i - 1u] * 131u + 17u);
    routeb_src_ready = 1;
}

static void routeb_fake_context(uint32_t format, uint16_t pitch) {
    routeb_fill_src();
    memset(routeb_fake_k, 0, sizeof(routeb_fake_k));
    memset(routeb_fake_p, 0, sizeof(routeb_fake_p));
    memset(routeb_fake_f, 0, sizeof(routeb_fake_f));
    memset(routeb_fake_c, 0, sizeof(routeb_fake_c));
    rb_put32(routeb_fake_k, 0u, 7u);
    rb_put64(routeb_fake_k, 0x600u, (uint64_t)(uintptr_t)routeb_fake_p);
    rb_put64(routeb_fake_k, 0x620u, (uint64_t)(uintptr_t)routeb_fake_f);
    rb_put64(routeb_fake_k, 0x710u, (uint64_t)(uintptr_t)routeb_fake_c);
    rb_put32(routeb_fake_c, 0x26cu, FX_Z63_PHOTO_AREA_FX);
    rb_put32(routeb_fake_c, 0x294u, 0u);
    rb_put32(routeb_fake_c, 0x2fcu, format == FX_Z63_ROUTE_B_HEIF ? 1u : 0u);
    rb_put32(routeb_fake_c, 0x71u, 0u);
    rb_put32(routeb_fake_c, 0x2578u, 0u);
    uint8_t *d = routeb_fake_p + 0x30u;
    rb_put32(d, 0x00u, 0u);
    rb_put32(d, 0x04u, format == FX_Z63_ROUTE_B_HEIF ? 3u : 0u);
    rb_put16(d, 0x08u, pitch);
    rb_put16(d, 0x0au, pitch);
    rb_put16(d, 0x0cu, 6048u);
    rb_put16(d, 0x0eu, 4032u);
    rb_put16(d, 0x10u, 6048u);
    rb_put16(d, 0x12u, 4032u);
    rb_put16(d, 0x14u, 8u);
    rb_put16(d, 0x16u, 4u);
    rb_put64(d, 0x18u, (uint64_t)(uintptr_t)routeb_src);
    rb_put64(d, 0x20u, (uint64_t)(uintptr_t)routeb_src +
                         (uint64_t)pitch * 4032u);
}

static void routeb_test_enable(FxZ63PortState *p, uint32_t area) {
    init_port();
    assert(fx_z63_photo_tools_routeb_observe(p, FX_Z63_ROUTE_B_EVIDENCE_ALL));
    assert(fx_z63_photo_tools_routeb_select(p, area) == FX_OK);
    assert(fx_z63_photo_tools_routeb_active(p));
}

static void routeb_check_rows(const uint8_t *dst, uint32_t pitch,
                              uint32_t top, uint32_t height) {
    for (uint32_t y = 0u; y < height; ++y) {
        const uint8_t *row = dst + (size_t)y * pitch;
        const uint8_t *src = routeb_src + (size_t)(top + y) * pitch;
        assert(row[0] == src[0] && row[7] == src[7]);
        assert(memcmp(row + 64u, src + 64u, 128u) == 0);
        assert(row[pitch - 1u] == src[pitch - 1u]);
    }
}

static void test_routeb_geometry(void) {
    FxZ63PortState *p = &host_port;
    routeb_test_enable(p, FX_Z63_PHOTO_AREA_239);
    assert(setting_writes == 0u && setting_area == FX_Z63_PHOTO_AREA_FX);
    assert(fx_z63_photo_tools_image_area(p) == FX_Z63_PHOTO_AREA_FX);
    assert(fx_z63_photo_tools_routeb_select(p, FX_Z63_PHOTO_AREA_169) ==
           FX_CAPABILITY);
    FxZ63RouteBView view;
    assert(fx_z63_photo_tools_routeb_liveview(p, 1600u, 1066u, &view));
    assert(view.width == 1600u && view.height == 668u && view.stride == 1600u);
    assert(fx_z63_photo_tools_routeb_liveview(p, 1000u, 200u, &view));
    assert(view.width == 478u && view.height == 200u);
    assert(fx_z63_photo_tools_routeb_select(p, FX_Z63_PHOTO_AREA_6524) == FX_OK);
    assert(fx_z63_photo_tools_routeb_liveview(p, 1600u, 1066u, &view));
    assert(view.width == 1600u && view.height == 590u);

    assert(fx_z63_photo_tools_routeb_select(p, FX_Z63_PHOTO_AREA_239) == FX_OK);
    rb_put32(routeb_fake_s, 0x380u, 0x1000u);
    rb_put32(routeb_fake_s, 0x388u, 0x1000u);
    rb_put32(routeb_fake_s, 0x390u, FX_Z63_PHOTO_AREA_FX);
    _Alignas(8) uint8_t lv_out[0x20];
    memset(lv_out, 0, sizeof(lv_out));
    assert(fx_z63_photo_tools_routeb_lv_route(
               (uint64_t)(uintptr_t)routeb_fake_s,
               (uint64_t)(uintptr_t)lv_out) == 1u);
    assert(rb_get16(lv_out, 0x10u) == 1600u && rb_get16(lv_out, 0x12u) == 668u);
    assert(rb_get32(routeb_fake_s, 0x390u) == FX_Z63_PHOTO_AREA_FX);
    int32_t in[4] = {100 << 8, 800 << 8, 2000 << 8, 3000 << 8};
    int32_t out[4] = {0, 0, 0, 0};
    assert(fx_z63_photo_tools_routeb_af_map(p, in, out));
    assert(out[0] == (100 << 8) && out[1] == ((800 - 752) << 8));
    assert(out[2] == (2000 << 8) && out[3] == ((3000 - 752) << 8));
    assert(fx_z63_photo_tools_routeb_select(p, FX_Z63_PHOTO_AREA_6524) == FX_OK);
    assert(fx_z63_photo_tools_routeb_af_map(p, in, out));
    assert(out[1] == 0 && out[3] == ((3000 - 900) << 8));
    int32_t bad[4] = {7000 << 8, 0, 7000 << 8, 100};
    assert(!fx_z63_photo_tools_routeb_af_map(p, bad, out));

    assert(fx_z63_photo_tools_routeb_observe(p, FX_Z63_ROUTE_B_EVIDENCE_QUEUE));
    assert(!fx_z63_photo_tools_routeb_active(p));
    assert(fx_z63_photo_tools_routeb_select(p, FX_Z63_PHOTO_AREA_239) ==
           FX_CAPABILITY);
    assert(fx_z63_photo_tools_rollback(p) == FX_OK);
    assert(atomic_load_explicit(&p->photo.selected_custom, memory_order_acquire) == 0u);
    assert(atomic_load_explicit(&p->photo.routeb_evidence, memory_order_acquire) == 0u);
}

static void test_routeb_jpeg_route(void) {
    FxZ63PortState *p = &host_port;
    routeb_test_enable(p, FX_Z63_PHOTO_AREA_239);
    routeb_fake_context(FX_Z63_ROUTE_B_JPEG, 6048u);
    uint8_t original_d[0x28];
    memcpy(original_d, routeb_fake_p + 0x30u, sizeof(original_d));
    _Alignas(8) uint8_t req[0x60];
    memset(req, 0, sizeof(req));
    uint64_t d = (uint64_t)(uintptr_t)(routeb_fake_p + 0x30u);
    uint64_t fdesc = (uint64_t)(uintptr_t)(routeb_fake_f + 0x38u);
    rb_put64(req, 0x08u, d);
    rb_put64(req, 0x10u, fdesc);
    assert(fx_z63_photo_tools_routeb_jpeg(0u, (uint64_t)(uintptr_t)req,
               (uint64_t)(uintptr_t)routeb_fake_k,
               (uint64_t)(uintptr_t)routeb_fake_p,
               (uint64_t)(uintptr_t)routeb_fake_f) == 0u);
    assert(stock_jpeg_calls == 1u && routeb_alloc_calls == 1u);
    assert(stock_jpeg_req_f == fdesc);
    assert(stock_jpeg_req_d != d);
    const uint8_t *copy = (const uint8_t *)(uintptr_t)stock_jpeg_req_d;
    assert(rb_get16(copy, 0x0cu) == 6048u && rb_get16(copy, 0x0eu) == 2528u);
    assert(rb_get16(copy, 0x10u) == 6048u && rb_get16(copy, 0x12u) == 2528u);
    assert(rb_get16(copy, 0x08u) == 6048u && rb_get16(copy, 0x14u) == 0u &&
           rb_get16(copy, 0x16u) == 0u);
    uint64_t base = rb_get64(copy, 0x18u);
    assert(base == (uint64_t)(uintptr_t)routeb_live_alloc);
    assert(rb_get64(copy, 0x20u) == base + 2528u * 6048u);
    routeb_check_rows((const uint8_t *)(uintptr_t)base, 6048u, 752u, 2528u);
    assert(memcmp(original_d, routeb_fake_p + 0x30u, sizeof(original_d)) == 0);
    assert(rb_get64(req, 0x08u) == d);

    assert(fx_z63_photo_tools_routeb_jpeg(0u, (uint64_t)(uintptr_t)req,
               (uint64_t)(uintptr_t)routeb_fake_k,
               (uint64_t)(uintptr_t)routeb_fake_p,
               (uint64_t)(uintptr_t)routeb_fake_f) == 0u);
    assert(stock_jpeg_calls == 2u && stock_jpeg_req_d == d &&
           routeb_alloc_calls == 1u);
    assert(fx_z63_photo_tools_rollback(p) == FX_OK);
    assert(routeb_free_calls == 1u && routeb_live_alloc == 0);
}

static void test_routeb_heif_route(void) {
    FxZ63PortState *p = &host_port;
    routeb_test_enable(p, FX_Z63_PHOTO_AREA_6524);
    routeb_fake_context(FX_Z63_ROUTE_B_HEIF, ROUTE_B_STRIDE_MAX);
    uint8_t original_d[0x28];
    memcpy(original_d, routeb_fake_p + 0x30u, sizeof(original_d));
    _Alignas(8) uint8_t req[0x10];
    memset(req, 0, sizeof(req));
    uint64_t d = (uint64_t)(uintptr_t)(routeb_fake_p + 0x30u);
    rb_put64(req, 0u, d);
    assert(fx_z63_photo_tools_routeb_heif((uint64_t)(uintptr_t)req, 0x1234u,
               (uint64_t)(uintptr_t)routeb_fake_k) == 0u);
    assert(stock_heif_calls == 1u && routeb_alloc_calls == 1u);
    assert(stock_heif_req_d != d);
    const uint8_t *copy = (const uint8_t *)(uintptr_t)stock_heif_req_d;
    assert(rb_get16(copy, 0x0cu) == 6048u && rb_get16(copy, 0x0eu) == 2232u);
    assert(rb_get16(copy, 0x10u) == 6048u && rb_get16(copy, 0x12u) == 2232u);
    assert(rb_get16(copy, 0x08u) == ROUTE_B_STRIDE_MAX &&
           rb_get16(copy, 0x14u) == 0u && rb_get16(copy, 0x16u) == 0u);
    uint64_t base = rb_get64(copy, 0x18u);
    assert(base == (uint64_t)(uintptr_t)routeb_live_alloc);
    assert(rb_get64(copy, 0x20u) == base + 2232u * ROUTE_B_STRIDE_MAX);
    routeb_check_rows((const uint8_t *)(uintptr_t)base, ROUTE_B_STRIDE_MAX,
                      900u, 2232u);
    assert(memcmp(original_d, routeb_fake_p + 0x30u, sizeof(original_d)) == 0);
    assert(rb_get64(req, 0u) == d);
    assert(fx_z63_photo_tools_rollback(p) == FX_OK);
    assert(routeb_free_calls == 1u && routeb_live_alloc == 0);
}

static uint64_t routeb_call_jpeg(uint8_t *req) {
    return fx_z63_photo_tools_routeb_jpeg(0u, (uint64_t)(uintptr_t)req,
               (uint64_t)(uintptr_t)routeb_fake_k,
               (uint64_t)(uintptr_t)routeb_fake_p,
               (uint64_t)(uintptr_t)routeb_fake_f);
}

static void test_routeb_fail_closed(void) {
    FxZ63PortState *p = &host_port;
    routeb_test_enable(p, FX_Z63_PHOTO_AREA_239);
    routeb_fake_context(FX_Z63_ROUTE_B_JPEG, 6048u);
    _Alignas(8) uint8_t req[0x60];
    memset(req, 0, sizeof(req));
    uint64_t d = (uint64_t)(uintptr_t)(routeb_fake_p + 0x30u);
    rb_put64(req, 0x08u, d);
    rb_put64(req, 0x10u, (uint64_t)(uintptr_t)(routeb_fake_f + 0x38u));

    routeb_alloc_fail = 1;
    assert(routeb_call_jpeg(req) == 0u && stock_jpeg_calls == 1u &&
           stock_jpeg_req_d == d && routeb_alloc_calls == 1u);
    assert(atomic_load_explicit(&p->photo.routeb_buffer, memory_order_acquire) == 0u);
    routeb_alloc_fail = 0;

    rb_put32(routeb_fake_c, 0x26cu, FX_Z63_PHOTO_AREA_DX);
    assert(routeb_call_jpeg(req) == 0u && stock_jpeg_req_d == d);
    rb_put32(routeb_fake_c, 0x26cu, FX_Z63_PHOTO_AREA_FX);
    rb_put32(routeb_fake_c, 0x2fcu, 1u);
    assert(routeb_call_jpeg(req) == 0u && stock_jpeg_req_d == d);
    rb_put32(routeb_fake_c, 0x2fcu, 0u);
    rb_put32(routeb_fake_c, 0x294u, 2u);
    assert(routeb_call_jpeg(req) == 0u && stock_jpeg_req_d == d);
    rb_put32(routeb_fake_c, 0x294u, 0u);
    rb_put32(routeb_fake_c, 0x71u, 1u);
    assert(routeb_call_jpeg(req) == 0u && stock_jpeg_req_d == d);
    rb_put32(routeb_fake_c, 0x71u, 0u);

    uint8_t *desc = routeb_fake_p + 0x30u;
    rb_put16(desc, 0x08u, 6016u);
    rb_put16(desc, 0x0au, 6016u);
    assert(routeb_call_jpeg(req) == 0u && stock_jpeg_req_d == d);
    routeb_fake_context(FX_Z63_ROUTE_B_JPEG, 6048u);
    desc = routeb_fake_p + 0x30u;
    rb_put16(desc, 0x16u, 6u);
    assert(routeb_call_jpeg(req) == 0u && stock_jpeg_req_d == d);
    assert(routeb_alloc_calls == 1u);

    routeb_fake_context(FX_Z63_ROUTE_B_JPEG, 6048u);
    assert(fx_z63_photo_tools_routeb_observe(p, FX_Z63_ROUTE_B_EVIDENCE_QUEUE));
    assert(routeb_call_jpeg(req) == 0u && stock_jpeg_req_d == d);
    assert(fx_z63_photo_tools_routeb_observe(p, FX_Z63_ROUTE_B_EVIDENCE_ALL));
    fx_test_z63_photo_routeb_preimages_ok = 0;
    assert(routeb_call_jpeg(req) == 0u && stock_jpeg_req_d == d);
    fx_test_z63_photo_routeb_preimages_ok = 1;

    assert(fx_z63_photo_tools_routeb_observe(p, FX_Z63_ROUTE_B_EVIDENCE_ALL));
    stock_af_corners[0] = 7000 << 8; stock_af_corners[1] = 0;
    stock_af_corners[2] = 7000 << 8; stock_af_corners[3] = 100;
    int32_t unchanged[4] = {0, 0, 0, 0};
    assert(fx_z63_photo_tools_routeb_af_route(
               0u, 0u, (uint64_t)(uintptr_t)unchanged, 0u, 0u) == 0u);
    assert(memcmp(unchanged, stock_af_corners, sizeof(unchanged)) == 0);
}
#endif

#if !FX_Z63_ROUTE_B_PRODUCTION
static void test_routeb_compile_gate_closed(void) {
    FxZ63PortState *p = &host_port;
    init_port();
    assert(!fx_z63_photo_tools_routeb_observe(p, FX_Z63_ROUTE_B_EVIDENCE_ALL));
    assert(!fx_z63_photo_tools_routeb_active(p));
    assert(fx_z63_photo_tools_routeb_select(p, FX_Z63_PHOTO_AREA_239) ==
           FX_CAPABILITY);
    FxZ63RouteBView view;
    assert(!fx_z63_photo_tools_routeb_liveview(p, 1600u, 1066u, &view));
    FxZ63PhotoRoiRect roi;
    uint8_t probe = 0u;
    FxZ63PhotoRoiPlane plane = {6048u, 4032u, 1u, 1u, 1u, 6048u, 0u, 4032u * 6048u};
    assert(!fx_z63_photo_tools_routeb_crop(p, FX_Z63_ROUTE_B_JPEG,
                                           &probe, &plane, &probe, 6048u, 1u,
                                           &roi));
    int32_t in[4] = {100 << 8, 800 << 8, 2000 << 8, 3000 << 8};
    int32_t out[4] = {1, 2, 3, 4};
    assert(!fx_z63_photo_tools_routeb_af_map(p, in, out));
    assert(out[0] == 1 && out[1] == 2 && out[2] == 3 && out[3] == 4);
}
#endif

int main(void) {
    test_photo_roi_copy();
    test_route_b_frame();
#if FX_Z63_ROUTE_B_PRODUCTION
    test_routeb_geometry();
    test_routeb_jpeg_route();
    test_routeb_heif_route();
    test_routeb_fail_closed();
#else
    test_routeb_compile_gate_closed();
#endif
    test_photo_tools_state();
    test_image_area_layout();
    test_area_layout();
    test_tone_layout();
    test_photo_roi_baseline();
    test_photo_roi_crops();
    test_photo_roi_mapping();
    test_photo_roi_planes();
    printf("PASS item51 photo tools: menu/gate/state/rollback/preimage/photo_roi\n");
    return 0;
}
static void test_photo_roi_copy(void) {
    uint8_t src[64];
    uint8_t dst[32];
    FxZ63PhotoRoiRect roi = {2u, 1u, 4u, 2u};
    FxZ63PhotoRoiPlane plane = {8u, 4u, 1u, 1u, 1u, 8u, 0u, 64u};
    for (uint32_t i = 0u; i < 64u; ++i) src[i] = (uint8_t)i;
    memset(dst, 0xee, sizeof(dst));
    assert(fx_z63_photo_roi_copy_plane(&roi, &plane, src, dst, 4u, sizeof(dst)));
    assert(dst[0] == 10u && dst[3] == 13u && dst[4] == 18u && dst[7] == 21u);
    assert(dst[8] == 0xee);
    assert(!fx_z63_photo_roi_copy_plane(&roi, &plane, src, dst, 3u, sizeof(dst)));
}
