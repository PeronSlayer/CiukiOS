/* fx-anim3d: large window animations through the 3D engine
 * (docs/design/window-animations.md section 16).
 *
 * A close or minimise whose window is larger than what the CPU image path
 * can draw within a refresh (desk_sprite_budget_px: a maximised 1024x736
 * window on the T23) moves the window's image as textures drawn by the 3D
 * engine, as a GL compositor does: the image is uploaded once as strip
 * textures while the window is held, then every refresh draws one textured
 * quad a strip at the image's place and the kernel copies that box from the
 * private front plane to the screen. What the image uncovers is the staged
 * scene presented from RAM exactly as on the CPU path (round 2's sprite
 * hold, its staging gate and its commit), and once the image is small
 * enough for the CPU path (or fades) the CPU draws it and the device is
 * closed again. The 2D off-screen rows round 4 keeps the scene in belong to
 * the 3D heap while the device is open, so such a hold keeps none.
 *
 * The 3D work goes through the ported stack only (driver rule 3): the
 * production backend (anim3d_mesa.c) is sdk/mesa/compositor.c, i.e. the
 * complete Mesa 7.11.2 savage driver and the pinned Linux savage verifier
 * behind the kernel's DRM framework, with the desktop's own client
 * (CIUKI_DRM_DESKTOP_TOKEN). Host tests replace the backend with a priced
 * model (desk_gpu_backend_override).
 *
 * The compositor (compositor.c) and the motion (client.c) reach this file
 * through weak hooks only: a desktop linked without it keeps round 4.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESK_ANIM3D_H
#define CIUKI_DESK_ANIM3D_H
#include <stdint.h>
struct desktop;
struct desk_box;
int desk_anim3d_preparing(const struct desktop *);

/* The 3D backend. ctx is the backend's own; every call returns 0 or a
 * negative errno (EACCES: the display is not the desktop's or the client
 * was taken by a game; EBUSY: another client has the device; others: a
 * fault). */
struct desk_gpu_backend {
    const char *name;
    void *ctx;
    /* The card texture bytes a screen-sized client would get, without
     * opening one (the kernel's QUERY: refused while 3D is not qualified,
     * quarantined or busy). Round 5: keep_rows, the off-screen rows the 2D
     * cache keeps beside the client (abi.h, CIUKI_DRM_DESKTOP_TOKEN's
     * resource): the layout after them (ENOMEM: no room for it). */
    int (*query)(void *ctx, uint32_t width, uint32_t height, uint32_t generation, uint32_t keep_rows, uint32_t *texture_bytes);
    uint32_t (*texture_need)(uint32_t w, uint32_t h);
    int (*open)(void *ctx, uint32_t width, uint32_t height, uint32_t generation, uint32_t keep_rows);
    /* The image to move (kept by the caller until close); the strip count. */
    int (*image)(void *ctx, const uint32_t *pixels, uint32_t stride, uint32_t w, uint32_t h);
    int (*load)(void *ctx, unsigned strip);
    /* Strip 0 drawn at scale one over the box into the private front plane
     * (never presented) and the engine finished: the caller times it
     * (sdk/mesa/compositor.c cm_comp_probe). */
    int (*probe)(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h);
    /* The image scaled into the box, opaque, then that box to the screen. */
    int (*draw)(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h);
    /* Round 2: the image at scale one (w, h its size) with nearest sampling,
     * exactly its pixels (an opening motion's last frame), then like draw. */
    int (*draw_exact)(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h);
    int (*present)(void *ctx, int32_t x1, int32_t y1, int32_t x2, int32_t y2);
    void (*close)(void *ctx);
    /* Round 3 (section 16.9), optional. present_async: as present, but the
     * kernel may leave the copy queued behind the frame's draw (1: queued,
     * one frame in flight, the caller finishes it before its CPU touches
     * the screen; 0: completed). finish: everything queued completes and
     * the engine goes back to the 2D owner. retain: the loaded strips stay
     * and now carry the image at pixels (same w x h; later loads read it
     * there): the strip count, or a negative errno. */
    int (*present_async)(void *ctx, int32_t x1, int32_t y1, int32_t x2, int32_t y2);
    int (*finish)(void *ctx);
    int (*retain)(void *ctx, const uint32_t *pixels, uint32_t stride, uint32_t w, uint32_t h);
    /* Round 4 (lead decision 2026-11-22 17:40 item 4), optional: the box of
     * the private front plane filled by the engine's solid fill (Mesa's
     * SAVAGE_CMD_CLEAR, sdk/mesa/compositor.c cm_comp_clear), queued: the
     * kernel marks the tiles it writes whole as clean instead of zeroing
     * their pages with the CPU at their first use. Without it the plane's
     * pages are used through probe draws (the kernel's CPU zeroing). */
    int (*clear)(void *ctx, int32_t x, int32_t y, int32_t w, int32_t h);
};
/* anim3d_mesa.c (absent in host builds without Mesa). */
extern const struct desk_gpu_backend desk_gpu_mesa __attribute__((weak));
/* Host tests: the backend to use instead (NULL: desk_gpu_mesa). */
extern const struct desk_gpu_backend *desk_gpu_backend_override;

