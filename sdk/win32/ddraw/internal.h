/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_DD_INTERNAL_H
#define CIUKI_DD_INTERNAL_H
#include <w32/ddraw.h>
#include <w32/services.h>
#include "provider.h"
#define DD_SLOT_NS 16666667ull
#define DD_MAX_RECTS 1024u
/* fx-scperf: an exclusive primary goes out whole at least once a second,
 * whatever its recorded damage: a program that writes outside the rectangle
 * it locked (the frame buffer of a Windows 98 primary shows such writes at
 * once) is seen within a second, at the cost of one whole frame. */
#define DD_WHOLE_REFRESH_NS 1000000000ull
/* fx-scperf round 2: the start of the INTERVAL-th 60 Hz slot after NOW, on
 * the kernel presenter's own grid (vga_presenter.c cvp_present_deadline:
 * sixtieths of each whole second of CLOCK_MONOTONIC, the tick clock the
 * kernel's FRAME pacing reads). A frame is due from this time on; the
 * kernel's FRAME then never waits inside the call (trial upd12r: ddraw's
 * own grid, taken before the call, let StarCraft's game thread into
 * FRAME up to a whole refresh early, 19-27 ms per second in the kernel's
 * pacing sleep). */
static inline uint64_t dd_slot_after(uint64_t now, DWORD interval) {
  uint64_t sec = now / 1000000000u;
  uint64_t slot = (now % 1000000000u) * 60u / 1000000000u + (interval ? interval : 1);
  return sec * 1000000000u + (slot * 1000000000u + 59u) / 60u;
}
/* fx-scperf round 2: one "[ddraw] cadence" record per DD_CADENCE_NS while
 * a device presents exclusively (the pacing worker writes it): the game's
 * displayed-frame intervals and the time its threads spent in the kernel
 * FRAME call. hist: <=17, <=20, <=34, <=50, >50 ms. */
#define DD_CADENCE_NS 2000000000ull
struct dd_cadence {
  uint64_t start, last;
  DWORD presents, by_tick, refused, updates, gaps, gap_min, gap_max, over20;
  DWORD hist[5], frame_max_us, game_max_us;
  uint64_t gap_total, frame_total_us;
};
#define API W32API
struct dd_object {
  struct dd_object *next;
  DWORD kind, refs, bytes;
  DWORD provider_busy;
  /* fx-d3dsav round 2: a device's IDirect3D, 2, 3, 7 are entries 7-10. */
  DD interfaces[11];
};
struct dd_device;
/* fx-wormsdd: object kinds: 1 device, 2 surface, 3 palette, 4 clipper, and 5
 * a device handed to Wine's DirectDraw by QueryInterface(IID_IDirect3D*)
 * (direct3d.c): its interfaces forward to Wine's object from then on. */
