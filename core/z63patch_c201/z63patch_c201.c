#include "z63patch_c201.h"

_Static_assert(sizeof(z63p_ctrl_t) == 64u, "z63p_ctrl_t must be exactly 64 bytes");

#define Z63P_BIN_MAGIC      0x314E49425033365AULL /* "Z63PBIN1" */
#define Z63P_CFG_MAGIC      0x5033365Au           /* "Z63P" */
#define Z63P_BIN_MAX_CHUNKS 256u
#define Z63P_RAM_LO         0x0A00000000ULL
#define Z63P_PAGE_HI        0x0A3FFFF000ULL

static void zero_bytes(void *dst, uint32_t n)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t i;
    for (i = 0u; i < n; i++)
        p[i] = 0u;
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t rd64(const uint8_t *p)
{
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void wr64(uint8_t *p, uint64_t v)
{
    wr32(p, (uint32_t)(v & 0xFFFFFFFFULL));
    wr32(p + 4, (uint32_t)((v >> 32) & 0xFFFFFFFFULL));
}

uint32_t z63p_crc32_update(uint32_t seed_crc, const void *buf, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    uint32_t c = ~seed_crc;
    uint32_t i, k;
    for (i = 0u; i < len; i++) {
        c ^= p[i];
        for (k = 0u; k < 8u; k++)
            c = (c >> 1) ^ (0xEDB88320U & (0u - (c & 1u)));
    }
    return ~c;
}

uint32_t z63p_crc32(const void *buf, uint32_t len)
{
    return z63p_crc32_update(0u, buf, len);
}

uint32_t z63p_deps_for(uint32_t group_mask)
{
    uint32_t deps = 0u;
    if (group_mask & (Z63P_GRP_PRORES | Z63P_GRP_H265 | Z63P_GRP_NRAW |
                      Z63P_GRP_DESQUEEZE | Z63P_GRP_OPENGATE | Z63P_GRP_BLACKLEVEL))
        deps |= Z63P_GRP_MENU;
    if (group_mask & Z63P_GRP_LOG)
        deps |= Z63P_GRP_MENU | Z63P_GRP_INDICATORS;
    if (group_mask & Z63P_GRP_VIEWASSIST)
        deps |= Z63P_GRP_LOG | Z63P_GRP_MENU | Z63P_GRP_INDICATORS;
    return deps;
}

static int io_can_read(const z63p_io_t *io)
{
    return io && io->read16 && io->read32 && io->read64;
}

static int io_can_patch(const z63p_io_t *io)
{
    return io_can_read(io) && io->patch_block;
}

static uint32_t compute_span_crc_io(const z63p_io_t *io)
{
    uint64_t va;
    uint32_t c = 0xFFFFFFFFU;
    for (va = Z63P_CAVE_LO; va < Z63P_HEADER_VA; va += 4u) {
        uint32_t w = io->read32(io->ctx, va);
        uint32_t b, k;
        for (b = 0u; b < 4u; b++) {
            c ^= (w >> (8u * b)) & 0xFFu;
            for (k = 0u; k < 8u; k++)
                c = (c >> 1) ^ (0xEDB88320U & (0u - (c & 1u)));
        }
    }
    return ~c;
}

static int page_valid(const z63p_io_t *io, uint64_t p, uint64_t expected_build_id)
{
    if (p < Z63P_RAM_LO || p >= Z63P_PAGE_HI || (p & 0xFFFULL) != 0ULL)
        return 0;
    if (io->read32(io->ctx, p + 0xF80u) != Z63P_PAGE_MAGIC)
        return 0;
    if (io->read64(io->ctx, p + 0xF88u) != p)
        return 0;
    if (expected_build_id && io->read64(io->ctx, p + 0xF90u) != expected_build_id)
        return 0;
    return 1;
}

static uint64_t sanitize_reusable_page(uint64_t p)
{
    if (p < Z63P_RAM_LO || p >= Z63P_PAGE_HI || (p & 0xFFFULL) != 0ULL)
        return 0ULL;
    return p;
}

static int exact_read(const z63p_stream_t *s, void *dst, uint32_t len)
{
    uint8_t *p = (uint8_t *)dst;
    uint32_t done = 0u;
    if (!s || !s->read)
        return Z63P_ERR_INVALID;
    while (done < len) {
        int32_t n = s->read(s->ctx, p + done, len - done);
        if (n <= 0)
            return Z63P_ERR_IO;
        done += (uint32_t)n;
    }
    return 0;
}

static int stream_skip(const z63p_stream_t *s, uint32_t len)
{
    uint8_t scratch[64];
    uint32_t left = len;
    while (left > 0u) {
        uint32_t chunk = (left > 64u) ? 64u : left;
        int rc = exact_read(s, scratch, chunk);
        if (rc != 0)
            return rc;
        left -= chunk;
    }
    return 0;
}

static int cave_has_foreign_payload(const z63p_io_t *io)
{
    if (io->read64(io->ctx, Z63P_HEADER_VA) == Z63P_GATE_MAGIC)
        return 1;
    if (io->read64(io->ctx, Z63P_GUARD_VA + 96u) == Z63P_GATE_MAGIC)
        return 1;
    if (io->read64(io->ctx, Z63P_CTRL_VA) == Z63P_CTRL_MAGIC)
        return 1;
    return 0;
}

static int zero_cave_range(const z63p_io_t *io, uint64_t lo, uint64_t hi)
{
    uint8_t zeros64[64];
    uint64_t va;

    zero_bytes(zeros64, (uint32_t)sizeof(zeros64));
    for (va = lo; va < hi; va += 64u) {
        uint64_t end = (va + 64u <= hi) ? (va + 64u) : hi;
        uint32_t chunk = (uint32_t)(end - va);
        uint32_t off;
        int dirty = 0;

        for (off = 0u; off < chunk; off += 4u) {
            if (io->read32(io->ctx, va + off) != 0U) {
                dirty = 1;
                break;
            }
        }
        if (dirty) {
            int32_t prc = io->patch_block(io->ctx, va, zeros64, chunk);
            if (prc != 0)
                return (int)prc;
        }
    }
    return 0;
}

static int32_t patch_insn32(const z63p_io_t *io, uint64_t addr, uint32_t word)
{
    uint8_t b[4];
    wr32(b, word);
    return io->patch_block(io->ctx, addr, b, 4u);
}

static void encode_ctrl_bytes(uint8_t out[64], uint64_t build_id, uint32_t cmd,
                              uint32_t mask, uint32_t seq, uint32_t flags,
                              uint64_t arm_tick, uint64_t reusable_page)
{
    zero_bytes(out, 64u);
    wr64(out + 0x00u, Z63P_CTRL_MAGIC);
    wr64(out + 0x08u, build_id);
    wr32(out + 0x10u, cmd);
    wr32(out + 0x14u, mask);
    wr32(out + 0x18u, seq);
    wr32(out + 0x1Cu, flags);
    wr64(out + 0x20u, arm_tick);
    wr64(out + 0x28u, reusable_page);
}

int z63p_query_status_ex(const z63p_io_t *io, int verify_crc, z63p_status_t *out)
{
    uint64_t h_magic, h_bid, h_entry, guard_magic, guard_bid;
    uint32_t h_ver, h_crc, h_tab, h_rec;
    uint64_t anchor_w;

    if (!io_can_read(io) || !out)
        return Z63P_ERR_INVALID;

    zero_bytes(out, (uint32_t)sizeof(*out));

    /* Check HOOK word */
    out->hook_word = io->read32(io->ctx, Z63P_HOOK_VA);
    if (out->hook_word == Z63P_HOOK_INSN_STOCK)
        out->hook_state = Z63P_HOOK_STOCK;
    else if (out->hook_word == Z63P_HOOK_INSN_GUARD)
        out->hook_state = Z63P_HOOK_GUARD;
    else if (out->hook_word == Z63P_HOOK_INSN_ARMED)
        out->hook_state = Z63P_HOOK_ARMED;
    else
        out->hook_state = Z63P_HOOK_FOREIGN;

    /* Strict header + guard verification in rebased W2 cave (never touches 0x401A0000) */
    h_magic = io->read64(io->ctx, Z63P_HEADER_VA + 0x00u);
    h_bid   = io->read64(io->ctx, Z63P_HEADER_VA + 0x08u);
    h_ver   = io->read32(io->ctx, Z63P_HEADER_VA + 0x10u);
    h_crc   = io->read32(io->ctx, Z63P_HEADER_VA + 0x14u);
    h_entry = io->read64(io->ctx, Z63P_HEADER_VA + 0x18u);
    h_tab   = io->read32(io->ctx, Z63P_HEADER_VA + 0x20u);
    h_rec   = io->read32(io->ctx, Z63P_HEADER_VA + 0x24u);

    guard_magic = io->read64(io->ctx, Z63P_GUARD_VA + 96u);
    guard_bid   = io->read64(io->ctx, Z63P_GUARD_VA + 104u);

    if (h_magic == Z63P_GATE_MAGIC &&
        h_ver == 1u &&
        h_bid == Z63P_EXPECTED_BUILD_ID &&
        h_entry == Z63P_ENTRY_VA &&
        h_tab == (uint32_t)Z63P_TABLE_VA &&
        h_rec == Z63P_EXPECTED_RECORDS &&
        guard_magic == Z63P_GATE_MAGIC &&
        guard_bid == h_bid) {
        out->payload_loaded = 1u;
        out->build_id = h_bid;
        if (verify_crc) {
            out->crc_checked = 1u;
            out->crc_ok = (compute_span_crc_io(io) == h_crc && h_crc == Z63P_EXPECTED_SPAN_CRC32) ? 1u : 0u;
        }
    }

    /* Inspect CTRL block */
    out->ctrl_magic = io->read64(io->ctx, Z63P_CTRL_VA + 0x00u);
    if (out->ctrl_magic == Z63P_CTRL_MAGIC) {
        out->ctrl_cmd       = io->read32(io->ctx, Z63P_CTRL_VA + 0x10u);
        out->requested_mask = io->read32(io->ctx, Z63P_CTRL_VA + 0x14u);
        out->ctrl_seq       = io->read32(io->ctx, Z63P_CTRL_VA + 0x18u);
        out->ctrl_flags     = io->read32(io->ctx, Z63P_CTRL_VA + 0x1Cu);
        out->reusable_page  = sanitize_reusable_page(io->read64(io->ctx, Z63P_CTRL_VA + 0x28u));
    }

    /* Inspect ANCHOR */
    anchor_w = io->read64(io->ctx, Z63P_ANCHOR_VA);
    if ((uint16_t)(anchor_w & 0xFFFFULL) == Z63P_ANCHOR_MAGIC) {
        uint32_t streak = (uint32_t)(anchor_w >> 32);
        out->anchor_state    = (uint8_t)((anchor_w >> 16) & 0xFFu);
        out->anchor_reason   = (uint8_t)((anchor_w >> 24) & 0xFFu);
        out->anchor_finished = (streak & Z63P_ANCHOR_FINISHED) ? 1u : 0u;
    }

    /* Inspect Z63_P 4 KiB state page */
    {
        uint64_t p = io->read64(io->ctx, Z63P_VIDEO_MENU_ROWS_PTR);
        if (page_valid(io, p, out->build_id)) {
            uint32_t gword = io->read32(io->ctx, p + 0xF84u);
            out->page_addr    = p;
            out->gate_phase   = (uint8_t)(gword & 0xFu);
            out->broken_mask  = gword >> 16;
            out->fault_bits   = io->read32(io->ctx, p + 0xFACu);
            out->polls        = io->read32(io->ctx, p + 0x9C4u);
            out->active_mask  = io->read32(io->ctx, p + 0x9CCu);
            out->dropped_mask = io->read32(io->ctx, p + 0xFF0u);
        }
    }

    /* Summarize runtime_state */
    if (!out->payload_loaded || (verify_crc && !out->crc_ok)) {
        out->runtime_state = Z63P_RT_UNLOADED;
    } else if (out->hook_state == Z63P_HOOK_FOREIGN ||
               out->anchor_state == Z63P_ANCHOR_PARTIAL ||
               out->fault_bits != 0u) {
        out->runtime_state = Z63P_RT_FAULT;
    } else if (out->hook_state == Z63P_HOOK_ARMED) {
        if (out->page_addr && out->gate_phase == Z63P_PHASE_LIVE)
            out->runtime_state = Z63P_RT_LIVE;
        else if (out->page_addr &&
                 (out->gate_phase == Z63P_PHASE_DRAINING || out->gate_phase == Z63P_PHASE_RESTORING))
            out->runtime_state = Z63P_RT_DISARMING;
        else if (out->anchor_state == Z63P_ANCHOR_DRAINING || out->anchor_state == Z63P_ANCHOR_RESTORING)
            out->runtime_state = Z63P_RT_DISARMING;
        else
            out->runtime_state = Z63P_RT_ARM_PENDING;
    } else if (out->hook_state == Z63P_HOOK_GUARD) {
        out->runtime_state = (out->ctrl_magic == Z63P_CTRL_MAGIC && out->ctrl_cmd == Z63P_CTRL_CMD_ARM)
                                 ? Z63P_RT_ARM_PENDING
                                 : Z63P_RT_READY;
    } else {
        out->runtime_state = (out->anchor_state == Z63P_ANCHOR_STOCK) ? Z63P_RT_STOCK : Z63P_RT_READY;
    }

    return 0;
}

int z63p_query_status(const z63p_io_t *io, z63p_status_t *out)
{
    return z63p_query_status_ex(io, 0, out);
}

int z63p_load_payload(const z63p_io_t *io, const z63p_stream_t *stream, uint64_t *out_build_id)
{
    uint8_t fh[64];
    uint64_t f_magic, f_bid, f_rlo, f_rhi, f_hdr, f_grd, f_anc;
    uint32_t f_ver, f_chunks, i;
    z63p_status_t st;
    int rc;

    if (!io_can_patch(io) || !stream || !stream->read)
        return Z63P_ERR_INVALID;

    rc = exact_read(stream, fh, 64u);
    if (rc != 0)
        return rc;

    f_magic  = rd64(fh + 0x00u);
    f_ver    = rd32(fh + 0x08u);
    f_chunks = rd32(fh + 0x0Cu);
    f_bid    = rd64(fh + 0x10u);
    f_rlo    = rd64(fh + 0x18u);
    f_rhi    = rd64(fh + 0x20u);
    f_hdr    = rd64(fh + 0x28u);
    f_grd    = rd64(fh + 0x30u);
    f_anc    = rd64(fh + 0x38u);

    if (f_magic != Z63P_BIN_MAGIC ||
        f_ver != 1u ||
        f_chunks == 0u || f_chunks > Z63P_BIN_MAX_CHUNKS ||
        f_bid != Z63P_EXPECTED_BUILD_ID ||
        f_rlo != Z63P_CAVE_LO || f_rhi != Z63P_CAVE_HI ||
        f_hdr != Z63P_HEADER_VA || f_grd != Z63P_GUARD_VA || f_anc != Z63P_ANCHOR_VA) {
        return Z63P_ERR_BAD_BIN;
    }
    if (out_build_id)
        *out_build_id = f_bid;

    rc = z63p_query_status_ex(io, 1, &st);
    if (rc != 0)
        return rc;

    /* Idempotent when exact matching build + valid CRC-32 is already in W2 cave */
    if (st.payload_loaded && st.crc_ok && st.build_id == f_bid)
        return 0;

    if (st.hook_state != Z63P_HOOK_STOCK)
        return Z63P_ERR_BUSY_LIVE;

    /* Reject foreign z63patch payload headers, otherwise scrub uninitialized W2 DRAM before streaming */
    if (cave_has_foreign_payload(io))
        return Z63P_ERR_CAVE_IN_USE;
    rc = zero_cave_range(io, Z63P_CAVE_LO, Z63P_CAVE_HI);
    if (rc != 0)
        return rc;

    for (i = 0u; i < f_chunks; i++) {
        uint8_t ch[16];
        uint64_t va;
        uint32_t sz, exp_crc, got_crc = 0u, off;

        rc = exact_read(stream, ch, 16u);
        if (rc != 0)
            return rc;

        va      = rd64(ch + 0x00u);
        sz      = rd32(ch + 0x08u);
        exp_crc = rd32(ch + 0x0Cu);

        if (sz == 0u || (sz & 63u) != 0u || (va & 63u) != 0u ||
            va < Z63P_CAVE_LO || va > Z63P_CAVE_HI || sz > Z63P_CAVE_HI - va) {
            (void)stream_skip(stream, sz);
            return Z63P_ERR_BAD_BIN;
        }
        /* Chunks must never overwrite ANCHOR+reserved [GUARD+128 .. CTRL+64) */
        if (va + sz > Z63P_GUARD_VA + 128ULL && va < Z63P_CTRL_VA + 64ULL) {
            return Z63P_ERR_BAD_BIN;
        }

        for (off = 0u; off < sz; off += 64u) {
            uint8_t blk[64];
            int32_t prc;
            rc = exact_read(stream, blk, 64u);
            if (rc != 0)
                return rc;
            got_crc = z63p_crc32_update(got_crc, blk, 64u);
            prc = io->patch_block(io->ctx, va + off, blk, 64u);
            if (prc < 0)
                return (int)prc;
        }
        if (got_crc != exp_crc)
            return Z63P_ERR_BAD_BIN;
    }

    rc = z63p_query_status_ex(io, 1, &st);
    if (rc != 0)
        return rc;
    if (!st.payload_loaded || !st.crc_ok)
        return Z63P_ERR_VERIFY_FAIL;

    return 0;
}

int z63p_request_arm(uint32_t feature_mask, uint64_t now_tick, uint32_t flags, const z63p_io_t *io)
{
    z63p_status_t st;
    uint32_t clean_feats, full_mask, new_seq;
    uint64_t reused;
    uint8_t ctrl_buf[64];
    int32_t rc;

    if (!io_can_patch(io))
        return Z63P_ERR_INVALID;

    clean_feats = feature_mask & Z63P_GRP_ALL_FEATURES;
    if (clean_feats == 0u)
        return Z63P_ERR_INVALID;

    rc = z63p_query_status_ex(io, 1, &st);
    if (rc != 0)
        return rc;
    if (!st.payload_loaded || !st.crc_ok)
        return Z63P_ERR_NO_PAYLOAD;

    if (st.hook_state == Z63P_HOOK_FOREIGN)
        return Z63P_ERR_FOREIGN_HOOK;
    if (st.runtime_state == Z63P_RT_DISARMING)
        return Z63P_ERR_BUSY_DISARM;
    if (st.runtime_state == Z63P_RT_LIVE || st.hook_state == Z63P_HOOK_ARMED)
        return Z63P_ERR_BUSY_LIVE;

    full_mask = Z63P_GRP_INFRA | Z63P_GRP_MARKER | clean_feats | z63p_deps_for(clean_feats);
    reused = st.reusable_page;
    new_seq = (st.ctrl_magic == Z63P_CTRL_MAGIC) ? (st.ctrl_seq + 1u) : 1u;

    /* Clear ANCHOR cache line [0x416E00C0, 0x416E0100) cleanly when starting from STOCK hook */
    if (st.hook_state == Z63P_HOOK_STOCK) {
        uint64_t va;
        int dirty = 0;
        for (va = Z63P_ANCHOR_VA - 0x30ULL; va < Z63P_CTRL_VA; va += 4u) {
            if (io->read32(io->ctx, va) != 0U) {
                dirty = 1;
                break;
            }
        }
        if (dirty) {
            uint8_t zbuf[64];
            zero_bytes(zbuf, 64u);
            rc = io->patch_block(io->ctx, Z63P_ANCHOR_VA - 0x30ULL, zbuf, 64u);
            if (rc < 0)
                return (int)rc;
        }
    }

    encode_ctrl_bytes(ctrl_buf, st.build_id, Z63P_CTRL_CMD_ARM, full_mask,
                      new_seq, flags, now_tick, reused);
    rc = io->patch_block(io->ctx, Z63P_CTRL_VA, ctrl_buf, 64u);
    if (rc < 0)
        return (int)rc;

    if (st.hook_state == Z63P_HOOK_STOCK) {
        rc = patch_insn32(io, Z63P_HOOK_VA, Z63P_HOOK_INSN_GUARD);
        if (rc < 0)
            return (int)rc;
    }

    return 0;
}

int z63p_request_disarm(const z63p_io_t *io)
{
    z63p_status_t st;
    uint32_t new_seq;
    uint64_t reused, tick;
    uint8_t ctrl_buf[64];
    int32_t rc;

    if (!io_can_patch(io))
        return Z63P_ERR_INVALID;

    rc = z63p_query_status(io, &st);
    if (rc != 0)
        return rc;

    if (st.hook_state == Z63P_HOOK_FOREIGN)
        return Z63P_ERR_FOREIGN_HOOK;

    reused  = st.reusable_page;
    new_seq = (st.ctrl_magic == Z63P_CTRL_MAGIC) ? (st.ctrl_seq + 1u) : 1u;
    tick    = (st.ctrl_magic == Z63P_CTRL_MAGIC) ? io->read64(io->ctx, Z63P_CTRL_VA + 0x20u) : 0ULL;

    if (st.hook_state == Z63P_HOOK_STOCK) {
        if (st.ctrl_magic == Z63P_CTRL_MAGIC && st.ctrl_cmd != Z63P_CTRL_CMD_IDLE) {
            encode_ctrl_bytes(ctrl_buf, st.build_id, Z63P_CTRL_CMD_IDLE, st.requested_mask,
                              new_seq, st.ctrl_flags, tick, reused);
            rc = io->patch_block(io->ctx, Z63P_CTRL_VA, ctrl_buf, 64u);
            if (rc < 0)
                return (int)rc;
        }
        return 0;
    }

    if (st.hook_state == Z63P_HOOK_GUARD) {
        rc = patch_insn32(io, Z63P_HOOK_VA, Z63P_HOOK_INSN_STOCK);
        if (rc < 0)
            return (int)rc;
        if (st.ctrl_magic == Z63P_CTRL_MAGIC) {
            encode_ctrl_bytes(ctrl_buf, st.build_id, Z63P_CTRL_CMD_IDLE, st.requested_mask,
                              new_seq, st.ctrl_flags, tick, reused);
            rc = io->patch_block(io->ctx, Z63P_CTRL_VA, ctrl_buf, 64u);
            if (rc < 0)
                return (int)rc;
        }
        return 0;
    }

    /* HOOK == ARMED: request graceful disarm through gate.c */
    if (!st.payload_loaded)
        return Z63P_ERR_NO_PAYLOAD;

    encode_ctrl_bytes(ctrl_buf, st.build_id, Z63P_CTRL_CMD_DISARM, st.requested_mask,
                      new_seq, st.ctrl_flags, tick, reused);
    rc = io->patch_block(io->ctx, Z63P_CTRL_VA, ctrl_buf, 64u);
    if (rc < 0)
        return (int)rc;

    return 1;
}

void z63p_cfg_encode(const z63p_cfg_t *cfg, uint8_t out16[Z63P_CFG_BYTES])
{
    uint32_t mask = cfg ? (cfg->feature_mask & Z63P_GRP_ALL_FEATURES) : 0u;
    uint32_t crc;
    if (!out16)
        return;
    wr32(out16 + 0u, Z63P_CFG_MAGIC);
    out16[4] = 1u; /* version */
    out16[5] = (cfg && cfg->autoload) ? 1u : 0u;
    out16[6] = cfg ? cfg->flags : Z63P_CTRL_FLAG_NO_CFX_OUT;
    out16[7] = 0u;
    wr32(out16 + 8u, mask);
    crc = z63p_crc32(out16, 12u);
    wr32(out16 + 12u, crc);
}

int z63p_cfg_decode(const uint8_t in16[Z63P_CFG_BYTES], z63p_cfg_t *out)
{
    uint32_t crc;
    if (!in16 || !out)
        return -1;
    if (rd32(in16 + 0u) != Z63P_CFG_MAGIC || in16[4] != 1u)
        return -1;
    crc = z63p_crc32(in16, 12u);
    if (crc != rd32(in16 + 12u))
        return -1;
    out->feature_mask = rd32(in16 + 8u) & Z63P_GRP_ALL_FEATURES;
    out->autoload     = in16[5] ? 1u : 0u;
    out->flags        = in16[6];
    return 0;
}

static uint32_t crc8_2bytes(uint32_t b0, uint32_t b1)
{
    uint32_t crc = 0u;
    uint32_t b;
    crc ^= (b0 & 0xFFu);
    for (b = 0u; b < 8u; b++)
        crc = ((crc << 1) ^ ((crc & 128u) ? 7u : 0u)) & 0xFFu;
    crc ^= (b1 & 0xFFu);
    for (b = 0u; b < 8u; b++)
        crc = ((crc << 1) ^ ((crc & 128u) ? 7u : 0u)) & 0xFFu;
    return crc;
}

static int og_term_ok(uint32_t payload, uint32_t d)
{
    d &= 0xFFu;
    if (d == 0u)
        return 1;
    if (((payload >> 12) & 1u) == 0u && (d == 0x0Fu || d == 0x33u || d == 0x3Cu))
        return 1;
    if (d == 0xAAu || d == 0xC3u || d == 0xCCu)
        return 1;
    if (((payload >> 12) & 1u) != 0u) {
        if (d == 0x0Fu || d == 0x33u || d == 0x3Cu || d == 0x55u ||
            d == 0x5Au || d == 0x66u || d == 0x69u || d == 0x96u ||
            d == 0x99u || d == 0xA5u)
            return 1;
    }
    return 0;
}

int z63p_decode_settings_word(uint32_t word)
{
    uint32_t payload, d, h, l;

    if ((word >> 8) == 0u)
        return Z63P_CFG_EMPTY;

    if (((word >> 8) & 0xFFu) == 0x63u) {
        uint32_t q = (word >> 16) & 0xFFu;
        if (q <= 3u && (word >> 24) == crc8_2bytes(0x63u, q))
            return Z63P_CFG_LEGACY;
    }

    payload = (word >> 8) & 0xFFFFu;
    d = ((word >> 24) ^ crc8_2bytes(payload & 0xFFu, payload >> 8)) & 0xFFu;

    if ((payload & 0x8000u) == 0u)
        return Z63P_CFG_FOREIGN;
    if (!og_term_ok(payload, d))
        return Z63P_CFG_FOREIGN;

    h = (payload >> 2) & 7u;
    l = (payload >> 8) & 3u;
    if (h >= 5u && ((h - 5u) * 4u + l) >= 10u)
        return Z63P_CFG_FOREIGN;

    return (payload & 0x4000u) ? Z63P_CFG_V3 : Z63P_CFG_V2;
}

int z63p_sanitize_settings_word(const z63p_io_t *io, int force_reset,
                                uint32_t *out_before, uint32_t *out_after)
{
    uint32_t old, next, after;
    uint64_t p;
    int p_ok, fatal_set, kind;

    if (!io || !io->read32 || !io->write32 || !io->read64)
        return Z63P_ERR_INVALID;

    old = io->read32(io->ctx, Z63P_SETTINGS_WORD_VA);
    if (out_before)
        *out_before = old;

    p = io->read64(io->ctx, Z63P_VIDEO_MENU_ROWS_PTR);
    p_ok = page_valid(io, p, 0ULL);
    fatal_set = (p_ok && io->read32(io->ctx, p + 0x880u) != 0u) ? 1 : 0;

    kind = z63p_decode_settings_word(old);
    if (!force_reset && kind != Z63P_CFG_FOREIGN) {
        if (out_after)
            *out_after = old;
        if (fatal_set) {
            io->write32(io->ctx, p + 0x880u, 0u);
            return 1;
        }
        return 0;
    }

    if ((old & 0xFFu) > 1u) {
        if (out_after)
            *out_after = old;
        return Z63P_ERR_CFG_LOWBYTE;
    }

    next = old & 0xFFu;
    io->write32(io->ctx, Z63P_SETTINGS_WORD_VA, next);
    if (p_ok)
        io->write32(io->ctx, p + 0x880u, 0u);

    after = io->read32(io->ctx, Z63P_SETTINGS_WORD_VA);
    if (out_after)
        *out_after = after;
    if (after != next)
        return Z63P_ERR_VERIFY_FAIL;
    return 1;
}

int z63p_read_diag(const z63p_io_t *io, z63p_diag_t *out)
{
    int rc;

    if (!io || !out)
        return Z63P_ERR_INVALID;

    zero_bytes(out, (uint32_t)sizeof(*out));
    rc = z63p_query_status(io, &out->st);
    if (rc != 0)
        return rc;

    out->cfg_word     = io->read32(io->ctx, Z63P_SETTINGS_WORD_VA);
    out->cfg_kind     = z63p_decode_settings_word(out->cfg_word);
    out->cfg_low_byte = (uint8_t)(out->cfg_word & 0xFFu);
    out->save_skip    = (uint8_t)(io->read16(io->ctx, Z63P_SAVE_SKIP_VA) & 0xFFu);
    out->save_busy    = (uint8_t)(io->read16(io->ctx, Z63P_SAVE_BUSY_VA) & 0xFFu);
    out->img_qual     = io->read32(io->ctx, Z63P_IMG_QUAL_VA);
    out->rel_mode     = io->read32(io->ctx, Z63P_REL_MODE_VA);

    if (out->st.page_addr != 0ULL) {
        uint64_t p = out->st.page_addr;
        out->page_ok       = 1u;
        out->save_inflight = io->read32(io->ctx, p + 0x870u);
        out->save_seq      = io->read32(io->ctx, p + 0x874u);
        out->save_res      = io->read32(io->ctx, p + 0x878u);
        out->save_err      = io->read32(io->ctx, p + 0x87Cu);
        out->save_fatal    = io->read32(io->ctx, p + 0x880u);

        out->g11_latch = io->read32(io->ctx, p + 0x920u);
        out->g11_last  = io->read32(io->ctx, p + 0x924u);
        out->g11_fault = io->read32(io->ctx, p + 0x928u);
        out->g11_marks = io->read32(io->ctx, p + 0x92Cu);
        out->g11_fills = io->read32(io->ctx, p + 0x930u);
        out->g11_ends  = io->read32(io->ctx, p + 0x934u);
        out->g11_pvs   = io->read32(io->ctx, p + 0x938u);
    }

    return 0;
}

void z63p_live_cfg_init(z63p_live_cfg_t *cfg)
{
    if (!cfg)
        return;
    zero_bytes(cfg, (uint32_t)sizeof(*cfg));
    cfg->version = Z63P_LIVE_CFG_VER;
}

void z63p_live_cfg_encode(const z63p_live_cfg_t *cfg, uint8_t out24[Z63P_LIVE_CFG_BYTES])
{
    uint32_t crc;
    if (!out24)
        return;
    zero_bytes(out24, Z63P_LIVE_CFG_BYTES);
    wr32(out24 + 0u, Z63P_LIVE_CFG_MAGIC);
    out24[4]  = Z63P_LIVE_CFG_VER;
    out24[5]  = (cfg && cfg->r3d_ne) ? 1u : 0u;
    out24[6]  = (cfg && cfg->log3g10) ? 1u : 0u;
    out24[7]  = (cfg && cfg->nraw_tier <= 5u) ? cfg->nraw_tier : 0u;
    out24[8]  = (cfg && cfg->nraw_crop <= 4u) ? cfg->nraw_crop : 0u;
    out24[9]  = (cfg && cfg->osd_frame <= 5u) ? cfg->osd_frame : 0u;
    out24[10] = (cfg && cfg->osd_fc) ? 1u : 0u;
    out24[11] = (cfg && cfg->osd_crosshair) ? 1u : 0u;
    out24[12] = (cfg && cfg->peaking) ? 1u : 0u;
    out24[13] = (cfg && cfg->quality) ? 1u : 0u;
    out24[14] = (cfg && cfg->gyro_auto) ? 1u : 0u;
    crc = z63p_crc32(out24, 20u);
    wr32(out24 + 20u, crc);
}

int z63p_live_cfg_decode(const uint8_t in24[Z63P_LIVE_CFG_BYTES], z63p_live_cfg_t *out)
{
    uint32_t crc;
    if (!in24 || !out)
        return -1;
    if (rd32(in24 + 0u) != Z63P_LIVE_CFG_MAGIC || in24[4] != Z63P_LIVE_CFG_VER)
        return -1;
    crc = z63p_crc32(in24, 20u);
    if (crc != rd32(in24 + 20u))
        return -1;
    if (in24[7] > 5u || in24[8] > 4u || in24[9] > 5u)
        return -1;
    z63p_live_cfg_init(out);
    out->r3d_ne        = in24[5] ? 1u : 0u;
    out->log3g10       = in24[6] ? 1u : 0u;
    out->nraw_tier     = in24[7];
    out->nraw_crop     = in24[8];
    out->osd_frame     = in24[9];
    out->osd_fc        = in24[10] ? 1u : 0u;
    out->osd_crosshair = in24[11] ? 1u : 0u;
    out->peaking       = in24[12] ? 1u : 0u;
    out->quality       = in24[13] ? 1u : 0u;
    out->gyro_auto     = in24[14] ? 1u : 0u;
    return 0;
}

int z63p_live_cfg_has_any(const z63p_live_cfg_t *cfg)
{
    if (!cfg)
        return 0;
    return (cfg->r3d_ne || cfg->log3g10 || cfg->nraw_tier || cfg->nraw_crop ||
            cfg->osd_frame || cfg->osd_fc || cfg->osd_crosshair ||
            cfg->peaking || cfg->quality || cfg->gyro_auto) ? 1 : 0;
}
