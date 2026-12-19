#include "photo_tools.h"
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

/* Source: unmodified Nikon Z6III C2.01 eg.bi
 * (SHA-256 236bbd874e0942fd91fb54a99af456f4ebcc0fd966af930753c43efd1839fe87).
 * Route sites (descriptor/admission/capacity/ctx-copy/DCF/naming/dispatch):
 *   0x41040380, 0x410403B4, 0x410403BC   descriptor reads combo / mode
 *   0x410518A8, 0x410518D4, 0x410518E4   admission predicates
 *   0x4103F628, 0x4103F6F4               capacity estimators
 *   0x41051CD4, 0x41051CD8               snapshot+0x3E0 -> ctx+0x2FC
 *   0x40E818F8, 0x40E818FC, 0x40E81900   DCF plan from mode / combo
 *   0x408BC518, 0x408BC558, 0x442763D0   naming; type 1 -> "HIF"
 *   0x40E91E44                           container dispatch
 * Encode chain call sites (statically verified, no stock patch installed):
 *   0x40E94108 / 0x40E9410C / 0x40E94110 ctx+0x2FC mode read, cmp #1, branch
 *   0x40E941DC -> 0x40E5FAE4             single encode-job caller
 *   0x40E941EC / 0x40E941F0             output state == 3 gate
 *   0x40E9421C -> 0x40E5FEF0             result stream copy wrapper
 *   0x40E5FB20 -> 0x40C9662C             serialized worker loop
 *   0x40C96764 / 0x40C96868 -> 0x40C96DAC  worker step calls (two sites)
 *   0x40C96DF8 -> 0x40C98378 / 0x40C96E04 -> 0x40C98564  config/desc prep
 *   0x40C96E44 / 0x40C96E4C / 0x40C96E5C param+0x18 flag -> desc byte 0
 *   0x40C96E64 -> 0x40C5B220             validate/write encoder descriptor
 *   0x40C96EB4 -> 0x40C5B238             submit register sequence
 *   0x40C41C58 / 0x40C41C5C / 0x40C41C60 / 0x40C41C78  dispatch -> 0x40C537D0
 *   0x40C53848 / 0x40C5385C / 0x40C538CC / 0x40C5391C  submit / wait
 *   0x40C539B0                           encoded length delta store
 *   0x40E5FF04 -> 0x40C964D4             stream copy
 *   0x406F77E0 -> 0x40CCF56C / 0x406F7804 -> 0x40CCF5D8  BMFF writer
 *   0x40CCF5C4 -> 0x40CD0CE0             BMFF box construction
 * This slice installs no stock route.  Any word mismatch closes the gate. */
#define PHOTO_SDR_WORD_DESCRIPTOR_COMBO    UINT32_C(0xb9429668)
#define PHOTO_SDR_WORD_DESCRIPTOR_MODE     UINT32_C(0xb942fe69)
#define PHOTO_SDR_WORD_DESCRIPTOR_CMP      UINT32_C(0x7100053f)
#define PHOTO_SDR_WORD_ADMISSION_MODE      UINT32_C(0xb9409008)
#define PHOTO_SDR_WORD_ADMISSION_TRUE      UINT32_C(0x52800020)
#define PHOTO_SDR_WORD_CAPACITY_A_MODE     UINT32_C(0xb942fe68)
#define PHOTO_SDR_WORD_CAPACITY_B_MODE     UINT32_C(0xb942fe89)
#define PHOTO_SDR_WORD_CTX_COPY_LOAD       UINT32_C(0xb943e288)
#define PHOTO_SDR_WORD_CTX_COPY_STORE      UINT32_C(0xb902fe68)
#define PHOTO_SDR_WORD_CTX_COPY_CALL       UINT32_C(0x940000f5)
#define PHOTO_SDR_WORD_PLAN_MODE           UINT32_C(0xb9409288)
#define PHOTO_SDR_WORD_PLAN_CMP            UINT32_C(0x7100051f)
#define PHOTO_SDR_WORD_PLAN_CSET           UINT32_C(0x1a9f17f9)
#define PHOTO_SDR_WORD_NAMING_RANGE        UINT32_C(0x7100301f)
#define PHOTO_SDR_WORD_NAMING_HIF          UINT32_C(0xd28c7a00)
#define PHOTO_SDR_WORD_CONTAINER_DISPATCH  UINT32_C(0xa9bb6ffe)
#define PHOTO_SDR_WORD_HIF_SUFFIX          UINT32_C(0x00464948)

