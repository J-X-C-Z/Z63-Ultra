#include <stdint.h>

/* Z6III C2.01 verified stock firmware functions & tables:
 * - 0x404066c8: ascii_writer(const char *s, uint32_t slot, uint32_t style)
 * - 0x404068f0: conversion_writer(const char *utf8, uint32_t slot, uint32_t style)
 *               (UTF-8 -> UTF-16LE via 0x403fd860, max 24 chars = 48B + 2B NUL)
 * - 0x40409f44: bind_widget_text(void *widget, uint32_t mode, uint32_t slot)
 *               (mode=3 ASCII, mode=4 UTF-16)
 * - 0x0a03429680: descriptor_base (stride 0x18, +0x08 = uint8_t *buf of 51 bytes)
 * - 0x0a0342b2a0: font_cache_base (stride 0x10; style 0x61e dedicated for UTF-16)
 *   NOTE: 0x40406744..0x4040678c writes fc[2] = rec[3] = 0x64 (100% horiz scale),
 *   fc[3] = rec[2] = 0x00! Font ID 0x02 (0x42c681a8, 317356 B) is Simplified Chinese.
 *
 * buf[50] (offset 0x32) tag:
 * - ASCII path sets buf[50] = 0 (always safe: len<=50 => buf[50] is NUL or past NUL).
 * - UTF-8 path sets buf[50] = 1 (always safe: max 48B + 2B NUL = bytes 0..49).
 */
#define Z63_ASCII_WRITER   ((void (*)(const char *, uint32_t, uint32_t))0x404066c8UL)
#define Z63_UTF8_WRITER    ((void (*)(const char *, uint32_t, uint32_t))0x404068f0UL)
#define Z63_BIND_WIDGET    ((void (*)(void *, uint32_t, uint32_t))0x40409f44UL)
#define Z63_DESC_BASE      ((uintptr_t)0x0a03429680ULL)
#define Z63_FONT_CACHE     ((uintptr_t)0x0a0342b2a0ULL)
#define Z63_UTF16_STYLE    0x4b9u
#define Z63_FONT_ZH_CN     0x02u

static inline volatile uint8_t *slot_buf(uint32_t slot)
{
    uint32_t idx = slot & 0xffffu;
    if (idx >= 300u)
        return 0;
    uintptr_t desc = Z63_DESC_BASE + (uintptr_t)idx * 0x18u;
    return *(volatile uint8_t * volatile *)(desc + 8u);
}

__attribute__((section(".text.store"), used))
void z63_utf8_text_store(const char *text, uint32_t slot, uint32_t style)
{
    volatile uint8_t *buf = slot_buf(slot);
    if (!buf)
        return;
    char empty = 0;
    const char *s = text ? text : &empty;
    int utf8 = 0;
    for (const char *p = s; *p; p++) {
        if ((uint8_t)*p >= 0x80u) {
            utf8 = 1;
            break;
        }
    }
    if (utf8) {
        Z63_UTF8_WRITER(s, slot, Z63_UTF16_STYLE);
        volatile uint8_t *fc = (volatile uint8_t *)(Z63_FONT_CACHE + (uintptr_t)Z63_UTF16_STYLE * 16u);
        fc[0] = (uint8_t)Z63_FONT_ZH_CN;
        fc[1] = 0x24u;  /* 36px height (matches stock row style 3/4) */
        fc[2] = 0x64u;  /* 100% horizontal scale (rec[3] -> fc[2]) */
        fc[3] = 0x00u;  /* rec[2] -> fc[3] */
        fc[4] = 0x00u;
        *(volatile uint32_t *)(fc + 8u) = 0x000000ffu;
        fc[12] = 0x00u;
        buf[50] = 1u;
    } else {
        Z63_ASCII_WRITER(s, slot, style);
        buf[50] = 0u;
    }
}

__attribute__((section(".text.bind"), used))
void z63_utf8_text_bind(void *widget, uint32_t slot)
{
    if (!widget)
        return;
    volatile uint8_t *buf = slot_buf(slot);
    uint32_t mode = (buf && buf[50] == 1u) ? 4u : 3u;
    volatile uint32_t *w_slot = (volatile uint32_t *)((uint8_t *)widget + 0x08u);
    volatile uint32_t *w_mode = (volatile uint32_t *)((uint8_t *)widget + 0x0cu);
    *w_mode = mode;
    *w_slot = 0xffffffffu;
    Z63_BIND_WIDGET(widget, mode, slot & 0xffffu);
}
