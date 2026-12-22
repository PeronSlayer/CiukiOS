/* Bounded native BO allocation for xf86fbman's explicitly linear interval.
 * Units/records are the pinned server's pixels and FBLinearRec. The native
 * presenter has no movable/evictable X pixmaps. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include "xf86fbman.h"
#include <limits.h>
struct xddx_linear { FBLinear record; struct xddx_linear *next; };
struct xddx_area { FBArea record; FBLinearPtr storage; struct xddx_area *next; };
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
int xddx_fbman_hold(struct xddx *p, const void *identity)
{
    if (!p || p != xddx_current || !identity) return -22;
    if (p->framebuffer_owner || p->scanout_owner || p->allocator_callbacks || p->mapping_callbacks) return -16;
    bool found = false;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; ++i)
        if (p->current == &p->screens[i]) found = true;
    if (!found || p->state != XDDX_ACTIVE || p->fault || !p->current->open ||
        !p->current->scrn || p->current->scrn->pScreen != &p->current->screen) return -13;
    /* No eviction/sync callbacks while preparing a native record. The
     * physical owner still supplies the exact retained VRAM/MMIO resources.
     * Check every cached screen, not just the currently active one. */
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; ++i) {
        const struct xddx_screen *s = &p->screens[i];
        if (s->linears || s->areas || s->mono_pattern || s->mono_original_valid || s->exa) return -16;
    }
    p->framebuffer_owner = identity;
    return 0;
}
int xddx_fbman_release(struct xddx *p, const void *identity)
{
    if (!p || p != xddx_current || !identity) return -22;
    if (p->framebuffer_owner != identity) return -13;
    /* Cleanup authority survives admission/generation loss. The physical
     * caller has already proved completion and detached every native user. */
    p->framebuffer_owner = NULL;
    return 0;
}
int xddx_scanout_hold(struct xddx *p, const void *identity)
{
    if (!p || p != xddx_current || !identity) return -22;
    if (p->framebuffer_owner || p->scanout_owner || p->allocator_callbacks ||
        p->mapping_callbacks || p->event_dispatch) return -16;
    if (p->state != XDDX_ACTIVE || p->fault || p->engine_timeouts ||
        !p->current || !p->current->open || !p->current->scrn ||
        !p->current->scrn->vtSema) return -13;
    p->scanout_owner = identity;
    return 0;
}
int xddx_scanout_release(struct xddx *p, const void *identity)
{
    if (!p || p != xddx_current || !identity) return -22;
    if (p->mapping_callbacks || p->event_dispatch) return -16;
    if (p->scanout_owner != identity) return -13;
    /* Caller has withdrawn every CPU publication. A fault is not a veto
     * on dropping this reference; normal close still needs its idle proof. */
    p->scanout_owner = NULL;
    return 0;
}
Bool xf86InitFBManagerLinear(ScreenPtr pScreen,int offset,int size)
{
    struct xddx_screen *s=screen(pScreen);
    struct xddx *p=xddx_current;
    /* OpenChrome initializes its BO manager before fbScreenInit publishes
     * the root pixels. Its retained PCI maps live in the multi-aperture
     * ledger, not the legacy fb_map slot. Only the bound framebuffer BAR
     * proves the interval; another register or unrelated WC map cannot. */
    uint64_t bytes=p ? p->fb_bytes : 0;
    bool mapped=p && p->fb_map;
    if (p && p->sv->physical_read) {
        bool found=false;
        for (unsigned i=0;i<32;i++)
            if (p->maps[i].address && p->maps[i].kind==XDDX_MAP_FRAMEBUFFER &&
                p->maps[i].physical==p->pci.bar0) {
                if (found) return FALSE;
                found=true; mapped=true; bytes=p->maps[i].bytes;
            }
    }
    if (!s || p->framebuffer_owner || s->linears || offset < 0 || size <= 0 || offset > INT_MAX-size ||
        s->scrn->bitsPerPixel < 8 || s->scrn->bitsPerPixel > 32 || (s->scrn->bitsPerPixel & 7) ||
        !mapped || (uint64_t)(offset+size)*(s->scrn->bitsPerPixel/8) > bytes) return FALSE;
    s->linear_start=offset;s->linear_end=offset+size;
    return TRUE;
}
FBLinearPtr xf86AllocateOffscreenLinear(ScreenPtr pScreen,int length,int granularity,
                                       MoveLinearCallbackProcPtr moveCB,RemoveLinearCallbackProcPtr removeCB,pointer privData)
{
    struct xddx_screen *s=screen(pScreen);
    if (!s || xddx_current->framebuffer_owner || length <= 0 || granularity < 0 || s->linear_end <= s->linear_start) return NULL;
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
/* fx-i740 round 3: the first framebuffer byte past every linear (and so every
 * area and the borrowed mono pattern, which live in linears) of the port's
 * screens; 0 when none. Read-only, existing display reservation held. A 3D
 * session of the same owner places its planes at or above it. */
uint32_t xddx_fbman_end(const struct xddx *p)
{
    return xddx_fbman_end_except(p, NULL);
}
/* fx-gpuedges E1: the same end without one area's storage (an i740 resident
 * band the 3D OPEN retires through the presenter's prepare step before it
 * places its planes). An area that is not this port's counts as none. */
uint32_t xddx_fbman_end_except(const struct xddx *p, const FBArea *skip)
{
    uint64_t end = 0;
    if (!p) return 0;
    for (unsigned i = 0; i < XDDX_MAX_SCREENS; ++i) {
        const struct xddx_screen *s = &p->screens[i];
        unsigned cpp = s->scrn && s->scrn->bitsPerPixel >= 8 ? (unsigned)s->scrn->bitsPerPixel / 8u : 0;
        const FBLinear *skipped = NULL;
        for (const struct xddx_area *a = s->areas; a && skip; a = a->next)
            if (&a->record == skip) skipped = a->storage;
        for (const struct xddx_linear *n = s->linears; n && cpp; n = n->next) {
            if (&n->record == skipped) continue;
            uint64_t e = ((uint64_t)(unsigned)n->record.offset + (unsigned)n->record.size) * cpp;
            if (e > end) end = e;
        }
    }
    return end > UINT32_MAX ? UINT32_MAX : (uint32_t)end;
}
void xf86FreeOffscreenLinear(FBLinearPtr area)
{
    if (!area || !xddx_current || xddx_current->framebuffer_owner) return;
    for(unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
        struct xddx_linear **at=&xddx_current->screens[i].linears;
        for(;*at;at=&(*at)->next) if (&(*at)->record==area) {
            struct xddx_linear *node=*at;*at=node->next;xfree(node);return;
        }
    }
}
Bool xf86ResizeOffscreenLinear(FBLinearPtr area,int size)
{
    if (!area || size <= 0 || !xddx_current || xddx_current->framebuffer_owner) return FALSE;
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
    if (!s || xddx_current->framebuffer_owner || !size || granularity < 0 || s->linear_end <= s->linear_start) return FALSE;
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
    if (!s || (xddx_current && xddx_current->framebuffer_owner)) return;
    while(s->areas) {struct xddx_area *n=s->areas;s->areas=n->next;xfree(n);}
    s->mono_pattern=NULL;
    s->mono_original_valid=false;
    while(s->linears) { struct xddx_linear *n=s->linears;s->linears=n->next;xfree(n); }
    s->linear_start=s->linear_end=0;
}

/* A framebuffer may be a separate mapping in the checked PCI profile.
 * Validate the actual borrowed FB pixmap pointer, never infer storage from
 * dimensions or from the first MMIO mapping. */
static unsigned char *framebuffer(struct xddx_screen *s,uint64_t *bytes)
{
    struct xddx *p=xddx_current;
    unsigned char *bits=s->screen.pixmap.devPrivate.ptr;
    uintptr_t address=(uintptr_t)bits;
    if(!bits || !p)return NULL;
    if(!p->sv->physical_read) {
        uintptr_t base=(uintptr_t)p->fb_map;
        if(!base || address<base || address-base>=p->fb_bytes)return NULL;
        *bytes=p->fb_bytes-(address-base);return bits;
    }
    for(unsigned i=0;i<32;i++) {
        uintptr_t base=(uintptr_t)p->maps[i].address;
        if(base && p->maps[i].kind==XDDX_MAP_FRAMEBUFFER && address>=base && address-base<p->maps[i].bytes) {
            *bytes=p->maps[i].bytes-(address-base);return bits;
        }
    }
    return NULL;
}
static bool area_pool(struct xddx_screen *s)
{
    if(!s || !xddx_current || xddx_current->framebuffer_owner || !xddx_driver_offscreen())return false;
    int pitch=s->scrn->displayWidth,bpp=s->scrn->bitsPerPixel;
    int top=s->scrn->virtualY>s->offscreen.y1?s->scrn->virtualY:s->offscreen.y1;
    int end=s->offscreen.y2;
    uint64_t bytes=0;
    if(pitch<=0 || pitch>32767 || bpp<8 || bpp>32 || (bpp&7) ||
       s->offscreen.x1!=0 || s->offscreen.x2!=pitch || top<0 || end<=top ||
       end>INT_MAX/pitch || !framebuffer(s,&bytes) || (uint64_t)end*pitch*(bpp/8)>bytes)return false;
    if(!s->linear_end) {s->linear_start=top*pitch;s->linear_end=end*pitch;}
    return s->linear_start>=top*pitch && s->linear_end<=end*pitch;
}
FBAreaPtr xf86AllocateOffscreenArea(ScreenPtr p,int w,int h,int granularity,
    MoveAreaCallbackProcPtr move,RemoveAreaCallbackProcPtr remove,pointer priv)
{
    struct xddx_screen *s=screen(p);
    if(!area_pool(s) || w<=0 || h<=0 || w>s->scrn->displayWidth || granularity<0 ||
       h>INT_MAX/s->scrn->displayWidth)return NULL;
    struct xddx_area *node=xcalloc(1,sizeof(*node));
    if(!node)return NULL;
    node->storage=xf86AllocateOffscreenLinear(p,h*s->scrn->displayWidth,s->scrn->displayWidth,NULL,NULL,NULL);
    if(!node->storage){xfree(node);return NULL;}
    int y=node->storage->offset/s->scrn->displayWidth;
    node->record=(FBArea){.pScreen=p,.box={0,(short)y,(short)w,(short)(y+h)},.granularity=granularity,
        .MoveAreaCallback=move,.RemoveAreaCallback=remove,.devPrivate={.ptr=priv}};
    node->next=s->areas;s->areas=node;return &node->record;
}
void xf86FreeOffscreenArea(FBAreaPtr area)
{
    if(!area || !xddx_current || xddx_current->framebuffer_owner)return;
    for(unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
        struct xddx_screen *s=&xddx_current->screens[i];
        struct xddx_area **at=&s->areas;
        for(;*at;at=&(*at)->next)if(&(*at)->record==area) {
            struct xddx_area *node=*at;*at=node->next;
            if(s->mono_pattern==area) {s->mono_pattern=NULL;s->mono_original_valid=false;}
            xf86FreeOffscreenLinear(node->storage);xfree(node);return;
        }
    }
}
Bool xf86ResizeOffscreenArea(FBAreaPtr area,int w,int h)
{
    if(!area || !xddx_current || xddx_current->framebuffer_owner)return FALSE;
    for(unsigned i=0;i<XDDX_MAX_SCREENS;i++) {
        struct xddx_screen *s=&xddx_current->screens[i];
        for(struct xddx_area *n=s->areas;n;n=n->next)if(&n->record==area) {
            int pitch=s->scrn->displayWidth;
            if(w<=0 || h<=0 || w>pitch || h>INT_MAX/pitch ||
               !xf86ResizeOffscreenLinear(n->storage,h*pitch))return FALSE;
            n->record.box.x2=(short)w;n->record.box.y2=(short)(n->record.box.y1+h);return TRUE;
        }
    }
    return FALSE;
}
Bool xf86QueryLargestOffscreenArea(ScreenPtr p,int *w,int *h,int granularity,int preferences,int priority)
{
    if(w)*w=0;if(h)*h=0;
    struct xddx_screen *s=screen(p);int pixels=0;
    if(!w || !h || granularity<0 || !area_pool(s) ||
       !xf86QueryLargestOffscreenLinear(p,&pixels,s->scrn->displayWidth,priority))return FALSE;
    *h=pixels/s->scrn->displayWidth;*w=*h?s->scrn->displayWidth:0;return TRUE;
}
/* XAA's framebuffer-cached mono pattern, in the native presenter's pinned
 * cache. Screen-origin callbacks consume the original eight bytes. */
int xddx_fbman_pattern(struct xddx_screen *s,const uint8_t rows[8],int *x,int *y)
{
    if(!s || !rows || !x || !y || !area_pool(s))return -95;
    uint64_t bytes=0;unsigned char *bits=framebuffer(s,&bytes);
    if(!bits)return -5;
    if(!s->mono_pattern)s->mono_pattern=xf86AllocateOffscreenArea(&s->screen,8,1,8,NULL,NULL,NULL);
    if(!s->mono_pattern)return -12;
    uint64_t offset=((uint64_t)s->mono_pattern->box.y1*s->scrn->displayWidth+s->mono_pattern->box.x1)*(s->scrn->bitsPerPixel/8);
    if(offset>bytes || bytes-offset<8)return -5;
    if(!s->mono_original_valid) {
        for(unsigned i=0;i<8;i++)s->mono_original[i]=((volatile unsigned char *)bits)[offset+i];
        s->mono_original_valid=true;
    }
    for(unsigned i=0;i<8;i++)bits[offset+i]=rows[i];
    *x=s->mono_pattern->box.x1;*y=s->mono_pattern->box.y1;return 0;
}
int xddx_fbman_restore_pattern(struct xddx_screen *s)
{
    if(!s || !xddx_current || xddx_current->fault)return -5;
    if(xddx_current->framebuffer_owner)return -16;
    if(!s->mono_original_valid)return 0;
    uint64_t bytes=0;
    volatile unsigned char *bits=framebuffer(s,&bytes);
    if(!bits || !s->mono_pattern || s->scrn->displayWidth<=0)return -5;
    uint64_t offset=((uint64_t)s->mono_pattern->box.y1*s->scrn->displayWidth+s->mono_pattern->box.x1)*(s->scrn->bitsPerPixel/8);
    if(offset>bytes || bytes-offset<8)return -5;
    for(unsigned i=0;i<8;i++)bits[offset+i]=s->mono_original[i];
    for(unsigned i=0;i<8;i++)if(bits[offset+i]!=s->mono_original[i])return -5;
    s->mono_original_valid=false;
    return 0;
}
