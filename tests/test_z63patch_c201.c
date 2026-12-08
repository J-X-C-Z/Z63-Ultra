#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../core/z63patch_c201/z63patch_c201.h"

#define W2_CAVE_SIZE  (Z63P_CAVE_HI - Z63P_CAVE_LO)
#define PAGE_ADDR     0x0A10000000ULL

typedef struct mock_mem {
    uint8_t  w2_cave[W2_CAVE_SIZE];
    uint8_t  nloader_nor[0x26000]; /* 0x401A0000..0x401C6000 */
    uint8_t  state_page[4096];
    uint32_t hook_word;
    uint64_t video_menu_rows_ptr;
    uint32_t patch_calls;
    uint32_t settings_word;
    uint8_t  save_skip;
    uint8_t  save_busy;
    uint32_t img_qual;
    uint32_t rel_mode;
} mock_mem_t;

static void write_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void write_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void write_le64(uint8_t *p, uint64_t v)
{
    write_le32(p, (uint32_t)(v & 0xFFFFFFFFULL));
    write_le32(p + 4, (uint32_t)((v >> 32) & 0xFFFFFFFFULL));
}

static uint16_t read_le16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t read_le64(const uint8_t *p)
{
    return (uint64_t)read_le32(p) | ((uint64_t)read_le32(p + 4) << 32);
}

static uint8_t *map_ptr(mock_mem_t *m, uint64_t addr, uint32_t size)
{
    if (addr >= Z63P_CAVE_LO && addr + size <= Z63P_CAVE_HI)
        return m->w2_cave + (addr - Z63P_CAVE_LO);
    if (addr >= 0x401A0000ULL && addr + size <= 0x401C6000ULL)
        return m->nloader_nor + (addr - 0x401A0000ULL);
    if (addr >= PAGE_ADDR && addr + size <= PAGE_ADDR + sizeof(m->state_page))
        return m->state_page + (addr - PAGE_ADDR);
    return NULL;
}

static uint16_t mock_read16(void *ctx, uint64_t addr)
{
    mock_mem_t *m = (mock_mem_t *)ctx;
    uint8_t *p;
    if (addr == Z63P_SAVE_SKIP_VA)
        return (uint16_t)m->save_skip;
    if (addr == Z63P_SAVE_BUSY_VA)
        return (uint16_t)m->save_busy;
    p = map_ptr(m, addr, 2u);
    if (p) return read_le16(p);
    return 0u;
}

static void mock_write16(void *ctx, uint64_t addr, uint16_t val)
{
    mock_mem_t *m = (mock_mem_t *)ctx;
    uint8_t *p = map_ptr(m, addr, 2u);
    if (p) write_le16(p, val);
}

static uint32_t mock_read32(void *ctx, uint64_t addr)
{
    mock_mem_t *m = (mock_mem_t *)ctx;
    uint8_t *p;
    if (addr == Z63P_HOOK_VA)
        return m->hook_word;
    if (addr == Z63P_VIDEO_MENU_ROWS_PTR)
        return (uint32_t)(m->video_menu_rows_ptr & 0xFFFFFFFFULL);
    if (addr == Z63P_SETTINGS_WORD_VA)
        return m->settings_word;
    if (addr == Z63P_IMG_QUAL_VA)
        return m->img_qual;
    if (addr == Z63P_REL_MODE_VA)
        return m->rel_mode;
    p = map_ptr(m, addr, 4u);
    if (p) return read_le32(p);
    return 0u;
}

static void mock_write32(void *ctx, uint64_t addr, uint32_t val)
{
    mock_mem_t *m = (mock_mem_t *)ctx;
    uint8_t *p;
    if (addr == Z63P_SETTINGS_WORD_VA) {
        m->settings_word = val;
        return;
    }
    if (addr == Z63P_IMG_QUAL_VA) {
        m->img_qual = val;
        return;
    }
    if (addr == Z63P_REL_MODE_VA) {
        m->rel_mode = val;
        return;
    }
    p = map_ptr(m, addr, 4u);
    if (p) write_le32(p, val);
}

