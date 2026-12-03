/* f7-family-radeon-r300 21.22: the shared server's ramdac screen record and
 * xf86ForceHWCursor, against xorg-server 1.7.7 ramdac/xf86Cursor.c:296-435
 * and xf86HWCurs.c:113-176 (the oracle for every expected call below).
 * Built with the server's RENDER configuration (ARGB cursors) and without.
 * SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* Linux errno values, as server.c returns them. */
enum { EINVAL_ = 22, ENOMEM_ = 12, EOPNOTSUPP_ = 95 };
static struct xddx port;
static ScrnInfoRec scrn;
static DevUnion privates[8];
static int allocations, fail_at, live;
static unsigned hides, shows, loads, argb_loads, colours, positions, uses, argb_uses;
static int at_x, at_y, colour_bg, colour_fg;
static Bool accept_mono, accept_argb;
static unsigned char loaded[1024];
static int sprites[32], sprite_count;
static void *allocate(void *ctx, size_t n)
{ (void)ctx; if (++allocations == fail_at) return NULL; void *p = malloc(n); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t n) { (void)ctx; (void)n; assert(live); live--; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static void sprite(void *ctx, bool software) { (void)ctx; assert(sprite_count < 32); sprites[sprite_count++] = software; }
static struct xddx_services services = {.alloc = allocate, .free = release, .now_us = now, .sprite = sprite};
static Bool use(ScreenPtr s, CursorPtr c) { (void)s; assert(c && c->bits && !c->bits->argb); uses++; return accept_mono; }
static void hide(ScrnInfoPtr p) { assert(p == &scrn); hides++; }
static void show(ScrnInfoPtr p) { assert(p == &scrn); shows++; }
static void load(ScrnInfoPtr p, unsigned char *bits) { assert(p == &scrn); loads++; memcpy(loaded, bits, sizeof(loaded)); }
static void position(ScrnInfoPtr p, int x, int y) { assert(p == &scrn); positions++; at_x = x; at_y = y; }
static void colour(ScrnInfoPtr p, int bg, int fg) { assert(p == &scrn); colours++; colour_bg = bg; colour_fg = fg; }
#ifdef RENDER
static CARD32 seen_argb;
static Bool use_argb(ScreenPtr s, CursorPtr c)
{ (void)s; assert(c && c->bits && c->bits->argb); argb_uses++; return accept_argb; }
static void load_argb(ScrnInfoPtr p, CursorPtr c)
{ assert(p == &scrn && c->bits->argb && c->bits->width == 3 && c->bits->height == 2); argb_loads++; seen_argb = c->bits->argb[5]; }
#endif
static void zero(void) { hides = shows = loads = argb_loads = colours = positions = uses = argb_uses = 0; sprite_count = 0; }
static uint8_t source[512], mask[512];
int main(void)
{
    struct xddx_screen *screen = &port.screens[0];
    port.sv = &services; port.alloc_owner = 1; port.current = screen; port.state = XDDX_ACTIVE; xddx_current = &port;
    scrn.privates = privates; scrn.pScreen = &screen->screen; scrn.vtSema = TRUE; scrn.scrnIndex = 0;
    scrn.frameX0 = 4; scrn.frameY0 = 2;
    xf86Screens[0] = &scrn; screen->used = true; screen->scrn = &scrn; screen->screen.myNum = 0;
    /* No cursor registration: upstream has no record (ATI checks
     * info->cursor first); nothing happens, nothing is allocated. */
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(!screen->ramdac && !port.fault);
    xf86CursorInfoPtr info = xf86CreateCursorInfoRec();
    assert(info);
    info->MaxWidth = info->MaxHeight = 64;
    info->Flags = HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_32 | HARDWARE_CURSOR_INVERT_MASK;
    info->UseHWCursor = use; info->HideCursor = hide; info->ShowCursor = show;
    info->LoadCursorImage = load; info->SetCursorPosition = position; info->SetCursorColors = colour;
#ifdef RENDER
    info->UseHWCursorARGB = use_argb; info->LoadCursorARGB = load_argb;
#endif
    assert(xf86InitCursor(&screen->screen, info));

    /* ForceHWCursorCount without CurrentCursor: no replay (1.7.7:414-424). */
    zero();
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(screen->ramdac && screen->ramdac->force_count == 1 && !screen->ramdac->hw_forced);
    assert(screen->ramdac->sw_cursor); /* xf86InitCursor: SWCursor = TRUE */
    xf86ForceHWCursor(&screen->screen, FALSE);
    assert(screen->ramdac->force_count == 0 && !hides && !shows && !loads && !sprite_count && !uses);

    /* A declined mono cursor is the platform's sprite (SWCursor). */
    for (unsigned i = 0; i < 512; i++) { source[i] = (uint8_t)(i * 7); mask[i] = (uint8_t)(0xff - i); }
    struct xddx_cursor_def mono = {.width = 16, .height = 16, .hot_x = 3, .hot_y = 5, .source = source,
                                   .mask = mask, .bg = 0x102030, .fg = 0xa0b0c0};
    accept_mono = FALSE; zero();
    assert(xddx_cursor_set(&port, &mono, 40, 50) == -EOPNOTSUPP_);
    assert(uses == 1 && !loads && !shows && !hides && xddx_cursor_software(&port));
    assert(sprite_count == 1 && sprites[0] == 1);
    /* The sprite moves it; the hardware is untouched (1.7.7:390-393). */
    assert(!xddx_cursor_move(&port, 41, 52) && !positions);
    assert(screen->ramdac->x == 41 && screen->ramdac->y == 52);

    /* Force on with a software current cursor: HWCursorForced, replayed
     * through xf86SetCursor (hide, load, recolour, position, show), and the
     * sprite removed. UseHWCursor is not asked again (short circuit). */
    zero();
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(screen->ramdac->hw_forced && screen->ramdac->is_up && !xddx_cursor_software(&port));
    assert(!uses && hides == 1 && loads == 1 && colours == 1 && positions == 1 && shows == 1);
    assert(colour_bg == 0x102030 && colour_fg == 0xa0b0c0 && at_x == 41 - 4 && at_y == 52 - 2);
    assert(sprite_count == 1 && sprites[0] == 0);
    unsigned char image[1024];
    memcpy(image, loaded, sizeof(image));
    /* The same realization xddx_cursor_image gives the platform. */
    assert(!xddx_cursor_image(&port, source, mask) && !memcmp(image, loaded, sizeof(image)));
    /* Decisions while forced accept without asking the driver. */
    zero();
    assert(!xddx_cursor_use(&port, 1, 1) && !uses);
    assert(xddx_cursor_set(&port, &mono, 60, 70) == 0 && !uses && loads == 1 && shows == 1 && !sprite_count);
    assert(!xddx_cursor_move(&port, 61, 72) && positions == 2 && at_x == 57 && at_y == 70);
    /* Nested requests replay nothing until the count returns to zero. */
    zero();
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(screen->ramdac->force_count == 2 && !loads && !hides);
    xf86ForceHWCursor(&screen->screen, FALSE);
    assert(screen->ramdac->force_count == 1 && !loads && !hides && !sprite_count);
    /* Last release: replay with the driver's decision, declined: the
     * hardware cursor goes, the sprite returns. */
    xf86ForceHWCursor(&screen->screen, FALSE);
    assert(!screen->ramdac->force_count && uses == 1 && hides == 1 && !loads && !shows);
    assert(!screen->ramdac->is_up && xddx_cursor_software(&port) && sprite_count == 1 && sprites[0] == 1);

    /* A hardware current cursor is not HWCursorForced: no replay at the end. */
    accept_mono = TRUE; zero();
    assert(xddx_cursor_set(&port, &mono, 10, 10) == 0 && uses == 1 && loads == 1 && shows == 1);
    assert(sprite_count == 1 && sprites[0] == 0 && !xddx_cursor_software(&port));
    zero();
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(!screen->ramdac->hw_forced && !loads && !hides);
    accept_mono = FALSE;
    xf86ForceHWCursor(&screen->screen, FALSE);
    assert(!loads && !hides && !uses && !sprite_count && screen->ramdac->is_up);
    /* The next platform cursor is decided normally again. */
    assert(xddx_cursor_set(&port, &mono, 10, 10) == -EOPNOTSUPP_ && hides == 1 && xddx_cursor_software(&port));

    /* HARDWARE_CURSOR_SHOW_TRANSPARENT: the cursor stays up, transparent
     * (xf86SetTransparentCursor: NullCursor's realization, INVERT_MASK's
     * mask plane all ones). */
    accept_mono = TRUE;
    assert(xddx_cursor_set(&port, &mono, 10, 10) == 0);
    info->Flags |= HARDWARE_CURSOR_SHOW_TRANSPARENT;
    accept_mono = FALSE; zero();
    assert(xddx_cursor_set(&port, &mono, 10, 10) == -EOPNOTSUPP_);
    assert(loads == 1 && shows == 1 && hides == 1 && screen->ramdac->is_up && xddx_cursor_software(&port));
    for (unsigned i = 0; i < 1024; i += 8) {
        static const unsigned char clear[4], set[4] = {0xff, 0xff, 0xff, 0xff};
        assert(!memcmp(loaded + i, clear, 4) && !memcmp(loaded + i + 4, set, 4)); /* INTERLEAVE_32 */
    }
    info->Flags &= ~HARDWARE_CURSOR_SHOW_TRANSPARENT;

    /* Without the VT (vtSema) nothing is forced onto the hardware. */
    accept_mono = FALSE;
    assert(xddx_cursor_set(&port, NULL, 0, 0) == 0 && !xddx_cursor_software(&port));
    assert(xddx_cursor_set(&port, &mono, 5, 5) == -EOPNOTSUPP_);
    scrn.vtSema = FALSE; zero();
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(screen->ramdac->hw_forced && !loads && !shows && xddx_cursor_software(&port));
    scrn.vtSema = TRUE;
    xf86ForceHWCursor(&screen->screen, FALSE);
    assert(!loads && xddx_cursor_software(&port));

    /* Unbalanced release follows upstream's integer arithmetic. */
    zero();
    xf86ForceHWCursor(&screen->screen, FALSE);
    assert(screen->ramdac->force_count == -1 && !loads);
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(screen->ramdac->force_count == 0 && !loads);

    /* NullCursor: a software cursor is the sprite's to remove; a hardware
     * one is hidden. */
    zero();
    assert(xddx_cursor_set(&port, NULL, 0, 0) == 0 && !hides && !xddx_cursor_software(&port));
    accept_mono = TRUE;
    assert(xddx_cursor_set(&port, &mono, 5, 5) == 0);
    zero();
    assert(xddx_cursor_set(&port, NULL, 0, 0) == 0 && hides == 1 && !screen->ramdac->is_up);

    /* Invalid cursors leave CurrentCursor as it was. */
    assert(xddx_cursor_set(&port, &mono, 1, 1) == 0);
    struct xddx_cursor_def bad = mono;
    bad.hot_x = 16;
    assert(xddx_cursor_set(&port, &bad, 0, 0) == -EINVAL_);
    bad = mono; bad.width = 65;
    assert(xddx_cursor_set(&port, &bad, 0, 0) == -EINVAL_);
    bad = mono; bad.source = NULL;
    assert(xddx_cursor_set(&port, &bad, 0, 0) == -EINVAL_);
    assert(screen->ramdac->current && screen->ramdac->width == 16 && screen->ramdac->x == 1);

    /* ARGB: UseHWCursorARGB decides, LoadCursorARGB loads, no recolour
     * (xf86RecolorCursor returns for an ARGB image). */
    CARD32 pixels[6] = {1, 2, 3, 4, 5, 0x80402010};
    struct xddx_cursor_def argb = {.width = 3, .height = 2, .hot_x = 1, .hot_y = 1, .argb = pixels};
    accept_argb = FALSE; zero();
#ifdef RENDER
    assert(xddx_cursor_set(&port, &argb, 7, 9) == -EOPNOTSUPP_ && argb_uses == 1 && !uses);
    assert(xddx_cursor_software(&port) && hides == 1);
    pixels[5] = 0; /* the record holds its own copy */
    zero();
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(argb_loads == 1 && seen_argb == 0x80402010 && !loads && !colours && shows == 1 && positions == 1);
    assert(!argb_uses && !xddx_cursor_software(&port));
    zero();
    xf86ForceHWCursor(&screen->screen, FALSE);
    assert(argb_uses == 1 && hides == 1 && xddx_cursor_software(&port));
#else
    /* No ARGB cursors without RENDER: an ARGB-only cursor is the sprite's,
     * forced or not (deviation: upstream would realize the DIX's mono
     * planes, which this cursor does not carry). */
    assert(xddx_cursor_set(&port, &argb, 7, 9) == -EOPNOTSUPP_ && !uses && xddx_cursor_software(&port));
    zero();
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(!loads && !shows && xddx_cursor_software(&port));
    xf86ForceHWCursor(&screen->screen, FALSE);
#endif
    (void)argb_uses; (void)argb_loads; (void)accept_argb;

    /* Allocation failure of the record: the fault is latched, nothing runs. */
    xddx_ramdac_free(screen);
    fail_at = allocations + 1;
    xf86ForceHWCursor(&screen->screen, TRUE);
    assert(!screen->ramdac && port.fault && !strcmp(port.fault, "cursor_force_record"));
    port.fault = NULL; fail_at = 0;
    /* ... and of the ARGB copy: CurrentCursor is unchanged. */
    accept_mono = TRUE;
    assert(xddx_cursor_set(&port, &mono, 3, 3) == 0);
    fail_at = allocations + 1;
    assert(xddx_cursor_set(&port, &argb, 0, 0) == -ENOMEM_ && screen->ramdac->has_mono && !screen->ramdac->has_argb);
    fail_at = 0;

    xddx_ramdac_free(screen);
    xddx_cursor_record_free(screen);
    xf86DestroyCursorInfoRec(info);
    xfree(screen->cursor_bits); /* the realization buffer, as generation_end */
    screen->cursor_bits = NULL;
    assert(!screen->cursor && !live);
    printf("xf86ForceHWCursor and the ramdac screen record (%s): PASS, %d live server blocks\n",
#ifdef RENDER
           "RENDER, ARGB",
#else
           "no RENDER",
#endif
           live);
    return 0;
}