/* Rates (T23, section 16.3): the 3D engine's opaque bilinear textured fill
 * (7 ns: the SuperSavage IX's one pixel a clock at 143 MHz; this machine's
 * is measured before any motion depends on it: the calibration below) plus
 * the BCI box copy to the screen (13 ns: the engine copy measured on the
 * T23, fx-deskaccel), a pixel; the frame's fixed part (two DRM requests
 * through the display worker and Mesa's submission); the strip upload
 * (Mesa's texstore and tiling plus the kernel's uncached store per texel
 * word: 32 ns a byte as the T23's CPU-replayed WRITE records). The frames
 * refine the calibrated rate (anim3d.c learned_ps). */
#define DESK_GPU_FILL_PS 7000ull
#define DESK_GPU_COPY_PS 13000ull
#define DESK_GPU_PIXEL_PS (DESK_GPU_FILL_PS+DESK_GPU_COPY_PS)
#define DESK_GPU_FRAME_NS 400000ull
/* The calibration (desk_anim3d_idle): once a session, in the desktop's idle
 * turns, as soon as a window above the CPU image budget is on the screen
 * (a close or minimise the 3D path would carry may follow): the device
 * opened, one strip of that window loaded, the probe timed over the
 * window's frame, the device closed (one step a turn). The probe's part that
 * is not fill: Mesa's submission (its DRM requests count as fill: a higher,
 * safer rate). Until it has measured, no motion takes the 3D path
 * (gpu=uncalibrated: round 4). A refusal (3D not qualified yet, a game
 * has the device) is asked again after DESK_GPU_CAL_RETRY_NS; after
 * DESK_GPU_CAL_TRIES refused OPENs the session keeps round 4. */
#define DESK_GPU_PROBE_FIXED_NS 150000ull
#define DESK_GPU_CAL_RETRY_NS 10000000000ull
#define DESK_GPU_CAL_TRIES 3
/* fx-animsmooth: the calibration is taken again, DESK_GPU_CAL_AGAIN_NS
 * apart, until DESK_GPU_CAL_SAMPLES samples are in, and each rate is the
 * best (the lowest) of them: another task only ever adds time to a sample,
 * never removes it. Trial upd12p (boot 65): the one calibration of the
 * session ran while Quake III loaded and measured fill 18.5 ns a pixel,
 * an upload of 84 ns a byte (the kernel's own record of that transfer:
 * 0.87 ms of the desktop's 11 ms) and an OPEN of 218 ms (the boot's first,
 * with its MTRR extension and alias mapping); every large close of the
 * session then predicted a start of 551-585 ms (gpu=start) and took round
 * 4's ring hold. Never while the resident strips' device is open. */
