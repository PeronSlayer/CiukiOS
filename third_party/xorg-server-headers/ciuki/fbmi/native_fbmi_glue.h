/* Native glue of the fb/mi GC layer (ciuki/fbmi_generate.py): the few
 * server globals and record names the pinned xorg-server 1.7.7 units read
 * that the native server keeps in its own state. Each entry names the 1.7.7
 * definition it stands for. Hand-written; see ../../PATCHES.md (fb/mi GC
 * layer). SPDX-License-Identifier: MIT */
#ifndef XDDX_NATIVE_FBMI_GLUE_H
#define XDDX_NATIVE_FBMI_GLUE_H
#include "dix.h"
/* include/misc.h 141-179: the C headers every unit gets through misc.h. */
#include <stdlib.h>
#include <limits.h>
#include <math.h>
#include <ctype.h>
/* xorg-server 1.7.7 is built without NDEBUG (configure.ac 449-451 and
 * 1213-1216 define only DEBUG), so dix/gc.c's assertions are live. A failed
 * one ends in the server's contained process-fatal path, as libdrm's and
 * the UXA composition's do (ciuki/uxa/assert.h): the GC layer is linked
 * only beside that composition's DRM provider (xddx/build.py FBMI). */
#include "libdrm/assert.h"
#include <stdio.h>
#ifdef CIUKI_DDX_STDLIB_H
/* The server's freestanding C library subset (xddx/include/libc/stdlib.h)
 * declares no allocator or rand: libXfont's patcache.c calls them
 * (fontmisc.h includes <stdlib.h>); they are the server heap and the
 * server's rand (xddx_dix.h xddx_malloc/xddx_free/xddx_rand). */
#define malloc(n) xddx_malloc(n)
#define free(p) xddx_free(p)
#define rand() xddx_rand()
#endif
/* include/X11/Xmd.h 120 (xorgproto). */
typedef CARD32 BITS32;
/* dix/dispatch.c 184 (declared extern by dix/gc.c 69); defined in
 * xddx/xserver.c. */
extern XID clientErrorValue;
/* include/globals.h 22: the root windows (defined in xddx/xserver.c). The
 * native server creates no window tree, so every entry is NULL; the units
 * read it only for window drawables (fb.h fbWindowEnabled, miexpose.c
 * miHandleExposures' root fallback, window.c NotClippedByChildren). */
extern WindowPtr WindowTable[MAXSCREENS];
/* dix/window.c 3125-3250 state (SaveScreens, struct xddx screen_saved):
 * screenIsSaved, and HasSaverWindow (window.c 147-148): the native server
 * never creates a saver window. */
int xddx_screen_is_saved(void);
#define screenIsSaved (xddx_screen_is_saved())
#define HasSaverWindow(i) FALSE
/* render/picture.h 181: typedef pixman_fixed_32_32_t xFixed_32_32;
 * pixman.h: typedef int64_t pixman_fixed_32_32_t. */
typedef int64_t xFixed_32_32;
#endif
