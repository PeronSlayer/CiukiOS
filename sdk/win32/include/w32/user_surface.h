/* SPDX-License-Identifier: LGPL-2.1-or-later
 * USER/GDI handoff: v1 prefix, v2 window pixel-format slot. All rectangles use half-open pixel coordinates. */
#ifndef CIUKI_USER_SURFACE_H
#define CIUKI_USER_SURFACE_H
#include <w32/user32.h>
#include <w32/display_lease.h>
struct u32_surface {
  void *pixels;
  DWORD width, height, pitch, format;
  int fd;
};
/* u32_surface.format. Window surfaces are XRGB8888; fx-hlplay round 2: the
 * screen surface of a 16-bit full-screen lease is RGB565 (5:6:5, no fd); a
 * 32-bit lease's is XRGB8888 with the lease pitch (round 3). */
#define U32_SURFACE_XRGB8888 1u
#define U32_SURFACE_RGB565 2u
/* fx-hlplay round 4: a 16-bit lease of a 5:5:5 mode (x1r5g5b5). */
#define U32_SURFACE_XRGB1555 3u
/* USER retains the surface until every DC is released. Origin is client (0,0)
 * in root-surface coordinates. Include/exclude rectangles are in that surface.
 * GDI must intersect its own clipping with this immutable visible clip.
 * release returns root-surface damage rectangles (up to capacity). USER
 * coalesces publication and retains separate rectangles below the region cap.
 * The icon callback consumes ARGB pixels and one-byte AND masks, no HWND.
 * region callbacks operate on GDI's HRGN; no shared representation is assumed.
 * The production USER adapter binds f5-10B w32_gdi_surface_dc, visible
 * regions, DeleteDC and the drawing helpers; no second GDI engine is embedded.
 */
struct u32_gdi {
  DWORD version;
  HDC (*acquire)(const struct u32_surface *, POINT, const RECT *, UINT,
                 const RECT *, UINT);
  UINT (*release)(HDC, RECT *, UINT);
  BOOL (*fill)(HDC, const RECT *, HBRUSH);
  BOOL (*icon)(HDC, int, int, int, int, const DWORD *, const uint8_t *, UINT,
               UINT);
  UINT (*region_rects)(HRGN, RECT *, UINT);
  BOOL (*region_set)(HRGN, const RECT *, UINT);
  /* FALSE snapshots a bitmap; TRUE releases the snapshot (surface non-NULL),
   * or deletes an owned bitmap (surface NULL). */
  BOOL (*bitmap)(HANDLE, struct u32_surface *, BOOL);
  HANDLE (*bitmap_create)(const struct u32_surface *);
  /* v2 tail: never read for a v1 table. USER retains the slot until release. */
  BOOL (*window_pixel_format)(HDC, int *);
  /* v3 tail (q3exec4): replace the visible region of a DC USER acquired
   * (surface coordinates; no rectangles = nothing visible). Never read for
   * a v1 or v2 table. */
  BOOL (*visible)(HDC, const RECT *, UINT);
  /* v4 tail (fx-wormsauto): point a DC USER acquired at the window's new
   * surface after a resize (its visible region is set again with visible).
   * Never read for a v1 to v3 table. */
  BOOL (*retarget)(HDC, const struct u32_surface *);
  /* v5 tail (fx-hlplay): take what a DC USER still holds has drawn (root
   * surface rectangles, up to capacity) once the oldest of it is at least
   * the given number of ms old; the DC stays acquired. Returns the count
   * (above capacity: nothing taken). Never read for a v1 to v4 table. */
  UINT (*touched)(HDC, RECT *, UINT, DWORD);
  /* v6 tail (fx-hlplay round 2): convert the first surface's pixels into
   * the second (same size) and move every window DC drawing on the first to
   * the second, atomically against drawing threads (w32_gdi_move_surface).
   * Never read for a v1 to v5 table. */
  BOOL (*move)(const struct u32_surface *, const struct u32_surface *);
  /* v7 tail (fx-hlplay round 3): convert the rectangle of the first surface
   * into the second (same size), atomically against drawing threads; no DC
   * moves (w32_gdi_copy_surface). Never read for a v1 to v6 table. */
  BOOL (*copy)(const struct u32_surface *, const struct u32_surface *, const RECT *);
};
/* Install before USER use; the table and callbacks outlive the process. Host
 * adapters replace transport only; public USER APIs execute the same code. */
