/* fx-deskaccel: the desktop's 2D acceleration backend.
 *
 * Windows 98 composes the desktop through its display driver: GDI's
 * screen-to-screen BitBlt, solid fills and off-screen bitmaps go to the
 * accelerator, the DIB engine is only the fallback. X.Org does the same with
 * EXA (xorg-server 1.7.7 exa/exa.h, struct _ExaDriver): PrepareSolid/Solid/
 * DoneSolid, PrepareCopy/Copy/DoneCopy, UploadToScreen, DownloadFromScreen,
 * WaitMarker, and the off-screen memory manager (exa/exa_offscreen.c).
 *
 * This interface is that hook set as the desktop drives it, behind one table
 * per backend, chosen at run time:
 *   desk_accel_engine    the kernel's 2D engine through CIUKI_SYS_DISPLAY_ACCEL
 *                        (every family whose accel_ops offers copy/fill/write/
 *                        offscreen: Savage (the xf86-video-savage 2.3.9 EXA
 *                        port), Rage 128, SiS, i810, ...);
 *   desk_accel_software  the same operations on CPU memory: the fallback for
 *                        VESA without an engine or a quarantined engine, and
 *                        the host model of the engine.
 * The compositor (compositor.c) reaches this file only through weak hooks:
 * a desktop linked without it keeps the plain software paths.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESK_ACCEL_BACKEND_H
#define CIUKI_DESK_ACCEL_BACKEND_H
#include <stddef.h>
#include <stdint.h>

struct desktop;
struct desk_box;

/* A CPU surface for the software backend: rows of XRGB8888, `stride`
 * pixels apart; rows [0, height) (scanout and off-screen rows alike). */
struct desk_accel_surface {
    uint32_t *pixels;
    uint32_t stride, width, height;
    /* PrepareSolid/PrepareCopy state, as the EXA driver keeps it. */
    uint32_t fg;
    int xdir, ydir, error;
};

/* EXA hook set (exa/exa.h, ExaDriverRec, EXA 2.x). `ctx` is the backend's
 * own object: a struct desktop for the engine, a desk_accel_surface for
 * software. Prepare* return 0 or a negative errno (EXA: FALSE = fall back);
 * Solid/Copy latch the first error, which Done* and wait_marker report. */
struct desk_accel_backend {
    const char *name;
    int (*prepare_solid)(void *ctx, uint32_t fg);
    void (*solid)(void *ctx, int x1, int y1, int x2, int y2);
    int (*done_solid)(void *ctx);
    int (*prepare_copy)(void *ctx, int xdir, int ydir);
    void (*copy)(void *ctx, int sx, int sy, int dx, int dy, int w, int h);
    int (*done_copy)(void *ctx);
    int (*upload)(void *ctx, int x, int y, int w, int h, const uint32_t *src, uint32_t src_pitch);
    int (*download)(void *ctx, int x, int y, int w, int h, uint32_t *dst, uint32_t dst_pitch);
    int (*wait_marker)(void *ctx);
    /* Optional (NULL: none): wait for the start of vertical blank as the DDX
     * does before reprogramming the scanout (savage_regs.h VerticalRetraceWait). */
    int (*vblank)(void *ctx);
};
extern const struct desk_accel_backend desk_accel_engine, desk_accel_software;

/* The backend that composes the next frame: the engine while it is offered,
 * not quarantined and owns the pointer; software otherwise. */
const struct desk_accel_backend *desk_accel_select(const struct desktop *);

/* ---- compositor hooks (declared weak in compositor.c) ----
 * Lazy RAM frame: an engine move copies the window on the scanout and the
 * RAM frame is left older there ("stale") instead of being memmoved too;
 * a later reader of those RAM pixels recomposes them first, and idle turns
 * recompose them in bounded slices. */
int desk_accel_lazy_move(struct desktop *);
void desk_accel_stale_add(struct desktop *, struct desk_box);
void desk_accel_fresh(struct desktop *, struct desk_box);
int desk_accel_stale_hit(const struct desktop *, struct desk_box);
void desk_accel_settle(struct desktop *);
void desk_accel_settle_all(struct desktop *);
/* Idle turn: 1 and the next slice of stale rows for the compositor to
 * compose (no present: the scanout already shows them), or 0. */
