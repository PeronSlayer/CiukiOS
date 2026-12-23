/* Pinned CRTC cursor algorithms through native retained-image callbacks. SPDX-License-Identifier: MIT */
#define ARGB_CURSOR 1
#include "xddx.h"
#include "randrstr.h"
#include "xf86Crtc.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct xddx instance;
static unsigned live, allocations, refuse, calls, fail_call, shown[2], hidden[2], loaded[2], colours[2];
static int positions[2][2];
static CARD8 mono_received[1024];
static CARD32 argb_received[2][4096];
static void *allocate(void *ctx, unsigned long bytes)
{ (void)ctx; if (++allocations == refuse) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *ptr, unsigned long bytes)
{ (void)ctx; (void)bytes; assert(ptr && live); live--; free(ptr); }
static const struct xddx_services sv = {.alloc = allocate, .free = release};
static unsigned head(xf86CrtcPtr c) { return (unsigned)(uintptr_t)c->driver_private; }
static void event(void) { if (++calls == fail_call) instance.fault = "injected"; }
static void show(xf86CrtcPtr c) { event(); shown[head(c)]++; }
static void hide(xf86CrtcPtr c) { event(); hidden[head(c)]++; }
static void pos(xf86CrtcPtr c, int x, int y)
{ event(); positions[head(c)][0] = x; positions[head(c)][1] = y; }
static void load_mono(xf86CrtcPtr c, CARD8 *image)
{ event(); assert(head(c) == 0); loaded[0]++; memcpy(mono_received, image, sizeof(mono_received)); }
static void load_argb(xf86CrtcPtr c, CARD32 *image)
{ event(); loaded[head(c)]++; memcpy(argb_received[head(c)], image, sizeof(argb_received[0])); }
static void set_colours(xf86CrtcPtr c, int bg, int fg)
{ event(); assert(head(c) == 0 && bg == 0x112233 && fg == 0x445566); colours[0]++; }
static const xf86CrtcFuncsRec mono_ops = {.show_cursor = show, .hide_cursor = hide, .set_cursor_position = pos,
    .load_cursor_image = load_mono, .load_cursor_argb = load_argb, .set_cursor_colors = set_colours};
static const xf86CrtcFuncsRec argb_ops = {.show_cursor = show, .hide_cursor = hide, .set_cursor_position = pos,
    .load_cursor_argb = load_argb};
