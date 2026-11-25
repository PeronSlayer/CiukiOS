/* Bounded native BO allocation for xf86fbman's explicitly linear interval.
 * Units/records are the pinned server's pixels and FBLinearRec. The native
 * presenter has no movable/evictable X pixmaps. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86fbman.h"
#include <limits.h>
struct xddx_linear { FBLinear record; struct xddx_linear *next; };
static struct xddx_screen *screen(ScreenPtr p)
{
    if (!p || p->myNum < 0 || p->myNum >= MAXSCREENS) return NULL;
    struct xddx_screen *s = xddx_screen(xf86Screens[p->myNum]);
    return s && &s->screen == p ? s : NULL;
}
static int aligned(int offset,int granularity)
{
    if (granularity <= 1) return offset;
    int rem=offset%granularity, add=rem ? granularity-rem : 0;
    return offset > INT_MAX-add ? INT_MAX : offset+add;
}
Bool xf86InitFBManagerLinear(ScreenPtr pScreen,int offset,int size)
{
    struct xddx_screen *s=screen(pScreen);
    struct xddx *p=xddx_current;
    if (!s || s->linears || offset < 0 || size <= 0 || offset > INT_MAX-size ||
        s->scrn->bitsPerPixel < 8 || s->scrn->bitsPerPixel > 32 || (s->scrn->bitsPerPixel & 7) ||
        !p->fb_map || (uint64_t)(offset+size)*(s->scrn->bitsPerPixel/8) > p->fb_bytes) return FALSE;
    s->linear_start=offset;s->linear_end=offset+size;
    return TRUE;
}
FBLinearPtr xf86AllocateOffscreenLinear(ScreenPtr pScreen,int length,int granularity,
                                       MoveLinearCallbackProcPtr moveCB,RemoveLinearCallbackProcPtr removeCB,pointer privData)
{
    struct xddx_screen *s=screen(pScreen);
    if (!s || length <= 0 || granularity < 0 || s->linear_end <= s->linear_start) return NULL;
    int offset=aligned(s->linear_start,granularity);
    struct xddx_linear **at=&s->linears;
    while (*at) {
        if (offset <= (*at)->record.offset && length <= (*at)->record.offset-offset) break;
        offset=aligned((*at)->record.offset+(*at)->record.size,granularity);
        at=&(*at)->next;
    }
    if (offset > s->linear_end || length > s->linear_end-offset) return NULL;
    struct xddx_linear *node=xcalloc(1,sizeof(*node));
    if (!node) return NULL;
    node->record=(FBLinear){.pScreen=pScreen,.size=length,.offset=offset,.granularity=granularity,
        .MoveLinearCallback=moveCB,.RemoveLinearCallback=removeCB,.devPrivate={.ptr=privData}};
    node->next=*at;*at=node;
    return &node->record;
}
void xf86FreeOffscreenLinear(FBLinearPtr area)
{
    if (!area || !xddx_current) return;
    for(unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
        struct xddx_linear **at=&xddx_current->screens[i].linears;
        for(;*at;at=&(*at)->next) if (&(*at)->record==area) {
            struct xddx_linear *node=*at;*at=node->next;xfree(node);return;
        }
    }
}
Bool xf86ResizeOffscreenLinear(FBLinearPtr area,int size)
{
    if (!area || size <= 0 || !xddx_current) return FALSE;
    for(unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
        struct xddx_screen *s=&xddx_current->screens[i];
        for(struct xddx_linear *n=s->linears;n;n=n->next) if (&n->record==area) {
            int end=n->next ? n->next->record.offset : s->linear_end;
            if (size > end-n->record.offset) return FALSE;
            n->record.size=size;return TRUE;
        }
    }
    return FALSE;
}
Bool xf86QueryLargestOffscreenLinear(ScreenPtr pScreen,int *size,int granularity,int priority)
{
    (void)priority;
    if (size) *size=0;
    struct xddx_screen *s=screen(pScreen);
    if (!s || !size || granularity < 0 || s->linear_end <= s->linear_start) return FALSE;
    int offset=aligned(s->linear_start,granularity),best=0;
    for(struct xddx_linear *n=s->linears;n;n=n->next) {
        if (n->record.offset-offset>best)best=n->record.offset-offset;
        offset=aligned(n->record.offset+n->record.size,granularity);
    }
    if (s->linear_end-offset>best)best=s->linear_end-offset;
    *size=best;return TRUE;
}
void xddx_fbman_fini(struct xddx_screen *s)
{
    while(s->linears) { struct xddx_linear *n=s->linears;s->linears=n->next;xfree(n); }
    s->linear_start=s->linear_end=0;
}
