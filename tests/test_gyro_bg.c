#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "../adapters/nloader/nlr_gyro_bg.h"
#include "../adapters/nloader/nlr_z63p_bridge.h"
#include "../include/z63_fw_addrs.h"
#include "../include/z63_a64_emit.h"

#define MAX_RANGES 32
#define PAGE_SIZE  0x1000u

typedef struct mem_range {
    uint64_t base;
    uint32_t size;
    uint8_t  data[PAGE_SIZE];
} mem_range_t;

typedef struct mock_fw {
    mem_range_t ranges[MAX_RANGES];
    uint32_t    nranges;
    uint32_t    patch32_calls;
    uint32_t    patch_block_calls;
    int         fail_patch_block_rc;
} mock_fw_t;

/* Satisfy link dependency from nlr_gyro_bg.c:gyro_bg_task without pulling full bridge. */
void z63p_nl_init_io(const struct nlr_api *api, z63p_io_t *io)
{
    (void)api;
    if (io)
        memset(io, 0, sizeof(*io));
}

static uint8_t *find_ptr(mock_fw_t *fw, uint64_t va, uint32_t len)
{
    uint32_t i;
    for (i = 0u; i < fw->nranges; i++) {
        uint64_t lo = fw->ranges[i].base;
        uint64_t hi = lo + fw->ranges[i].size;
        if (va >= lo && (va + len) <= hi)
            return fw->ranges[i].data + (va - lo);
    }
    return NULL;
}

static void ensure_page(mock_fw_t *fw, uint64_t va)
{
    uint64_t page = va & ~0xFFFULL;
    uint32_t i;
    for (i = 0u; i < fw->nranges; i++) {
        if (fw->ranges[i].base == page)
            return;
    }
    assert(fw->nranges < MAX_RANGES);
    fw->ranges[fw->nranges].base = page;
    fw->ranges[fw->nranges].size = PAGE_SIZE;
    memset(fw->ranges[fw->nranges].data, 0, PAGE_SIZE);
    fw->nranges++;
}

