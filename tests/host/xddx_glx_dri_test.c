/* Per-client GLX lifetime and callback refusal oracles. SPDX-License-Identifier: MIT */
#include "xddx_glx_dri.h"
#include "xddx_dri.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
bool xddx_glx_remote_screen_busy(ScreenPtr s) { (void)s; return false; }
unsigned xddx_glx_remote_references(uint32_t lo, uint32_t hi) { (void)lo; (void)hi; return 0; }
struct xddx *xddx_current;
unsigned long serverGeneration = 1;
static ClientRec clients[2];
ClientPtr serverClient = &clients[0];
static unsigned allocated, contexts, draws, objects, swaps, creates;
static int fail_core, refuse;
static Bool capable = TRUE;
static Bool window_live = TRUE;
static uint64_t epoch;
static XID serial;
static WindowRec window;
static void *last_created;
void *xddx_alloc(unsigned long bytes, int zero) { (void)zero; void *p = calloc(1, bytes); if (p) allocated++; return p; }
void xfree(void *p) { if (p) { assert(allocated); allocated--; free(p); } }
Bool xddx_client_active(ClientPtr c) { return c == &clients[0] || c == &clients[1]; }
Bool xddx_client_closing(ClientPtr c) { (void)c; return FALSE; }
uint64_t xddx_client_generation(unsigned i) { return epoch + i + 1; }
XID FakeClientID(int i) { assert(i == 0); return ++serial; }
Bool DRIQueryDirectRenderingCapable(ScreenPtr s, Bool *out) { (void)s; *out = capable; return TRUE; }
Bool DRICreateContext(ScreenPtr s, VisualPtr v, XID id, drm_context_t *hw)
{ assert(s && v && id); contexts++; *hw = contexts; return TRUE; }
Bool DRIDestroyContext(ScreenPtr s, XID id) { assert(s && id && contexts); contexts--; return TRUE; }
Bool DRICreateDrawable(ScreenPtr s, ClientPtr c, DrawablePtr d, drm_drawable_t *hw)
{ assert(s && c == serverClient && d == &window.drawable); draws++; *hw = draws; return TRUE; }
Bool DRIDestroyDrawable(ScreenPtr s, ClientPtr c, DrawablePtr d)
{ assert(s && c == serverClient && d == &window.drawable && draws); draws--; return TRUE; }
int dixLookupDrawable(DrawablePtr *out, XID id, ClientPtr c, Mask type, Mask access)
{ (void)c; (void)type; (void)access; *out = window_live && id == window.drawable.id ? &window.drawable : NULL; return *out ? Success : 9 /* BadDrawable */; }
WindowPtr xddx_legacy_lookup(XID id, ClientPtr c) { (void)c; return window_live && id == window.drawable.id ? &window : NULL; }
static void *create_context(void *ctx, unsigned hw, void *share)
{ (void)ctx; (void)share; assert(hw); creates++; if (fail_core) return NULL; objects++; return last_created = malloc(1); }
static int destroy_context(void *ctx, void *p) { (void)ctx; if (refuse) return -EBUSY; assert(p && objects); free(p); objects--; return 0; }
static void *create_drawable(void *ctx, unsigned hw) { return create_context(ctx, hw, NULL); }
static int bind(void *ctx, void *c, void *d, void *r) { (void)ctx; assert(c && d && r); return refuse ? -EAGAIN : 0; }
static int unbind(void *ctx, void *c) { (void)ctx; assert(c); return refuse ? -EBUSY : 0; }
static int swap(void *ctx, void *d) { (void)ctx; assert(d); swaps++; return refuse ? -ENOMEM : 0; }
int main(void)
{
    struct xddx *p = calloc(1, sizeof(*p)); assert(p); xddx_current = p;
    clients[0].index = 1; clients[1].index = 2;
    ScreenPtr s = &p->screens[0].screen;
    VisualRec visual = {.vid = 42}; s->numVisuals = 1; s->visuals = &visual;
    __GLXvisualConfig config = {.vid = 42};
    p->glx[0] = (xddx_glx_screen){.pGlxVisual = &config, .numVisuals = 1, .generation = 1};
    window.drawable = (DrawableRec){.id = 7, .pScreen = s, .type = DRAWABLE_WINDOW};
    const struct xddx_glx_core core = {&serial, create_context, destroy_context, create_drawable,
        destroy_context, bind, unbind, swap};
    struct xddx_glx_context *a = NULL, *b = NULL;
    struct xddx_glx_drawable *d = NULL;
    capable = FALSE;
    assert(xddx_glx_context_create(s, &clients[0], 42, &core, NULL, &a) == -EOPNOTSUPP);
    assert(xddx_glx_drawable_create(s, &clients[0], &window.drawable, &core, &d) == -EOPNOTSUPP);
    assert(!allocated && !contexts && !draws);
    capable = TRUE;
    fail_core = 1;
    assert(xddx_glx_context_create(s, &clients[0], 42, &core, NULL, &a) == -ENOMEM && !a && !contexts && !allocated);
    assert(xddx_glx_drawable_create(s, &clients[0], &window.drawable, &core, &d) == -ENOMEM && !d && !draws && !allocated);
    fail_core = 0;
    assert(!xddx_glx_context_create(s, &clients[0], 42, &core, NULL, &a));
    assert(xddx_glx_context_create(s, &clients[1], 42, &core, a, &b) == -EACCES && !b);
    struct xddx_glx_core other = core; other.ctx = &epoch;
    assert(xddx_glx_context_create(s, &clients[0], 42, &other, a, &b) == -EACCES && !b);
    assert(!xddx_glx_context_create(s, &clients[0], 42, &core, a, &b));
    assert(!xddx_glx_drawable_create(s, &clients[0], &window.drawable, &core, &d));
    uint32_t module_ctx = (uint32_t)(uintptr_t)&serial, module_fn = (uint32_t)(uintptr_t)create_context;
    assert(module_ctx != UINT32_MAX && module_fn != UINT32_MAX);
    assert(xddx_glx_references(module_ctx, module_ctx + 1) == 3);
    assert(xddx_glx_references(module_fn, module_fn + 1) == 3);
    const void *callbacks[] = {destroy_context, create_drawable, bind, unbind, swap};
    for (unsigned i = 0; i < sizeof(callbacks) / sizeof(*callbacks); i++) {
        uint32_t at = (uint32_t)(uintptr_t)callbacks[i];
        assert(at != UINT32_MAX && xddx_glx_references(at, at + 1) == (i ? 3u : 6u));
    }
    uint32_t module_object = (uint32_t)(uintptr_t)last_created;
    assert(module_object != UINT32_MAX && xddx_glx_references(module_object, module_object + 1) == 1);
    assert(xddx_glx_make_current(&clients[1], a, d, d) == -EACCES);
    assert(!xddx_glx_make_current(&clients[0], a, d, d));
    assert(xddx_glx_drawable_destroy(&clients[0], d) == -EBUSY);
    assert(!xddx_glx_swap(&clients[0], d) && swaps == 1 && xddx_glx_screen_busy(s));
    epoch = 100;
    assert(xddx_glx_swap(&clients[0], d) == -EACCES && swaps == 1);
    assert(xddx_glx_context_destroy(&clients[0], a) == -EACCES);
    epoch = 0;
    window_live = FALSE;
    assert(xddx_glx_swap(&clients[0], d) == -ENODEV && swaps == 1);
    assert(xddx_glx_make_current(&clients[0], a, d, d) == -ENODEV);
    window_live = TRUE;
    refuse = 1;
    assert(xddx_glx_make_current(&clients[0], a, d, d) == -EAGAIN);
    assert(xddx_glx_lose_current(&clients[0], a) == -EBUSY);
    assert(xddx_glx_drawable_destroy(&clients[0], d) == -EBUSY);
    assert(xddx_glx_swap(&clients[0], d) == -ENOMEM);
    assert(xddx_glx_client_close(&clients[0]) == -EBUSY && objects == 3 && contexts == 2 && draws == 1);
    assert(xddx_glx_references(module_ctx, module_ctx + 1) == 3);
    assert(xddx_glx_references(module_fn, module_fn + 1) == 3);
    refuse = 0;
    assert(!xddx_glx_client_close(&clients[0]) && !objects && !contexts && !draws && !allocated);
    assert(!xddx_glx_references(module_ctx, module_ctx + 1));
    assert(!xddx_glx_references(module_fn, module_fn + 1));
    assert(!xddx_glx_references(module_object, module_object + 1));
    assert(xddx_glx_context_destroy(&clients[0], a) == -EACCES);
    assert(!xddx_glx_screen_busy(s) && creates == 5);
    xddx_current = NULL; free(p);
    puts("PASS R7 GLX: per-client context/drawable, share ownership, rollback, binding, swap, refused close and disconnect");
}