#define PHOTO_SDR_WORD_JOB_MODE_READ       UINT32_C(0xb942fd08)
#define PHOTO_SDR_WORD_JOB_MODE_CMP        UINT32_C(0x7100051f)
#define PHOTO_SDR_WORD_JOB_MODE_BRANCH     UINT32_C(0x540000a0)
#define PHOTO_SDR_WORD_JOB_CALL_DISPATCH   UINT32_C(0x97ff2e42)
#define PHOTO_SDR_WORD_JOB_STATUS_LOAD     UINT32_C(0xb94006c8)
#define PHOTO_SDR_WORD_JOB_STATUS_CMP      UINT32_C(0x71000d1f)
#define PHOTO_SDR_WORD_JOB_STATUS_BRANCH   UINT32_C(0x54000081)
#define PHOTO_SDR_WORD_JOB_CALL_COPY       UINT32_C(0x97ff2f35)
#define PHOTO_SDR_WORD_WORKER_CALL_LOOP    UINT32_C(0x97f8dac3)
#define PHOTO_SDR_WORD_WORKER_CALL_A       UINT32_C(0x94000192)
#define PHOTO_SDR_WORD_WORKER_CALL_B       UINT32_C(0x94000151)
#define PHOTO_SDR_WORD_ENCODER_PREP        UINT32_C(0x94000560)
#define PHOTO_SDR_WORD_ENCODER_DESC        UINT32_C(0x940005d8)
#define PHOTO_SDR_WORD_ENCODER_MODE_CMP    UINT32_C(0x7100051f)
#define PHOTO_SDR_WORD_ENCODER_MODE_CSET   UINT32_C(0x1a9f17e8)
#define PHOTO_SDR_WORD_ENCODER_MODE_STORE  UINT32_C(0x390423e8)
#define PHOTO_SDR_WORD_ENCODER_CONFIG      UINT32_C(0x97ff10ef)
#define PHOTO_SDR_WORD_ENCODER_SUBMIT      UINT32_C(0x97ff10e1)
#define PHOTO_SDR_WORD_ENCODER_TAIL        UINT32_C(0x940005a5)
#define PHOTO_SDR_WORD_SUBMIT_TYPE_LOAD    UINT32_C(0xb9401408)
#define PHOTO_SDR_WORD_SUBMIT_TYPE_CMP     UINT32_C(0x7100091f)
#define PHOTO_SDR_WORD_SUBMIT_TYPE_BRANCH  UINT32_C(0x540000c3)
#define PHOTO_SDR_WORD_SUBMIT_TAIL         UINT32_C(0x140046d6)
#define PHOTO_SDR_WORD_SUBMIT_REG_A        UINT32_C(0x97ffabb8)
#define PHOTO_SDR_WORD_SUBMIT_REG_B        UINT32_C(0x97ffabb3)
#define PHOTO_SDR_WORD_SUBMIT_REG_C        UINT32_C(0x97ffab97)
#define PHOTO_SDR_WORD_SUBMIT_WAIT         UINT32_C(0x97ffaf79)
#define PHOTO_SDR_WORD_SUBMIT_LEN_STORE    UINT32_C(0xf9000689)
#define PHOTO_SDR_WORD_STREAM_COPY_CALL    UINT32_C(0x97f8d974)
#define PHOTO_SDR_WORD_BMFF_INIT_CALL      UINT32_C(0x94175f63)
#define PHOTO_SDR_WORD_BMFF_ADD_CALL       UINT32_C(0x94175f75)
#define PHOTO_SDR_WORD_BMFF_INIT_TAIL      UINT32_C(0x140005c7)

#define PHOTO_SDR_READ_WORD(address) \
    (*(const volatile uint32_t *)(uintptr_t)UINT64_C(address))