static int32_t mock_patch32(void *ctx, uint64_t addr, uint32_t val)
{
    mock_mem_t *m = (mock_mem_t *)ctx;
    uint8_t *p;
    if (addr == Z63P_HOOK_VA) {
        m->hook_word = val;
        m->patch_calls++;
        return 0;
    }
    p = map_ptr(m, addr, 4u);
    assert(p != NULL);
    write_le32(p, val);
    m->patch_calls++;
    return 0;
}

static int32_t mock_patch_block(void *ctx, uint64_t addr, const void *bytes, uint32_t len)
{
    mock_mem_t *m = (mock_mem_t *)ctx;
    uint8_t *p;
    assert(len >= 4u && len <= 64u && (len & 3u) == 0u && (addr & 3u) == 0u);
    assert(((addr & 63u) + len) <= 64u);
    if (addr == Z63P_HOOK_VA && len == 4u) {
        m->hook_word = read_le32((const uint8_t *)bytes);
        m->patch_calls++;
        return 0;
    }
    p = map_ptr(m, addr, len);
    assert(p != NULL);
    memcpy(p, bytes, len);
    m->patch_calls++;
    return 0;
}

static uint64_t mock_read64(void *ctx, uint64_t addr)
{
    mock_mem_t *m = (mock_mem_t *)ctx;
    uint8_t *p;
    if (addr == Z63P_VIDEO_MENU_ROWS_PTR)
        return m->video_menu_rows_ptr;
    p = map_ptr(m, addr, 8u);
    if (p) return read_le64(p);
    return 0ULL;
}

static void mock_write64(void *ctx, uint64_t addr, uint64_t val)
{
    mock_mem_t *m = (mock_mem_t *)ctx;
    uint8_t *p;
    if (addr == Z63P_VIDEO_MENU_ROWS_PTR) {
        m->video_menu_rows_ptr = val;
        return;
    }
    p = map_ptr(m, addr, 8u);
    if (p) write_le64(p, val);
}

typedef struct mem_stream {
    const uint8_t *data;
    size_t         size;
    size_t         pos;
    uint32_t       max_step;
} mem_stream_t;

static int32_t mem_stream_read(void *ctx, void *buf, uint32_t len)
{
    mem_stream_t *s = (mem_stream_t *)ctx;
    size_t rem, take;
    if (s->pos >= s->size)
        return 0;
    rem = s->size - s->pos;
    take = len;
    if (s->max_step > 0u && take > s->max_step)
        take = s->max_step;
    if (take > rem)
        take = rem;
    memcpy(buf, s->data + s->pos, take);
    s->pos += take;
    return (int32_t)take;
}

static void init_mock(mock_mem_t *m, z63p_io_t *io)
{
    memset(m, 0, sizeof(*m));
    m->hook_word = Z63P_HOOK_INSN_STOCK;
    m->video_menu_rows_ptr = Z63P_VIDEO_MENU_ROWS_STOCK;
    /* Populate NLoader machine code at 0x401A0000..0x401C5000 (regression guard) */
    memset(m->nloader_nor, 0xAA, 0x25000);

    io->read16      = mock_read16;
    io->write16     = mock_write16;
    io->read32      = mock_read32;
    io->write32     = mock_write32;
    io->patch32     = mock_patch32;
    io->patch_block = mock_patch_block;
    io->read64      = mock_read64;
    io->write64     = mock_write64;
    io->ctx         = m;
}