#define DESK_GPU_CAL_SAMPLES 3u
#define DESK_GPU_CAL_AGAIN_NS 30000000000ull
#define DESK_GPU_UPLOAD_PS_BYTE 32000ull
/* The device opens in desk_anim3d_prepare, before the hold is chosen (the
 * kernel's heap reservation and guard pages, the DRI1 screen and Mesa's
 * context; round 3: nothing is zero-filled at OPEN, every page at its first
 * use: savage3d_owner.c mesa_open), unless the resident strips' device is
 * open already: a refused OPEN leaves the motion to round 4. Then a load step
 * a frame: strips while its time is under DESK_GPU_LOAD_SLICE_NS (at least
 * one), the staging beside it leaving DESK_GPU_LOAD_RESERVE_NS of the frame
 * to it. */
#define DESK_GPU_LOAD_SLICE_NS 6000000ull
#define DESK_GPU_LOAD_RESERVE_NS 11000000ull
/* fx-anim3d round 2: the screen does not change while the image waits, so a
 * waiting frame's load step fills the frame's work budget (the hold's
 * DESK_HOLD_FRAME_NS, 13/16 of a refresh, from the frame's begin) with
 * strips, at least one, after the staging slice that sprite_fit sized with
 * DESK_GPU_WAIT_RESERVE_NS left for them (about one strip on the T23). */
#define DESK_GPU_FRAME_WORK_NS (DESK_FRAME_NS*13u/16u)
#define DESK_GPU_WAIT_RESERVE_NS 2000000ull
/* How long the image may wait for its device and its textures before the
 * motion starts, at most (then the change goes as on the CPU path). */
#define DESK_GPU_LOAD_NS 300000000ull
/* fx-anim3d round 2 (lead decision 2026-11-22 item 2): a window that round 4
 * moves with an image of its own (any but a maximised one: its ring hold
 * starts at once, from part of the window's size) takes the 3D path (from
 * full size) only when the 3D motion would start within two refreshes of the
 * click: the device's opening (none when the resident strips' device is
 * open) and the strips' upload as this machine's calibration measured them,
 * the front-plane pages used first (round 3: the kernel zeroes each at its
 * first use), and the scene behind staged first (desk_sprite_stage_ps, less
 * what was staged ahead; none with asynchronous frames). A maximised window,
 * which round 4 changes without an image, takes the 3D path whatever its
 * start. */
#define DESK_GPU_START_NS (2ull*DESK_FRAME_NS)

/* fx-anim3d round 3 (lead decisions 2026-11-22 11:32, section 16.9).
 * Item 1, the close within two refreshes of the click:
 * - asynchronous 3D frames: each frame's copy is queued (present_async) and
 *   finished at the next frame's start, before its first CPU access to the
 *   screen (desk_anim3d_fence), as a GL compositor's swap with a fence (Mesa
 *   7.11.2 savageSwapBuffers: "don't sync, but limit the lag to one frame");
 *   the staging beside a 3D frame runs while the engine draws it
 *   (compositor.c, after desk_anim3d_frame).
 * - the scene behind the focused large window staged ahead in idle turns
 *   (compositor.c prestage, invalidated by damage), adopted by the hold.
 * - the focused maximised window's image kept resident as strips in the
 *   desktop's client in idle turns (resident strips: its device open, the
 *   strips re-uploaded where the RAM frame changed, after the window has
 *   been quiet DESK_GPU_WARM_QUIET_NS, at most DESK_GPU_WARM_SLICE_NS of
 *   work an idle turn), and its front-plane pages used once (the kernel
 *   zeroes them lazily at first use: savage3d_owner.c mesa_plane_use) so no
 *   frame pays for it. The 2D off-screen rows are the 3D heap meanwhile:
 *   behind a maximised window they hold nothing the screen shows; a motion
 *   the 3D engine does not carry closes the device first (prepare). */
#define DESK_GPU_WARM_QUIET_NS 100000000ull
/* sdk/mesa/compositor.h's strip grid (CM_COMP_TILE_W, CM_COMP_STRIP_INNER):
 * which strips a change of the RAM frame makes stale. */
