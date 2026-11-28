/* SPDX-License-Identifier: MIT
 * fx-gpuhist round 22 (lead decision 1): the native (X) half of the retained-owner frontend test. It makes the one thing the
 * physical display driver owns in production: the unified X server's screen the original ViRGE DDX runs on (a ScrnInfoRec of
 * the live mode, the xddx port that the native records bind to, one borrowed driver-private block that must survive). The
 * original native code (gpuhist_s3v_native_prepare/attach/detach/release, the whole X.Org DRI module behind it) is the real
 * one, linked from the same objects as test_native_dri_device_binding. Only the allocator behind the xddx services is
 * the test's (counted, so a leak is an assertion). Separate from the kernel-domain half: the old private DRM record names
 * and the native X names never share a translation unit. */
#define _XF86DRI_SERVER_
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "s3v_ddx.h"
#include "dristruct.h"
#include "dri_transport.h"
#include "dri_protocol.h"
#include "dri_physical.h"
#include "xf86fbman.h"

static struct xddx port;
static struct xddx *saved;
static ScrnInfoRec scrn;
static unsigned char *borrowed;
static unsigned allocations;
static void *allocate(void *ctx, unsigned long bytes) { (void)ctx; void *p = calloc(1, bytes); if (p) ++allocations; return p; }
static void release(void *ctx, void *p, unsigned long bytes) { (void)ctx; (void)bytes; assert(p && allocations); --allocations; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 1; }
static const struct xddx_services services = {.alloc = allocate, .free = release, .now_us = now};


/* The screen of a width x height 16 bpp mode on a VRAM of `vram_bytes`; returns the port the physical snapshot carries. */
struct xddx *s3v_screen_open(unsigned width, unsigned height, unsigned vram_bytes)
{
    assert(!saved && !allocations);
    saved = xddx_current;
    port = (struct xddx){.sv = &services, .state = XDDX_ACTIVE, .alloc_owner = 2};
    xddx_current = &port;
    serverGeneration++;
    ScreenPtr screen = &port.screens[0].screen;
    screen->myNum = 0; screen->width = (unsigned short)width; screen->height = (unsigned short)height;
    scrn = (ScrnInfoRec){.scrnIndex = 0, .pScreen = screen, .depth = 16, .bitsPerPixel = 16, .virtualX = (int)width,
        .virtualY = (int)height, .displayWidth = (int)width, .videoRam = (int)(vram_bytes / 1024u)};
    port.current = &port.screens[0]; port.current->open = true; port.current->scrn = &scrn;
    xf86Screens[0] = &scrn; screenInfo.screens[0] = screen; screenInfo.numScreens = 1;
    borrowed = xddx_alloc(64, 0);
    assert(borrowed);
    memset(borrowed, 0xd9, 64);
    scrn.driverPrivate = borrowed;
    return &port;
}

/* After the owner closed and the native record was released: nothing of the native side is left, the driver's own block is intact. */
void s3v_screen_close(void)
{
    assert(saved || xddx_current == &port);
    assert(!port.framebuffer_owner && port.current == &port.screens[0] && port.current->open);
    for (unsigned i = 0; i < 64; ++i) assert(borrowed[i] == 0xd9);
    xddx_extensions_close();
    xfree(borrowed); borrowed = NULL;
    xddx_free_all();
    assert(!allocations);
    xf86Screens[0] = NULL; screenInfo.screens[0] = NULL; screenInfo.numScreens = 0;
    xddx_current = saved; saved = NULL;
}
unsigned s3v_screen_allocations(void) { return allocations; }
