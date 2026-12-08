#include "peaking_unlock.h"
#include "z63_fw_addrs.h"
#include "z63_a64_emit.h"

#define PEAKING_SLOT_COUNT 2u

static void fill_peaking_slots(z63_a64_word_slot_t s[PEAKING_SLOT_COUNT])
{
    /* C2.01 0x405168BC / 0x405168C8: stock mov w1, wzr (0x2A1F03E1) -> mov w1, #1 (0x52800021) */
    s[0] = (z63_a64_word_slot_t){
        Z63_VA_PEAKING_SHOW_W1,
        0x2A1F03E1U,
        a64_movz(1u, 1u, 0u, 0u)
    };
    s[1] = (z63_a64_word_slot_t){
        Z63_VA_PEAKING_EN_W1,
        0x2A1F03E1U,
        a64_movz(1u, 1u, 0u, 0u)
    };
}

int z63_peaking_unlock_detect_io(const z63_mem_io_t *io)
{
    z63_a64_word_slot_t slots[PEAKING_SLOT_COUNT];
    int state;

    if (!io || !io->read32)
        return -1;
    fill_peaking_slots(slots);
    state = z63_a64_inspect_slots(io, slots, PEAKING_SLOT_COUNT);
    if (state == 0 || state == 1)
        return state;
    return -1;
}

int z63_peaking_unlock_apply_io(const z63_mem_io_t *io, int enable)
{
    z63_a64_word_slot_t slots[PEAKING_SLOT_COUNT];
    int state;

    if (!io || !io->read32 || !io->patch32)
        return -1;
    fill_peaking_slots(slots);
    state = z63_a64_inspect_slots(io, slots, PEAKING_SLOT_COUNT);
    if (state < 0)
        return -1;
    return z63_a64_write_slots(io, slots, PEAKING_SLOT_COUNT, enable ? 1 : 0);
}