int desk_accel_idle(struct desktop *, uint64_t now, struct desk_box *slice);
/* Vertical-blank synchronisation before a frame's engine move copy, and the
 * phase lock: the next frame's start is moved to `lead` before the next
 * blank (lead = this frame's start-to-wait time plus a 1 ms margin), so the
 * following wait is short instead of up to a whole refresh. The refresh
 * period is measured from consecutive blanks (DESK_FRAME_NS until then).
 * `top` is the first scanout row the frame's copy writes: a frame woken just
 * after a blank skips the wait only while the beam is still above it. */
void desk_accel_vblank(struct desktop *, int top);
void desk_accel_prepare_timing(struct desktop *);
uint64_t desk_accel_frame_deadline(struct desktop *, uint64_t frame_begin, uint64_t frame_end, uint64_t deadline);
/* fx-deskaccel round 6 (T23 a92b2aa0: waits=13 wait_us=131605 for 13 moves,
 * refresh_us=0): the move copy's wait, scheduled against the beam. The
 * refresh period and the CRTC's vertical total/sync start come from the
 * kernel (CIUKI_ACCEL_REFRESH, once per display generation), the phase from
 * the last retrace a wait or a flip returned at. A copy of scanout rows
 * [top, bottom) whose front first reaches `top` after the engine wrote
 * `lead_px` pixels (all of them for a bottom-up copy, one row for a top-down
 * one, the lower rows plus the first band for a split banded move) starts
 * at once when the beam allows it, otherwise when the beam has left the
 * rows (never a whole refresh); the kernel's retrace wait is used only when
 * a retrace comes first anyway, or to re-anchor an old phase. Without the
 * timing: desk_accel_vblank, as before. desk_accel_spin_hook (host tests)
 * replaces the wait on the clock. */
void desk_accel_copy_wait(struct desktop *, int top, int bottom, uint64_t lead_px);
extern void (*desk_accel_spin_hook)(struct desktop *, uint64_t until);
/* Banded downward move (fx-deskaccel round 2, lead decision 2026-11-19).
 * EXA copies a downward overlap bottom-up (exaCopyNtoN: ydir<0), so the copy
 * front runs against the beam and a tall window tears. Instead the region is
 * written in bands from the top, each band before the beam reaches it (bands
 * of DESK_ACCEL_BAND_ROWS growing by half the distance already written; the
 * front outruns the beam while one row costs the engine less than a scan
 * line). A move down by k rows destroys, per band, only the source of the
 * next band's first k rows: those are stashed first in a 2k-row staging area
 * in video memory (EXA exaOffscreenAlloc). Per band: stash, the band below
 * its first k rows straight from the scanout (its own source is intact),
 * then its first k rows from the stash (band 0: from the scanout). All steps
 * are plain engine copies (PrepareCopy/Copy); the caller waits for vertical
 * blank before step `*first_visible`, the first write to the scanout.
 * `boxes` (n, destination coordinates, pixman order) is the region the move
 * copies. Returns the step count, or 0: not a tall downward move, no staging
 * rows in video memory (none offered or all taken), too many steps; the
 * caller then copies as before. */
#define DESK_ACCEL_BAND_ROWS 32u
#define DESK_ACCEL_SINGLE_WAIT_NS 2000000ull   /* round 6: a whole-copy start this near beats the bands */
#define DESK_ACCEL_BAND_MAX 64   /* fx-deskmotion2: bands sized against the beam, at most */
#define DESK_ACCEL_STEP_NS 30000ull   /* fx-deskmotion2: one synchronous step's request (T23 round 6: 25 us) */
#define DESK_ACCEL_WAKE_LATE_MAX_NS 4000000ull   /* fx-deskmotion2: the phase lock's lateness allowance, at most */
#define DESK_ACCEL_BAND_STEPS 1024   /* fx-deskmotion2: was 512 (compositor.c DESK_MOVE_STEPS) */
struct ciuki_rect;
int desk_accel_band_plan(struct desktop *, const struct desk_box *boxes, int n, const struct ciuki_rect *copy,
                         struct ciuki_rect *steps, int max, int *first_visible);