#define DD_KIND_FORWARD 5u
struct dd_palette {
  struct dd_object base;
  /* Creation through DD4/DD7 retains that interface, independently of
   * attachments and of any private rendering view (Wine refcount.c). */
  DD *parent;
  DWORD flags;
  PALETTEENTRY colors[256];
};
struct dd_clipper {
  struct dd_object base;
  uintptr_t hwnd;
  RECT *rects;
  DWORD count, changed, initialized;
};
struct dd_private {
  struct dd_private *next;
  DDGUID key;
  DWORD size, flags, uniqueness;
  void *data;
};
struct dd_surface {
  struct dd_object base;
  struct dd_surface *next, *attached[3], *depth;
  struct dd_device *device;
  DD *parent; /* DD4/DD7 creating interface; legacy surfaces use a storage pin. */
  DWORD count, implicit, caps, lost, locked, lock_flags, busy, uniqueness;
  /* fx-d3dsav2d: busy is a normal-level present's (surface.c dd_present:
   * USER/GDI read the primary with the DirectDraw lock released). busy_tid:
   * the presenting thread; busy_waiters: callers that asked to wait for it
   * (dd_surface_idle), woken when it ends. */
  DWORD busy_tid;
  volatile uint32_t busy_waiters;
  /* fx-wormsrun: an implicit surface whose complex root was destroyed while
   * the application still held a reference (GetAttachedSurface): storage
   * returned, unlinked from the device, lost until its last Release. */
  DWORD orphan;
  DWORD created_generation;
  struct dd_d3d_child *legacy_device;
  DDPF format; /* Exact texture/depth format; zero for ordinary RGB surfaces. */
  struct w32_dib dib;
  void *allocation, *lock_pointer;
  DWORD allocation_bytes, charge;
  RECT lock_rect;
  DDKEY source_key, dest_key;
  DWORD keys;
  struct dd_palette *palette;
  struct dd_clipper *clipper;
  HDC dc;
  struct dd_private *private_data;
  DDCOLOR color;
  DDGAMMA gamma;
  DWORD resident_id, resident_token, resident_generation, resident_stale, resident_dc;
  DWORD resident_ram, resident_ram_token, resident_ram_generation; /* fx-hlblack2: the lease during which CPU drawing reached this surface without resident storage */
};
struct dd_device {
  struct dd_object base;
  struct dd_device *next;
  struct dd_surface *surfaces, *primary;
  uint64_t provider_bytes[2];
  uint64_t provider_peak;
  uintptr_t hwnd;
  DWORD coop, mode_set, generation, dirty, windowed_shim;
  DWORD palette_pending, gamma_pending;
  /* fx-ddraw8b: entries [palette_first, palette_end) of the primary's
   * palette wait for the next frame slot (one hardware load per frame).
   * fx-wormsmatch round 2: palette_due, the slot from which the next load
   * may go (one load per 60 Hz slot, dd_palette_flush), on its own grid:
   * a palette change no longer sends a frame of the front buffer nor moves
   * the next Flip's slot. */
  DWORD palette_first, palette_end;
  uint64_t palette_due;
  struct dd_display display;
  struct dd_mode mode;
  struct dd_lease lease;
  uint64_t next_frame;
  /* fx-scperf: the primary's area changed since its last exclusive frame
   * (Wine 10.0 ddraw primary_lock and the Blt rectangles it hands to
   * ddraw_surface_update_frontbuffer): the union damage_rect when
   * damage_any, everything when damage_whole. whole_due: the next frame
   * sent whole whatever its damage (DD_WHOLE_REFRESH_NS). presenting: a
   * frame of this device is in the kernel with the DirectDraw lock
   * released (dd_present); a Flip waits for its end, a present that
   * arrives meanwhile leaves its damage for the next slot. */
  RECT damage_rect;
  DWORD damage_any, damage_whole;
  volatile DWORD presenting;
  volatile uint32_t presenting_waiters;
  uint64_t whole_due;
  /* fx-wormsmatch: what this device's exclusive presenter did since its
   * last [ddraw] lease-frames record (surface.c dd_frames_line): Flips,
   * frames sent (partial: a damage rectangle; ticks: by the pacing
   * worker), refused frames, palette changes and hardware palette loads,
   * writes to the front buffer outside a Flip (Unlock, ReleaseDC, Blt),
   * lost and restored primaries. */
  struct {
    uint64_t since;
    DWORD flips, frames, partial, ticks, refused, palette_sets, dac_loads;
    DWORD front_locks, front_dcs, front_blts, lost, restores;
    /* fx-wormsflick: Flips with a target override (front and target
     * exchange their memory); palette loads sent in the same present as a
     * frame (with_frame) or on their own (alone); frames the kernel showed
     * at a vertical retrace (DD_FRAME_RETRACE). */
    DWORD flip_overrides, palette_with_frame, palette_alone, retrace_frames;
  } stats;
  /* fx-wormsflick: the last closed window's lease-sync counters, until the
   * pacing worker takes their line (dd_sync_line). */
  struct {
    DWORD due, window_ms, flips, overrides, with_frame, alone, retrace;
  } sync_record;
  /* fx-scperf round 2: in_tick: the pacing worker's w32_ddraw_tick is
   * presenting (set and read under the DirectDraw lock); cadence: the
   * current record window. */
  DWORD in_tick;
  struct dd_cadence cadence;
  /* fx-wormsmatch round 2: the pacing worker sent this device's last frame
   * or palette load and looks again at the next slot (a program drawing
   * into its primary or fading its palette all the time needs no wake per
   * frame); cleared by a pass that finds nothing left (objects.c). */
  DWORD linger;
  /* Factory origin and explicit non-display board forwarding. Normal roots
   * keep authored DD/D3D vtables; wine[] is used only by the board COM bind. */
  DWORD created_ex, handover;
  /* DirectX 7 SDK factory families: legacy D3D1/2/3 or modern D3D7.
   * DD-interface QI and Initialize never change this mask. */
  DWORD d3d_mask;
  DWORD legacy_surface_pins;
  DWORD com_pending; /* COM activation requires Initialize before device methods. */
  uintptr_t driver;
  void *wine[4], *wine_d3d[4];
  const struct dd_provider_ops *provider_ops;
  void *provider_root;
  struct dd_provider_view *provider_views;
  DWORD provider_busy;
  volatile uint32_t provider_waiters;
  uint64_t provider_serial;
  struct dd_provider_display provider_display;
  /* fx-triwin32 round 2: the provider refused a root (a display without 3D,
   * DDRAW_NO3D) for this display snapshot and driver. Later Direct3D calls
   * return DDERR_UNSUPPORTED without a new GL adapter attempt or a resident
   * readback; a mode set, cooperative change or driver change retries. */
  DWORD provider_refused;
  uintptr_t provider_refused_driver;
  struct dd_provider_display provider_refused_display;
  struct dd_d3d_child *d3d_children;
  /* fx-d3dsav round 14 (glcaps.c): DDCAPS2_CANRENDERWINDOWED, asked of
   * opengl32 at the first GetCaps for the creation-time display depth. */
  DWORD window_caps_asked, window_caps;
};
extern const void *const dd_device_vt[4][30];
extern const void *const dd_surface_vt[5][49];
extern const void *const dd_palette_vt[],
    *const dd_clipper_vt[], *const dd_gamma_vt[], *const dd_color_vt[];