int main(void)
{
    static const xf86CrtcConfigFuncsRec config_funcs = {0};
    instance.sv = &sv; xddx_current = &instance;
    DevUnion privates[XDDX_SCRN_PRIVATES] = {0}; ScreenRec screen = {0};
    ScrnInfoRec scrn = {.privates = privates, .pScreen = &screen, .vtSema = TRUE};
    xf86Screens[0] = &scrn; instance.screens[0].scrn = &scrn;
    xf86CrtcConfigInit(&scrn, &config_funcs); xf86CrtcConfigPtr cfg = XF86_CRTC_CONFIG_PTR(&scrn);
    xf86CrtcPtr a = xf86CrtcCreate(&scrn, &mono_ops), b = xf86CrtcCreate(&scrn, &argb_ops); assert(a && b);
    a->enabled = b->enabled = TRUE; a->mode.HDisplay = b->mode.HDisplay = 800;
    a->mode.VDisplay = b->mode.VDisplay = 600; b->x = 800; b->driver_private = (void *)1;
    int flags = HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_1 | HARDWARE_CURSOR_ARGB;
    unsigned held = live;
    for (unsigned fail = 1; fail <= 4; fail++) {
        refuse = allocations + fail; assert(!xf86_cursors_init(&screen, 64, 64, flags)); refuse = 0;
        assert(live == held && !cfg->cursor_info && !cfg->cursor_image && !instance.crtc_cursors && !instance.screens[0].cursor);
    }
    /* Registration precedes VT entry in nouveau ScreenInit. Keep the
     * runtime callbacks blocked even after that registration succeeds. */
    scrn.vtSema = FALSE;
    assert(xf86_cursors_init(&screen, 64, 64, flags));
    unsigned pre_vt_calls = calls;
    CARD8 pre_vt_image[1024] = {0};
    cfg->cursor_info->ShowCursor(&scrn);
    cfg->cursor_info->LoadCursorImage(&scrn, pre_vt_image);
    cfg->cursor_info->SetCursorPosition(&scrn, 1, 1);
    xf86_reload_cursors(&screen);
    assert(calls == pre_vt_calls);
    scrn.vtSema = TRUE;
    xf86_cursors_fini(&screen);
    assert(live == held && !cfg->cursor_info && !cfg->cursor_image && !instance.crtc_cursors);
    /* xorg-server 1.7.7 xf86_cursors_init registers only: allowed before
     * the driver holds the VT (xf86-video-intel 2.21.15 I830ScreenInit),
     * reaching no CRTC hook then or at its release. */
    scrn.vtSema = FALSE; calls = 0;
    assert(xf86_cursors_init(&screen, 64, 64, flags) && cfg->cursor_info && instance.crtc_cursors);
    xf86_cursors_fini(&screen); scrn.vtSema = TRUE;
    assert(!calls && live == held && !cfg->cursor_info && !cfg->cursor_image && !instance.crtc_cursors &&
           !instance.screens[0].cursor);
    assert(!xf86_cursors_init(&screen, 65, 64, flags));
    a->rotation = RR_Rotate_90 | RR_Rotate_0; assert(!xf86_cursors_init(&screen, 64, 64, flags)); a->rotation = RR_Rotate_0;
    assert(xf86_cursors_init(&screen, 64, 64, flags));
    xf86CursorInfoPtr info = cfg->cursor_info;
    assert(info && instance.screens[0].cursor == info && info->UseHWCursor && info->UseHWCursorARGB);
    /* fx-chromeh6 part 6 (review r1 finding 20): a hotspot off the origin and
     * unequal on the two axes, so swapped or ignored fields fail */
    XddxCursorBits probe_bits = {.width=64,.height=64,.xhot=3,.yhot=5};
    struct _CursorStub probe = {.bits=&probe_bits};
    assert(info->UseHWCursor(&screen,&probe) && info->UseHWCursorARGB(&screen,&probe));
    /* fx-chromeh6 part 3: an accepted offer stores the registration's copy
     * of its size and hotspot in xf86_config->cursor (1.7.7
     * xf86_use_hw_cursor; modesetting's drmmode_show_cursor reads the
     * hotspot); the native preflight still retains no X cursor resource. */
    CursorPtr offered = cfg->cursor;
    assert(offered && offered != &probe && offered->bits && offered->bits != &probe_bits &&
           offered->bits->width == 64 && offered->bits->height == 64 && offered->bits->xhot == 3 &&
           offered->bits->yhot == 5);
    probe_bits.width=65;
    assert(!info->UseHWCursor(&screen,&probe) && !info->UseHWCursorARGB(&screen,&probe));
    assert(cfg->cursor == offered && offered->bits->width == 64); /* a refused offer changes nothing */
    assert(!xf86_cursors_init(&screen, 64, 64, flags));
    CARD8 mono[1024] = {0x0b};
    info->SetCursorPosition(&scrn, 1, 1); info->ShowCursor(&scrn);
    assert(!shown[0] && !shown[1]);
    info->SetCursorColors(&scrn, 0x112233, 0x445566);
    info->LoadCursorImage(&scrn, mono);
    assert(loaded[0] == 1 && loaded[1] == 1 && !memcmp(mono_received, mono, sizeof(mono)));
    assert(argb_received[1][0] == 0xff445566 && argb_received[1][1] == 0xff112233 && argb_received[1][2] == 0);
    /* Native colours replay the retained mono snapshot for ARGB-only CRTCs. */
    mono[0] = 0; info->SetCursorColors(&scrn, 0x112233, 0x445566);
    assert(argb_received[1][0] == 0xff445566);
    info->SetCursorPosition(&scrn, 799, 3);
    assert(!shown[0] && !shown[1] && positions[0][0] == 799 && positions[1][0] == -1);
    info->ShowCursor(&scrn); assert(shown[0] == 1 && shown[1] == 1);
    info->SetCursorPosition(&scrn, 865, 3);
    assert(hidden[0] == 1 && !a->cursor_in_range && positions[1][0] == 65);
    info->HideCursor(&scrn); assert(!a->cursor_shown && !b->cursor_shown && !cfg->cursor_on);
    unsigned was_shown = shown[0] + shown[1];
    xf86_reload_cursors(&screen);
    assert(shown[0] + shown[1] == was_shown && !cfg->cursor_on && argb_received[1][0] == 0xff445566);
    info->ShowCursor(&scrn); assert(b->cursor_shown && !a->cursor_shown);
    xf86_reload_cursors(&screen); assert(b->cursor_shown && !a->cursor_shown && cfg->cursor_on);
    /* The native borrowed ARGB view is copied, padded and replayed after the
     * caller mutates/frees its source. No X resource reference is retained. */
    CARD32 *pixels = malloc(6 * sizeof(*pixels)); assert(pixels);
    for (unsigned i = 0; i < 6; i++) pixels[i] = 0xff010203 + i;
    XddxCursorBits bits = {.width = 3, .height = 2, .argb = pixels}; struct _CursorStub view = {.bits = &bits};
    info->LoadCursorARGB(&scrn, &view);
    assert(argb_received[0][0] == 0xff010203 && argb_received[1][64] == 0xff010206 && argb_received[1][3] == 0);
    unsigned colour_calls = calls;
    info->SetCursorColors(&scrn, 0x112233, 0x445566);
    assert(calls == colour_calls && a->cursor_argb && b->cursor_argb);
    memset(pixels, 0, 6 * sizeof(*pixels)); free(pixels);
    xf86_reload_cursors(&screen); assert(argb_received[0][0] == 0xff010203 && argb_received[1][64] == 0xff010206);
    /* Every reload callback failure must stop the whole native request. */
    calls = 0; xf86_reload_cursors(&screen); unsigned reload_calls = calls; assert(reload_calls);
    for (unsigned fault = 1; fault <= reload_calls; fault++) {
        instance.fault = NULL; calls = 0; fail_call = fault;
        a->cursor_shown = FALSE; b->cursor_shown = TRUE; cfg->cursor_on = TRUE;
        xf86_reload_cursors(&screen); assert(instance.fault && calls == fault);
    }
    instance.fault = NULL; fail_call = 0;
    unsigned before = calls; scrn.vtSema = FALSE;
    info->ShowCursor(&scrn); info->HideCursor(&scrn); info->LoadCursorImage(&scrn, mono);
    info->SetCursorPosition(&scrn, 0, 0); xf86_reload_cursors(&screen); assert(calls == before);
    scrn.vtSema = TRUE; a->rotation = 0; xf86_reload_cursors(&screen); assert(calls == before); a->rotation = RR_Rotate_0;
    bits.width = 65; info->LoadCursorARGB(&scrn, &view); assert(calls == before); bits.width = 3;
    info->SetCursorPosition(&scrn, 0x7fffffff, 0); assert(calls == before);
    /* A fault in the first head cannot dispatch an upload to the second. */
    calls = 0; fail_call = 1; unsigned second_loads = loaded[1];
    info->LoadCursorImage(&scrn, mono); assert(calls == 1 && loaded[1] == second_loads && instance.fault);
    before = calls; xf86_reload_cursors(&screen); assert(calls == before);
    instance.fault = NULL; fail_call = 0;
    xf86_cursors_fini(&screen); assert(live == held && !instance.crtc_cursors && !cfg->cursor_info && !cfg->cursor && !instance.screens[0].cursor);
    xf86_cursors_fini(&screen);
    assert(xf86_cursors_init(&screen, 64, 64, flags));
    /* Detaching the head drops the configuration's offered cursor with the
     * registration that owns it. */
    probe_bits.width = 64; assert(cfg->cursor_info->UseHWCursor(&screen,&probe) && cfg->cursor);
    xf86CrtcDestroy(b);
    assert(!cfg->cursor_info && !cfg->cursor && !instance.crtc_cursors);
    xf86CrtcDestroy(a); xfree(cfg->crtc); xfree(cfg); assert(!live);
    /* Teardown before raw owner heap reclamation, even after failed init. */
    privates[xf86CrtcConfigPrivateIndex].ptr = NULL; instance.alloc_owner = 7;
    xf86CrtcConfigInit(&scrn, &config_funcs); a = xf86CrtcCreate(&scrn, &mono_ops); assert(a);
    assert(xf86_cursors_init(&screen, 64, 64, flags)); xddx_cursors_release(6); assert(instance.crtc_cursors);
    xddx_free_owner(7); assert(!instance.crtc_cursors && !live && !instance.screens[0].cursor);
    privates[xf86CrtcConfigPrivateIndex].ptr = NULL; instance.alloc_owner = 0;
    xf86CrtcConfigInit(&scrn, &config_funcs); assert(xf86CrtcCreate(&scrn, &mono_ops));
    assert(xf86_cursors_init(&screen, 64, 64, flags)); xddx_free_all(); assert(!live && !instance.crtc_cursors);
    puts("xddx CRTC cursors: PASS (two heads, mono/ARGB snapshots, colour conversion, clipping, hidden reload, VT, fault, OOM, destroy/owner/all cleanup)");
    return 0;
}