#if defined(__aarch64__)
static int photo_sdr_route_ok(void) {
    uint32_t word = PHOTO_SDR_READ_WORD(0x41051cdc);
    return (word >> 26) == UINT32_C(0x25) &&
        word != PHOTO_SDR_WORD_CTX_COPY_CALL;
}

static int photo_sdr_preimage_ok(void) {
    return
        photo_sdr_route_ok() &&
        PHOTO_SDR_READ_WORD(0x41040380) == PHOTO_SDR_WORD_DESCRIPTOR_COMBO &&
        PHOTO_SDR_READ_WORD(0x410403b4) == PHOTO_SDR_WORD_DESCRIPTOR_MODE &&
        PHOTO_SDR_READ_WORD(0x410403bc) == PHOTO_SDR_WORD_DESCRIPTOR_CMP &&
        PHOTO_SDR_READ_WORD(0x410518a8) == PHOTO_SDR_WORD_ADMISSION_MODE &&
        PHOTO_SDR_READ_WORD(0x410518d4) == PHOTO_SDR_WORD_ADMISSION_MODE &&
        PHOTO_SDR_READ_WORD(0x410518e4) == PHOTO_SDR_WORD_ADMISSION_TRUE &&
        PHOTO_SDR_READ_WORD(0x4103f628) == PHOTO_SDR_WORD_CAPACITY_A_MODE &&
        PHOTO_SDR_READ_WORD(0x4103f6f4) == PHOTO_SDR_WORD_CAPACITY_B_MODE &&
        PHOTO_SDR_READ_WORD(0x41051cd4) == PHOTO_SDR_WORD_CTX_COPY_LOAD &&
        PHOTO_SDR_READ_WORD(0x41051cd8) == PHOTO_SDR_WORD_CTX_COPY_STORE &&
        PHOTO_SDR_READ_WORD(0x40e818f8) == PHOTO_SDR_WORD_PLAN_MODE &&
        PHOTO_SDR_READ_WORD(0x40e818fc) == PHOTO_SDR_WORD_PLAN_CMP &&
        PHOTO_SDR_READ_WORD(0x40e81900) == PHOTO_SDR_WORD_PLAN_CSET &&
        PHOTO_SDR_READ_WORD(0x408bc518) == PHOTO_SDR_WORD_NAMING_RANGE &&
        PHOTO_SDR_READ_WORD(0x408bc558) == PHOTO_SDR_WORD_NAMING_HIF &&
        PHOTO_SDR_READ_WORD(0x40e91e44) == PHOTO_SDR_WORD_CONTAINER_DISPATCH &&
        PHOTO_SDR_READ_WORD(0x442763d0) == PHOTO_SDR_WORD_HIF_SUFFIX &&
        PHOTO_SDR_READ_WORD(0x40e94108) == PHOTO_SDR_WORD_JOB_MODE_READ &&
        PHOTO_SDR_READ_WORD(0x40e9410c) == PHOTO_SDR_WORD_JOB_MODE_CMP &&
        PHOTO_SDR_READ_WORD(0x40e94110) == PHOTO_SDR_WORD_JOB_MODE_BRANCH &&
        PHOTO_SDR_READ_WORD(0x40e941dc) == PHOTO_SDR_WORD_JOB_CALL_DISPATCH &&
        PHOTO_SDR_READ_WORD(0x40e941e8) == PHOTO_SDR_WORD_JOB_STATUS_LOAD &&
        PHOTO_SDR_READ_WORD(0x40e941ec) == PHOTO_SDR_WORD_JOB_STATUS_CMP &&
        PHOTO_SDR_READ_WORD(0x40e941f0) == PHOTO_SDR_WORD_JOB_STATUS_BRANCH &&
        PHOTO_SDR_READ_WORD(0x40e9421c) == PHOTO_SDR_WORD_JOB_CALL_COPY &&
        PHOTO_SDR_READ_WORD(0x40e5fb20) == PHOTO_SDR_WORD_WORKER_CALL_LOOP &&
        PHOTO_SDR_READ_WORD(0x40c96764) == PHOTO_SDR_WORD_WORKER_CALL_A &&
        PHOTO_SDR_READ_WORD(0x40c96868) == PHOTO_SDR_WORD_WORKER_CALL_B &&
        PHOTO_SDR_READ_WORD(0x40c96df8) == PHOTO_SDR_WORD_ENCODER_PREP &&
        PHOTO_SDR_READ_WORD(0x40c96e04) == PHOTO_SDR_WORD_ENCODER_DESC &&
        PHOTO_SDR_READ_WORD(0x40c96e44) == PHOTO_SDR_WORD_ENCODER_MODE_CMP &&
        PHOTO_SDR_READ_WORD(0x40c96e4c) == PHOTO_SDR_WORD_ENCODER_MODE_CSET &&
        PHOTO_SDR_READ_WORD(0x40c96e5c) == PHOTO_SDR_WORD_ENCODER_MODE_STORE &&
        PHOTO_SDR_READ_WORD(0x40c96e64) == PHOTO_SDR_WORD_ENCODER_CONFIG &&
        PHOTO_SDR_READ_WORD(0x40c96eb4) == PHOTO_SDR_WORD_ENCODER_SUBMIT &&
        PHOTO_SDR_READ_WORD(0x40c96f58) == PHOTO_SDR_WORD_ENCODER_TAIL &&
        PHOTO_SDR_READ_WORD(0x40c41c58) == PHOTO_SDR_WORD_SUBMIT_TYPE_LOAD &&
        PHOTO_SDR_READ_WORD(0x40c41c5c) == PHOTO_SDR_WORD_SUBMIT_TYPE_CMP &&
        PHOTO_SDR_READ_WORD(0x40c41c60) == PHOTO_SDR_WORD_SUBMIT_TYPE_BRANCH &&
        PHOTO_SDR_READ_WORD(0x40c41c78) == PHOTO_SDR_WORD_SUBMIT_TAIL &&
        PHOTO_SDR_READ_WORD(0x40c53848) == PHOTO_SDR_WORD_SUBMIT_REG_A &&
        PHOTO_SDR_READ_WORD(0x40c5385c) == PHOTO_SDR_WORD_SUBMIT_REG_B &&
        PHOTO_SDR_READ_WORD(0x40c538cc) == PHOTO_SDR_WORD_SUBMIT_REG_C &&
        PHOTO_SDR_READ_WORD(0x40c5391c) == PHOTO_SDR_WORD_SUBMIT_WAIT &&
        PHOTO_SDR_READ_WORD(0x40c539b0) == PHOTO_SDR_WORD_SUBMIT_LEN_STORE &&
        PHOTO_SDR_READ_WORD(0x40e5ff04) == PHOTO_SDR_WORD_STREAM_COPY_CALL &&
        PHOTO_SDR_READ_WORD(0x406f77e0) == PHOTO_SDR_WORD_BMFF_INIT_CALL &&
        PHOTO_SDR_READ_WORD(0x406f7804) == PHOTO_SDR_WORD_BMFF_ADD_CALL &&
        PHOTO_SDR_READ_WORD(0x40ccf5c4) == PHOTO_SDR_WORD_BMFF_INIT_TAIL;
}
#elif defined(FENESTRA_PHOTO_TOOLS_TEST)
extern int fx_test_z63_photo_tools_sdr_preimage_ok;
#define photo_sdr_preimage_ok() (fx_test_z63_photo_tools_sdr_preimage_ok != 0)
#else
#define photo_sdr_preimage_ok() 0
#endif

