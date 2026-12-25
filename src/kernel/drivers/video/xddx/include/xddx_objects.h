/* Shared native CPU pixmap/private lifetime, pinned X server 1.7.7.
 * SPDX-License-Identifier: MIT */
#ifndef XDDX_OBJECTS_H
#define XDDX_OBJECTS_H
#include "xddx.h"
#include "native_privates.h"
#include "native_callbacks.h"
#include <string.h>
#define _X_INLINE inline
#define DRAWABLE_PIXMAP 1
#define NullPixmap ((PixmapPtr)0)
#include "native_fbbits.h"
#define NEXT_SERIAL_NUMBER xddx_next_serial()
#define BitsPerPixel(depth) xddx_bits_per_pixel(depth)
Bool AddCallback(CallbackListPtr *, CallbackProcPtr, pointer);
Bool DeleteCallback(CallbackListPtr *, CallbackProcPtr, pointer);
void CallCallbacks(CallbackListPtr *, pointer);
void DeleteCallbackList(CallbackListPtr *);
void InitCallbackManager(void);
void *xddx_global_alloc(unsigned long, int);
void *xddx_global_realloc(void *, unsigned long);
unsigned long xddx_next_serial(void);
int xddx_bits_per_pixel(int);
PixmapPtr AllocatePixmap(ScreenPtr, int);
PixmapPtr fbCreatePixmapBpp(ScreenPtr, int, int, int, int, unsigned);
PixmapPtr fbCreatePixmap(ScreenPtr, int, int, int, unsigned);
Bool fbDestroyPixmap(PixmapPtr);
Bool miModifyPixmapHeader(PixmapPtr, int, int, int, int, int, pointer);
PixmapPtr GetScratchPixmapHeader(ScreenPtr, int, int, int, int, int, pointer);
void FreeScratchPixmapHeader(PixmapPtr);
Bool CreateScratchPixmapsForScreen(int);
void FreeScratchPixmapsForScreen(int);
void xddx_objects_screen_fini(ScreenPtr);
void xddx_objects_reset(void);
Bool xddx_pixmap_track(PixmapPtr, ScreenPtr);
Bool xddx_pixmap_untrack(PixmapPtr);
Bool xddx_pixmap_tracked(PixmapPtr);
pointer xddx_lookup_private(PrivateRec **, const DevPrivateKey);
Bool xddx_bind_pixmap_driver_private(PixmapPtr, pointer);
Bool xddx_exa_storage_init(ScreenPtr);
Bool xddx_exa_storage_fini(ScreenPtr);
void xddx_exa_screen_private_fini(ScreenPtr);
/* render.c (fx-r300 continuation 20): the Render private's teardown and
 * the release of filter.c's names with the heap; weak for the harnesses
 * that do not link the picture layer. */
void xddx_render_screen_fini(ScreenPtr) __attribute__((weak));
void xddx_render_release(void) __attribute__((weak));
Bool xddx_exa_usable(ScreenPtr);
Bool exaPixmapIsOffscreen(PixmapPtr);
Bool exaDrawableIsOffscreen(DrawablePtr);
void exaMoveInPixmap(PixmapPtr);
void exaMoveOutPixmap(PixmapPtr);
Bool xddx_exa_prepare_access(PixmapPtr, int);
void exaPrepareAccess(DrawablePtr, int);
void exaFinishAccess(DrawablePtr, int);
Bool xddx_exa_gpu_ready(PixmapPtr);
Bool xddx_exa_access_active(ScreenPtr);
Bool xddx_exa_managed_pixmap(PixmapPtr);
Bool xddx_exa_access_pinned(PixmapPtr);
void DRI2CloseScreen(ScreenPtr);
void xddx_dri2_invalidate(ScreenPtr);
#endif