extern int desk_accel_band_disabled;   /* host tests: 1 = the plain bottom-up copy */
/* Page flipping (fx-deskaccel round 3, lead decision 2026-11-19: no tearing
 * where the engine is slower than the beam). The desktop composes a move
 * frame into the page the display does not show and shows it with
 * CIUKI_ACCEL_FLIP at vertical blank (the DDX's AdjustFrame, as the
 * X.Org Savage driver's DGA viewport flip). Page 0 is the visible frame;
 * page 1 is a locked EXA area of the screen's height, aligned to
 * DESK_ACCEL_PAGE_ALIGN rows (the Savage's tiled start address granule),
 * which the wallpaper's area gives way to when both do not fit.
 * desk_accel_page: page 1's first row (placed if needed: want 1 in the
 *   free or removable rows, want 2 also in place of the wallpaper; want 0
 *   releases it), UINT32_MAX when video memory does not hold it: the
 *   banded copy is used then.
 * desk_accel_flip_wanted: flip a move of a `width` x `height` window? 2: yes,
 *   forced by desk_accel_flip_mode (1 always, -1 never) or because the
 *   measured engine time of one such row is within 10 % of a scan line;
 *   1: the rate is not known yet, or (round 6) the window is at least three
 *   quarters of the screen tall (flip only if page 1 fits as it is, the
 *   frame times the engine); 0: no.
 * desk_accel_engine_rate: one timed engine copy of `px` pixels.
 * desk_accel_flip: show the page at `row`; `sync_px` the pixels the frame
 *   copied to bring the page up to date (record); 0 or a negative errno. */
#define DESK_ACCEL_PAGE_ALIGN 32u
#define DESK_ACCEL_CALIBRATE_ROWS 64u   /* one timed copy before the first move decision */
uint32_t desk_accel_page(struct desktop *, int want);
int desk_accel_flip_wanted(struct desktop *, int width, int height);
void desk_accel_engine_rate(struct desktop *, uint64_t ns, uint64_t px);
int desk_accel_flip(struct desktop *, uint32_t row, uint64_t sync_px);
/* 1 when the kernel and driver offer CIUKI_ACCEL_FLIP: learned once per
 * display by showing row 0 (already shown), before page 1 is placed. */
int desk_accel_flip_probe(struct desktop *);
extern int desk_accel_flip_mode;
/* Off-screen memory manager (EXA exaOffscreenAlloc): rows for cache slot
 * `slot` (0: the wallpaper, locked; others: windows, removable), absolute
 * row or UINT32_MAX when video memory does not hold it. `keep` reuses the
 * slot's area when it still has `rows` rows. */
uint32_t desk_accel_place(struct desktop *, int slot, uint32_t rows, int keep);
void desk_accel_offscreen_reset(struct desktop *);
/* fx-animfluid round 5: the refresh timing deferred during a reveal is learned now. */
void desk_accel_timing_due(struct desktop *);
void desk_accel_release(struct desktop *);

/* Diagnostics for the host harness and the [desktop] record. */
struct desk_accel_stats {
    uint64_t lazy_moves, lazy_bytes, settled_px, idle_px, vblank_waits, vblank_errors, vblank_wait_us, vblank_late;
    uint64_t refresh_ns; /* measured refresh period, 0 until two consecutive blanks */
    uint64_t areas_allocated, areas_evicted, place_failures;
    uint64_t band_moves, band_steps, band_nofit;   /* banded downward moves */
    uint64_t flips, flip_wait_us, flip_sync_px, flip_errors, page_nofit, page_wallpaper, calibrations;   /* page flipping */
    unsigned stale_boxes;
    /* fx-deskaccel round 6 (last: the layout before it is unchanged): move
     * copies scheduled against the beam: started without any wait, the
     * user-space waits on the clock (ns), retrace waits taken only to
     * re-anchor the phase, downward moves copied whole because the beam
     * allowed it, banded moves whose lower rows were copied whole first. */
    uint64_t beam_now, beam_spin_ns, anchor_waits, beam_single, band_split;
    /* fx-deskmotion2 (last): banded moves for which no start kept every
     * band's first rows ahead of the beam (the old growth rule then). */
    uint64_t band_late;
};
void desk_accel_stats(const struct desktop *, struct desk_accel_stats *);
/* One "[desktop] deskaccel" trial record with the counters since the last
 * one (written after each "[desktop] interact" line); length or 0. */
int desk_accel_record_line(struct desktop *, char *line, size_t size);
/* The stale boxes (RAM older than the scanout), at most `max`; the count. */
unsigned desk_accel_stale_boxes(const struct desktop *, struct desk_box *out, unsigned max);
/* Host tests: 1 disables the lazy RAM frame (the pre-fx-deskaccel model). */
extern int desk_accel_lazy_disabled;
#endif