extern const struct dd_backend dd_native_backend;
/* fx-d3dsav round 2 (direct3d.c): Direct3D without a HAL. */
extern const void *const dd_direct3d_vt[4][12];
extern const void *const dd_bridge_root_vt[4][12];
extern const void *const dd_bridge_texture_vt[2][8];
DDRESULT dd_bridge_surface_query(DD *, const DDGUID *, void **);
void dd_bridge_destroy(struct dd_object *);
void dd_bridge_detach(struct dd_device *);
void dd_bridge_forget(struct dd_object *);
DD *dd_bridge_outer(struct dd_object *);
extern const DDGUID dd_direct3d_iids[4];
extern DWORD dd_direct3d_no_hal;
/* Static supported-family QI; private Wine module export resolution. */
DDRESULT dd_direct3d_query(DD *, unsigned index, const DDGUID *, void **);
extern DWORD dd_direct3d_proven; /* explicit board diagnostic only */
/* fx-d3dctx: process-use diagnostics, written once per process (direct3d.c
 * direct3d:requested) and at each change of the provider choice
 * (provider.c); host tests reset them between modelled processes. */
extern DWORD dd_direct3d_requested, dd_provider_choice;
extern void *(*dd_wine_proc)(const char *);
/* provider.c: internal resource operations, called with the DD lock held.
 * Every call into Wine drops that lock. Views contain only private pointers. */
