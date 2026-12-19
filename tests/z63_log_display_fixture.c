#include <assert.h>
#include <string.h>
#include "log_display.c"
static FxZ63PortState port;
static uint32_t file = 3, fallback;
static const char *label;
uint32_t fx_test_z63_movie_state;
_Atomic uint32_t fx_card_port_phase = 1;
FxZ63RecordSession *fx_z63_record_session_state(void) { return 0; }
FxZ63PortState *fx_z63_port_state(void) { return &port; }
uint32_t fx_z63_menu_file_type(void) { return file; }
uint64_t fx_log_stock_label(const char *s, uint32_t slot, uint32_t group) {
    assert(group == 70 && slot == file - 1);
    label = s;
    return 42;
}
void fx_log_stock_index(const uint32_t *id, void *out) { (void)out; fallback = *id; }
static void check(const char *input, const char *expect, uint32_t fill) {
    assert(fx_log_label(input, file - 1, 70) == 42);
    assert(!strcmp(label, expect) && fx_log_fill() == fill);
}
int main(void) {
    fx_z63_item51_init(&port.item51);
    port.item51.allowed = FX_Z63_ITEM51_ALLOW_LOG_TYPE;
    port.item51.master = 1;
    check("N-Log", "N-Log", 0);
    for (file = 3; file <= 4; file++) {
        assert(fx_z63_item51_select_log_type(&port, 1));
        check("N-Log", "S-Log3", 0x7015);
        assert(fx_z63_item51_select_log_type(&port, 2));
        check("N-Log", "Log3G10", 0x7017);
        check("SDR", "SDR", 0x7017);
        check("HLG*", "HLG*", 0x7017);
        port.item51.master = 0;
        check("N-Log", "N-Log", 0);
        port.item51.master = 1;
        assert(fx_z63_item51_select_log_type(&port, 0));
        check("N-Log", "N-Log", 0);
    }
    assert(fx_z63_item51_select_log_type(&port, 1) && !fx_log_fill());
    for (uint32_t id = 0x7014; id <= 0x7019; id++) {
        Index idx = {0};
        fx_log_index(&id, &idx);
        if (id == 0x7014 || id == 0x7019) assert(fallback == id && !idx.data);
        else assert(idx.flags == 256 && idx.bytes > 400 && idx.data[19] == (id & 1 ? 64 : 68));
    }
}
