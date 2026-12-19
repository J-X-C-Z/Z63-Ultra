#include "port.h"
#include "log_png.h"

extern uint32_t fx_z63_menu_file_type(void);
extern _Atomic uint32_t fx_card_port_phase;
extern uint64_t fx_log_stock_label(const char *, uint32_t, uint32_t);
extern void fx_log_stock_index(const uint32_t *, void *);

static uint32_t selected(void) {
    uint32_t type = 0;
    if (atomic_load_explicit(&fx_card_port_phase, memory_order_acquire))
        fx_z63_item51_log_type(fx_z63_port_state(), &type);
    return type;
}

uint64_t fx_log_label(const char *s, uint32_t slot, uint32_t group) {
    if (s[0]=='N' && s[1]=='-' && s[2]=='L' && s[3]=='o' && s[4]=='g' && !s[5]) {
        uint32_t type = selected();
        if (type == FX_Z63_LOG_SLOG3) s = "S-Log3";
        if (type == FX_Z63_LOG_LOG3G10) s = "Log3G10";
    }
    return fx_log_stock_label(s, slot, group);
}

uint32_t fx_log_fill(void) {
    uint32_t type = selected();
    if (!type) return 0;
    uint32_t file = fx_z63_menu_file_type();
    return file == 3 || file == 4 ? 0x7013 + 2 * type : 0;
}

/* Cached IDs can outlive the selection. Always resolve all four. */
static const unsigned char *png(uint32_t id, uint32_t *bytes) {
#define ICON(n, data) case n: *bytes = sizeof(data); return data
    switch (id) {
    ICON(0x7015, slog3_fill);
    ICON(0x7016, slog3_outline);
    ICON(0x7017, log3g10_fill);
    ICON(0x7018, log3g10_outline);
    default: return 0;
    }
#undef ICON
}

typedef struct { uint16_t flags, pad; uint32_t bytes; uint64_t reserved; const unsigned char *data; } Index;
typedef struct { const unsigned char *data; uint32_t bytes; } Value;

void fx_log_index(const uint32_t *id, Index *out) {
    const unsigned char *data = png(*id, &out->bytes);
    if (!data) return fx_log_stock_index(id, out);
    out->flags = 0x100;
    out->data = data;
}

void fx_log_value(const uint32_t *obj, uint32_t kind, Value *out) {
    if (kind - 0xe700u > 2u) return;
    const uint32_t *field = obj + 0x94/4 + 3 * (kind - 0xe700u);
    if (field[0] != 1 || field[1] - 0x7015u > 3u) return;
    if (*(volatile uintptr_t *)UINT64_C(0xa02fc0d78) != 0x40339b30) return;
    out->data = png(field[1], &out->bytes);
}