int fx_z63_photo_tools_sdr_preimage_ok(void) {
    return photo_sdr_preimage_ok() != 0;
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
}

static int photo_admitted(const FxZ63PortState *port) {
    return port && fx_z63_item51_master(&port->item51) &&
        fx_z63_fenestra_feature_allowed(port, FX_Z63_PHOTO_TOOLS_FEATURE);
}

int fx_z63_photo_tools_menu_allowed(const FxZ63PortState *port) {
    return photo_admitted(port);
}

int fx_z63_photo_tools_sdr_heif_wired(void) {
#if defined(__aarch64__)
    return 1;
#elif defined(FENESTRA_PHOTO_TOOLS_TEST)
    extern int fx_test_z63_photo_tools_sdr_wired;
    return fx_test_z63_photo_tools_sdr_wired != 0;
#else
    return 0;
#endif
}

int fx_z63_photo_tools_sdr_menu_allowed(const FxZ63PortState *port) {
    return fx_z63_photo_tools_menu_allowed(port) &&
        fx_z63_photo_tools_sdr_heif_wired() &&
        fx_z63_photo_tools_sdr_preimage_ok();
}

int fx_z63_photo_tools_sdr_heif(const FxZ63PortState *port) {
    return port && fx_z63_photo_tools_sdr_menu_allowed(port) &&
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

int fx_z63_photo_tools_ordinary_mode(const FxZ63PortState *port) {
    return photo_admitted(port) && ordinary_photo_mode();
}

int fx_z63_photo_tools_sdr_route_ready(const FxZ63PortState *port) {
    if (!port || !fx_z63_photo_tools_sdr_menu_allowed(port) ||
        !fx_z63_photo_tools_sdr_heif(port) ||
        !photo_admitted(port) || !ordinary_photo_mode() ||
        fx_z63_item51_record_busy() || !photo_preimage_ok())
        return 0;
    if (fx_z63_photo_setting_get(FX_Z63_PHOTO_KEY_TONE_MODE) != 0u)
        return 0;
    uint32_t area = atomic_load_explicit(&port->photo.image_area,
                                         memory_order_acquire);
    if (!stock_area(area))
        return 0;
    if (atomic_load_explicit(&port->photo.raw_uncropped, memory_order_acquire) != 0u)
        return 0;
    return 1;
}

uint32_t fx_z63_photo_tools_sdr_effective_mode(const FxZ63PortState *port,
                                               uint32_t stock_mode, uint32_t combo) {
    if (!fx_z63_photo_tools_sdr_route_ready(port))
        return stock_mode;
    if (combo != UINT32_C(0) && combo != UINT32_C(3))
        return stock_mode;
    if (stock_mode == FX_Z63_PHOTO_SDR_MODE_HEIF)
        return FX_Z63_PHOTO_SDR_MODE_HEIF;
    if (stock_mode != FX_Z63_PHOTO_SDR_MODE_JPEG)
        return stock_mode;
    return FX_Z63_PHOTO_SDR_MODE_HEIF;
}

uint32_t fx_z63_photo_tools_sdr_chain_mode(const FxZ63PortState *port,
                                           uint32_t stock_mode, uint32_t combo,
                                           uint32_t dcf_type,
                                           uint32_t container_job) {
    uint32_t mode = fx_z63_photo_tools_sdr_effective_mode(port, stock_mode, combo);
    if (mode == stock_mode)
        return stock_mode;
    if (dcf_type != FX_Z63_PHOTO_DCF_TYPE_HEIF ||
        container_job != FX_Z63_PHOTO_CONTAINER_HEIF)
        return stock_mode;
    return FX_Z63_PHOTO_SDR_MODE_HEIF;
}

uint32_t fx_z63_photo_tools_sdr_apply_ctx(void *ctx) {
    if (!ctx) return FX_Z63_PHOTO_SDR_MODE_JPEG;
    uint8_t *base = (uint8_t *)ctx;
    volatile uint32_t *combo = (volatile uint32_t *)(void *)(
        base + FX_Z63_PHOTO_CTX_COMBO_OFFSET);
    volatile uint32_t *mode = (volatile uint32_t *)(void *)(
        base + FX_Z63_PHOTO_CTX_MODE_OFFSET);
    uint32_t stock = *mode;
    uint32_t effective = fx_z63_photo_tools_sdr_effective_mode(
        fx_z63_port_state(), stock, *combo);
    if (effective != stock) *mode = effective;
    return effective;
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
    photo_give(photo);
    return result;
}

FxResult fx_z63_photo_tools_select_sdr(FxZ63PortState *port, int heif) {
    if (!port) return FX_ARGUMENT;
    if (!fx_z63_photo_tools_sdr_menu_allowed(port) ||
        !photo_common_selectable(port) || (heif && !ordinary_photo_mode()))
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