static uint32_t mock_read32(void *ctx, uint64_t va)
{
    mock_fw_t *fw = (mock_fw_t *)ctx;
    uint8_t *p = find_ptr(fw, va, 4u);
    assert(p != NULL);
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void write_u32_raw(mock_fw_t *fw, uint64_t va, uint32_t v)
{
    uint8_t *p;
    ensure_page(fw, va);
    p = find_ptr(fw, va, 4u);
    assert(p != NULL);
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static int32_t mock_patch32(void *ctx, uint64_t va, uint32_t insn)
{
    mock_fw_t *fw = (mock_fw_t *)ctx;
    uint8_t *p = find_ptr(fw, va, 4u);
    assert(p != NULL);
    p[0] = (uint8_t)(insn & 0xFFu);
    p[1] = (uint8_t)((insn >> 8) & 0xFFu);
    p[2] = (uint8_t)((insn >> 16) & 0xFFu);
    p[3] = (uint8_t)((insn >> 24) & 0xFFu);
    fw->patch32_calls++;
    return 0;
}

static int32_t mock_patch_block(void *ctx, uint64_t va, const void *bytes, uint32_t len)
{
    mock_fw_t *fw = (mock_fw_t *)ctx;
    uint8_t *p;
    fw->patch_block_calls++;
    if (fw->fail_patch_block_rc != 0)
        return fw->fail_patch_block_rc;
    p = find_ptr(fw, va, len);
    assert(p != NULL);
    memcpy(p, bytes, len);
    return 0;
}

static void dummy_evr_cb(void *oscom, uint32_t mode, uint8_t *evr_obj)
{
    (void)oscom;
    (void)mode;
    (void)evr_obj;
}

static void dummy_dcf_cb(const char *name, uint32_t type_idx)
{
    (void)name;
    (void)type_idx;
}

static int g_alloc_fail;
static uint32_t g_alloc_bytes;
static uint32_t g_alloc_calls;
static uint32_t g_free_calls;
static void *g_last_alloc;
static int32_t g_task_start_rc;
static uint32_t g_task_stack;
static uint32_t g_task_calls;
static void (*g_task_fn)(void *);
static void *g_task_arg;

static void *mock_mem_alloc(uint32_t size, uint32_t attrs)
{
    (void)attrs;
    g_alloc_calls++;
    g_alloc_bytes = size;
    if (g_alloc_fail)
        return NULL;
    g_last_alloc = malloc(size);
    return g_last_alloc;
}

static void mock_mem_free(void *ptr)
{
    g_free_calls++;
    if (ptr == g_last_alloc)
        g_last_alloc = NULL;
    free(ptr);
}

static void mock_sleep_ms(uint32_t ms)
{
    (void)ms;
}

static int32_t mock_fs_open(const char *path, uint32_t mode)
{
    (void)path;
    (void)mode;
    return -1;
}

static int32_t mock_fs_write(int32_t fd, const void *buf, uint32_t len)
{
    (void)fd;
    (void)buf;
    (void)len;
    return -1;
}

static int32_t mock_fs_close(int32_t fd)
{
    (void)fd;
    return 0;
}

static int32_t mock_task_start(void (*fn)(void *), void *arg, uint32_t stack_bytes, uint32_t priority)
{
    (void)priority;
    g_task_calls++;
    g_task_fn = fn;
    g_task_arg = arg;
    g_task_stack = stack_bytes;
    return g_task_start_rc;
}

static void reset_mocks(mock_fw_t *fw, struct nlr_api *api, z63_mem_io_t *io)
{
    memset(fw, 0, sizeof(*fw));
    write_u32_raw(fw, Z63_VA_EVR_MSG10,    0xF81C0FFEU);
    write_u32_raw(fw, Z63_VA_EVR_MSG10_OK, 0x14000009U);
    write_u32_raw(fw, Z63_VA_DCF_DIR_WRAP, 0xA9BF4FFEU);
    ensure_page(fw, Z63_VA_EVR_MSG10_CAVE);
    ensure_page(fw, Z63_VA_GYRO_STATE_PTR);
    ensure_page(fw, Z63_VA_DCF_NAME_CAVE);

    memset(io, 0, sizeof(*io));
    io->ctx         = fw;
    io->read32      = mock_read32;
    io->patch32     = mock_patch32;
    io->patch_block = mock_patch_block;

    memset(api, 0, sizeof(*api));
    api->abi        = 9u;
    api->mem_alloc  = mock_mem_alloc;
    api->mem_free   = mock_mem_free;
    api->sleep_ms   = mock_sleep_ms;
    api->fs_open    = mock_fs_open;
    api->fs_write   = mock_fs_write;
    api->fs_close   = mock_fs_close;
    api->task_start = mock_task_start;

    g_alloc_fail = 0;
    g_alloc_bytes = 0u;
    g_alloc_calls = 0u;
    g_free_calls = 0u;
    g_last_alloc = NULL;
    g_task_start_rc = 1;
    g_task_stack = 0u;
    g_task_calls = 0u;
    g_task_fn = NULL;
    g_task_arg = NULL;
}

int main(void)
{
    mock_fw_t fw;
    struct nlr_api api;
    z63_mem_io_t io;
    int32_t detail = 0;

    /* 1. Verify e-VR sample parser offsets and signed 16-bit decoding */
    {
        uint8_t evr_obj[0x1220];
        z63_evr_sample_t s;
        memset(evr_obj, 0, sizeof(evr_obj));
        evr_obj[0x11D0] = 0x05u; evr_obj[0x11D1] = 0x00u;
        evr_obj[0x11D8] = 0x11u; evr_obj[0x11D9] = 0x22u;
        evr_obj[0x1200] = 0x78u; evr_obj[0x1201] = 0x56u; evr_obj[0x1202] = 0x34u; evr_obj[0x1203] = 0x12u;
        evr_obj[0x1208] = 0xEFu; evr_obj[0x1209] = 0xCDu; evr_obj[0x120A] = 0xABu; evr_obj[0x120B] = 0x89u;
        /* -321 = 0xFEBF */
        evr_obj[0x1210] = 0xBFu; evr_obj[0x1211] = 0xFEu;
        /* 1234 = 0x04D2 */
        evr_obj[0x1212] = 0xD2u; evr_obj[0x1213] = 0x04u;
        /* -12 = 0xFFF4 */
        evr_obj[0x121A] = 0xF4u; evr_obj[0x121B] = 0xFFu;
        z63p_evr_parse_sample(evr_obj, &s);
        assert(s.evr_mode == 5u);
        assert(s.msg7_flags[0] == 0x11u && s.msg7_flags[1] == 0x22u);
        assert(s.param32 == 0x12345678u);
        assert(s.param64 == 0x89ABCDEFULL);
        assert(s.v[0] == -321 && s.v[1] == 1234 && s.v[5] == -12);
    }

    /* 2. Verify Z63_VA_EVR_MSG10_OK (0x41025464) trampoline install/remove + guards */
    reset_mocks(&fw, &api, &io);
    assert(z63p_evr_trampoline_install(&io, dummy_evr_cb) == 0);
    assert(mock_read32(&fw, Z63_VA_EVR_MSG10) == 0xF81C0FFEU); /* prologue untouched */
    assert(mock_read32(&fw, Z63_VA_EVR_MSG10_OK) == a64_b(Z63_VA_EVR_MSG10_OK, Z63_VA_EVR_MSG10_CAVE));
    assert(mock_read32(&fw, Z63_VA_EVR_MSG10_CAVE) != 0u);
    /* Reinstall while cave already occupied must refuse cleanly */
    assert(z63p_evr_trampoline_install(&io, dummy_evr_cb) == -1);
    z63p_evr_trampoline_remove(&io, &api);
    assert(mock_read32(&fw, Z63_VA_EVR_MSG10_OK) == 0x14000009U);
    assert(mock_read32(&fw, Z63_VA_EVR_MSG10_CAVE) == 0u);

    /* Reject mismatch at either Z63_VA_EVR_MSG10 or Z63_VA_EVR_MSG10_OK */
    write_u32_raw(&fw, Z63_VA_EVR_MSG10_OK, 0xD503201FU);
    assert(z63p_evr_trampoline_install(&io, dummy_evr_cb) == -1);
    write_u32_raw(&fw, Z63_VA_EVR_MSG10_OK, 0x14000009U);

    /* 3. Verify DCF_DIR_WRAP trampoline install/remove */
    assert(z63p_dcf_trampoline_install(&io, dummy_dcf_cb) == 0);
    assert(mock_read32(&fw, Z63_VA_DCF_DIR_WRAP) == a64_b(Z63_VA_DCF_DIR_WRAP, Z63_VA_DCF_NAME_CAVE));
    assert(mock_read32(&fw, Z63_VA_DCF_NAME_CAVE) != 0u);
    z63p_dcf_trampoline_remove(&io, &api);
    assert(mock_read32(&fw, Z63_VA_DCF_DIR_WRAP) == 0xA9BF4FFEU);
    assert(mock_read32(&fw, Z63_VA_DCF_NAME_CAVE) == 0u);

    /* 4. Verify z63p_gyro_bg_init_and_start error paths (-11..-15) and footprint */
    reset_mocks(&fw, &api, &io);
    api.abi = 6u;
    assert(z63p_gyro_bg_init_and_start(&api, &io, 1, &detail) == -11 && detail == 6);
    api.abi = 9u;

    write_u32_raw(&fw, Z63_VA_GYRO_STATE_PTR, 0x12345678u);
    assert(z63p_gyro_bg_init_and_start(&api, &io, 1, &detail) == -12);
    write_u32_raw(&fw, Z63_VA_GYRO_STATE_PTR, 0u);

    g_alloc_fail = 1;
    assert(z63p_gyro_bg_init_and_start(&api, &io, 1, &detail) == -13);
    g_alloc_fail = 0;

    fw.fail_patch_block_rc = -5;
    assert(z63p_gyro_bg_init_and_start(&api, &io, 1, &detail) == -14 && detail == -5);
    assert(g_free_calls == 1u);
    fw.fail_patch_block_rc = 0;

    g_task_start_rc = -16;
    assert(z63p_gyro_bg_init_and_start(&api, &io, 1, &detail) == -15 && detail == -16);
    g_task_start_rc = 1;
    if (g_last_alloc) {
        free(g_last_alloc);
        g_last_alloc = NULL;
    }

    /* 5. Verify clean init: shrunk bg size <= 24 KiB, stack == 20480u, 64B-aligned VA written */
    reset_mocks(&fw, &api, &io);
    assert(sizeof(z63_gyro_bg_t) <= 24576u);
    assert(z63p_gyro_bg_init_and_start(&api, &io, 1, &detail) == 0 && detail == 0);
    assert(g_alloc_calls == 1u && g_alloc_bytes == (uint32_t)sizeof(z63_gyro_bg_t) + 64u);
    assert(g_task_calls == 1u && g_task_stack == 20480u && g_task_fn != NULL && g_task_arg != NULL);
    {
        uint64_t lo = mock_read32(&fw, Z63_VA_GYRO_STATE_PTR);
        uint64_t hi = mock_read32(&fw, Z63_VA_GYRO_STATE_PTR + 4ULL);
        uint64_t stored_va = lo | (hi << 32);
        z63_gyro_bg_t *bg = (z63_gyro_bg_t *)(uintptr_t)stored_va;
        assert(stored_va == (uint64_t)(uintptr_t)g_task_arg);
        assert((stored_va & 63ULL) == 0ULL);
        assert(bg->magic == Z63_GYRO_BG_MAGIC && bg->enabled == 1u);
    }
    if (g_last_alloc) {
        free(g_last_alloc);
        g_last_alloc = NULL;
    }

    printf("test_gyro_bg passed (bg=%zu B, alloc=%u B, stack=%u B)\n",
           sizeof(z63_gyro_bg_t), g_alloc_bytes, g_task_stack);
    return 0;
}