struct dd_provider_view {
  struct dd_provider_view *next;
  struct dd_object *object;
  void *private;
  DWORD cpu_newer, provider_newer;
  uint64_t serial;
};
DDRESULT dd_provider_open(struct dd_device *);
DDRESULT dd_provider_view(struct dd_device *, DD *, void **);
DDRESULT dd_provider_read(struct dd_surface *);
DDRESULT dd_provider_drawable(struct dd_surface *);
DDRESULT dd_provider_flip(struct dd_surface *, DD *, DWORD, DWORD);
DDRESULT dd_provider_window(struct dd_surface *, const RECT *, struct dd_surface *, const RECT *, DWORD);
void dd_provider_written(struct dd_surface *);
void dd_provider_modified(struct dd_surface *);
void dd_provider_forget(struct dd_object *);
void dd_provider_close(struct dd_device *);
void dd_provider_settle(struct dd_device *);
BOOL dd_unlink(struct dd_object *); /* objects.c: off the object list */
/* fx-d3dsav round 14 (glcaps.c): Wine's per-family/depth windowed rendering
 * question (opengl32 gl_caps_window over a capability context of a hidden
 * window at display depth BITS), asked without the DirectDraw lock; the
 * export, library load and unload resolvers (host tests replace them). */
BOOL dd_gl_window_rendering(DWORD bits);
/* fx-voodoo12 round 3 (glcaps.c, device.c): the 3D add-in board, DirectDraw's
 * non-display device: opengl32's gl_board_query (INFO: PCI device, revision,
 * frame-buffer and texture bytes), FALSE without a board. Round 4: its GUIDs
 * as the 3dfx kit INFs register them, [0] Voodoo Graphics (121a:0001), [1]
 * Voodoo2 (121a:0002), shared with the Wine 9 platform patch's DirectDraw
 * (CIUKI_VOODOO_DEVICE_GUID). */
BOOL dd_gl_board(DWORD info[4]);
/* fx-d3d89 round 2 (glcaps.c): the primary display adapter's identity
 * (opengl32 gl_adapter_query): INFO PCI vendor, device, video memory bytes. */
BOOL dd_gl_adapter(DWORD info[4], char *description, DWORD size);
extern const DDGUID dd_voodoo_guids[2];
extern void *(*dd_gl_proc)(const char *module, const char *name);
extern void *(*dd_gl_load)(const char *module, BOOL *loaded);
extern BOOL(API *dd_gl_free)(void *module);
/* Validate public resource arguments by vtable before reading their layout. */
BOOL dd_interface_is(const DD *, DWORD kind);
extern const void *const dd_forward_vt[4][30];
extern const void *const dd_forward_d3d_vt[4][12];
/* fx-hlplay round 5 (device.c): a 16-bit lease of WxH is 1:5:5:5. */
BOOL dd_lease_mode_555(const struct dd_display *, DWORD w, DWORD h);
extern const struct dd_backend *dd_backend;
extern struct dd_device *dd_devices;
extern DWORD dd_bytes, dd_budget;
extern uint64_t dd_private_bytes, dd_storage_peak;
DWORD dd_storage_available(void);
BOOL dd_storage_reserve(uint64_t);
void dd_storage_return(uint64_t);
void dd_lock(void);
void dd_unlock(int *);
DWORD dd_suspend(void);
void dd_resume(DWORD);
#define GUARD int dd_guard __attribute__((cleanup(dd_unlock))) = (dd_lock(), 0)
void *dd_alloc(DWORD);
void dd_free(void *);
void dd_init(struct dd_object *, DWORD, DWORD, const DWORD *,
             const void *const *const *, DWORD);
