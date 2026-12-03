/* pixman 0.46.4 in the shared X server: the platform services of the
 * kernel profile (fx-r300 continuation 17, f7-family-radeon-r300 21.27).
 * SPDX-License-Identifier: MIT
 *
 * Compiled with pixman's kernel include set and configuration
 * (xddx/pixman_build.py kernel_units); pixman's own units reach these
 * names through the generated pixman-config.h, never through the server's
 * libc headers, so no other port sees them.
 *
 *  - The implementation chain. pixman builds it once and never frees it
 *    (pixman-implementation.c _pixman_implementation_create, reached from
 *    get_implementation's lazy _pixman_choose_implementation when
 *    TOOLCHAIN_SUPPORTS_ATTRIBUTE_CONSTRUCTOR is unset, pixman-private.h
 *    817-825). In Xorg the chain lives as long as the server process; here
 *    the server's heap is released when a port's server ends
 *    (xserver.c xddx_free_all), and the chain and fast_path_cache
 *    (pixman-implementation.c, a global with PIXMAN_NO_TLS) would dangle.
 *    pixman-implementation.c's malloc is therefore bound to this static
 *    pool, sized for the generic chain of this configuration (general,
 *    fast path, noop: pixman-implementation.c 389-407 with every SIMD
 *    option disabled). A request beyond it fails as malloc does.
 *  - Messages: _pixman_log_error (pixman-utils.c 352-367) and the debug
 *    printers go to the server log as X errors.
 *  - getenv answers no PIXMAN_DISABLE (pixman-implementation.c 352-380):
 *    the kernel has no process environment.
 *  - strchr for that parser (reached only with an environment value). */
#include <pixman-config.h>
#include <stdarg.h>
#include <stddef.h>
#include "pixman-private.h"

/* xserver 1.7.7 os.h MessageType: X_PROBED, X_CONFIG, X_DEFAULT, X_CMDLINE,
 * X_NOTICE, X_ERROR (5); the server's xf86Msg (xddx/xserver.c). The X headers
 * are not included here: pixman's and the server's names stay apart. */
#define XDDX_X_ERROR 5
void xf86Msg(int type, const char *format, ...);
int vsnprintf(char *, size_t, const char *, va_list);

#define POOL_IMPLEMENTATIONS 3
static pixman_implementation_t pool[POOL_IMPLEMENTATIONS];
static unsigned pool_used;

void *xddx_pixman_implementation_alloc(size_t bytes)
{
    if (bytes != sizeof(pixman_implementation_t) || pool_used >= POOL_IMPLEMENTATIONS)
        return NULL;
    return &pool[pool_used++];
}

/* The host test reads how many pool entries pixman took. */
unsigned xddx_pixman_implementations(void)
{
    return pool_used;
}

static void message(const char *format, va_list args)
{
    char text[160];
    vsnprintf(text, sizeof(text), format, args);
    xf86Msg(XDDX_X_ERROR, "pixman: %s", text);
}

int xddx_pixman_fprintf(void *stream, const char *format, ...)
{
    va_list args;
    (void)stream;
    va_start(args, format);
    message(format, args);
    va_end(args);
    return 0;
}

int xddx_pixman_printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    message(format, args);
    va_end(args);
    return 0;
}

char *xddx_pixman_getenv(const char *name)
{
    (void)name;
    return NULL;
}

char *xddx_pixman_strchr(const char *s, int c)
{
    for (;; s++) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return NULL;
    }
}
