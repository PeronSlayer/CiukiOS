/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 4: the window copy of the Glide game DLLs (window.h).
 * Compiled into the four per-chip game DLLs (dll.py) and the host tests,
 * not into the OpenGL modules, which copy through opengl32
 * (sdk/voodoo/mesa/frontend.c). Glide's own units are unchanged: the DLL
 * exports grSstWinOpen, grBufferSwap and grSstWinClose under their API
 * names from the cg_window_* wrappers below (dll.py WRAPPED, a module-
 * definition `export=internal` alias), which call Glide's function and the
 * window hooks. Glide's internal calls (the splash's swaps, grGlideShutdown's
 * grSstWinClose) reach Glide directly; a session the hooks did not see open
 * is never copied, and a closed one is noticed at the next hook. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <3dfx.h>
#include <glide.h>
#include "glue_internal.h"
#include "window.h"

#define E_NOMEM 12

struct cm_voodoo_glide_window_stats cm_voodoo_glide_window_stats;
#define STAT(f) (cm_voodoo_glide_window_stats.f++)

static struct cm_voodoo_glide_gdi gdi;
static struct {
    uint32_t hwnd;          /* the window of the session, 0 none */
    uint32_t session;       /* cm_voodoo_glide_sessions when it opened */
    int foreground;         /* the window was the foreground window at the last hook */
    uint32_t width, height; /* the frame buffers' size */
    uint16_t *rows;         /* the front buffer as read (RGB565) */
    uint32_t *frame;        /* widened for the DIB (XRGB8888, top-down) */
} w;

static void buffers_free(void)
{
    free(w.rows);
    free(w.frame);
    w.rows = NULL; w.frame = NULL;
    w.width = w.height = 0;
}
static void forget(void)
{
    buffers_free();
    w.hwnd = 0;
    w.session = 0;
    w.foreground = 0;
}
static int is_foreground(void)
{
    return gdi.foreground ? gdi.foreground(gdi.ctx) == w.hwnd : 1;
}
/* The session the hooks saw open is still the glue's open session. */
static int current(void)
{
    if (!w.hwnd) return 0;
    if (cm_voodoo_glide_opened && w.session == cm_voodoo_glide_sessions) return 1;
    forget();
    return 0;
}

void cm_voodoo_glide_window_bind(const struct cm_voodoo_glide_gdi *g)
{
    forget();
    if (g) gdi = *g;
    else memset(&gdi, 0, sizeof(gdi));
}

void cm_voodoo_glide_window_opened(uint32_t hwnd)
{
    forget();
    if (!cm_voodoo_glide_opened) return;
    STAT(opens);
    if (!hwnd && gdi.active_window) hwnd = gdi.active_window(gdi.ctx);
    if (!hwnd) { STAT(no_window); return; }
    w.hwnd = hwnd;
    w.session = cm_voodoo_glide_sessions;
    w.foreground = is_foreground();
}

void cm_voodoo_glide_window_closed(void)
{
    forget();
}

static int buffers(uint32_t width, uint32_t height)
{
    if (w.rows && w.width == width && w.height == height) return 0;
    buffers_free();
    w.rows = malloc((size_t)width * height * sizeof(*w.rows));
    w.frame = malloc((size_t)width * height * sizeof(*w.frame));
    if (!w.rows || !w.frame) { buffers_free(); return -E_NOMEM; }
    w.width = width; w.height = height;
    return 0;
}