DDRESULT dd_com_create(const DDGUID *, void **, BOOL modern);
DDRESULT API dd_query(DD *, const DDGUID *, void **);
DWORD API dd_add(DD *);
DWORD API dd_release(DD *);
void dd_device_unpin(struct dd_device *);
BOOL dd_equal(const DDGUID *, const DDGUID *);
void dd_sync(struct dd_device *);
void dd_lose(struct dd_device *);
void dd_device_finalized(struct dd_device *);
void dd_native_start(void);
void dd_native_stop(void);
void dd_native_frame_release(void); /* fx-hlplay round 2 */
BOOL dd_resident_ensure(struct dd_surface *);
struct ciuki_present2d;
DDRESULT dd_native_surface(const struct dd_lease *, struct ciuki_present2d *);
void dd_native_presented(const struct dd_lease *);
DDRESULT dd_resident_read(struct dd_surface *);
DDRESULT dd_resident_write(struct dd_surface *, const RECT *);
DDRESULT dd_resident_show(struct dd_surface *, DWORD);
DDRESULT dd_resident_blt(struct dd_surface *, const RECT *, struct dd_surface *, const RECT *, BOOL, DWORD);
void dd_resident_forget(struct dd_surface *);
void dd_resident_dc(struct dd_surface *, BOOL);
DDRESULT dd_native_window_mode(uintptr_t, DWORD, DWORD);
DDRESULT dd_native_exclusive_window(uintptr_t, BOOL, BOOL); /* window, changes, band (fx-ddrawtop round 4) */
DDRESULT dd_native_fullscreen_window(uintptr_t, DWORD, DWORD); /* fx-wormsplay */
void dd_native_exclusive_end(uintptr_t, uintptr_t, BOOL); /* fx-ddrawtop */
void dd_native_exclusive_primary(uintptr_t); /* fx-ddrawtop round 4 */
DDRESULT dd_native_exclusive_show(uintptr_t, BOOL); /* fx-hlreturn: the deferred show; before a mode request */
void dd_native_exclusive_shown(uintptr_t); /* fx-hlreturn round 7: SetDisplayMode returns; its mode show's hold ends */
BOOL dd_native_window_live(uintptr_t);
void dd_native_record_modes(DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD);
/* fx-wormsmatch (surface.c): the window of D's lease-frames counters opens
 * at its first exclusive frame; round 2: its "[ddraw] lease-frames" line
 * into LINE (0: no window due at NOW, or the 300 records of the process
 * written), restarting the window. The pacing worker writes it with no
 * lock held, as the cadence line (native.c). */
void dd_stats_frame(struct dd_device *, uint64_t now);
DWORD dd_frames_line(struct dd_device *, uint64_t now, char *line, DWORD size);
DWORD dd_frames_take(char *line, DWORD size); /* objects.c, takes the lock */
/* fx-wormsflick (surface.c): the "[ddraw] lease-sync" line of the window
 * whose lease-frames line was taken last (0: none due); dd_sync_take
 * (objects.c) takes the lock, as dd_frames_take. */
DWORD dd_sync_line(struct dd_device *, char *line, DWORD size);
DWORD dd_sync_take(char *line, DWORD size);
#define DD_FRAMES_NS 2000000000ull
/* fx-wormsmatch round 2 (objects.c): the pacing worker sleeps until a frame
 * or a palette load is due or a record window ends, or until a present
 * signals it, as a flip waits for the vertical blank; it no longer polls
 * every millisecond (trial upd12r: ~980 CIUKI_SYS_SLEEP_MS a second with
 * nothing to present). dd_pacing_signal: work was left for the worker that
 * is due at DUE (CLOCK_MONOTONIC ns); it wakes the worker only when it
 * sleeps past DUE. dd_pacing_due: when the worker must run again
 * (DD_PACING_IDLE: only when signalled), at least one slot after NOW when
 * something due could not go. The worker's sleep: dd_pacing_sleep 0 awake,
 * 1 until dd_pacing_until (CLOCK_MONOTONIC ms), 2 until signalled. */
#define DD_PACING_IDLE (~0ull)
extern volatile uint32_t dd_pacing_word, dd_pacing_sleep, dd_pacing_until;
void dd_pacing_signal(uint64_t due);
uint64_t dd_pacing_due(uint64_t now);
/* fx-wormsmatch round 2 (surface.c): the pending entries of D's primary
 * palette to the display, at most one load per slot, with no frame when
 * the display's own palette shows them (DD_PALETTE_SHOWN); the caller
 * holds the DirectDraw lock. 1: a load was made. */