#define DESK_GPU_STRIP_W 512u
#define DESK_GPU_STRIP_INNER 62u
/* The kernel's lazy zeroing of a front-plane page at its first use, a byte
 * (savage3d_owner.c lazy_zero: a write-combined CPU store, the row
 * present's rate: 7.46 ns in the T23 model, 6.33 on the T23). */
#define DESK_GPU_ZERO_PS_B 7500ull
#define DESK_GPU_WARM_SLICE_NS 4000000ull
/* The calibration's probe and the resident strips' plane use: at most this
 * many rows of the window's frame a step (each row's front-plane pages are
 * zeroed by the kernel at their first use: about 7.5 ns a byte of the T23's
 * write-combined stores, 31 us a 1024-pixel row). */
#define DESK_GPU_TOUCH_ROWS 128
/* An asynchronous 3D frame's CPU part: Mesa's submission and the two DRM
 * requests (the draw and the queued copy); the engine draws while the CPU
 * stages, and the next frame's finish waits for what is left of it. */
#define DESK_GPU_ASYNC_CPU_NS 400000ull

/* Why a motion did or did not use the 3D engine (the record's gpu=). */
enum desk_gpu_reason {
    DESK_GPU_OFF = 0,        /* not wanted: a small window, an opening kind, no image */
    DESK_GPU_ON,             /* the 3D engine drew the image */
    DESK_GPU_UNAVAILABLE,    /* no backend (no Mesa, no device node) */
    DESK_GPU_REFUSED,        /* 3D not qualified, quarantined or busy (QUERY) */
    DESK_GPU_MEMORY,         /* the strips do not fit the card texture heap */
    DESK_GPU_SLOW,           /* its first frame would not fit a refresh at this machine's rate */
    DESK_GPU_BUSY,           /* another client (a game, a GL window) has the device */
    DESK_GPU_LEASE,          /* the display is not the desktop's */
    DESK_GPU_YIELD,          /* lost the device to another client during the motion */
    DESK_GPU_FAULT,          /* a 3D fault: no 3D path for the rest of the session */
    DESK_GPU_DISABLED,       /* an earlier fault this session */
    DESK_GPU_LATE,           /* the device and textures took longer than DESK_GPU_LOAD_NS */
    DESK_GPU_CURSOR,         /* a software pointer (the GPU copy would cover it) */
    DESK_GPU_UNCALIBRATED,   /* this machine's 3D rate not measured yet (desk_anim3d_idle) */
    DESK_GPU_START,          /* round 2: round 4 moves this window's image sooner (DESK_GPU_START_NS) */
    DESK_GPU_LOADING,        /* round 2: its strips would not be in within DESK_GPU_LOAD_NS on this machine */
};
const char *desk_anim3d_reason_name(unsigned reason);

/* ---- hooks (declared weak by their callers) ----
 * client.c, before a close's or minimise's hold (the box the screen keeps)
 * of the image's box (the window's frame): 1 when the 3D engine will carry
 * this motion (its device is open; the hold must keep no off-screen rows),
 * 0 otherwise (a refused OPEN too: the hold may take round 4's rows). */
int desk_anim3d_prepare(struct desktop *, struct desk_box hold, struct desk_box image, int kind, int index);
/* client.c, once the image is taken and the record reset: binds the image. */
void desk_anim3d_start(struct desktop *);
/* client.c: the largest image (pixels) the 3D path draws within a refresh
 * for this motion: UINT64_MAX while it carries it, 0 otherwise. */
uint64_t desk_anim3d_budget_px(const struct desktop *);
/* client.c desk_animation_tick, every turn: while the device and the
 * textures load the motion waits at its start (0); the 3D path was lost:
 * -2 before the image moved (the motion goes on without an image,
 * desk_animation_imageless), -1 after (the motion ends now). */