void cm_voodoo_glide_window_swapped(void)
{
    if (!current()) return;
    STAT(swaps);
    /* The kernel's relay now: a revoke is not reported to the session. */
    int shown = cm_voodoo_glide_relay_state();
    int foreground = is_foreground(), activated = foreground && !w.foreground;
    w.foreground = foreground;
    if (shown < 0) { STAT(errors); return; }           /* lost, or no answer */
    if (shown) { STAT(shown_by_board); return; }
    if (activated && cm_voodoo_glide_relay_wanted()) {
        /* Windows 9x: the activated game takes the board again
         * (grSstControl(GR_CONTROL_ACTIVATE)); refused while another
         * program holds the screen. */
        STAT(regain_attempts);
        if (!cm_voodoo_glide_relay(1)) { STAT(regained); return; }
    }
    uint32_t cw = 0, ch = 0;
    if (!gdi.client || !gdi.draw || !gdi.client(gdi.ctx, w.hwnd, &cw, &ch) || !cw || !ch) { STAT(hidden); return; }
    const struct cm_voodoo_info *i = cm_voodoo_glide_info();
    uint32_t width = i->width, height = i->height;
    if (!width || !height || buffers(width, height)) { STAT(errors); return; }
    /* The displayed (front) buffer after the swap, the whole screen in
     * scan-out order; the kernel idles the engine first, so the swap has
     * happened (voodoo_owner_read_buffer). */
    if (cm_voodoo_glide_read(0, 0, 0, width, height, w.rows)) { STAT(errors); return; }
    size_t n = (size_t)width * height;
    for (size_t k = 0; k < n; k++) {
        uint32_t p = w.rows[k];
        /* xm_api.c FXgetImage's RGB565 widening, as frontend.c window_copy */
        w.frame[k] = 0xff000000u | ((p & 0xf800u) >> 8) << 16 | ((p & 0x07e0u) >> 3) << 8 | (p & 0x001fu) << 3;
    }
    if (gdi.draw(gdi.ctx, w.hwnd, cw, ch, w.frame, width, height)) { STAT(errors); return; }
    STAT(copies);
    cm_voodoo_glide_window_stats.hwnd = w.hwnd;
    cm_voodoo_glide_window_stats.width = cw;
    cm_voodoo_glide_window_stats.height = ch;
}

/* ---- the exported wrappers (dll.py WRAPPED) ------------------------------ */
#ifdef CIUKI_GLIDE2
FX_ENTRY FxBool FX_CALL cg_window_grSstWinOpen(FxU32 hWnd, GrScreenResolution_t res, GrScreenRefresh_t refresh,
                                               GrColorFormat_t format, GrOriginLocation_t origin, int ncol, int naux);
FX_ENTRY void FX_CALL cg_window_grBufferSwap(int interval);
FX_ENTRY void FX_CALL cg_window_grSstWinClose(void);

FX_ENTRY FxBool FX_CALL cg_window_grSstWinOpen(FxU32 hWnd, GrScreenResolution_t res, GrScreenRefresh_t refresh,
                                               GrColorFormat_t format, GrOriginLocation_t origin, int ncol, int naux)
{
    FxBool ok = grSstWinOpen(hWnd, res, refresh, format, origin, ncol, naux);
    if (ok) cm_voodoo_glide_window_opened(hWnd);
    return ok;
}
FX_ENTRY void FX_CALL cg_window_grBufferSwap(int interval)
{
    grBufferSwap(interval);
    cm_voodoo_glide_window_swapped();
}
FX_ENTRY void FX_CALL cg_window_grSstWinClose(void)
{
    cm_voodoo_glide_window_closed();
    grSstWinClose();
}
#else
FX_ENTRY GrContext_t FX_CALL cg_window_grSstWinOpen(FxU32 hWnd, GrScreenResolution_t res, GrScreenRefresh_t refresh,
                                                    GrColorFormat_t format, GrOriginLocation_t origin, int ncol,
                                                    int naux);
FX_ENTRY void FX_CALL cg_window_grBufferSwap(FxU32 interval);
FX_ENTRY FxBool FX_CALL cg_window_grSstWinClose(GrContext_t context);

FX_ENTRY GrContext_t FX_CALL cg_window_grSstWinOpen(FxU32 hWnd, GrScreenResolution_t res, GrScreenRefresh_t refresh,
                                                    GrColorFormat_t format, GrOriginLocation_t origin, int ncol,
                                                    int naux)
{
    GrContext_t c = grSstWinOpen(hWnd, res, refresh, format, origin, ncol, naux);
    if (c) cm_voodoo_glide_window_opened(hWnd);
    return c;
}
FX_ENTRY void FX_CALL cg_window_grBufferSwap(FxU32 interval)
{
    grBufferSwap(interval);
    cm_voodoo_glide_window_swapped();
}
FX_ENTRY FxBool FX_CALL cg_window_grSstWinClose(GrContext_t context)
{
    cm_voodoo_glide_window_closed();
    return grSstWinClose(context);
}
#endif