BOOL dd_palette_flush(struct dd_device *d);
/* fx-scperf round 2 (surface.c): the "[ddraw] cadence" line of D's window
 * into LINE (0: no window due at NOW), restarting the window; the native
 * backend's pacing worker writes it to the log (native.c). */
DWORD dd_cadence_line(struct dd_device *, uint64_t now, char *line, DWORD size);
DWORD dd_cadence_take(char *line, DWORD size); /* objects.c, takes the lock */
DDRESULT dd_present(struct dd_surface *, BOOL, DWORD);
/* fx-scperf (surface.c): S changed inside AREA (NULL: anywhere); recorded
 * for its device's next exclusive frame when S is that device's primary. */
void dd_damage(struct dd_surface *s, const RECT *area);
/* fx-scperf (surface.c): wait, lock released, until no frame of D is in the
 * kernel; the caller holds the DirectDraw lock. */
void dd_present_settle(struct dd_device *d);
DDRESULT dd_create_surface(DD *, const DDDESC *, DD **, void *);
DDRESULT dd_create_palette(DD *, DWORD, PALETTEENTRY *, DD **, void *);
DDRESULT dd_create_clipper(DD *, DWORD, DD **, void *);
void dd_palette_update(struct dd_palette *, DWORD, DWORD);
void dd_surface_destroy(struct dd_surface *);
void dd_surface_detach_private(struct dd_surface *);
DDRESULT dd_description(DD *, DDDESC *, BOOL);
DDRESULT dd_surface_ready(struct dd_surface *, DWORD, DWORD);
/* fx-d3dsav2d: S is not lost, locked, in a DC or in a provider call, and no
 * normal-level present reads it (busy, dd_present: USER's GetDC, GDI's
 * StretchDIBits and ReleaseDC with the DirectDraw lock released, on the
 * pacing worker or another program thread). That present is DirectDraw's
 * own work on the surface, the busy bitbltter of Microsoft's
 * IDirectDrawSurface7::Blt: DDBLT_WAIT "Postpones the DDERR_WASSTILLDRAWING
 * return value if the bitbltter is busy, and returns as soon as the bitblt
 * can be set up or another error occurs", DDBLT_DONOTWAIT "returns
 * DDERR_WASSTILLDRAWING if the bitbltter is busy"; IDirectDrawSurface7::Lock
 * with DDLOCK_WAIT (its default) "retries until a lock is obtained or another
 * error occurs, such as DDERR_SURFACEBUSY". A caller with WAIT_FLAG in FLAGS
 * therefore waits for the present's end and looks again; without it,
 * DDERR_WASSTILLDRAWING. It answered DDERR_SURFACEBUSY to a waiting caller
 * (f5-11, dbe7b8dd6): release suite acc-d3dsav-d3d7-2d on chain20
 * (a4446a3dd), "RESULT fail stage=normal2d-primary-blt hr=887601ae", a
 * DDBLT_WAIT Blt of the program thread while the worker's present was held
 * by the window manager's open animation. Wine 10.0 has no such refusal: its
 * front-buffer update (dlls/ddraw/surface.c
 * ddraw_surface_update_frontbuffer) runs under the wined3d mutex the next
 * Blt takes, and wined3d_texture_blt answers WINEDDERR_SURFACEBUSY only for
 * a mapped sub-resource (Lock, GetDC), as here. Two callers never wait:
 * the presenting thread itself (its USER/GDI calls may enter DirectDraw
 * again: it would wait for itself) and ExitProcess's thread after the
 * other threads were terminated (a present left busy never ends;
 * dd_present_settle's rule); both keep DDERR_SURFACEBUSY. The caller holds
 * the DirectDraw lock (GUARD). dd_surface_ready (surface.c) adds the
 * provider read; provider.c calls this directly. Inline: the fixtures that
 * link a historical surface.c with today's provider.c (test_hlreturn) need
 * no stub. */