int desk_anim3d_tick(struct desktop *);
/* client.c: the motion ended or was replaced. */
void desk_anim3d_end(struct desktop *);
/* Round 2 (lead decision 2026-11-22 item 7): an open, restore or maximise of
 * a maximised window through the 3D engine, the close reversed: smoothstep
 * growth, the fade-in over the first half drawn by the CPU (an open, a
 * restore out of the taskbar button) while the strips upload, the 3D engine
 * from the first opaque frame, and a last frame of the whole image at the
 * window's frame drawn exact (nearest sampling at scale one), after which
 * the hold's commit presents only what the image does not cover
 * (compositor.c desk_hold_gpu_cover). client.c: 1 while the 3D engine
 * carries such a motion (its curve and its image: the window drawn alone). */
int desk_anim3d_opening(const struct desktop *);
/* client.c desk_animation_tick at the end of an opening motion: 1 while its
 * last frame is still to be drawn (the motion goes on for it). */
int desk_anim3d_final(struct desktop *);
/* compositor.c: the image box the 3D engine draws this frame (1), which the
 * CPU neither paints nor presents. */
int desk_anim3d_owned(const struct desktop *, struct desk_box *);
/* compositor.c: the measured cost of a pixel drawn by the 3D path (ps),
 * for the staging budget beside it. */
uint64_t desk_anim3d_rate_ps(const struct desktop *);
uint64_t desk_anim3d_ready_ns(const struct desktop *);
/* compositor.c: the running motion is carried by the 3D engine (its record
 * says gpu=on): what it uncovers is presented as rows. */
int desk_anim3d_carried(const struct desktop *);
/* compositor.c sprite_fit: the part of this frame the 3D path's own step
 * takes (a load step) beside the staging. */
uint64_t desk_anim3d_reserve_ns(const struct desktop *);
/* compositor.c redraw_frame, after the frame's own presents and its marker
 * wait: the 3D frame (one load step, or the image drawn and copied);
 * frame_begin is the frame's begin (round 2: the load step's budget). */
void desk_anim3d_frame(struct desktop *, uint64_t frame_begin);
/* compositor.c desk_accel_cache_step, the desktop's idle turns: the
 * calibration's next step; 1 while it has work (the device open: the 2D
 * off-screen rows are the 3D heap, no cache step may run), 2 when it just
 * closed the device (the rows are back as a new cache epoch), 0 none. */
int desk_anim3d_idle(struct desktop *, uint64_t now);
/* ---- round 3 hooks ----
 * compositor.c redraw_frame (before the frame's first access to the
 * screen) and desk_accel_cache_step: a 3D frame or load left work queued:
 * finish it now (the engine back to the 2D owner). Returns the wait (ns). */
uint64_t desk_anim3d_fence(struct desktop *);
/* compositor.c: 1 when the running 3D motion's frames are asynchronous (the
 * last copy was queued): the staging may run after the 3D step. */
int desk_anim3d_async(const struct desktop *);
/* compositor.c prestage: the window whose close the 3D path would carry
 * and whose scene behind is worth staging ahead (the focused large window:
 * visible, above the CPU image budget), or -1. */
int desk_anim3d_candidate(const struct desktop *);
/* compositor.c scene(): the RAM frame was composed in this box (the
 * resident strips over it are stale). */
void desk_anim3d_ram_changed(struct desktop *, struct desk_box);
/* compositor.c exports for anim3d.c (round 3): learn the cache epoch at once
 * after the device closed outside an idle turn (the rows are back), and the
 * pre-staged scene's figures for the record. */
void desk_accel_rows_back(struct desktop *);
/* ---- round 4 (lead decisions 2026-11-22 17:40) ----
 * Item 1, compositor.c present_move: a window move's frame needs off-screen
 * memory (page 1 to flip, the staging rows of a banded downward move) while
 * the resident strips' device holds it as the 3D heap: the strips are
 * evicted (the device closed, record `[desktop] anim3d evict`), 1 when they
 * were (the caller learns the new cache epoch at once: desk_accel_rows_back).
 * They are built again in the first idle turn without such a move. */
int desk_anim3d_evict(struct desktop *);
uint64_t desk_anim3d_evictions(void);
/* input.c desk_focus (declared weak there): the focus changed; the resident
 * strips of a window that lost it are evicted at once when no maximised
 * window has the focus now. */