void u32_set_gdi(const struct u32_gdi *);
/* f5-19b (Win16 contract P2): the Win16 host's token yields where Windows
 * 3.1 yields. USER calls before_block after it has dropped its own lock and
 * after_block before it takes it back, at exactly two sites: the W32_WAIT of
 * MsgWaitForMultipleObjectsEx when it may block (timeout not 0), and the
 * pause of the inter-thread SendMessage reply loop. The token therefore is
 * always taken before the USER lock. A NULL table (the default) changes
 * nothing; the hooks act only when the calling thread owns the token. */
struct u32_wait_hooks {
  DWORD version; /* 1 */
  void (*before_block)(void);
  void (*after_block)(void);
};
void W32API CiukiUserSetWaitHooks(const struct u32_wait_hooks *);
/* f5-11 USER-owned display seam. Poll/clip only copy cached process state;
 * workers never consume GUI events or send desktop transactions. */
int32_t W32API w32_user_display_lease(uintptr_t, DWORD, DWORD, DWORD, struct dd_lease *);
void W32API w32_user_display_release(uintptr_t);
void W32API w32_user_display_poll(uintptr_t, struct dd_lease *);
int32_t W32API w32_user_display_clip(uintptr_t, RECT *, DWORD *);
/* fx-alttab: FALSE for DDSCL_NOWINDOWCHANGES (no minimise on deactivation). */
void W32API w32_user_display_window_changes(uintptr_t, BOOL);
/* fx-hlreturn: the exclusive level on a hidden window: its thread activates
 * it (WM_ACTIVATEAPP, WM_ACTIVATE, the focus), it stays hidden until its
 * display mode. Then the end of that level, for one that had no mode. */
void W32API w32_user_display_activate_app(uintptr_t);
void W32API w32_user_display_activate_end(uintptr_t);
/* fx-hlreturn round 3: before DirectDraw shows and activates that hidden
 * window for its mode: FALSE when the desktop's foreground policy refuses it
 * (nothing is shown; the thread's own activation of it ends). REFUSED: the
 * activation was refused after all; only the end. Round 5: the second
 * argument says which (U32_DISPLAY_ASK, U32_DISPLAY_REFUSED); the notice value
 * is USER's own (its message to the window's thread). */
#define U32_DISPLAY_ASK 0
#define U32_DISPLAY_REFUSED 1
#define U32_DISPLAY_NOTICE_END 2
BOOL W32API w32_user_display_activate_may(uintptr_t, BOOL);
/* fx-hlreturn round 6: ShowWindow(SW_SHOWNA) of a hidden exclusive window
 * DirectDraw shows for the display mode it asks for next: the desktop keeps
 * it out of the scene until that mode is answered (DESK_V3_PLACE_MODE). */
BOOL W32API w32_user_display_show_mode(uintptr_t);
/* fx-hlreturn round 7 (review r6, finding 3): SetDisplayMode returned; what
 * its request left held of that window (no answer from the desktop) ends. */
void W32API w32_user_display_show_mode_end(uintptr_t);
/* fx-hlreturn round 4: the desktop's foreground window, which a claimed
 * foreground (GetForegroundWindow's answer while that hidden window waits for
 * its mode) is not: DirectDraw's activation policy reads this one. */
uintptr_t W32API w32_user_display_foreground(void);
/* fx-hlvideo: a DirectDraw or OpenGL frame reached this lease token and
 * generation; USER's GDI presenter then sends only what GDI draws. */
void W32API w32_user_display_presented(DWORD, DWORD);
/* f7 display settings (Windows 98 DEVMODEA layout, 124..156 bytes). */
LONG W32API ChangeDisplaySettingsA(void *, DWORD);
BOOL W32API EnumDisplaySettingsA(const char *, DWORD, void *);
BOOL W32API CloseWindow(HWND);
/* Value-only seams for gdi32: the physical display as programs see it
 * (width, height, bpp) and the full-screen mode this process set. */
BOOL W32API w32_user_display_caps(DWORD *);
BOOL W32API w32_user_display_mode(DWORD *);
/* Forced teardown only: target has been admitted for termination by kernel32.
 * Ordinary ExitThread/ExitProcess use UserDllMain's detach path. */
void W32API w32_user_thread_cleanup(DWORD);
void W32API w32_user_thread_exit(void);
#endif