static inline DDRESULT dd_surface_idle(struct dd_surface *s, DWORD flags, DWORD wait_flag) {
  const struct w32_services *svc = w32_get_services();
  for (;;) {
    dd_sync(s->device);
    if (s->lost)
      return DDERR_SURFACELOST;
    if (s->locked || s->dc || s->base.provider_busy || s->device->provider_busy)
      return DDERR_SURFACEBUSY;
    if (!__atomic_load_n(&s->busy, __ATOMIC_SEQ_CST))
      return 0;
    if (!(flags & wait_flag))
      return DDERR_WASSTILLDRAWING;
    if (s->busy_tid == svc->thread_id(svc->opaque) || w32_exit_takeover())
      return DDERR_SURFACEBUSY;
    dd_add(&s->base.interfaces[0]); /* the storage outlives the wait */
    __atomic_add_fetch(&s->busy_waiters, 1, __ATOMIC_SEQ_CST);
    DWORD depth = dd_suspend();
    if (__atomic_load_n(&s->busy, __ATOMIC_SEQ_CST))
      svc->wait_word(svc->opaque, (volatile uint32_t *)&s->busy, 1);
    dd_resume(depth);
    __atomic_sub_fetch(&s->busy_waiters, 1, __ATOMIC_SEQ_CST);
    dd_release(&s->base.interfaces[0]);
  }
}
BOOL dd_rect_valid(RECT, const struct w32_dib *);
DDRESULT dd_clip_rects(struct dd_clipper *, RECT *, DWORD *);
void dd_set_format(struct w32_dib *, DWORD);
void dd_pixel_format(const struct w32_dib *, DDPF *);
/* fx-hlplay round 4: a 16-bit layout of an x1r5g5b5 lease (X555: the lease
 * is 5:5:5); nothing for other depths or a 5:6:5 lease. */
static inline void dd_lease_masks(struct w32_dib *dib, BOOL x555) {
  if (dib->bpp == 16 && x555) {
    dib->masks[0] = 0x7c00;
    dib->masks[1] = 0x3e0;
    dib->masks[2] = 31;
  }
}

/* fx-hlfix: XRGB1555 to RGB565 exactly as the DIB engine converts through
 * 24-bit RGB (gdi32/dib.c expand, then w32_dib_encode): red and blue keep
 * their five bits, green 5->8->6 bits is (g << 1) | (g >> 4). */
static inline uint16_t dd_555_to_565(uint16_t v) {
  unsigned g = (v >> 5) & 31u;
  return (uint16_t)(((v >> 10) & 31u) << 11 | ((g << 1) | (g >> 4)) << 5 | (v & 31u));
}
/* fx-hlplay round 4: RGB565 to XRGB1555 (an RGB565 surface presented on a
 * 5:5:5 lease) as the DIB engine converts through 24-bit RGB: green
 * 6->8->5 bits keeps its five high bits (g >> 1); the X bit is 0. */
static inline uint16_t dd_565_to_555(uint16_t v) {
  return (uint16_t)(((v >> 11) & 31u) << 10 | ((v >> 6) & 31u) << 5 | (v & 31u));
}
static inline void dd_565_to_555_row(uint8_t *dst, const uint8_t *src, DWORD width) {
  for (DWORD x = 0; x < width; x++) {
    uint16_t v;
    __builtin_memcpy(&v, src + x * 2, 2);
    v = dd_565_to_555(v);
    __builtin_memcpy(dst + x * 2, &v, 2);
  }
}
static inline void dd_555_to_565_row(uint8_t *dst, const uint8_t *src, DWORD width) {
  for (DWORD x = 0; x < width; x++) {
    uint16_t v;
    __builtin_memcpy(&v, src + x * 2, 2);
    v = dd_555_to_565(v);
    __builtin_memcpy(dst + x * 2, &v, 2);
  }
}
#endif