static uint8_t *load_file(const char *path, size_t *out_sz)
{
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *buf;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    assert(sz > 64);
    buf = (uint8_t *)malloc((size_t)sz);
    assert(buf != NULL);
    assert(fread(buf, 1u, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    *out_sz = (size_t)sz;
    return buf;
}

static void setup_live_page(mock_mem_t *m, uint32_t active_mask, uint8_t phase, uint32_t polls)
{
    memset(m->state_page, 0, sizeof(m->state_page));
    write_le32(m->state_page + 0x9B0u, 0x3650365AU); /* Z6P6 */
    write_le32(m->state_page + 0x9B4u, 7u);
    write_le64(m->state_page + 0x9B8u, PAGE_ADDR);
    write_le64(m->state_page + 0x9C0u, Z63P_EXPECTED_BUILD_ID);
    write_le32(m->state_page + 0x9C4u, polls);
    write_le32(m->state_page + 0x9CCu, active_mask);

    write_le32(m->state_page + 0xF80u, Z63P_PAGE_MAGIC);
    write_le32(m->state_page + 0xF84u, (uint32_t)phase);
    write_le64(m->state_page + 0xF88u, PAGE_ADDR);
    write_le64(m->state_page + 0xF90u, Z63P_EXPECTED_BUILD_ID);
    write_le64(m->state_page + 0xFF8u, Z63P_CTRL_FLAG_NO_CFX_OUT);

    write_le64(map_ptr(m, Z63P_CTRL_VA + 0x28u, 8u), PAGE_ADDR);
    m->video_menu_rows_ptr = PAGE_ADDR;
}

int main(int argc, char **argv)
{
    const char *bin_path = (argc >= 2) ? argv[1] : "out/nloader_c201/Z63P201.BIN";
    mock_mem_t *m = (mock_mem_t *)malloc(sizeof(mock_mem_t));
    z63p_io_t io;
    z63p_status_t st;
    uint8_t *bin_buf;
    size_t bin_sz = 0u;
    uint64_t bid = 0ULL;
    uint8_t *corrupt_buf;

    assert(m != NULL);
    init_mock(m, &io);

    /* 1. Dependency table checks */
    assert(z63p_deps_for(Z63P_GRP_PRORES) == Z63P_GRP_MENU);
    assert(z63p_deps_for(Z63P_GRP_H265) == Z63P_GRP_MENU);
    assert(z63p_deps_for(Z63P_GRP_NRAW) == Z63P_GRP_MENU);
    assert(z63p_deps_for(Z63P_GRP_DESQUEEZE) == Z63P_GRP_MENU);
    assert(z63p_deps_for(Z63P_GRP_OPENGATE) == Z63P_GRP_MENU);
    assert(z63p_deps_for(Z63P_GRP_BLACKLEVEL) == Z63P_GRP_MENU);
    assert(z63p_deps_for(Z63P_GRP_LOG) == (Z63P_GRP_MENU | Z63P_GRP_INDICATORS));
    assert(z63p_deps_for(Z63P_GRP_VIEWASSIST) == (Z63P_GRP_LOG | Z63P_GRP_MENU | Z63P_GRP_INDICATORS));
    assert(z63p_deps_for(Z63P_GRP_PRECAPTURE) == 0u);

    /* 2. Config encode / decode / CRC checks */
    {
        z63p_cfg_t c1 = { .feature_mask = Z63P_GRP_PRECAPTURE | Z63P_GRP_PRORES, .autoload = 1u, .flags = 1u };
        z63p_cfg_t c2;
        uint8_t raw[Z63P_CFG_BYTES];
        z63p_cfg_encode(&c1, raw);
        assert(z63p_cfg_decode(raw, &c2) == 0);
        assert(c2.feature_mask == c1.feature_mask && c2.autoload == 1u && c2.flags == 1u);
        raw[9] ^= 0x01u;
        assert(z63p_cfg_decode(raw, &c2) == -1);
    }

    /* 3. NLoader NOR at 0x401A0000 present + zero W2 cave -> MUST report UNLOADED, NEVER false-positive */
    assert(z63p_query_status_ex(&io, 1, &st) == 0);
    assert(st.payload_loaded == 0u);
    assert(st.runtime_state == Z63P_RT_UNLOADED);
    assert(st.hook_state == Z63P_HOOK_STOCK);
    assert(z63p_request_arm(Z63P_GRP_PRECAPTURE, 1000ULL, 1u, &io) == Z63P_ERR_NO_PAYLOAD);

    /* Load real generated Z63P201.BIN */
    bin_buf = load_file(bin_path, &bin_sz);
    assert(bin_buf != NULL);

    /* 4a. Foreign z63patch payload headers -> MUST return Z63P_ERR_CAVE_IN_USE without mutating anything */
    write_le64(map_ptr(m, Z63P_HEADER_VA, 8u), Z63P_GATE_MAGIC);
    write_le64(map_ptr(m, Z63P_HEADER_VA + 8u, 8u), 0x1122334455667788ULL);
    {
        mem_stream_t ms = { .data = bin_buf, .size = bin_sz, .pos = 0u, .max_step = 13u };
        z63p_stream_t s = { .read = mem_stream_read, .ctx = &ms };
        m->patch_calls = 0u;
        assert(z63p_load_payload(&io, &s, &bid) == Z63P_ERR_CAVE_IN_USE);
        assert(m->patch_calls == 0u);
    }
    write_le64(map_ptr(m, Z63P_HEADER_VA, 8u), 0ULL);
    write_le64(map_ptr(m, Z63P_HEADER_VA + 8u, 8u), 0ULL);

    write_le64(map_ptr(m, Z63P_CTRL_VA, 8u), Z63P_CTRL_MAGIC);
    {
        mem_stream_t ms = { .data = bin_buf, .size = bin_sz, .pos = 0u, .max_step = 13u };
        z63p_stream_t s = { .read = mem_stream_read, .ctx = &ms };
        m->patch_calls = 0u;
        assert(z63p_load_payload(&io, &s, &bid) == Z63P_ERR_CAVE_IN_USE);
        assert(m->patch_calls == 0u);
    }
    write_le64(map_ptr(m, Z63P_CTRL_VA, 8u), 0ULL);

    /* 4b. Uninitialized LPDDR W2 cave (0xFFEFFFF7 noise) -> scrub cleanly and load */
    for (uint64_t off = 0u; off < W2_CAVE_SIZE; off += 4u)
        write_le32(m->w2_cave + off, 0xFFEFFFF7U);
    assert(z63p_query_status_ex(&io, 1, &st) == 0);
    assert(st.payload_loaded == 0u && st.runtime_state == Z63P_RT_UNLOADED);
    {
        mem_stream_t ms = { .data = bin_buf, .size = bin_sz, .pos = 0u, .max_step = 64u };
        z63p_stream_t s = { .read = mem_stream_read, .ctx = &ms };
        assert(z63p_load_payload(&io, &s, &bid) == 0);
        assert(bid == Z63P_EXPECTED_BUILD_ID);
        assert(z63p_query_status_ex(&io, 1, &st) == 0);
        assert(st.payload_loaded == 1u && st.crc_checked == 1u && st.crc_ok == 1u);
        assert(st.runtime_state == Z63P_RT_READY);
        assert(read_le64(map_ptr(m, Z63P_ANCHOR_VA, 8u)) == 0ULL);
        assert(read_le64(map_ptr(m, Z63P_CTRL_VA, 8u)) == 0ULL);
    }
    init_mock(m, &io);

    /* 5. Corrupt chunk CRC -> MUST reject with Z63P_ERR_BAD_BIN */
    corrupt_buf = (uint8_t *)malloc(bin_sz);
    assert(corrupt_buf != NULL);
    memcpy(corrupt_buf, bin_buf, bin_sz);
    corrupt_buf[64u + 16u + 12u] ^= 0x80u; /* flip 1 bit inside chunk[0] data */
    {
        mem_stream_t ms = { .data = corrupt_buf, .size = bin_sz, .pos = 0u, .max_step = 32u };
        z63p_stream_t s = { .read = mem_stream_read, .ctx = &ms };
        assert(z63p_load_payload(&io, &s, &bid) == Z63P_ERR_BAD_BIN);
    }
    free(corrupt_buf);

    /* 6. Clean load with fragmented reads (7 bytes per read) + idempotency */
    init_mock(m, &io);
    {
        mem_stream_t ms = { .data = bin_buf, .size = bin_sz, .pos = 0u, .max_step = 7u };
        z63p_stream_t s = { .read = mem_stream_read, .ctx = &ms };
        uint32_t calls_after_load;
        assert(z63p_load_payload(&io, &s, &bid) == 0);
        assert(bid == Z63P_EXPECTED_BUILD_ID);
        assert(m->patch_calls > 100u);
        calls_after_load = m->patch_calls;

        assert(z63p_query_status_ex(&io, 1, &st) == 0);
        assert(st.payload_loaded == 1u && st.crc_checked == 1u && st.crc_ok == 1u);
        assert(st.runtime_state == Z63P_RT_READY);
        assert(read_le64(map_ptr(m, Z63P_ANCHOR_VA, 8u)) == 0ULL);
        assert(read_le64(map_ptr(m, Z63P_CTRL_VA, 8u)) == 0ULL);

        /* Second call is strictly idempotent (zero patches) */
        ms.pos = 0u;
        assert(z63p_load_payload(&io, &s, &bid) == 0);
        assert(m->patch_calls == calls_after_load);
    }

    /* 7. Full lifecycle: ARM -> early DISARM -> re-ARM -> LIVE -> DISARM -> STOCK -> re-ARM */
    assert(z63p_request_arm(Z63P_GRP_PRECAPTURE | Z63P_GRP_PRORES, 123456ULL, Z63P_CTRL_FLAG_NO_CFX_OUT, &io) == 0);
    assert(z63p_query_status(&io, &st) == 0);
    assert(st.hook_state == Z63P_HOOK_GUARD);
    assert(st.runtime_state == Z63P_RT_ARM_PENDING);
    assert(st.ctrl_cmd == Z63P_CTRL_CMD_ARM);
    assert(st.ctrl_seq == 1u);
    assert(st.requested_mask == (Z63P_GRP_INFRA | Z63P_GRP_MARKER | Z63P_GRP_MENU | Z63P_GRP_PRORES | Z63P_GRP_PRECAPTURE));

    /* Early disarm while still GUARD (before LIVE) restores hook immediately */
    assert(z63p_request_disarm(&io) == 0);
    assert(z63p_query_status(&io, &st) == 0);
    assert(st.hook_state == Z63P_HOOK_STOCK);
    assert(st.ctrl_cmd == Z63P_CTRL_CMD_IDLE);
    assert(st.ctrl_seq == 2u);

    /* Re-arm and transition to LIVE (simulating gate.c) */
    assert(z63p_request_arm(Z63P_GRP_NLOGNR, 200000ULL, Z63P_CTRL_FLAG_NO_CFX_OUT, &io) == 0);
    m->hook_word = Z63P_HOOK_INSN_ARMED;
    write_le64(map_ptr(m, Z63P_ANCHOR_VA, 8u), (uint64_t)Z63P_ANCHOR_MAGIC | ((uint64_t)Z63P_ANCHOR_ARMED << 16));
    write_le64(map_ptr(m, Z63P_ANCHOR_VA + 8u, 8u), PAGE_ADDR);
    setup_live_page(m, Z63P_GRP_INFRA | Z63P_GRP_MARKER | Z63P_GRP_NLOGNR, Z63P_PHASE_LIVE, 42u);

    assert(z63p_query_status(&io, &st) == 0);
    assert(st.runtime_state == Z63P_RT_LIVE);
    assert(st.active_mask == (Z63P_GRP_INFRA | Z63P_GRP_MARKER | Z63P_GRP_NLOGNR));
    assert(st.polls == 42u);
    assert(st.reusable_page == PAGE_ADDR);
    assert(z63p_request_arm(Z63P_GRP_H265, 250000ULL, 1u, &io) == Z63P_ERR_BUSY_LIVE);

    /* Request graceful disarm during LIVE */
    assert(z63p_request_disarm(&io) == 1);
    assert(read_le32(map_ptr(m, Z63P_CTRL_VA + 0x10u, 4u)) == Z63P_CTRL_CMD_DISARM);
    assert(read_le64(map_ptr(m, Z63P_CTRL_VA + 0x28u, 8u)) == PAGE_ADDR);

    /* Simulate DRAINING phase */
    write_le32(m->state_page + 0xF84u, Z63P_PHASE_DRAINING);
    assert(z63p_query_status(&io, &st) == 0);
    assert(st.runtime_state == Z63P_RT_DISARMING);
    assert(z63p_request_arm(Z63P_GRP_H265, 260000ULL, 1u, &io) == Z63P_ERR_BUSY_DISARM);

    /* Simulate finished STOCK restoration */
    m->video_menu_rows_ptr = Z63P_VIDEO_MENU_ROWS_STOCK;
    m->hook_word = Z63P_HOOK_INSN_STOCK;
    write_le64(map_ptr(m, Z63P_ANCHOR_VA, 8u),
               (uint64_t)Z63P_ANCHOR_MAGIC | ((uint64_t)Z63P_ANCHOR_STOCK << 16) |
               ((uint64_t)Z63P_ANCHOR_FINISHED << 32));
    assert(z63p_query_status(&io, &st) == 0);
    assert(st.runtime_state == Z63P_RT_STOCK);

    /* Second-round re-arm in same boot clears anchor & preserves reusable_page */
    assert(z63p_request_arm(Z63P_GRP_OPENGATE, 300000ULL, Z63P_CTRL_FLAG_NO_CFX_OUT, &io) == 0);
    assert(read_le64(map_ptr(m, Z63P_ANCHOR_VA, 8u)) == 0ULL);
    assert(read_le64(map_ptr(m, Z63P_CTRL_VA + 0x28u, 8u)) == PAGE_ADDR);
    assert(m->hook_word == Z63P_HOOK_INSN_GUARD);
    assert(z63p_query_status(&io, &st) == 0);
    assert(st.runtime_state == Z63P_RT_ARM_PENDING);
    assert(st.requested_mask == (Z63P_GRP_INFRA | Z63P_GRP_MARKER | Z63P_GRP_MENU | Z63P_GRP_OPENGATE));

    /* 8. Settings word decode / sanitize & live diagnostic snapshot */
    {
        uint32_t before = 0u, after = 0u;
        z63p_diag_t diag;

        assert(z63p_decode_settings_word(0x00000000u) == Z63P_CFG_EMPTY);
        assert(z63p_decode_settings_word(0x00000001u) == Z63P_CFG_EMPTY);
        assert(z63p_decode_settings_word(0xCA006301u) == Z63P_CFG_LEGACY);
        assert(z63p_decode_settings_word(0xC4026301u) == Z63P_CFG_LEGACY);
        assert(z63p_decode_settings_word(0x7CA00101u) == Z63P_CFG_V2);
        assert(z63p_decode_settings_word(0x76C80001u) == Z63P_CFG_V3);
        assert(z63p_decode_settings_word(0x7C806001u) == Z63P_CFG_V2); /* BL_OPTIN 0x8000 */
        assert(z63p_decode_settings_word(0xB2E40001u) == Z63P_CFG_V3); /* BL_OPTIN 0xE000 */
        assert(z63p_decode_settings_word(0xC8A30801u) == Z63P_CFG_V2); /* PRRAW Normal */
        assert(z63p_decode_settings_word(0x6AA01401u) == Z63P_CFG_V2); /* PRRAW + Log */
        assert(z63p_decode_settings_word(0x16B00001u) == Z63P_CFG_V2); /* OG_BIND */
        assert(z63p_decode_settings_word(0xC3A00001u) == Z63P_CFG_V2); /* HEVC / HEVC10 */
        assert(z63p_decode_settings_word(0x5AA00001u) == Z63P_CFG_V2); /* HEVCL */

        assert(z63p_decode_settings_word(0xFFFFFF01u) == Z63P_CFG_FOREIGN);
        assert(z63p_decode_settings_word(0x00000101u) == Z63P_CFG_FOREIGN);
        assert(z63p_decode_settings_word(0xFFFFFFFFu) == Z63P_CFG_FOREIGN);
        assert(z63p_decode_settings_word(0x7DA00101u) == Z63P_CFG_FOREIGN); /* bad CRC */
        assert(z63p_decode_settings_word(0xCBA31C01u) == Z63P_CFG_FOREIGN); /* prraw h=7 l=3 */
        assert(z63p_decode_settings_word(0x3CA00001u) == Z63P_CFG_FOREIGN); /* d=0x55 bit20=0 */

        /* Foreign upper padding auto-cleaned while low byte preserved */
        m->settings_word = 0xFFFFFF01u;
        assert(z63p_sanitize_settings_word(&io, 0, &before, &after) == 1);
        assert(before == 0xFFFFFF01u && after == 0x00000001u && m->settings_word == 0x00000001u);

        /* Valid V2 untouched on non-force, cleared on force_reset=1 */
        m->settings_word = 0x7CA00101u;
        assert(z63p_sanitize_settings_word(&io, 0, &before, &after) == 0);
        assert(before == 0x7CA00101u && after == 0x7CA00101u);
        assert(z63p_sanitize_settings_word(&io, 1, &before, &after) == 1);
        assert(before == 0x7CA00101u && after == 0x00000001u && m->settings_word == 0x00000001u);

        /* Low byte > 1 must be refused without mutating memory */
        m->settings_word = 0xFFFFFF02u;
        assert(z63p_sanitize_settings_word(&io, 0, &before, &after) == Z63P_ERR_CFG_LOWBYTE);
        assert(before == 0xFFFFFF02u && after == 0xFFFFFF02u && m->settings_word == 0xFFFFFF02u);

        /* LIVE page Z63S_FATAL cleared even when word itself is valid */
        setup_live_page(m, Z63P_GRP_ALL_RUNTIME, Z63P_PHASE_LIVE, 9u);
        m->hook_word = Z63P_HOOK_INSN_ARMED;
        m->settings_word = 0x7CA00101u;
        write_le32(m->state_page + 0x870u, 2u);
        write_le32(m->state_page + 0x874u, 7u);
        write_le32(m->state_page + 0x878u, 1u);
        write_le32(m->state_page + 0x87Cu, 0u);
        write_le32(m->state_page + 0x880u, 1u); /* Z63S_FATAL */
        write_le32(m->state_page + 0x920u, 0x80000003u);
        write_le32(m->state_page + 0x924u, 4u);
        write_le32(m->state_page + 0x928u, 0x10u);
        write_le32(m->state_page + 0x92Cu, 5u);
        write_le32(m->state_page + 0x930u, 6u);
        write_le32(m->state_page + 0x934u, 7u);
        write_le32(m->state_page + 0x938u, 18u);
        m->save_skip = 1u;
        m->save_busy = 0u;
        m->img_qual  = 0u;
        m->rel_mode  = 3u;

        assert(z63p_sanitize_settings_word(&io, 0, &before, &after) == 1);
        assert(read_le32(m->state_page + 0x880u) == 0u);
        assert(m->settings_word == 0x7CA00101u);

        assert(z63p_read_diag(&io, &diag) == 0);
        assert(diag.page_ok == 1u);
        assert(diag.cfg_word == 0x7CA00101u && diag.cfg_kind == Z63P_CFG_V2 && diag.cfg_low_byte == 1u);
        assert(diag.save_skip == 1u && diag.save_busy == 0u);
        assert(diag.img_qual == 0u && diag.rel_mode == 3u);
        assert(diag.save_inflight == 2u && diag.save_seq == 7u && diag.save_res == 1u &&
               diag.save_err == 0u && diag.save_fatal == 0u);
        assert(diag.g11_latch == 0x80000003u && diag.g11_last == 4u && diag.g11_fault == 0x10u &&
               diag.g11_marks == 5u && diag.g11_fills == 6u && diag.g11_ends == 7u && diag.g11_pvs == 18u);
    }

    /* 7. Live-patch persistence (APPS/Z63LIVE.CFG) round-trip & bounds */
    {
        z63p_live_cfg_t lc, dec;
        uint8_t buf[Z63P_LIVE_CFG_BYTES];
        z63p_live_cfg_init(&lc);
        assert(z63p_live_cfg_has_any(&lc) == 0);
        z63p_live_cfg_encode(&lc, buf);
        assert(z63p_live_cfg_decode(buf, &dec) == 0);
        assert(z63p_live_cfg_has_any(&dec) == 0);

        lc.r3d_ne        = 1u;
        lc.log3g10       = 1u;
        lc.nraw_tier     = 2u;
        lc.nraw_crop     = 1u;
        lc.osd_frame     = 5u;
        lc.osd_fc        = 1u;
        lc.osd_crosshair = 1u;
        lc.peaking       = 1u;
        lc.quality       = 1u;
        lc.gyro_auto     = 1u;
        assert(z63p_live_cfg_has_any(&lc) == 1);
        z63p_live_cfg_encode(&lc, buf);
        assert(z63p_live_cfg_decode(buf, &dec) == 0);
        assert(dec.r3d_ne == 1u && dec.log3g10 == 1u && dec.nraw_tier == 2u &&
               dec.nraw_crop == 1u && dec.osd_frame == 5u && dec.osd_fc == 1u &&
               dec.osd_crosshair == 1u && dec.peaking == 1u && dec.quality == 1u &&
               dec.gyro_auto == 1u);

        buf[23] ^= 1u;
        assert(z63p_live_cfg_decode(buf, &dec) == -1);
    }

    free(bin_buf);
    free(m);
    printf("test_z63patch_c201 passed\n");
    return 0;
}
