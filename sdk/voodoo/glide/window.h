/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 4: the CiukiOS window copy of the Glide game DLLs
 * (glide2x-voodoo{1,2}.dll, glide3x-voodoo{1,2}.dll; dll.py), for a session
 * without the pass-through relay. Glide code, CiukiOS glue only (window.c).
 *
 * Upstream Glide has no window path for these boards: the board's own video
 * output reaches the monitor only through the pass-through cable. When the
 * kernel refuses the relay at grSstWinOpen (another program's full-screen
 * lease, DOS full screen: voodoo_owner_open round 2 point 9) or the desktop
 * revokes it during the session (mode change, lease change, Ctrl+Alt+Del:
 * voodoo_owner_revoke), the game would show nothing. The owner approved the
 * windowed copy path (directive fx-voodoo12 round 4 point 3, decision 3 of
 * 2026-11-25): after each grBufferSwap the board's front buffer is read
 * (cm_voodoo_glide_read, the kernel's CM_VOODOO_READ_BUFFER) and drawn into
 * the window grSstWinOpen named, as the OpenGL modules copy it after each
 * swap (sdk/voodoo/mesa/frontend.c window_copy: Mesa 6.2.1 xm_api.c
 * FXgetImage, RGB565 widened the same way).
 *
 * The window is the hWnd of grSstWinOpen; a NULL hWnd is "the application
 * window handle inferred through the GetActiveWindow() api" (Glide's own
 * definition: glide3x/sst1/init/init.c:416-419, glide3x/h5/glide3/src/
 * gsst.c:1333 and :1449 `if (!hWnd) hWnd = (FxU32) GetActiveWindow();`).
 * The whole Glide screen is stretched over the window's client area.
 *
 * The relay comes back as on Windows 9x, where a Glide game takes the board
 * again when its window is activated (WM_ACTIVATEAPP: grSstControl(
 * GR_CONTROL_ACTIVATE), Glide3 grEnable(GR_PASSTHRU), cvg glide3/src/
 * distate.c:1054-1056, gsst.c:1805-1830): at a swap where the window has
 * become the foreground window since the previous swap, and the program's
 * own last request was the board's output (cm_voodoo_glide_relay_wanted), the
 * relay is asked for once; the kernel refuses it while another program holds
 * the screen. No retry without an activation, so a revoke for Ctrl+Alt+Del
 * keeps the desktop on the monitor until the user returns to the game. */
#ifndef CM_VOODOO_GLIDE_WINDOW_H
#define CM_VOODOO_GLIDE_WINDOW_H
#include <stdint.h>

/* The window system the DLL binds (dll.c: user32/gdi32; the host tests a
 * fake). Window handles are Glide's FxU32 hWnd. */
struct cm_voodoo_glide_gdi {
    void *ctx;
    uint32_t (*active_window)(void *ctx);          /* GetActiveWindow */
    uint32_t (*foreground)(void *ctx);             /* GetForegroundWindow */
    /* The client area of a live, visible, not minimized window: 1 and its
     * size, or 0 when the window can show nothing. */
    int (*client)(void *ctx, uint32_t hwnd, uint32_t *width, uint32_t *height);
    /* The frame (top-down XRGB8888, width x height pixels, pitch width * 4)
     * stretched over the client area (cw x ch): 0, or -errno. */
    int (*draw)(void *ctx, uint32_t hwnd, uint32_t cw, uint32_t ch, const uint32_t *pixels, uint32_t width,
                uint32_t height);
};
/* At process attach (NULL at detach: the frame buffers are freed). */
void cm_voodoo_glide_window_bind(const struct cm_voodoo_glide_gdi *);

struct cm_voodoo_glide_window_stats {
    uint64_t opens, no_window, swaps, shown_by_board, copies, hidden, regain_attempts, regained, errors;
    uint32_t hwnd, width, height;                  /* the last copy */
};
extern struct cm_voodoo_glide_window_stats cm_voodoo_glide_window_stats;

/* The hooks of the exported wrappers (window.c cg_window_gr*), also called
 * by the host tests: after a successful grSstWinOpen, after grBufferSwap,
 * before grSstWinClose. */
void cm_voodoo_glide_window_opened(uint32_t hwnd);
void cm_voodoo_glide_window_swapped(void);
void cm_voodoo_glide_window_closed(void);
#endif