void desk_anim3d_focus(struct desktop *);
/* Host tests: 1 = round 2's behaviour (no resident strips and no scene
 * staged ahead: desk_anim3d_candidate is -1); 1 = round 3's (no eviction);
 * 1 = round 3's preparation (a new candidate waits for the quiet time, and
 * an opening motion's strips are not kept: item 5's "before"). */
extern int desk_anim3d_resident_disabled, desk_anim3d_evict_disabled, desk_anim3d_prepare_round3;
/* ---- round 5 (lead decisions 2026-11-22 21:25) ----
 * Item 1: the desktop's 3D client gets a smaller reservation so the 2D
 * caches keep their memory, as X.Org shares off-screen memory between its
 * DRI buffers and EXA (xf86-video-savage 2.3.9 savage_accel.c
 * SavageInitAccel): the device opens with the off-screen rows the 2D path
 * needs left to it (keep_rows, computed from the real cache needs by
 * compositor.c desk_accel_keep_rows), and the strips are kept resident only
 * when they fit the card texture heap that leaves; strips that do not fit
 * are not loaded and that close starts cold. The minimum card heap: below
 * it Mesa caps GL_MAX_TEXTURE_SIZE under the strips' 512 texels (Mesa 7.11.2
 * texmem.c driCalculateMaxTextureLevels with savage_xmesa.c's arguments: a
 * full 512x512x4 mip chain, 4 * (4^10 - 1) / 3 bytes rounded up to the heap's
 * granularity, 256 KiB at this size (driCreateTextureHeap), for each of the
 * two texture units: 3 MiB), and cm_comp_open refuses the context:
 * sdk/mesa/compositor.h CM_COMP_HEAP_MIN (derivation there). */
#define DESK_GPU_HEAP_MIN (2u*(((4u*((1u<<20)-1u)/3u)+262143u)&~262143u))
/* compositor.c: the off-screen rows the 2D caches need while `candidate`
 * (a maximised window carried by resident strips, or -1) is on the screen:
 * the window caches vram_check would place, front-most first, other than
 * the candidate's (the strips are its image; behind a maximised window the
 * wallpaper shows nowhere, so its locked screen of rows is no need), a
 * banded move's largest staging (accel_backend.c band_area: 2 x
 * DESK_ACCEL_CALIBRATE_ROWS) and the keyed WRITE command row. */
uint32_t desk_accel_keep_rows(const struct desktop *, int candidate);
/* compositor.c present_move: the rows the open 3D device leaves to the 2D
 * path (0: none, or no device): a move then finds its staging rows there and
 * evicts nothing, unless it wants page 1 (a flip), which never fits them. */
uint32_t desk_anim3d_keeps_rows(const struct desktop *);
/* Host tests: 1 = round 4's reservation (the device takes every off-screen
 * row, keep_rows 0; eviction for moves and focus as in round 4). */
extern int desk_anim3d_keep_disabled;
/* Host tests (fx-uiperf round 3): 1 = round 2's choice, the 3D path whatever
 * the CPU paths' measured first move (rows written before that rule). */
extern int desk_anim3d_cpu_yield_disabled;
/* Host tests: called with the bytes of every strip content hash (anim3d.c
 * strip_hash: a stale strip whose texels did not change is not uploaded
 * again), so the T23 model charges its CPU time. NULL in the desktop. */
extern void (*desk_anim3d_hash_hook)(uint64_t bytes);
/* Host tests: forget the session state (fault, learned rates). */
void desk_anim3d_reset(void);
/* fx-uiperf round 3: client.c, a motion ended: the first move of a window
 * above the CPU image budget is kept, by the CPU paths or a cold 3D motion
 * (prepare keeps the CPU path where the 3D motion started later in the same
 * state). _note: the same measurement given directly (gpu: 3D, opening kind,
 * a scene staged ahead behind the window). */
void desk_anim3d_motion_done(struct desktop *);
void desk_anim3d_first_note(int gpu, int opening, int prestaged, uint64_t ns);
#endif
