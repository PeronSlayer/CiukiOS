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
#define FB_MASK 31
#define FB_SHIFT 5
typedef uint32_t FbBits;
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
#endif
