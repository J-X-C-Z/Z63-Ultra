#ifndef Z63_PLATFORM_H
#define Z63_PLATFORM_H

#include <stdint.h>
#include <stddef.h>

/*
 * Loader-agnostic platform abstraction for Z63-Ultra core modules.
 * Implemented by adapters/nloader/ (.nlb) and later adapters/fenestra/ (.wlm).
 */
typedef struct z63_platform {
    void (*log)(const char *fmt, ...);
    int  (*fs_open)(const char *path, int flags);
    int  (*fs_write)(int fd, const void *buf, uint32_t len);
    int  (*fs_close)(int fd);
    void (*ui_draw_text)(int x, int y, const char *text);
    void (*ui_present)(void);
} z63_platform_t;

#endif /* Z63_PLATFORM_H */
