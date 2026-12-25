/* Checked native GC slice over pinned FB clipping. SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_GC_H
#define CIUKI_XDDX_GC_H
#include "xddx_fb.h"
#define XDDX_GC_MAX_BATCH 65536
#define XDDX_GC_CLIP_MASK (1UL << 19) /* X11 GCClipMask */
#define fbGetCompositeClip(gc) ((gc)->pCompositeClip)
/* The caller lends a GC and its patterns/composite clip synchronously.
 * NULL composite clip means the pixmap bounds. No GC/pattern/region is
 * changed or retained for borrowed GCs; managed scratch GCs rebuild their
 * owned composite clip. Only pixmaps are supported; no partial GCOps table
 * is installed. Rectangle and span semantics follow the original FB API.
 * Preflight/OOM errors precede all writes. Mid-batch access errors stop
 * immediately; earlier boxes may have been drawn. */
int xddx_gc_fill_rects(PixmapPtr, const GC *, int, const xRectangle *);
int xddx_gc_fill_spans(PixmapPtr, const GC *, int, const DDXPointRec *, const int *, int sorted);
/* Private native scratch records. Patterns/font/dash remain borrowed.
 * Set/copy clone a borrowed region; NULL means no clip, empty stays empty.
 * Only these managed objects are accepted by set/copy/destroy. */
GCPtr xddx_gc_create(ScreenPtr, int depth);
int xddx_gc_set_clip(GCPtr, const RegionRec *);
/* Borrow the bitmap synchronously and snapshot its bits as a region.
 * NULL clears the clip; failure preserves client/composite clip state. */
int xddx_gc_set_clip_bitmap(GCPtr, PixmapPtr);
int xddx_gc_set_clip_rects(GCPtr, int count, const xRectangle *, int ordering);
int xddx_gc_copy_clip(GCPtr dst, GCPtr src);
int xddx_gc_destroy(GCPtr);
/* The record only, after FreeGC ran the GC's own funcs (gcstate.c). */
int xddx_gc_release(GCPtr);
void xddx_gc_screen_fini(ScreenPtr);
int xddx_gc_prepare(PixmapPtr, const GC *);
int xddx_gc_raw_composite(GCPtr, DrawablePtr);
void miDestroyGC(GCPtr);
void miDestroyClip(GCPtr);
void fbPolyFillRect(DrawablePtr, GCPtr, int, xRectangle *);
void fbFillSpans(DrawablePtr, GCPtr, int, DDXPointPtr, int *, int);
/* Internal entry points of the separate generated translation units. */
int xddx_gc_raw_fbPolyFillRect(DrawablePtr, GCPtr, int, xRectangle *);
int xddx_gc_raw_fbFillSpans(DrawablePtr, GCPtr, int, DDXPointPtr, int *, int);
int xddx_gc_fill_box(DrawablePtr, GCPtr, int, int, int, int);
#endif
