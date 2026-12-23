/* SPDX-License-Identifier: MIT
 * Integer-only CPU compositor. All drawing is clipped before pixel access. */
#include "desktop.h"
/* Small host/LOGON links without client.c cannot arm a capture. */
__attribute__((weak)) void desk_trace_words(struct desktop *d, unsigned e, const uint64_t *v, unsigned n)
{ (void)d; (void)e; (void)v; (void)n; }
__attribute__((weak)) void desk_trace_bytes(struct desktop *d, unsigned e, const void *p, size_t n)
{ (void)d; (void)e; (void)p; (void)n; }
__attribute__((weak)) void desk_trace_frame(struct desktop *d, int end, uint64_t measured_ns) { (void)d; (void)end; (void)measured_ns; }
__attribute__((weak)) void desk_trace_image(struct desktop *d, int i, const uint32_t *p, uint32_t w, uint32_t h, uint32_t stride)
{ (void)d; (void)i; (void)p; (void)w; (void)h; (void)stride; }
__attribute__((weak)) int desk_trace_adopt(struct desktop *d, void *p) { (void)d; (void)p; return 0; }
#include "fd_guard.h"
/* fx-picfreeze round 2: empty fallbacks for programs that link libdeskui without fd_guard.c (the desktop's
 * strong definitions win); the SDK checker refuses undefined weak symbols. */
__attribute__((weak)) void desk_fd_guard(int fd, unsigned role) { (void)fd; (void)role; }
__attribute__((weak)) void desk_fd_unguard(int fd) { (void)fd; }
__attribute__((weak)) unsigned desk_fd_guarded(int fd) { (void)fd; return 0u; }
__attribute__((weak)) unsigned desk_fd_guard_refusals(void) { return 0u; }
#include "saver.h"
#include <ciuki/present_abi.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>   /* fx-picfreeze: PROT_*, MAP_FAILED (output re-creation) */
#include "rows.h"
#include "pointer_image.h"
#include <pthread.h>
#include "worker_role.h"
#include "../../assets/cursors/hourglass.h"
#include "../../assets/cursors/ciuki_ani.h"
#include "../libdeskui/deskui.h"
#include "l10n.h"   /* fx-l10n */
#pragma weak du_commands
/* f2-95 (lead amendment): damage and clip regions are the X11 sample
 * server's region algorithms as maintained in pixman 0.46.4 (MIT,
 * third_party/pixman, pinned in its README.md), compiled into this unit
 * with internal linkage; nothing floating point is emitted. */
static void *region_malloc(size_t);
static void *region_realloc(void *, size_t);
static void region_free(void *);
#define CIUKI_PIXMAN_ALLOC region_malloc
#define CIUKI_PIXMAN_REALLOC region_realloc
#define CIUKI_PIXMAN_FREE region_free
/* Any allocator macros of the includer (host footprint harness) return
 * afterwards; only the region code sees the pool. */
#pragma push_macro("malloc")
#pragma push_macro("realloc")
#pragma push_macro("free")
#undef malloc
#undef realloc
#undef free
#include "../../third_party/pixman/pixman-region32.c"
#undef malloc
#undef realloc
#undef free
#pragma pop_macro("free")
#pragma pop_macro("realloc")
#pragma pop_macro("malloc")
/* Region data comes from a fixed pool: the desktop allocates nothing after
 * its first frame (f2-55/f2-60, tests/host/desktop/test_memory_footprint.py).
 * The compositor runs on the desktop's main thread only. A request beyond
 * the pool fails like an exhausted heap: pixman marks the region broken
 * and the callers below fall back to a covering box. */
#define REGION_SMALL_RECTS 32
#define REGION_LARGE_RECTS 512
#define REGION_SMALL_BLOCKS 64
#define REGION_LARGE_BLOCKS 4
#define REGION_BYTES(n) (sizeof(pixman_region32_data_t)+(size_t)(n)*sizeof(pixman_box32_t))
static long region_small[REGION_SMALL_BLOCKS][REGION_BYTES(REGION_SMALL_RECTS)/sizeof(long)+1];
static long region_large[REGION_LARGE_BLOCKS][REGION_BYTES(REGION_LARGE_RECTS)/sizeof(long)+1];
static uint64_t region_small_used; static unsigned region_large_used;
static void *region_malloc(size_t n)
{
    if (n<=sizeof(region_small[0])) for (unsigned i=0;i<REGION_SMALL_BLOCKS;i++)
        if (!(region_small_used&(1ull<<i))) { region_small_used|=1ull<<i; return region_small[i]; }
    if (n<=sizeof(region_large[0])) for (unsigned i=0;i<REGION_LARGE_BLOCKS;i++)
        if (!(region_large_used&(1u<<i))) { region_large_used|=1u<<i; return region_large[i]; }
    return NULL;
}
/* Pool index of p, or -1: small blocks 0..63, large blocks 64.. */
static int region_block(const void *p)
{
    uintptr_t a=(uintptr_t)p, small=(uintptr_t)region_small, large=(uintptr_t)region_large;
    if (a>=small && a<small+sizeof(region_small)) return (int)((a-small)/sizeof(region_small[0]));
    if (a>=large && a<large+sizeof(region_large)) return REGION_SMALL_BLOCKS+(int)((a-large)/sizeof(region_large[0]));
    return -1;
}
static size_t region_capacity(const void *p)
{
    int i=region_block(p);
    return i<0 ? 0 : i<REGION_SMALL_BLOCKS ? sizeof(region_small[0]) : sizeof(region_large[0]);
}
static void region_free(void *p)
{
    int i=region_block(p);
    if (i>=REGION_SMALL_BLOCKS) region_large_used&=~(1u<<(i-REGION_SMALL_BLOCKS));
    else if (i>=0) region_small_used&=~(1ull<<i);
}
static void *region_realloc(void *p, size_t n)
{
    if (!p) return region_malloc(n);
    size_t have=region_capacity(p);
    if (n<=have) return p;
    void *q=region_malloc(n);
    if (!q) return NULL; /* p stays valid, as with realloc */
    memcpy(q,p,have); region_free(p);
    return q;
}
#include "../../assets/cursors/cursors.h"
#include "../../assets/cursors/paint.h"
/* libdeskui also links this unit for glyphs/frames without the desktop server. */
extern void desk_gfx_complete(struct desktop *,int,int,uint64_t,uint64_t) __attribute__((weak));
/* The host benchmark supplies this macro; native builds contain no timers. */
#ifndef DESK_PROFILE
#define DESK_PROFILE(name, ...) do { __VA_ARGS__; } while (0)
#endif
/* The shell (shell.c) is linked only into /Programs/desktop; the demo and the
 * libdeskui programs reuse this file for glyphs and frames without it. */
/* G25: the SoundSentry flash and the Magnifier panel (access_desktop.c). */
extern unsigned desk_access_overlay(const struct desktop *, struct desk_box *) __attribute__((weak));
/* fx-deskaccel: accel_backend.c (lazy RAM frame for engine moves, EXA
 * off-screen manager, vertical blank). Absent: the plain software paths. */
extern int desk_accel_lazy_move(struct desktop *) __attribute__((weak));
extern void desk_accel_stale_add(struct desktop *, struct desk_box) __attribute__((weak));
extern void desk_accel_fresh(struct desktop *, struct desk_box) __attribute__((weak));
extern int desk_accel_stale_hit(const struct desktop *, struct desk_box) __attribute__((weak));
extern void desk_accel_settle(struct desktop *) __attribute__((weak));
extern void desk_accel_settle_all(struct desktop *) __attribute__((weak));
extern int desk_accel_idle(struct desktop *, uint64_t, struct desk_box *) __attribute__((weak));
extern void desk_accel_prepare_timing(struct desktop *) __attribute__((weak));   /* fx-uiperf round 2 */
extern void desk_accel_vblank(struct desktop *, int) __attribute__((weak));
extern void desk_accel_copy_wait(struct desktop *, int, int, uint64_t) __attribute__((weak));
extern int desk_accel_band_plan(struct desktop *, const struct desk_box *, int, const struct ciuki_rect *,
                                struct ciuki_rect *, int, int *) __attribute__((weak));
extern uint64_t desk_accel_frame_deadline(struct desktop *, uint64_t, uint64_t, uint64_t) __attribute__((weak));
extern uint32_t desk_accel_place(struct desktop *, int, uint32_t, int) __attribute__((weak));
extern void desk_accel_offscreen_reset(struct desktop *) __attribute__((weak));
/* fx-animfluid round 5: accel_backend.c defines the real hook; programs that link libdeskui without the
 * accelerated backend get this empty weak definition (the SDK checker refuses undefined weak symbols). */
__attribute__((weak)) void desk_accel_timing_due(struct desktop *d) { (void)d; }
extern void desk_accel_release(struct desktop *) __attribute__((weak));
/* fx-deskaccel round 3: page flipping (accel_backend.h). */
extern uint32_t desk_accel_page(struct desktop *, int) __attribute__((weak));
extern int desk_accel_flip_wanted(struct desktop *, int, int) __attribute__((weak));
extern void desk_accel_engine_rate(struct desktop *, uint64_t, uint64_t) __attribute__((weak));
extern int desk_accel_flip(struct desktop *, uint32_t, uint64_t) __attribute__((weak));
extern int desk_accel_flip_probe(struct desktop *) __attribute__((weak));
/* fx-anim3d (anim3d.c): the window image the 3D engine draws this frame.
 * anim3d.c defines the real hooks in the desktop; programs that link
 * libdeskui without it get these empty weak definitions (the SDK checker
 * refuses undefined weak symbols, as for desk_gpu_window_regenerated). */
__attribute__((weak)) int desk_anim3d_owned(const struct desktop *d, struct desk_box *b) { (void)d; (void)b; return 0; }
__attribute__((weak)) uint64_t desk_anim3d_rate_ps(const struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) uint64_t desk_anim3d_budget_px(const struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) void desk_anim3d_frame(struct desktop *d, uint64_t t) { (void)d; (void)t; }
__attribute__((weak)) int desk_anim3d_idle(struct desktop *d, uint64_t t) { (void)d; (void)t; return 0; }
__attribute__((weak)) uint64_t desk_anim3d_reserve_ns(const struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) int desk_anim3d_preparing(const struct desktop *d) { (void)d; return 0; }
/* LOGON/libdeskui share this renderer without the desktop's client/lease
 * state machine. The full desktop supplies the composed-lease update. */
__attribute__((weak)) void desk_v3_present_update(struct desktop *d) { (void)d; }
__attribute__((weak)) int desk_anim3d_carried(const struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) const char *desk_anim3d_reason_name(unsigned r) { (void)r; return "off"; }
/* fx-anim3d round 3 (anim3d.h, section 16.9): the same for the new hooks.
 * All twelve are called without a null check: their addresses are never
 * NULL now, and gcc's -Werror=address (tests.host.desktop.test_desktop's
 * host builds) refuses such a check; each default returns what an absent
 * hook meant. */
__attribute__((weak)) uint64_t desk_anim3d_fence(struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) uint64_t desk_anim3d_ready_ns(const struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) int desk_anim3d_async(const struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) int desk_anim3d_candidate(const struct desktop *d) { (void)d; return -1; }
/* fx-animsmooth: the backend's cumulative retrace, beam and flip waits
 * (accel_backend.c), read when each frame begins and at its end for an
 * animation frame's share (a weak default: compositor.c links without the
 * backend in some host tests). */
__attribute__((weak)) uint64_t desk_accel_waited_ns(const struct desktop *d) { (void)d; return 0; }
static uint64_t accel_waited_before;
__attribute__((weak)) void desk_anim3d_ram_changed(struct desktop *d, struct desk_box b) { (void)d; (void)b; }
/* fx-anim3d round 4 (anim3d.h): the resident strips evicted for a window
 * move's off-screen memory (none without anim3d.c). */
__attribute__((weak)) int desk_anim3d_evict(struct desktop *d) { (void)d; return 0; }
__attribute__((weak)) uint32_t desk_anim3d_keeps_rows(const struct desktop *d) { (void)d; return 0; }   /* fx-anim3d round 5 */
extern void access_mag_paint(uint32_t *, size_t, struct access_mag_box, const uint32_t *, size_t, struct access_mag_box, unsigned, int, uint32_t) __attribute__((weak));
extern void desk_access_reconcile(struct desktop *) __attribute__((weak));
extern void desk_shell_background(struct desktop *, struct desk_box) __attribute__((weak));
extern void desk_shell_topbar(struct desktop *, struct desk_box) __attribute__((weak));
extern void desk_shell_bar(struct desktop *, struct desk_box) __attribute__((weak));
extern void desk_shell_overlay(struct desktop *, struct desk_box) __attribute__((weak));
extern unsigned desk_shell_occluders(const struct desktop *,struct desk_box *) __attribute__((weak));
extern void desk_shell_start(struct desktop *, struct desk_box) __attribute__((weak));
extern void desk_internal_paint(struct desktop *, int, struct desk_box, struct desk_box) __attribute__((weak));
extern const uint32_t *desk_shell_window_icon(struct desktop *, int, int) __attribute__((weak));
#include "catalog.h"
extern struct desk_box desk_shell_notification_bounds(const struct desktop *) __attribute__((weak));
int desk_notification_intersects(const struct desktop *d, struct desk_box box)
{
    struct desk_box ignored;
    return desk_shell_notification_bounds &&   /* fx-notify: closing panels included */
        desk_intersect(box,desk_shell_notification_bounds(d),&ignored);
}
int desk_intersect(struct desk_box a, struct desk_box b, struct desk_box *out)
{
    int64_t x = a.x > b.x ? a.x : b.x, y = a.y > b.y ? a.y : b.y;
    int64_t ax = (int64_t)a.x+a.w, bx = (int64_t)b.x+b.w;
    int64_t ay = (int64_t)a.y+a.h, by = (int64_t)b.y+b.h;
    int64_t r = ax < bx ? ax : bx, t = ay < by ? ay : by;
    if (a.w <= 0 || a.h <= 0 || b.w <= 0 || b.h <= 0 || r <= x || t <= y) return 0;
    *out = (struct desk_box){(int32_t)x,(int32_t)y,(int32_t)(r-x),(int32_t)(t-y)};
    return 1;
}
struct desk_box desk_frame(uint32_t w, uint32_t h, int32_t x, int32_t y)
{ return (struct desk_box){x,y,(int32_t)w+DESK_BORDER*2,(int32_t)h+DESK_TITLE+DESK_BORDER}; }
struct desk_box desk_content(const struct desk_client *c)
{ if ((c->v3_style&3)==DESK_V3_POPUP) {
      int b=desk_popup_border(c->v3_style); /* fx-bc-w32q round 6 */
      return (struct desk_box){c->frame.x+b,c->frame.y+b,c->frame.w-2*b,c->frame.h-2*b};
  }
  return (struct desk_box){c->frame.x+DESK_BORDER,c->frame.y+DESK_TITLE,c->frame.w-2*DESK_BORDER,c->collapsed ? 0 : c->frame.h-DESK_TITLE-DESK_BORDER}; }
/* The frame plus its theme's drop shadow: the area a frame change repaints. */
struct desk_box desk_outer(const struct desk_client *c)
{
    if ((c->v3_style&3)==DESK_V3_POPUP) return c->frame;
    int32_t s=desk_theme->shadow_size;
    if (!s) return c->frame;
    return (struct desk_box){c->frame.x-s+s/3,c->frame.y-s+s/2,c->frame.w+2*s,c->frame.h+2*s};
}
/* fx-area-shell: the shell's own dialogs are Windows 98 dialog boxes (no
 * WS_MINIMIZEBOX: Run, Shut Down, the shutdown progress, About, message
 * boxes, Not Responding, shortcut properties and wizard, game data): their
 * caption has Close only and they are never minimised. */
int desk_dialog_window(const struct desk_client *c)
{
    switch (c->internal) {
    case DESK_INTERNAL_ABOUT: case DESK_INTERNAL_RUN: case DESK_INTERNAL_SHUTDOWN: case DESK_INTERNAL_MESSAGE:
    case DESK_INTERNAL_POWER: case DESK_INTERNAL_GAME_DATA: case DESK_INTERNAL_END_TASK: case DESK_INTERNAL_SHORTCUT:
    case DESK_INTERNAL_SHORTCUT_WIZARD: case DESK_INTERNAL_RUN_BROWSE: case DESK_INTERNAL_TRANSFER_PROMPT: return 1;
    default: return 0;
    }
}
/* Title-bar hit boxes: theme.c desk_title_button_box, the same in every theme. */
static struct desk_box title_box(const struct desk_client *c, unsigned button)
{
    if ((c->v3_style&3)==DESK_V3_POPUP || ((c->v3_style&3)==DESK_V3_TOOL && button!=DESK_TB_CLOSE)) return (struct desk_box){0};
    if (button!=DESK_TB_CLOSE && desk_dialog_window(c)) return (struct desk_box){0};
    /* G15 WS_EX_CONTEXTHELP: the "?" takes the minimise slot and the window has no minimise or zoom. */
    int help=(c->v3_style&DESK_V3_CONTEXTHELP)!=0;
    if (button==DESK_TB_HELP ? !help : help && button!=DESK_TB_CLOSE) return (struct desk_box){0};
    int b[4];
    desk_title_button_box(c->frame.x,c->frame.y,c->frame.w,button,b);
    return (struct desk_box){b[0],b[1],b[2],b[3]};
}
struct desk_box desk_close_box(const struct desk_client *c) { return title_box(c,DESK_TB_CLOSE); }
/* The caption icon (WM-11): every caption has one since fx-arcade (theme.c
 * paint_frame); a click on it opens the window menu. */
struct desk_box desk_caption_icon_box(const struct desktop *d, const struct desk_client *c)
{
    /* fx-owned-dialogs: a native dialog window (DS_MODALFRAME) has no caption icon. */
    if (!d->shell || !c->window || (c->v3_style&3)==DESK_V3_POPUP || c->frame.w<56 ||
        c->owned_sub || (c->v3_style&DESK_V3_NOICON))
        return (struct desk_box){0};
    return (struct desk_box){c->frame.x+6,c->frame.y+4,16,16};
}
struct desk_box desk_min_box(const struct desk_client *c) { return title_box(c,DESK_TB_MINIMIZE); }
struct desk_box desk_help_box(const struct desk_client *c) { return title_box(c,DESK_TB_HELP); }   /* G15 */
/* Zoom button, left of minimise (the old function and theme flag names are retained). */
struct desk_box desk_shade_box(const struct desk_client *c) { return title_box(c,DESK_TB_COLLAPSE); }
/* The title button (DESK_TB_*) of the topmost window under the pointer, as
 * index*4+k+1 (k: 0 close, 1 minimise, 2 zoom, 3 help), or 0: hover tracking. */
static int inside(struct desk_box b, int32_t x, int32_t y)
{ return x>=b.x && y>=b.y && (int64_t)x<(int64_t)b.x+b.w && (int64_t)y<(int64_t)b.y+b.h; }
int desk_title_code(const struct desktop *d, int32_t x, int32_t y)
{
    if (d->shell && desk_start_contains(d,x,y)) return 0;
    /* desk_hit's rule (topmost visible window), kept here: the toolkit
     * programs link this file without input.c. */
    int i=-1;
    for (int k=0; k<DESK_CLIENTS; k++) if (desk_scene_visible(d,&d->clients[k]) &&
        inside(d->clients[k].frame,x,y) && (i<0 || desk_layer_above(&d->clients[k],&d->clients[i]))) i=k;
    if (i<0 || (d->shell && inside(desk_taskbar(d),x,y) && desk_taskbar_above(d,i))) return 0;
    for (int k=0; k<3; k++) {
        if (k && !d->shell) break;
        if (k && d->clients[i].owner_id) continue;
        if (k==2 && !desk_can_zoom(&d->clients[i])) continue;
        if (k==1 && !desk_can_minimize(&d->clients[i])) continue;   /* lead 2026-12-10: no WS_MINIMIZEBOX */
        struct desk_box b=title_box(&d->clients[i],1u<<k);
        if (b.w>0 && inside(b,x,y)) return i*4+k+1;
    }
    struct desk_box help=title_box(&d->clients[i],DESK_TB_HELP);   /* G15: k 3, also on owned dialogs */
    if (help.w>0 && inside(help,x,y)) return i*4+3+1;
    return 0;
}
struct desk_box desk_title_code_box(const struct desktop *d, int code)
{
    if (code<=0 || (code-1)/4>=DESK_CLIENTS || !d->clients[(code-1)/4].window) return (struct desk_box){0,0,0,0};
    return title_box(&d->clients[(code-1)/4],1u<<((code-1)%4));
}
void desk_collapse(struct desktop *d, int i)
{
    if (i<0 || i>=DESK_CLIENTS || !d->clients[i].window) return;
    struct desk_client *c=&d->clients[i];
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    c->collapsed=!c->collapsed;
    if (c->collapsed) { c->shade_height = c->frame.h; c->frame.h = DESK_TITLE; }
    else c->frame.h = c->shade_height;
    desk_damage_add(&d->damage,desk_outer(c),d->width,d->height);
    if (d->shell) desk_damage_add(&d->damage,desk_taskbar(d),d->width,d->height);
}
int desk_taskbar_above(const struct desktop *d, int i)
{
    if (i<0) return 1;
    return d->sh.bar_order>d->clients[i].order;
}
int desk_taskbar_front(const struct desktop *d)
{
    for (int i=0;i<DESK_CLIENTS;i++) if (desk_scene_visible(d,&d->clients[i]) && !desk_taskbar_above(d,i)) return 0;
    return 1;
}
struct desk_box desk_taskbar(const struct desktop *d)
{
    int size=d->sh.cfg.taskbar_size;
    if (size<DESK_TASKBAR_H) size=DESK_TASKBAR_H;
    int edge=d->sh.cfg.taskbar_edge;
    int limit=(edge>=CFG_BAR_LEFT ? (int)d->width : (int)d->height-DESK_TOPBAR)/2;
    if (size>limit) size=limit;
    if (d->sh.cfg.taskbar_autohide && d->sh.bar_hidden) size=2;
    switch (edge) {
    case CFG_BAR_TOP: return (struct desk_box){0,DESK_TOPBAR,(int)d->width,size};
    case CFG_BAR_LEFT: return (struct desk_box){0,DESK_TOPBAR,size,(int)d->height-DESK_TOPBAR};
    case CFG_BAR_RIGHT: return (struct desk_box){(int)d->width-size,DESK_TOPBAR,size,(int)d->height-DESK_TOPBAR};
    default: return (struct desk_box){0,(int)d->height-size,(int)d->width,size};
    }
}
struct desk_box desk_work_area(const struct desktop *d)
{
    struct desk_box w={0,DESK_TOPBAR,(int)d->width,(int)d->height-DESK_TOPBAR};
    if (!d->shell || (!d->sh.cfg.taskbar_top && !d->sh.cfg.taskbar_autohide)) return w;
    struct desk_box b=desk_taskbar(d);
    int size=d->sh.cfg.taskbar_autohide ? 2 : d->sh.cfg.taskbar_edge>=CFG_BAR_LEFT ? b.w : b.h;
    switch (d->sh.cfg.taskbar_edge) {
    case CFG_BAR_TOP: w.y+=size; w.h-=size; break;
    case CFG_BAR_LEFT: w.x+=size; w.w-=size; break;
    case CFG_BAR_RIGHT: w.w-=size; break;
    default: w.h-=size; break;
    }
    return w;
}
/* Shared top-bar tray geometry: non-shell programs also
 * link this compositor for frames and glyphs. Text is measured in the UI face. */
void desk_shell_clock_text_at(const struct desktop *d, uint64_t s, char *out, size_t size)
{
    unsigned h = (unsigned)(s / 3600 % 24), m = (unsigned)(s / 60 % 60), sec = (unsigned)(s % 60);
    if (d->sh.cfg.clock_24h) {
        if (d->sh.cfg.clock_seconds) snprintf(out, size, "%02u:%02u:%02u", h, m, sec);
        else snprintf(out, size, "%02u:%02u", h, m);
    } else {
        unsigned h12 = h % 12 ? h % 12 : 12;
        if (d->sh.cfg.clock_seconds) snprintf(out, size, "%u:%02u:%02u %s", h12, m, sec, h < 12 ? "AM" : "PM");
        else snprintf(out, size, "%u:%02u %s", h12, m, h < 12 ? "AM" : "PM");
    }
}
/* fx-startbar: the date beside the time on the one-line tray clock. Civil
 * date of a day count (Howard Hinnant, "chrono-Compatible Low-Level Date
 * Algorithms", civil_from_days), weekday 0 = Sunday. */
void desk_civil(uint64_t seconds, int *year, int *month, int *day, int *weekday)
{
    int64_t z = (int64_t)(seconds / 86400) + 719468, era = z / 146097;
    unsigned doe = (unsigned)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    *weekday = (int)((seconds / 86400 + 4) % 7);
    *day = (int)(doy - (153 * mp + 2) / 5 + 1);
    *month = (int)(mp < 10 ? mp + 3 : mp - 9);
    *year = (int)(yoe + era * 400 + (*month <= 2));
}
const char *const desk_weekday_names[7] = {N_("Sunday"), N_("Monday"), N_("Tuesday"), N_("Wednesday"), N_("Thursday"), N_("Friday"), N_("Saturday")};
const char *const desk_month_names[12] = {N_("January"), N_("February"), N_("March"), N_("April"), N_("May"), N_("June"), N_("July"),
                                          N_("August"), N_("September"), N_("October"), N_("November"), N_("December")};
/* Expand a Regional Settings date picture (d dd ddd dddd, M MM MMM MMMM,
 * yy yyyy, 'quoted text'), as GetDateFormat does. 0 when it does not fit. */
int desk_date_picture(const char *picture, int y, int mo, int day, int wd, char *out, size_t size)
{
    size_t used=0; int quote=0;
    if (!size) return 0;
    while (*picture) {
        char token=*picture++, part[64]; unsigned n=1; part[0]=0;
        if (token=='\'') {
            if (*picture=='\'') picture++;   /* '' is a literal quote */
            else { quote=!quote; continue; }
        } else if (!quote) while (*picture==token) { picture++; n++; }
        if (!quote && token=='d') {
            if (n<3) snprintf(part,sizeof(part),n==1 ? "%d" : "%02d",day);
            else snprintf(part,sizeof(part),n==3 ? "%.3s" : "%s",_(desk_weekday_names[wd]));
        } else if (!quote && token=='M') {
            if (n<3) snprintf(part,sizeof(part),n==1 ? "%d" : "%02d",mo);
            else snprintf(part,sizeof(part),n==3 ? "%.3s" : "%s",_(desk_month_names[mo-1]));
        } else if (!quote && token=='y') {
            if (n<3) snprintf(part,sizeof(part),n==1 ? "%d" : "%02d",y%100);
            else snprintf(part,sizeof(part),"%d",y);
        } else {
            if (n+1>sizeof(part)) return 0;
            memset(part,token,n); part[n]=0;
        }
        size_t bytes=strlen(part);
        if (bytes>=size-used) return 0;
        memcpy(out+used,part,bytes); used+=bytes;
    }
    out[used]=0;
    return used>0;
}
/* The Regional Settings short date (Windows 98: Regional Settings, Date,
 * "Short date style"; en_US M/d/yy, it_IT dd/MM/yyyy); ISO 8601 when the
 * stored picture is not a date picture. */
static const char *short_date_picture(const struct desktop *d)
{
    const char *picture=d->sh.cfg.regional.value[REG_DATE];
    return reg_picture(picture,0) ? picture : "yyyy-MM-dd";
}
void desk_shell_date_text_at(const struct desktop *d, uint64_t s, char *out, size_t size)
{
    int y, mo, day, wd;
    desk_civil(s,&y,&mo,&day,&wd);
    if (!desk_date_picture(short_date_picture(d),y,mo,day,wd,out,size) && size)
        snprintf(out,size,"%04d-%02d-%02d",y,mo,day);
}
/* Width of a clock or date text with every digit drawn as the widest one,
 * so the reserved column never changes while the clock runs. */
static int stable_width(int font, const char *text)
{
    int widest=0;
    for (char c='0'; c<='9'; c++) { char one[2]={c,0}; int w=desk_text_measure(font,one); if (w>widest) widest=w; }
    char rest[64]; size_t n=0; int digits=0;
    for (const char *t=text; *t && n+1<sizeof(rest); t++) { if (*t>='0' && *t<='9') digits++; else rest[n++]=*t; }
    rest[n]=0;
    return desk_text_measure(font,rest)+digits*widest;
}
/* Reserved columns: the widest time of the configured format over the 24
 * hours and the widest date of the short date picture over the months and
 * weekdays (two-digit days), measured once per format, face and language. */
int desk_shell_clock_time_width(const struct desktop *d)
{
    static int cached=-1, cached_font=-1, cached_24h=-1, cached_seconds=-1;
    int font=desk_bar_font(0);
    if (cached>=0 && cached_font==font && cached_24h==!!d->sh.cfg.clock_24h && cached_seconds==!!d->sh.cfg.clock_seconds) return cached;
    int widest=0;
    for (unsigned h=0; h<24; h++) {
        char text[24]; desk_shell_clock_text_at(d,(uint64_t)h*3600,text,sizeof(text));
        int w=stable_width(font,text); if (w>widest) widest=w;
    }
    cached=widest; cached_font=font; cached_24h=!!d->sh.cfg.clock_24h; cached_seconds=!!d->sh.cfg.clock_seconds;
    return widest;
}
/* fx-startbar round 2: the date column is the shown date, digits at their
 * widest, so the date sits right after the time; it changes width at most
 * once a day (desk_shell_clock_damage moves the tray then). */
int desk_shell_clock_date_width_at(const struct desktop *d, uint64_t second)
{
    static int cached=-1, cached_font=-1; static uint64_t cached_day=~0ull;
    static char cached_picture[REG_VALUE]; static const char *cached_language;
    int font=desk_bar_font(0);
    const char *picture=short_date_picture(d), *language=_(desk_month_names[0]);
    if (cached>=0 && cached_font==font && cached_language==language && cached_day==second/86400 &&
        !strcmp(cached_picture,picture)) return cached;
    char text[64]; desk_shell_date_text_at(d,second,text,sizeof(text));
    cached=stable_width(font,text); cached_font=font; cached_language=language; cached_day=second/86400;
    snprintf(cached_picture,sizeof(cached_picture),"%s",picture);
    return cached;
}
/* The clock capsule: its padding, then the time, SH_CLOCK_GAP and the date. */
int desk_shell_clock_width_at(const struct desktop *d, uint64_t second)
{
    if (!d->sh.cfg.taskbar_clock) return 0;
    return 2 * SH_CLOCK_PAD + desk_shell_clock_time_width(d) + SH_CLOCK_GAP + desk_shell_clock_date_width_at(d, second);
}
static int language_shown(const struct desktop *d)
{ return d->sh.cfg.language_indicator && (d->sh.cfg.keyboard_mask&(d->sh.cfg.keyboard_mask-1)); }
static int tray_width_at(const struct desktop *d, uint64_t second)
{
    unsigned icons = 3 + (d->sh.cfg.language_indicator && (d->sh.cfg.keyboard_mask&(d->sh.cfg.keyboard_mask-1))) +
        (desk_media_tray_mask(&d->sh.media) != 0) +
        (desk_shell_pccard_shown(d) != 0) +
        (desk_shell_power_shown(d) != 0) +
        (d->sh.resources.visible != 0) + d->acc.shown_visible + (d->sh.update_tray != 0);
    for (unsigned i=0;i<SH_PROGRAM_TRAY;i++) icons+=!!d->sh.program_tray[i].window;
    return 2 * SH_TRAY_MARGIN + (d->sh.cfg.taskbar_clock ? desk_shell_clock_width_at(d, second) : 0) +
           (int)icons * (SH_TRAY_ICON_SIZE + SH_TRAY_GAP) + (language_shown(d) ? SH_LANG_W - SH_TRAY_ICON_SIZE : 0);
}
struct desk_box desk_shell_tray_box(const struct desktop *d)
{
    int w = tray_width_at(d, d->app_test ? 12 * 3600 : d->realtime_second + (uint64_t)(int64_t)d->local_offset);
    /* fx-startbar: the tray band is centred in the 24 px top bar (2 px above
     * and below), so its 16 px icons and the one-line clock sit on the
     * bar's centre line. */
    return (struct desk_box){(int32_t)d->width - w - 4, 2, w, DESK_TOPBAR - 4};
}
struct desk_box desk_shell_clock_box(const struct desktop *d)
{
    int w = desk_shell_clock_width_at(d, d->app_test ? 12 * 3600 : d->realtime_second + (uint64_t)(int64_t)d->local_offset);
    struct desk_box t = desk_shell_tray_box(d);
    /* fx-startbar round 2: the capsule is one pixel inside the tray band
     * (18 px at 96 dpi), the same rows as the language chip. */
    return (struct desk_box){t.x + t.w - SH_TRAY_MARGIN - w, t.y + 1, w, t.h - 2};
}
struct desk_box desk_shell_tray_icon_box(const struct desktop *d, enum sh_tray_icon icon)
{
    int has_media = desk_media_tray_mask(&d->sh.media) != 0;
    int has_power = desk_shell_power_shown(d) != 0;
    int has_resources = d->sh.resources.visible != 0;
    /* fx-cardbus: the PC Card icon stands beside the removable-media icon,
     * before the battery gauge (Windows 98 kept both by the clock). */
    int has_pccard = desk_shell_pccard_shown(d) != 0;
    if (icon == SH_TRAY_PCCARD && !has_pccard) return (struct desk_box){0, 0, 0, 0};
    has_media += has_pccard;   /* every later slot moves one place */
    if (icon < SH_TRAY_VOLUME || icon > SH_TRAY_UPDATE ||
        (icon == SH_TRAY_UPDATE && !d->sh.update_tray) ||
        (icon == SH_TRAY_LANGUAGE && !(d->sh.cfg.language_indicator && (d->sh.cfg.keyboard_mask&(d->sh.cfg.keyboard_mask-1)))) ||
        (icon == SH_TRAY_POWER && !has_power) ||
        (icon == SH_TRAY_RESOURCES && !has_resources) ||
        (icon == SH_TRAY_ACCESS && !d->acc.shown_visible) ||
        (icon == SH_TRAY_MEDIA && has_media == has_pccard)) return (struct desk_box){0, 0, 0, 0};
    struct desk_box c = desk_shell_clock_box(d);
    int slot = icon == SH_TRAY_NOTIFICATION ? 0 :
        icon == SH_TRAY_MEDIA ? 3 : icon == SH_TRAY_PCCARD ? 2 + has_media : icon == SH_TRAY_POWER ? 3 + has_media :
        icon == SH_TRAY_RESOURCES ? 3 + has_media + has_power :
        icon == SH_TRAY_LANGUAGE ? 3 + has_media + has_power + has_resources :
        icon == SH_TRAY_ACCESS ? 3 + has_media + has_power + has_resources + (d->sh.cfg.language_indicator && (d->sh.cfg.keyboard_mask&(d->sh.cfg.keyboard_mask-1))) :
        /* fx-updatedist: the Automatic Updates icon, left of every other system icon (none of theirs moves) */
        icon == SH_TRAY_UPDATE ? 3 + has_media + has_power + has_resources + (d->sh.cfg.language_indicator && (d->sh.cfg.keyboard_mask&(d->sh.cfg.keyboard_mask-1))) + d->acc.shown_visible :
        (int)icon + 1;
    int language_slot = 3 + has_media + has_power + has_resources, extra = SH_LANG_W - SH_TRAY_ICON_SIZE;
    int x = c.x - (slot + 1) * (SH_TRAY_ICON_SIZE + SH_TRAY_GAP) - (language_shown(d) && slot >= language_slot ? extra : 0);
    /* fx-startbar round 2: the language chip is wider than an icon and has
     * the clock capsule's rows. */
    if (icon == SH_TRAY_LANGUAGE) return (struct desk_box){x, c.y, SH_LANG_W, c.h};
    return (struct desk_box){x, c.y + (c.h - SH_TRAY_ICON_SIZE) / 2, SH_TRAY_ICON_SIZE, SH_TRAY_ICON_SIZE};
}
static int toolbar_push(const struct desktop *d,struct desk_toolbar_slot *out,int *n,int *offset,int width,int kind,int arg)
{
    struct desk_box b=desk_taskbar(d);int vertical=d->sh.cfg.taskbar_edge>=CFG_BAR_LEFT;
    int length=vertical ? b.h : b.w;
    if (*n>=DESK_TOOLBAR_SLOTS || *offset+(vertical ? 26 : width)>length*2/3) return 0;
    out[*n]=(struct desk_toolbar_slot){vertical ? (struct desk_box){b.x+4,b.y+*offset,b.w-8,26} :
        (struct desk_box){b.x+*offset,b.y+3,width,26},kind,arg};
    (*n)++;*offset+=vertical ? 26 : width;return 1;
}
int desk_toolbar_slots(const struct desktop *d,struct desk_toolbar_slot *out)
{
    if (d->sh.cfg.taskbar_autohide && d->sh.bar_hidden) return 0;
    int n=0,offset=d->sh.cfg.quick_launch ? 30 : 4,overflow=0;
    const struct sh_folder_snapshot *s=d->sh.custom;
    if (d->sh.cfg.quick_launch && s) {
        unsigned seen=0;
        for (unsigned k=0;k<s->count;k++) if (s->entries[k].parent==SH_ROOT_QUICK && seen++<4)
            toolbar_push(d,out,&n,&offset,26,DESK_TOOLBAR_ITEM,(int)k);
        if (seen>4 && !toolbar_push(d,out,&n,&offset,30,DESK_TOOLBAR_FOLDER,SH_ROOT_QUICK)) overflow=1;
    }
    if (d->sh.cfg.toolbar_address && !toolbar_push(d,out,&n,&offset,160,DESK_TOOLBAR_ADDRESS,0)) overflow=1;
    for (int root=SH_ROOT_LINKS;root<SH_ROOT_CUSTOM+CFG_TOOLBARS;root++) {
        int enabled=root==SH_ROOT_LINKS ? d->sh.cfg.toolbar_links : root==SH_ROOT_DESKTOP ? d->sh.cfg.toolbar_desktop : d->sh.cfg.toolbar_folder[root-SH_ROOT_CUSTOM][0]!=0;
        if (!enabled) continue;
        if (!toolbar_push(d,out,&n,&offset,80,DESK_TOOLBAR_FOLDER,root)) { overflow=1;continue; }
        unsigned seen=0;
        if (s) for (unsigned k=0;k<s->count;k++) if (s->entries[k].parent==root && seen++<2)
            toolbar_push(d,out,&n,&offset,26,DESK_TOOLBAR_ITEM,(int)k);
    }
    if (overflow) {
        if (n) {
            struct desk_box b=desk_taskbar(d),last=out[n-1].box;
            offset=d->sh.cfg.taskbar_edge>=CFG_BAR_LEFT ? last.y-b.y : last.x-b.x;n--;
        }
        toolbar_push(d,out,&n,&offset,26,DESK_TOOLBAR_OVERFLOW,0);
    }
    return n;
}
int desk_toolbar_extent(const struct desktop *d)
{
    struct desk_toolbar_slot slots[DESK_TOOLBAR_SLOTS];int n=desk_toolbar_slots(d,slots);
    if (!n) return d->sh.cfg.quick_launch ? 30 : 0;
    struct desk_box b=desk_taskbar(d),last=slots[n-1].box;
    return d->sh.cfg.taskbar_edge>=CFG_BAR_LEFT ? last.y+last.h-b.y : last.x+last.w-b.x;
}
static unsigned task_position(const struct desktop *d,int index)
{
    unsigned position=0;
    for (int i=0;i<DESK_CLIENTS;i++) if (desk_task_visible(&d->clients[i]) &&
        (d->clients[i].task_order<d->clients[index].task_order ||
         (d->clients[i].task_order==d->clients[index].task_order && i<index))) position++;
    return position;
}
/* fx-uiperf round 2: the task band's pages for count buttons and a toolbar of
 * extent pixels; positions (by client index, NULL: computed here) gives the
 * shown task's place when there is more than one page. */
static int task_pages_for(const struct desktop *d,unsigned count,int extent,const uint16_t *positions,int *capacity,int *page)
{
    struct desk_box b=desk_taskbar(d);
    int vertical=d->sh.cfg.taskbar_edge>=CFG_BAR_LEFT;
    int rows=vertical ? (b.w-6)/120 : (b.h-6)/26;
    if (rows<1) rows=1;
    int available=(vertical ? b.h : b.w)-extent-2*DESK_TASK_X;
    int fit=available/(vertical?12:24); if (fit<1) fit=1;
    if (count<=(unsigned)(fit*rows)) { *capacity=fit*rows;*page=0;return 1; }
    available-=20;fit=available/(vertical?12:24);if(fit<1)fit=1;
    *capacity=fit*rows;
    int pages=((int)count+*capacity-1)/ *capacity;
    int current=d->sh.taskbar_key ? d->sh.task_pick : d->focus;
    /* Owned dialogs keep their owner's page visible. */
    for(int n=0;current>=0 && current<DESK_CLIENTS && d->clients[current].owner_id && n<DESK_CLIENTS;n++) {
        uint32_t owner=d->clients[current].owner_id;current=-1;
        for(int k=0;k<DESK_CLIENTS;k++) if(d->clients[k].window && d->clients[k].window_id==owner) {current=k;break;}
    }
    *page=current>=0 && current<DESK_CLIENTS && desk_task_visible(&d->clients[current]) ?
        (int)(positions ? positions[current] : task_position(d,current))/ *capacity : 0;
    if (d->sh.task_page_manual && !d->sh.taskbar_key) *page=d->sh.task_page;
    if (*page < 0) *page = 0;
    if (*page >= pages) *page = pages - 1;
    return pages;
}
int desk_task_pages(const struct desktop *d,int *capacity,int *page)
{
    unsigned count=0;
    for (int i=0;i<DESK_CLIENTS;i++) count+=desk_task_visible(&d->clients[i]);
    return task_pages_for(d,count,desk_toolbar_extent(d),NULL,capacity,page);
}
/* fx-uiperf round 2: what every task button's place depends on, computed once
 * (the count, the toolbar's extent, the pages). */
struct desk_task_band { unsigned count; int extent, pages, capacity, page; };
static void task_band(const struct desktop *d,struct desk_task_band *t,unsigned count,const uint16_t *positions)
{
    t->count=count; t->extent=desk_toolbar_extent(d);
    t->pages=task_pages_for(d,count,t->extent,positions,&t->capacity,&t->page);
}
static struct desk_box task_button_in(const struct desktop *d,const struct desk_task_band *t,unsigned position)
{
    if (d->sh.cfg.taskbar_autohide && d->sh.bar_hidden) return (struct desk_box){0};
    struct desk_box b=desk_taskbar(d);
    int vertical=d->sh.cfg.taskbar_edge>=CFG_BAR_LEFT;
    int offset=t->extent+DESK_TASK_X;
    int rows=vertical ? (b.w-6)/120 : (b.h-6)/26;
    if (rows<1) rows=1;
    int columns=((int)t->count+rows-1)/rows;
    int available=(vertical ? b.h : b.w)-offset-DESK_TASK_X;
    if (available<=0) return (struct desk_box){0};
    /* fx-bc-w32q round 4: with hundreds of windows the buttons keep a
     * minimum size, as Windows 98's taskbar does, and the buttons that do
     * not fit are on further pages; the page shown holds the active task
     * (Windows 98 scrolls the task band to it). */
    if (t->pages>1) {
        if ((int)position/t->capacity!=t->page) return (struct desk_box){0};
        position-=(unsigned)(t->page*t->capacity);
        columns=t->capacity/rows;
        available-=20;
    }
    int w=vertical ? (b.w-6)/rows : available/columns;
    int h=vertical ? available/columns : (b.h-6)/rows;
    if (!vertical && w>160) w=160;
    if (vertical && h>26) h=26;
    int col=(int)position/rows, row=(int)position%rows;
    return vertical ? (struct desk_box){b.x+3+row*w,b.y+offset+col*h,w,h} :
                      (struct desk_box){b.x+offset+col*w,b.y+3+row*h,w,h};
}
struct desk_box desk_task_button(const struct desktop *d, int index)
{
    unsigned count=0;
    if (index<0 || index>=DESK_CLIENTS || !desk_task_visible(&d->clients[index])) return (struct desk_box){0,0,0,0};
    for (int i=0; i<DESK_CLIENTS; i++) if (desk_task_visible(&d->clients[i])) count++;
    struct desk_task_band t; task_band(d,&t,count,NULL);
    return task_button_in(d,&t,task_position(d,index));
}
/* fx-uiperf round 2: every task button at once (out[i] as desk_task_button(d,i)), for the shell's reconcile
 * on every turn. desk_task_button counts the tasks, places its own (two passes over the client table) and
 * computes the toolbar's extent twice (a walk of the Quick Launch and toolbar folders), so the reconcile's
 * loop over the table was quadratic: with T buttons, 3-4 x T passes over the 320 client slots and 2 x T
 * toolbar walks a turn. Trial upd13t boot 159, the Wise installer: frame-prep 112 ms in 105 turns. Here: one
 * pass, the T buttons ranked among themselves, one toolbar walk. */
void desk_task_buttons(const struct desktop *d, struct desk_box out[DESK_CLIENTS])
{
    uint16_t shown[DESK_CLIENTS], positions[DESK_CLIENTS]; unsigned count=0;
    for (int i=0;i<DESK_CLIENTS;i++) {
        out[i]=(struct desk_box){0,0,0,0};
        if (desk_task_visible(&d->clients[i])) shown[count++]=(uint16_t)i;
    }
    for (unsigned a=0;a<count;a++) {
        const struct desk_client *c=&d->clients[shown[a]]; unsigned position=0;
        for (unsigned b=0;b<count;b++) {
            const struct desk_client *o=&d->clients[shown[b]];
            position+=o->task_order<c->task_order || (o->task_order==c->task_order && shown[b]<shown[a]);
        }
        positions[shown[a]]=(uint16_t)position;
    }
    if (!count) return;
    struct desk_task_band t; task_band(d,&t,count,positions);
    for (unsigned a=0;a<count;a++) out[shown[a]]=task_button_in(d,&t,positions[shown[a]]);
}
struct desk_box desk_task_pager(const struct desktop *d,int direction)
{
    int capacity,page;
    if(desk_task_pages(d,&capacity,&page)<=1)return (struct desk_box){0};
    struct desk_box b=desk_taskbar(d);
    if(d->sh.cfg.taskbar_edge>=CFG_BAR_LEFT) return (struct desk_box){b.x+3+(direction>0?b.w/2:0),b.y+b.h-20,b.w/2-3,18};
    return (struct desk_box){b.x+b.w-20,b.y+3+(direction>0?(b.h-6)/2:0),18,(b.h-6)/2};
}
struct desk_box desk_quick_launch_button(const struct desktop *d)
{
    if (!d->sh.cfg.quick_launch || (d->sh.cfg.taskbar_autohide && d->sh.bar_hidden)) return (struct desk_box){0};
    struct desk_box b=desk_taskbar(d);
    return (struct desk_box){b.x+4,b.y+3,26,26};
}
int32_t desk_menu_row(const struct desktop *d)
{ return d->sh.cfg.start_small ? SH_SUB_ROW : SH_START_ROW; }
/* The Ciuki (Start) button at the left end of the top bar. fx-startbar: a
 * tab of the bar's full height, flush with the screen's top-left corner,
 * scaled with the bar (the generated geometry is the 96 dpi source). */
struct desk_box desk_start_button(const struct desktop *d)
{ (void)d; return (struct desk_box){DESK_START_X,DESK_START_Y,desk_scale(DESK_START_W),DESK_TOPBAR}; }
/* The tab and its soft edge (shadow or hover glow) right of the curve. */
struct desk_box desk_start_bounds(const struct desktop *d)
{
    struct desk_box b=desk_start_button(d);
    b.w+=desk_scale(DESK_START_SHADOW);
    return b;
}
/* fx-startbar: the whole tab box is the target, including the corners
 * beside the curve and the screen's corner pixel (Fitts's law: the pointer
 * pushed into the top-left corner is on Start, as in Windows 98, whose
 * Start button reaches the corner of a bottom taskbar). */
int desk_start_contains(const struct desktop *d, int32_t x, int32_t y)
{
    struct desk_box b=desk_start_button(d);
    if (!inside(b,x,y)) return 0;
    if (d->saver_active || (d->v3_lease_state && !d->v3_lease_composed)) return 0;
    for (int i=0;i<DESK_CLIENTS;i++)
        if (desk_scene_visible(d,&d->clients[i]) && !desk_taskbar_above(d,i) &&
            inside(d->clients[i].frame,x,y)) return 0;
    return 1;
}
int desk_shell_chrome_intersects(const struct desktop *d, struct desk_box box)
{
    if (d->sh.user_gate) return 1;
    struct desk_box ignored;
    if(d->shell && d->sh.cfg.mouse_trails)for(unsigned k=0;k<d->pointer_trail_count;k++)
        if(desk_intersect(box,(struct desk_box){d->pointer_trail[k].x-64,d->pointer_trail[k].y-64,128,128},&ignored))return 1;
    /* G25: the SoundSentry flash and the Magnifier panel are painted above everything. */
    struct desk_box access[2]; unsigned access_n=desk_access_overlay ? desk_access_overlay(d,access) : 0;
    for (unsigned i=0;i<access_n;i++) if (desk_intersect(box,access[i],&ignored)) return 1;
    return desk_notification_intersects(d,box) ||
        (d->shell && desk_intersect(box,desk_start_bounds(d),&ignored)) ||
        /* fx-19: the translucent drag image and the desktop marquee. */
        (d->shell && d->sh.dnd.active && d->sh.dnd.image.w && desk_intersect(box,d->sh.dnd.image,&ignored)) ||
        (d->shell && d->sh.band);
}
/* The Start menu's box (open or not): shell.c drops it from the start
 * button, under the top bar, kept above the taskbar on short screens. */
struct desk_box desk_menu_box(const struct desktop *d)
{
    if (d->sh.levels && d->sh.menus[0].kind == SH_MENU_START) return d->sh.menus[0].box;
    int32_t h = 6 + 6 * SH_START_ROW + SH_SEPARATOR, y = DESK_TOPBAR, limit = (int32_t)d->height - DESK_TASKBAR_H;
    if (h>limit) h=limit;
    if (y + h > limit) y = limit - h;
    return (struct desk_box){desk_start_button(d).x, y < 0 ? 0 : y, 184, h};
}
static pixman_box32_t region_box(struct desk_box b)
{ return (pixman_box32_t){b.x,b.y,b.x+b.w,b.y+b.h}; }
static struct desk_box box_region(pixman_box32_t r)
{ return (struct desk_box){r.x1,r.y1,r.x2-r.x1,r.y2-r.y1}; }
/* f2-95: a damage list holds at most DESK_DAMAGE_MAX rectangles. Beyond
 * that, the two rectangles whose bounding box adds the least area are
 * joined (the joined box may overlap others: the frame's region union
 * removes overlaps), so scattered small damage never grows into the whole
 * screen the way a single bounding box did. */
static void damage_reduce(struct desk_damage *d, pixman_box32_t *r, unsigned n)
{
    while (n>DESK_DAMAGE_MAX) {
        unsigned bi=0, bj=1; uint64_t best=UINT64_MAX;
        for (unsigned i=0;i<n;i++) for (unsigned j=i+1;j<n;j++) {
            int32_t x1=r[i].x1<r[j].x1 ? r[i].x1 : r[j].x1, y1=r[i].y1<r[j].y1 ? r[i].y1 : r[j].y1;
            int32_t x2=r[i].x2>r[j].x2 ? r[i].x2 : r[j].x2, y2=r[i].y2>r[j].y2 ? r[i].y2 : r[j].y2;
            uint64_t grow=(uint64_t)(x2-x1)*(uint64_t)(y2-y1);
            uint64_t own=(uint64_t)(r[i].x2-r[i].x1)*(uint64_t)(r[i].y2-r[i].y1)+(uint64_t)(r[j].x2-r[j].x1)*(uint64_t)(r[j].y2-r[j].y1);
            grow=grow>own ? grow-own : 0;
            if (grow<best) { best=grow; bi=i; bj=j; }
        }
        pixman_box32_t a=r[bi], b=r[bj];
        r[bi]=(pixman_box32_t){a.x1<b.x1 ? a.x1 : b.x1,a.y1<b.y1 ? a.y1 : b.y1,a.x2>b.x2 ? a.x2 : b.x2,a.y2>b.y2 ? a.y2 : b.y2};
        r[bj]=r[--n];
    }
    for (unsigned i=0;i<n;i++) d->boxes[i]=box_region(r[i]);
    d->count=n;
}
/* fx-deskopen: the desktop whose hold watches its scene damage (one desktop
 * a process; desk_hold_begin sets it, desk_hold_drop clears it). Damage
 * inside the held box is noted as rows to compose off screen again (todo),
 * except the bands' own rows (hold.mute: client.c animation_damage). */
static struct desktop *hold_owner;
/* fx-animhw2 round 8: the desktop with a window copy planned (client.c
 * desk_move). Damage added to its list until the frame makes the copy is
 * noted (copy_changed): a later motion of the same refresh tells a change
 * of the window at its intermediate place (the copy is given up, fx-2)
 * from completion debt that was there before the copy was planned (rows
 * the copy carries as they are; the debt goes with them). */
static struct desktop *copy_watch;
void desk_copy_planned(struct desktop *d)
{
    copy_watch=d; d->copy_changed.count=0;
}
int desk_copy_changed(const struct desktop *d, struct desk_box box)
{
    struct desk_box in;
    for (unsigned k=0;k<d->copy_changed.count;k++) if (desk_intersect(d->copy_changed.boxes[k],box,&in)) return 1;
    return 0;
}
/* fx-anim3d round 3 (lead decision 2026-11-22 11:32 item 1, section 16.9):
 * the scene behind the focused large window (anim3d.c desk_anim3d_candidate)
 * composed ahead in the desktop's idle turns, as the hold of its close or
 * minimise would stage it (the window left out of the scene: prestage_skip),
 * kept valid by the damage noted since (todo: the parts to compose again),
 * and taken over by that hold (desk_hold_adopt_prestage): the close's image
 * then moves with its first frame instead of waiting for 70 ms of staging
 * on the T23. One window, one desktop a process. */
static struct {
    struct desktop *d;
    int client;
    struct desk_box box;        /* the window's outer box on the screen when begun */
    uint32_t *next;             /* d->width x (box.y + box.h), as a hold's next */
    struct desk_damage todo;
    uint64_t stage_ns, rate_px; /* its composition, measured (the hold that takes it starts measured) */
    uint32_t window_id;         /* the window in that slot */
    size_t bytes;               /* fx-animsmooth: next's size (anim_buffer_get) */
    uint64_t noted_ns;          /* fx-animsmooth: the last damage noted inside box */
    int complete;               /* fx-animsmooth: staged whole once (later damage waits for quiet) */
    int seeding, seed_rows;     /* fx-uiperf round 2: rows of an opening hold's underlay copied so far */
    uint64_t behind_until;      /* fx-uiperf round 3: an opening hold's preparation waits for this scene until then (0: not begun) */
} pre={.client=-1};
static int prestage_skip=-1;    /* scene_body leaves this window out (staging behind it) */
/* fx-animsmooth: the motions' screen-sized buffers (a hold's `next`, the
 * scene staged ahead, desk_sprite_take's scratch frame) are kept for the next
 * motion instead of being freed after each: newlib's malloc returns a freed
 * top chunk with a negative sbrk (sdk/libciuki/posix.c _sbrk_r -> ua_brk)
 * and the next motion's malloc grows the heap again, and the kernel zeroes
 * every page a heap growth publishes (proc/uaddr.c ua_brk: "Fresh pages
 * were zeroed before publication"): 3 MiB at 1024x768x32 a buffer, in the
 * click's turn or, for the scene staged ahead, in an idle turn. Two buffers
 * of the screen's size at most (the hold's and the one staged ahead or the
 * scratch), as docs/design/desktop-rendering-architecture.md (F2-55) keeps
 * the desktop's steady storage reserved rather than reallocated. A mode
 * change (another size) frees them at the next request. */
#define DESK_ANIM_POOL 2u
static uint32_t *anim_pool[DESK_ANIM_POOL];
static size_t anim_pool_bytes;
/* The same two screen buffers may be presentable surfaces. Keep ownership
 * with the buffer so a completed hold can exchange it with the output,
 * rather than copy a whole prepared window in the publication frame. */
static struct anim_surface {
    struct desktop *owner;
    uint32_t *pixels;
    int fd;
    size_t bytes;
} anim_surfaces[DESK_ANIM_POOL+2u];
static struct anim_surface *anim_surface_find(const uint32_t *p)
{
    for (unsigned i=0;i<DESK_ANIM_POOL+2u;i++) if (p && anim_surfaces[i].pixels==p) return &anim_surfaces[i];
    return NULL;
}
static void anim_buffer_free(uint32_t *p)
{
    struct anim_surface *s=anim_surface_find(p);
    if (!s) { free(p); return; }
    (void)s->owner->ops.unmap(p,s->bytes);
    desk_fd_unguard(s->fd); (void)s->owner->ops.close(s->fd);
    memset(s,0,sizeof(*s));
}
static size_t anim_screen_bytes(const struct desktop *d) { return (size_t)d->width*(size_t)d->height*4u; }
/* A pooled buffer of this screen's size, or NULL: nothing is created. */
static uint32_t *anim_buffer_pooled(struct desktop *d)
{
    size_t bytes=anim_screen_bytes(d);
    if (bytes!=anim_pool_bytes) {
        for (unsigned k=0;k<DESK_ANIM_POOL;k++) { anim_buffer_free(anim_pool[k]); anim_pool[k]=NULL; }
        anim_pool_bytes=bytes;
    }
    for (unsigned k=0;k<DESK_ANIM_POOL;k++) if (anim_pool[k]) {
        uint32_t *p=anim_pool[k]; anim_pool[k]=NULL;
        struct anim_surface *s=anim_surface_find(p);
        if ((s && s->owner!=d) || (!s && d->output_create)) { anim_buffer_free(p); continue; }
        return p;
    }
    return NULL;
}
static uint32_t *anim_surface_create(struct desktop *d);
static uint32_t *anim_buffer_get(struct desktop *d)
{
    uint32_t *p=anim_buffer_pooled(d);
    if (p) return p;
    p=anim_surface_create(d);
    return p ? p : malloc(anim_screen_bytes(d));
}
/* fx-uiperf round 2: an output surface of the screen's size (the kernel
 * creates and zeroes its pages: proc/uaddr.c), NULL when refused. */
static uint32_t *anim_surface_create(struct desktop *d)
{
    size_t bytes=anim_screen_bytes(d);
    if (d->output_create && d->ops.info && d->ops.map && d->ops.unmap && d->ops.close) {
        struct anim_surface *s=NULL;
        for (unsigned i=0;i<DESK_ANIM_POOL+2u;i++) if (!anim_surfaces[i].pixels) { s=&anim_surfaces[i]; break; }
        int fd=s ? d->output_create(d->width,d->height,CIUKI_SURFACE_XRGB8888) : -1;
        if (fd>=0) {
            struct ciuki_surface_info info={.size=sizeof(info)};
            uint32_t *p=d->ops.info(fd,&info) || info.width!=d->width || info.height!=d->height ||
                info.stride!=d->width*4u || info.format!=CIUKI_SURFACE_XRGB8888 || info.allocation_bytes<bytes ?
                MAP_FAILED : d->ops.map(fd,PROT_READ|PROT_WRITE);
            if (p && p!=MAP_FAILED) {
                *s=(struct anim_surface){d,p,fd,info.allocation_bytes};
                desk_fd_guard(fd,DESK_FD_OUTPUT);
                return p;
            }
            (void)d->ops.close(fd);
        }
    }
    return NULL;
}
/* fx-uiperf round 2 (the Files open of trial upd13t boot 159: one DAMAGE
 * receive held the desktop 227 ms, receive_max_us=227574): the click's turn
 * of an open takes two screen buffers (the hold's `next` and the scene
 * seeded ahead for an immediate close). desk_render_release gives the pool's
 * surfaces back (a game's lease, a mode set: the same log releases two
 * desktop surfaces before the launch), so the next open created both in its
 * click's turn; the kernel creates and zeroes 3 MiB a surface, and the same
 * boot's window surfaces of about 1.6 MB took 16-19 ms each ([deskui]
 * startup surface_us). The pool is refilled instead in idle turns once the
 * desktop owns a valid screen again, one surface a turn, never beyond the
 * DESK_ANIM_POOL buffers the desktop keeps (docs/design/
 * desktop-rendering-architecture.md, F2-55: steady storage reserved), never
 * during a lease, the screen saver or a motion, and not retried after a
 * refusal until the next release. 1: a surface was created this turn. */
/* fx-uiperf round 3 (review finding 7): a surface's creation is one kernel
 * call that creates and zeroes all its pages (src/kernel/proc/surface.c
 * desktop_buffer_alloc and the page loop of surface creation), about 30-38
 * ms at 3 MiB on the T23 by the window surfaces' rate: the desktop cannot
 * split it. So it waits for DESK_ANIM_WARM_QUIET_NS without input (a pointer
 * move right after a game exits is not held behind it), never while the
 * memory notice is raised or pending (after a game under memory pressure no
 * 6 MiB are committed ahead of a motion that may not come), and each
 * creation's time is recorded ([desktop] anim-warm). */
#define DESK_ANIM_WARM_QUIET_NS 1000000000ull
static uint64_t time_now(struct desktop *d);
static int anim_warm_refused;
static int anim_pool_warm(struct desktop *d)
{
    uint64_t now=d->now_ns;
    if (anim_warm_refused || !d->output_create || !d->time_ns || !d->pixels || !d->frame_valid || !d->scanout_valid ||
        d->saver_active || d->v3_lease_state || d->completion_repair || !desk_animations_enabled(d) ||
        d->animation.active || d->animation.hold.active) return 0;
    if (d->sh.lowres.memory_active || d->sh.lowres.memory_pending) return 0;   /* fx-uiperf round 3 */
    if (d->last_input_ns && (now<d->last_input_ns || now-d->last_input_ns<DESK_ANIM_WARM_QUIET_NS)) return 0;
    size_t bytes=anim_screen_bytes(d);
    if (bytes!=anim_pool_bytes) {
        for (unsigned k=0;k<DESK_ANIM_POOL;k++) { anim_buffer_free(anim_pool[k]); anim_pool[k]=NULL; }
        anim_pool_bytes=bytes;
    }
    unsigned live=0, slot=DESK_ANIM_POOL;
    for (unsigned i=0;i<DESK_ANIM_POOL+2u;i++) if (anim_surfaces[i].pixels && anim_surfaces[i].owner==d && anim_surfaces[i].bytes>=bytes) live++;
    for (unsigned k=0;k<DESK_ANIM_POOL;k++) if (!anim_pool[k]) { slot=k; break; }
    if (live>=DESK_ANIM_POOL || slot==DESK_ANIM_POOL) return 0;
    uint64_t t0=time_now(d);
    uint32_t *p=anim_surface_create(d);
    uint64_t spent=time_now(d)-t0;
    fprintf(stderr,"[desktop] anim-warm slot=%u bytes=%llu create_us=%llu result=%s\n",slot,(unsigned long long)bytes,
            (unsigned long long)(spent/1000u),p ? "ok" : "refused");
    if (!p) { anim_warm_refused=1; return 0; }
    anim_pool[slot]=p;
    return 1;
}
/* bytes: the size p was taken with (a screen's at that time) */
static void anim_buffer_put(uint32_t *p, size_t bytes)
{
    if (!p) return;
    if (bytes && bytes==anim_pool_bytes) for (unsigned k=0;k<DESK_ANIM_POOL;k++) if (!anim_pool[k]) { anim_pool[k]=p; return; }
    anim_buffer_free(p);
}
/* fx-anim3d round 3: damage the window's own change makes (its removal at a
 * close, its deactivation and the minimise's restyle: client.c around
 * desk_animate_close and desk_minimize) changes nothing of the scene behind
 * it inside its frame: neither the pre-staged scene nor the hold that took
 * it over compose that part again. -1: none. */
static int damage_owner=-1;
static struct desk_box damage_owner_frame;
static uint32_t damage_owner_id;
/* the window whose close or minimise hold took the scene staged ahead (its
 * own damage inside its frame stays out of that hold's todo too), by slot
 * and window id (a slot taken again by a new window is another window) */
static int adopted_client=-1;
static uint32_t adopted_id;
static int adopt_check;   /* fx-animsmooth: the adopting hold's first frame checks the window left */
void desk_damage_owner(struct desktop *d, int client)
{
    damage_owner=client>=0 && client<DESK_CLIENTS && d->clients[client].window ? client : -1;
    damage_owner_frame=damage_owner>=0 ? d->clients[client].frame : (struct desk_box){0,0,0,0};
    damage_owner_id=damage_owner>=0 ? d->clients[client].window_id : 0;
}
/* b less the owner's frame: at most four boxes. */
static unsigned owner_cut(struct desk_box b, struct desk_box out[4])
{
    struct desk_box f=damage_owner_frame, in;
    if (damage_owner<0 || f.w<=0 || f.h<=0 || !desk_intersect(b,f,&in)) { out[0]=b; return 1; }
    struct desk_box rest[4]={{b.x,b.y,b.w,in.y-b.y},{b.x,in.y+in.h,b.w,b.y+b.h-in.y-in.h},
                             {b.x,in.y,in.x-b.x,in.h},{in.x+in.w,in.y,b.x+b.w-in.x-in.w,in.h}};
    unsigned n=0;
    for (unsigned k=0;k<4;k++) if (rest[k].w>0 && rest[k].h>0) out[n++]=rest[k];
    return n;
}
static void prestage_drop(void)
{
    anim_buffer_put(pre.next,pre.bytes); pre.next=NULL; pre.bytes=0; pre.client=-1; pre.d=NULL; pre.todo.count=0; pre.box=(struct desk_box){0,0,0,0};
    pre.stage_ns=pre.rate_px=0; pre.window_id=0; pre.noted_ns=0; pre.complete=0;
    pre.seeding=pre.seed_rows=0; pre.behind_until=0;
}
/* fx-uiperf round 2: the rows of an opening hold's underlay not copied yet
 * (desk_hold_seed_prestage, hold_playback_seed) are composed as any other
 * part of the scene staged ahead. */
static void prestage_seed_end(void)
{
    if (!pre.seeding) return;
    if (pre.d && pre.seed_rows<pre.box.h)
        desk_damage_add(&pre.todo,(struct desk_box){pre.box.x,pre.box.y+pre.seed_rows,pre.box.w,pre.box.h-pre.seed_rows},pre.d->width,pre.d->height);
    pre.seeding=0; pre.complete=!pre.todo.count;
}
static void prestage_note(struct desk_box b)
{
    struct desk_box in, part[4];
    if (!pre.next || !desk_intersect(b,pre.box,&in)) return;
    pre.noted_ns=pre.d && pre.d->time_ns ? pre.d->time_ns() : pre.d ? pre.d->now_ns : 0;   /* fx-animsmooth */
    unsigned n=damage_owner==pre.client && damage_owner_id==pre.window_id ? owner_cut(in,part) : (part[0]=in,1u);
    for (unsigned k=0;k<n;k++) desk_damage_add(&pre.todo,part[k],pre.d->width,pre.d->height);
}

/* fx-deskopen round 2: the bounding box of a and b (an empty box is none). */
static struct desk_box desk_box_union(struct desk_box a, struct desk_box b)
{
    if (a.w<=0 || a.h<=0) return b;
    if (b.w<=0 || b.h<=0) return a;
    int x0=a.x<b.x ? a.x : b.x, y0=a.y<b.y ? a.y : b.y;
    int x1=a.x+a.w>b.x+b.w ? a.x+a.w : b.x+b.w, y1=a.y+a.h>b.y+b.h ? a.y+a.h : b.y+b.h;
    return (struct desk_box){x0,y0,x1-x0,y1-y0};
}
/* The frozen pieces exclude both the drag's live rectangle and the
 * completion prefix. Completion's released prefix may end within a row. Subtract it before
 * the drag's live rectangle; at most eight pieces remain. */
static unsigned hold_frozen(const struct desk_hold *h, struct desk_box clip, struct desk_box out[8])
{
    struct desk_box in, base[2]; unsigned nb=0,n=0;
    if (!desk_intersect(clip,h->box,&in)) return 0;
    if (h->finishing) {
        struct desk_box row={h->finish_x,h->finish_y,h->box.x+h->box.w-h->finish_x,1};
        struct desk_box below={h->box.x,h->finish_y+1,h->box.w,h->box.y+h->box.h-h->finish_y-1}, part;
        if (row.w>0 && desk_intersect(in,row,&part)) base[nb++]=part;
        if (below.h>0 && desk_intersect(in,below,&part)) base[nb++]=part;
    } else base[nb++]=in;
    for (unsigned j=0;j<nb;j++) {
        struct desk_box b=base[j],l;
        if (h->live.w<=0 || h->live.h<=0 || !desk_intersect(b,h->live,&l)) { out[n++]=b; continue; }
        struct desk_box rest[4]={{b.x,b.y,b.w,l.y-b.y},{b.x,l.y+l.h,b.w,b.y+b.h-l.y-l.h},
            {b.x,l.y,l.x-b.x,l.h},{l.x+l.w,l.y,b.x+b.w-l.x-l.w,l.h}};
        for (unsigned k=0;k<4;k++) if (rest[k].w>0 && rest[k].h>0) out[n++]=rest[k];
    }
    return n;
}
static void region_load(struct desktop *,pixman_region32_t *,const struct desk_damage *);
/* fx-animsmooth: the damage being noted is the covered window's own paint that
 * differs from its image (desk_client_damage): a change, even before the
 * hold's first frame. */
static int cover_change;
static uint64_t frame_style_key(struct desktop *d, int i);
static int box_eq(struct desk_box a, struct desk_box b) { return a.x==b.x && a.y==b.y && a.w==b.w && a.h==b.h; }
/* fx-animsmooth: damage b (clipped to the screen) is exactly the covered
 * window's own appearance on the CPU path: its outer box (the window shown,
 * desk_scene_reconcile) or one of its caption parts (its restyle) while the
 * desktop draws its frame as when its image was taken. Anything else over the
 * image (a menu or tooltip over it, another window, a restyle to another
 * state) is a change: staged and presented with the commit. */
static int cover_appearance(struct desktop *d, struct desk_box b)
{
    const struct desk_hold *h=&d->animation.hold;
    int i=d->animation.client;
    if (i<0 || i>=DESK_CLIENTS || !d->clients[i].window || frame_style_key(d,i)!=h->cover_style) return 0;
    /* (the parts already a change, gpu_changed, stay one: hold_note) */
    struct desk_box screen={0,0,(int32_t)d->width,(int32_t)d->height}, o;
    if (desk_intersect(desk_outer(&d->clients[i]),screen,&o) && box_eq(o,b)) return 1;
    struct desk_box f=d->clients[i].frame;
    struct desk_box parts[4]={{f.x,f.y,f.w,DESK_TITLE},{f.x,f.y+DESK_TITLE,DESK_BORDER,f.h-DESK_TITLE},
        {f.x+f.w-DESK_BORDER,f.y+DESK_TITLE,DESK_BORDER,f.h-DESK_TITLE},{f.x,f.y+f.h-DESK_BORDER,f.w,DESK_BORDER}};
    for (unsigned k=0;k<4;k++) if (desk_intersect(parts[k],screen,&o) && box_eq(o,b)) return 1;
    return 0;
}
static void hold_note(struct desktop *d, struct desk_box b)
{
    struct desk_hold *h=&d->animation.hold; struct desk_box in, part[8];
    if (!desk_intersect(b,h->box,&in)) return;
    if (h->mute) { desk_damage_add(&h->bands,in,d->width,d->height); return; }
    if (h->partial) desk_damage_add(&h->changed,in,d->width,d->height);   /* fx-animfluid */
    if (h->gpu_cover.w>0) {
        /* fx-anim3d round 2 (desk_hold_gpu_cover): until the hold's first frame
         * reconciled the scene, damage over the part `next` takes from the
         * window's image is the change itself (the window shown, resized), which
         * the image shows: not composed again. From then on it is a change
         * (the window painting): composed and presented at the commit
         * (gpu_changed). The parts, not whole rows: such a hold has no
         * off-screen rows to upload. */
        pixman_region32_t r; pixman_region32_init_rect(&r,in.x,in.y,(unsigned)in.w,(unsigned)in.h);
        /* fx-animsmooth: on the CPU path only the window's exact appearance is
         * not a change, before or after the first frame (cover_appearance); a
         * program's own paint that differs from the image always is
         * (desk_client_damage: cover_change) */
        if (h->cpu_cover ? !cover_change && cover_appearance(d,b) : !h->gpu_armed) {
            pixman_region32_t shown; region_load(d,&shown,&h->gpu_shown);
            /* fx-animsmooth: a part already a change (restaged since, e.g. while a
             * menu had the focus) no longer holds the image's pixels in `next`:
             * it is staged again */
            if (h->cpu_cover && h->gpu_changed.count) { pixman_region32_t ch; region_load(d,&ch,&h->gpu_changed); pixman_region32_subtract(&shown,&shown,&ch); pixman_region32_fini(&ch); }
            pixman_region32_subtract(&r,&r,&shown); pixman_region32_fini(&shown);
        } else {
            struct desk_box g;
            if (desk_intersect(in,h->gpu_cover,&g)) desk_damage_add(&h->gpu_changed,g,d->width,d->height);
        }
        int m; const pixman_box32_t *rb=pixman_region32_rectangles(&r,&m);
        for (int j=0;j<m;j++) {
            unsigned n=hold_frozen(h,box_region(rb[j]),part);
            for (unsigned k=0;k<n;k++) desk_damage_add(&h->todo,part[k],d->width,d->height);
        }
        pixman_region32_fini(&r);
        return;
    }
    /* fx-animsmooth: a prefilled open (desk_hold_prefill) before its first
     * frame: damage over the part taken from the image is the window's own
     * appearance, which the image shows. */
    if (h->prefill==1 && !(!cover_change && cover_appearance(d,b))) {
        /* a change over a prefilled open's window: remembered (cover_appearance) */
        struct desk_box f=d->animation.client>=0 && d->animation.client<DESK_CLIENTS ? d->clients[d->animation.client].frame : (struct desk_box){0,0,0,0}, g;
        if (desk_intersect(in,f,&g)) desk_damage_add(&h->gpu_changed,g,d->width,d->height);
    }
    if (h->prefill==1 && !cover_change && cover_appearance(d,b)) {
        pixman_region32_t r, shown; pixman_region32_init_rect(&r,in.x,in.y,(unsigned)in.w,(unsigned)in.h);
        region_load(d,&shown,&h->gpu_shown);
        if (h->gpu_changed.count) { pixman_region32_t ch; region_load(d,&ch,&h->gpu_changed); pixman_region32_subtract(&shown,&shown,&ch); pixman_region32_fini(&ch); }
        pixman_region32_subtract(&r,&r,&shown); pixman_region32_fini(&shown);
        int m; const pixman_box32_t *rb=pixman_region32_rectangles(&r,&m);
        struct desk_box rest[DESK_DAMAGE_MAX]; unsigned nr=0;
        for (int j=0;j<m && nr<DESK_DAMAGE_MAX;j++) rest[nr++]=box_region(rb[j]);
        int whole=m>(int)DESK_DAMAGE_MAX;
        pixman_region32_fini(&r);
        if (!whole) {
            h->prefill=2;   /* (re-entry guard: the parts below are noted the ordinary way) */
            for (unsigned j=0;j<nr;j++) hold_note(d,rest[j]);
            h->prefill=1;
            return;
        }
    }
    /* Whole rows of the box are composed again (and uploaded again: their
     * video memory rows are not the scene's until then); a released part is
     * composed with the frame, as outside the box. */
    unsigned n=hold_frozen(h,in,part);
    if (!h->clean || h->ring || h->prefill) {
        /* fx-anim3d round 3: a hold without off-screen rows (a sprite hold, the
         * 3D path's) uploads no rows: only the damaged parts are composed again
         * (whole rows made a window's activation behind a closing maximised
         * window, its 300-row borders, a 310,000-pixel restaging).
         * fx-animsmooth: a ring hold too: what it shows from its off-screen
         * rows is what is staged (ring_region: not in todo), and each part is
         * uploaded as it is staged (stage_region, hold_upload); its rows are
         * marked not clean until then, so its commit copies no stale row. A
         * whole-row restaging of a closing 766x550 Files window's box (the
         * scene staged ahead taken over) cost the model 58 ms of slices; and a
         * prefilled open's (desk_hold_prefill), whose rows hold the window
         * taken from its image: the caption of the window it covers turning
         * inactive restaged every row of a 766x550 Files window. */
        for (unsigned k=0;k<n;k++) {
            desk_damage_add(&h->todo,part[k],d->width,d->height);
            if (h->clean) memset(h->clean+(part[k].y-h->box.y),0,(size_t)part[k].h);
        }
        return;
    }
    for (unsigned k=0;k<n;k++) {
        struct desk_box rows[8];
        unsigned m=hold_frozen(h,(struct desk_box){h->box.x,part[k].y,h->box.w,part[k].h},rows);
        for (unsigned j=0;j<m;j++) desk_damage_add(&h->todo,rows[j],d->width,d->height);
        if (h->clean) memset(h->clean+(part[k].y-h->box.y),0,(size_t)part[k].h);
    }
}
void desk_damage_add(struct desk_damage *d, struct desk_box b, uint32_t w, uint32_t h)
{
    if (!desk_intersect(b, (struct desk_box){0,0,(int32_t)w,(int32_t)h}, &b)) return;
    if (hold_owner && d==&hold_owner->damage && hold_owner->animation.hold.active) {
        /* fx-anim3d round 3: the closing window's own damage inside its frame
         * is no change of the scene behind (desk_damage_owner). */
        struct desktop *ho=hold_owner;
        if (damage_owner>=0 && damage_owner==adopted_client && damage_owner_id==adopted_id && ho->animation.hold.sprite) {
            struct desk_box part[4]; unsigned n=owner_cut(b,part);
            for (unsigned k=0;k<n;k++) hold_note(ho,part[k]);
        } else hold_note(ho,b);
    }
    /* fx-animhw2 round 10 (finding 3): a window moved by screen copy changes
     * the scene behind the window the scene is staged ahead for as much as
     * one composed at both places does, and its boxes are in the move list
     * (client.c desk_move), which was not noted. The staged scene kept the
     * moved window's old place, and the close or minimise that adopted it
     * (desk_hold_adopt_prestage) put that on the screen for good: the
     * shadow of a window dragged up under a window opened over it, then
     * minimised (876 pixels, stress seed 13). */
    if (pre.d && (d==&pre.d->damage || d==&pre.d->move_damage) && !pre.d->animation.hold.mute) prestage_note(b);   /* image damage leaves the scene behind unchanged */
    if (copy_watch && d==&copy_watch->damage && copy_watch->copy_pending)
        desk_damage_add(&copy_watch->copy_changed,b,w,h);
    pixman_box32_t boxes[DESK_DAMAGE_MAX+1];
    unsigned count=d->count<=DESK_DAMAGE_MAX ? d->count : DESK_DAMAGE_MAX;
    for (unsigned i=0;i<count;i++) boxes[i]=region_box(d->boxes[i]);
    boxes[count]=region_box(b);
    /* Region union (pixman_region32_init_rects validates the list into
     * disjoint y-x bands and coalesces equal bands). */
    pixman_region32_t region;
    if (!pixman_region32_init_rects(&region,boxes,(int)count+1)) {
        /* No memory for the region: one bounding box still covers it all. */
        pixman_box32_t all=boxes[0];
        for (unsigned i=1;i<=count;i++) {
            if (boxes[i].x1<all.x1) all.x1=boxes[i].x1;
            if (boxes[i].y1<all.y1) all.y1=boxes[i].y1;
            if (boxes[i].x2>all.x2) all.x2=boxes[i].x2;
            if (boxes[i].y2>all.y2) all.y2=boxes[i].y2;
        }
        d->count=1; d->boxes[0]=box_region(all);
        return;
    }
    int n; pixman_box32_t *rects=pixman_region32_rectangles(&region,&n);
    if (n<=(int)DESK_DAMAGE_MAX) {
        for (int i=0;i<n;i++) d->boxes[i]=box_region(rects[i]);
        d->count=(unsigned)n;
    } else damage_reduce(d,rects,(unsigned)n); /* rects belong to the region */
    pixman_region32_fini(&region);
}
/* fx-deskurgent: an outline (drag or size frame) paints only a 3 px ring
 * (DESK_OUTLINE_W, see the outline loop in scene()); damaging its whole box
 * recomposed the window interior it merely surrounds. */
void desk_damage_outline(struct desk_damage *d, struct desk_box b, uint32_t w, uint32_t h)
{
    if (b.w<=0 || b.h<=0) return;
    int t=DESK_OUTLINE_W<b.h ? DESK_OUTLINE_W : b.h, side=DESK_OUTLINE_W<b.w ? DESK_OUTLINE_W : b.w;
    desk_damage_add(d,(struct desk_box){b.x,b.y,b.w,t},w,h);
    if (b.h>t) desk_damage_add(d,(struct desk_box){b.x,b.y+b.h-t,b.w,t},w,h);
    if (b.h>2*t) {
        desk_damage_add(d,(struct desk_box){b.x,b.y+t,side,b.h-2*t},w,h);
        desk_damage_add(d,(struct desk_box){b.x+b.w-side,b.y+t,side,b.h-2*t},w,h);
    }
}
static void fill(struct desktop *d, struct desk_box b, struct desk_box clip, uint32_t colour)
{
    if (!desk_intersect(b,clip,&b)) return;
    int stride=(int)d->width;
    uint32_t *first=d->pixels+(size_t)b.y*stride+b.x;
    for (int32_t y=0; y<b.h; y++) {
        uint32_t *row=first+(size_t)y*stride;
        if (y && b.w>=16) memcpy(row,first,(size_t)b.w*sizeof(*row));
        else for (int32_t x=0; x<b.w; x++) row[x]=colour;
    }
}
static struct desk_paint paint_of(struct desktop *d, struct desk_box clip)
{ return (struct desk_paint){d->pixels,(int)d->width,(int)d->height,clip.x,clip.y,clip.w,clip.h}; }
struct shadow_weight { uint32_t rb, g, inverse; };
static void shadow_span(uint32_t *dst, int n, const struct shadow_weight *weight)
{
    /* Two 16-bit lanes for red/blue. Every lane stays <= 65152, so no
     * carry crosses lanes. For 0<=v<=65152, (v+1+(v>>8))>>8 == v/255;
     * this preserves desk_mix's +127 rounding without integer division. */
    unsigned inv=weight->inverse;
    uint32_t fg_rb=weight->rb, fg_g=weight->g;
    for (int x=0; x<n; x++) {
        uint32_t old=dst[x], rb=(old&0xff00ffu)*inv+fg_rb;
        uint32_t g=((old>>8)&255u)*inv+fg_g;
        rb=(rb+0x00010001u+((rb>>8)&0xff00ffu))>>8;
        g=(g+1+(g>>8))>>8;
        dst[x]=(rb&0xff00ffu)|(g<<8);
    }
}
/* Shared with du_shadow (draw.c). Keep the theme's exact integer falloff,
 * but calculate dy once per row and alpha once per distance pair. The
 * opaque box is removed from the row before any blending or division. */
void desk_shadow_rows(struct desk_paint *p, int x, int y, int w, int h, int size, uint32_t colour)
{
    enum { MAX_SIZE=16 };
    /* Windows and menus have different radii. Two 3 KiB tables retain both
     * falloffs; foreground products are constant for each distance pair. */
    static struct {
        int size; uint32_t colour;
        struct shadow_weight weights[MAX_SIZE][MAX_SIZE];
    } cache[2];
    static unsigned victim;
    if (size<=0) return;
    if (desk_theme->shadow_step) {
        /* fx-arcade: the hard step shadow (theme.h desk_shadow_step), two strips at one weight. */
        int k=desk_shadow_step(size,desk_theme->shadow_step);
        struct desk_box clip={p->cx,p->cy,p->cw,p->ch}, b;
        if (k<=0 || !desk_intersect(clip,(struct desk_box){0,0,p->width,p->height},&clip)) return;
        unsigned a=DESK_SHADOW_STEP_ALPHA;
        struct shadow_weight weight={(colour&0xff00ffu)*a+0x007f007fu,((colour>>8)&255u)*a+127u,255-a};
        const struct desk_box strips[2]={{x+w,y+k,k,h},{x+k,y+h,w-k,k}};
        for (int i=0; i<2; i++) if (desk_intersect(strips[i],clip,&b))
            for (int yy=b.y; yy<b.y+b.h; yy++) shadow_span(p->pixels+(size_t)yy*p->width+b.x,b.w,&weight);
        return;
    }
    if (size>MAX_SIZE) { desk_paint_shadow(p,x,y,w,h,size,colour); return; }
    int ox=x+size/3, oy=y+size/2;
    struct desk_box b, clip={p->cx,p->cy,p->cw,p->ch};
    if (!desk_intersect(clip,(struct desk_box){0,0,p->width,p->height},&clip) ||
        !desk_intersect((struct desk_box){ox-size,oy-size,w+2*size,h+2*size},clip,&b)) return;
    unsigned slot=0;
    while (slot<2 && (cache[slot].size!=size || cache[slot].colour!=colour)) slot++;
    if (slot==2) {
        slot=victim++%2; cache[slot].size=size; cache[slot].colour=colour;
        for (int dy=0; dy<size; dy++) for (int dx=0; dx<size; dx++) {
            unsigned a=72u*(unsigned)(size-dx)*(unsigned)(size-dy)/(unsigned)(size*size);
            a=a*a/72u;
            cache[slot].weights[dy][dx]=(struct shadow_weight){
                (colour&0xff00ffu)*a+0x007f007fu, ((colour>>8)&255u)*a+127u, 255-a};
        }
    }
    uint32_t *first_row=p->pixels+(size_t)b.y*p->width+b.x;
    int stride=p->width;
    for (int yy=b.y; yy<b.y+b.h; yy++) {
        uint32_t *row=first_row+(size_t)(yy-b.y)*stride;
        int dy=yy<oy ? oy-yy : yy>=oy+h ? yy-(oy+h-1) : 0;
        if (dy>=size) continue;
        int ends[4]={b.x,b.x+b.w,b.x+b.w,b.x+b.w};
        if (yy>=y && yy<y+h) {
            ends[1]=x<b.x ? b.x : x>b.x+b.w ? b.x+b.w : x;
            ends[2]=x+w<b.x ? b.x : x+w>b.x+b.w ? b.x+b.w : x+w;
        }
        for (int span=0; span<2; span++) {
            int first=ends[span*2], last=ends[span*2+1];
            for (int xx=first; xx<last;) {
                int dx=xx<ox ? ox-xx : xx>=ox+w ? xx-(ox+w-1) : 0;
                if (dx>=size) { xx++; continue; }
                int n=!dx ? (last<ox+w ? last : ox+w)-xx : 1;
                /* Alpha zero still clears X, matching the shared painter. */
                shadow_span(row+xx-b.x,n,&cache[slot].weights[dy][dx]);
                xx+=n;
            }
        }
    }
}
/* Legacy entry (scale 1: UI face, scale 2: large face); y is the top of the
 * old 7-row cell, kept so every caller's vertical placement holds. */
void desk_text(struct desktop *d, struct desk_box clip, int32_t x, int32_t y,
                 const char *s, int scale, uint32_t colour)
{
    struct desk_paint p=paint_of(d,clip);
    if (scale>1) desk_paint_text(&p,desk_theme->font_large,x,y+15,s,colour);
    else desk_paint_text(&p,desk_theme->font_ui,x,y+8,s,colour);
}
static void portrait_at(struct desktop *d, struct desk_box clip, int32_t x, int32_t y, int32_t size);
static void portrait(struct desktop *d, struct desk_box clip)
{
    if (!d->portrait) return;
    int32_t x0 = ((int32_t)d->width-DESK_PORTRAIT_SIZE)/2;
    int32_t y0 = DESK_TOPBAR + ((int32_t)d->height-DESK_TOPBAR-DESK_PORTRAIT_SIZE-36)/2;
    if (y0 < DESK_TOPBAR) y0 = DESK_TOPBAR;
    struct desk_box b;
    /* The approved portrait is shown unchanged; its converted background is
     * the Platinum desktop colour, so other themes blend its edge pixels. */
    if (desk_intersect((struct desk_box){x0,y0,DESK_PORTRAIT_SIZE,DESK_PORTRAIT_SIZE},clip,&b)) {
        uint32_t *first_dst=d->pixels+(size_t)b.y*d->width+b.x;
        const uint32_t *first_src=d->portrait+(b.y-y0)*DESK_PORTRAIT_SIZE+b.x-x0;
        int stride=(int)d->width;
        uint32_t background=desk_theme->desktop;
        for (int32_t y=0; y<b.h; y++) {
            uint32_t *dst=first_dst+(size_t)y*stride;
            const uint32_t *src=first_src+(size_t)y*DESK_PORTRAIT_SIZE;
            for (int32_t x=0; x<b.w; x++) {
                uint32_t v=src[x];
                dst[x]=v==DESK_BACKGROUND ? background : v;
            }
        }
    }
    struct desk_paint p=paint_of(d,clip);
    int font=desk_theme->font_large, w=desk_text_measure(font,"CiukiOS");
    desk_paint_text(&p,font,((int32_t)d->width-w)/2,y0+DESK_PORTRAIT_SIZE+28,"CiukiOS",desk_theme->desktop_label);
}
static void portrait_at(struct desktop *d, struct desk_box clip, int32_t x, int32_t y, int32_t size)
{
    struct desk_box b;
    if (!d->portrait || size<=0 || !desk_intersect((struct desk_box){x,y,size,size},clip,&b)) return;
    uint32_t *first_dst=d->pixels+(size_t)b.y*d->width+b.x;
    int stride=(int)d->width;
    for (int32_t yy=b.y; yy<b.y+b.h; yy++) {
        uint32_t *dst=first_dst+(size_t)(yy-b.y)*stride;
        int y0=(yy-y)*DESK_PORTRAIT_SIZE/size, y1=(yy-y+1)*DESK_PORTRAIT_SIZE/size;
        for (int32_t xx=0; xx<b.w; xx++) {
            int x0=(b.x+xx-x)*DESK_PORTRAIT_SIZE/size, x1=(b.x+xx-x+1)*DESK_PORTRAIT_SIZE/size;
            uint32_t r=0,g=0,blue=0,n=0;
            for (int sy=y0; sy<y1; sy++) for (int sx=x0; sx<x1; sx++) {
                uint32_t v=d->portrait[sy*DESK_PORTRAIT_SIZE+sx];
                r+=(v>>16)&255; g+=(v>>8)&255; blue+=v&255; n++;
            }
            dst[xx]=(r/n)<<16 | (g/n)<<8 | blue/n;
        }
    }
}
/* Frames are opaque away from their rounded corners. Keep per-window bounded
 * caption/edge rasters from the shared theme painter and copy those spans on
 * moves/exposure. Corners still blend over the current scene. Nothing in
 * theme.c is duplicated here; title, icon bytes and every style input key
 * the cache. Small/unusual frames and allocation failure use the painter. */
enum { CAPTION_CACHES=DESK_CLIENTS, CAPTION_MAX_WIDTH=2048 };
struct caption_cache {
    uint32_t *pixels;
    const struct desk_theme *theme;
    int w, h;
    struct desk_frame_style style;
    char title[DESK_TITLE_MAX+1];
    uint32_t icon[16*16];
};
struct desk_render_cache {
    unsigned width, height;
    struct caption_cache captions[CAPTION_CACHES];
    uint32_t pixels[];
};
static void render_cache_prepare(struct desktop *d)
{
    if (d->system_paint) return; /* no window captions in a system scene */
    if (d->render_cache_prepared) return;
    d->render_cache_prepared=1;
    unsigned w=d->width<CAPTION_MAX_WIDTH ? d->width : CAPTION_MAX_WIDTH;
    unsigned h=d->height<CAPTION_MAX_WIDTH ? d->height : CAPTION_MAX_WIDTH;
    size_t stride=(size_t)w*(DESK_TITLE+DESK_BORDER)+2u*DESK_BORDER*h;
    struct desk_render_cache *cache=malloc(sizeof(*cache)+CAPTION_CACHES*stride*sizeof(*cache->pixels));
    if (!cache) return; /* Keep the painter fallback; never allocate on a client event. */
    memset(cache,0,sizeof(*cache)); cache->width=w; cache->height=h;
    for (unsigned i=0;i<CAPTION_CACHES;i++) cache->captions[i].pixels=cache->pixels+i*stride;
    d->render_cache=cache;
}

static void xrgb_row(uint32_t *restrict dst, const uint32_t *restrict src, int w)
{
    uint32_t used=w ? src[0]|src[w-1] : 0;
    if (!(used&0xff000000u)) for (int k=1;k+1<w;k++) used|=src[k];
    if (!(used&0xff000000u)) { desk_row_copy(dst,src,(size_t)w); return; }
    typedef uint64_t unaligned_pair __attribute__((aligned(1),may_alias));
    int x=0;
    for (; x+8<=w; x+=8) {
        /* Rows need only four-byte alignment. Integer pairs keep the exact
         * zero X byte without SSE/MMX; i686 splits them into ordinary words. */
        for (int k=0;k<8;k+=2)
            *(unaligned_pair *)(dst+x+k)=*(const unaligned_pair *)(src+x+k)&0x00ffffff00ffffffull;
    }
    for (; x<w; x++) dst[x]=src[x]&0xffffffu;
}

static void frame_border(struct desktop *d, struct desk_paint *p, int index, struct desk_box f,
                         const struct desk_frame_style *s)
{
    int pad=desk_theme->radius+1;
    if (pad<1) pad=1;
    if (!d->render_cache || f.w<=2*pad || (unsigned)f.w>d->render_cache->width ||
        f.h<=DESK_TITLE+3 || (unsigned)f.h>d->render_cache->height) {
        desk_paint_frame_border(p,f.x,f.y,f.w,f.h,s); return;
    }
    struct caption_cache *c=&d->render_cache->captions[index%CAPTION_CACHES];
    const char *title=s->title ? s->title : "";
    int same=c->pixels && c->theme==desk_theme && c->w==f.w && c->h==f.h &&
        c->style.active==s->active && c->style.alert==s->alert && c->style.collapsed==s->collapsed && c->style.maximized==s->maximized &&
        c->style.buttons==s->buttons && c->style.hot==s->hot && c->style.pressed==s->pressed &&
        !strcmp(c->title,title) && !!c->style.icon==!!s->icon &&
        (!s->icon || !memcmp(c->icon,s->icon,sizeof(c->icon)));
    if (!same) {
        d->chrome_rebuilds++;
        c->w=f.w; c->h=f.h; c->theme=desk_theme; c->style=*s;
        snprintf(c->title,sizeof(c->title),"%s",title);
        if (s->icon) memcpy(c->icon,s->icon,sizeof(c->icon));
        c->style.title=c->title; c->style.icon=s->icon ? c->icon : NULL;
        /* The face covers every cached pixel before text/button blending.
         * Exclude all corner pixels, whose result depends on the underlay. */
        struct desk_paint raster={c->pixels,f.w,DESK_TITLE,0,0,f.w,DESK_TITLE};
        memset(c->pixels,0,(size_t)f.w*DESK_TITLE*sizeof(*c->pixels));
        desk_paint_frame_border(&raster,0,0,f.w,f.h,s);
        /* Compact side/bottom strips, rather than a whole window raster. */
        uint32_t *left=c->pixels+(size_t)f.w*DESK_TITLE;
        uint32_t *right=left+(size_t)DESK_BORDER*f.h;
        uint32_t *bottom=right+(size_t)DESK_BORDER*f.h;
        raster=(struct desk_paint){left,DESK_BORDER,f.h,0,DESK_TITLE,DESK_BORDER,f.h-DESK_TITLE};
        desk_paint_frame_border(&raster,0,0,f.w,f.h,s);
        raster.pixels=right;
        desk_paint_frame_border(&raster,DESK_BORDER-f.w,0,f.w,f.h,s);
        raster=(struct desk_paint){bottom,f.w,DESK_BORDER,0,0,f.w,DESK_BORDER};
        desk_paint_frame_border(&raster,0,DESK_BORDER-f.h,f.w,f.h,s);
    }
    /* Only the tiny rounded corners depend on the current underlay. A
     * short frame gives the identical top corner without walking body rows. */
    struct desk_box strips[2]={{f.x,f.y,pad,desk_theme->radius},
        {f.x+f.w-pad,f.y,pad,desk_theme->radius}};
    struct desk_box clip={p->cx,p->cy,p->cw,p->ch}, b;
    for (unsigned k=0; k<2; k++) if (desk_intersect(strips[k],clip,&b)) {
        struct desk_paint edge=*p;
        edge.cx=b.x; edge.cy=b.y; edge.cw=b.w; edge.ch=b.h;
        desk_paint_frame_border(&edge,f.x,f.y,f.w,DESK_TITLE+4,s);
    }
    for (int y=0; y<DESK_TITLE; y++) {
        int inset=y<desk_theme->radius ? pad : 0;
        if (desk_intersect((struct desk_box){f.x+inset,f.y+y,f.w-2*inset,1},clip,&b))
            memcpy(p->pixels+(size_t)b.y*p->width+b.x,
                   c->pixels+(size_t)y*f.w+b.x-f.x,(size_t)b.w*sizeof(*c->pixels));
    }
    struct desk_box body[3]={{f.x,f.y+DESK_TITLE,DESK_BORDER,f.h-DESK_TITLE},
        {f.x+f.w-DESK_BORDER,f.y+DESK_TITLE,DESK_BORDER,f.h-DESK_TITLE},
        {f.x,f.y+f.h-DESK_BORDER,f.w,DESK_BORDER}};
    const uint32_t *srcs[3]={c->pixels+(size_t)f.w*DESK_TITLE,
        c->pixels+(size_t)f.w*DESK_TITLE+(size_t)DESK_BORDER*f.h,
        c->pixels+(size_t)f.w*DESK_TITLE+2u*DESK_BORDER*f.h};
    for (unsigned k=0; k<3; k++) if (desk_intersect(body[k],clip,&b)) {
        int stride=k==2 ? f.w : DESK_BORDER;
        int sy=k==2 ? b.y-body[k].y : b.y-f.y;
        const uint32_t *first_src=srcs[k]+(size_t)sy*stride+b.x-body[k].x;
        uint32_t *first_dst=p->pixels+(size_t)b.y*p->width+b.x;
        int dst_stride=p->width;
        for (int y=0; y<b.h; y++) {
            uint32_t *dst=first_dst+(size_t)y*dst_stride;
            const uint32_t *src=first_src+(size_t)y*stride;
            if (k==2) memcpy(dst,src,(size_t)b.w*sizeof(*dst));
            else for (int x=0; x<b.w; x++) dst[x]=src[x];
        }
    }
}
static uint64_t time_now(struct desktop *d);
static void vram_client_changed(struct desktop *,int,struct desk_box);
static void client_rows(struct desktop *d, struct desk_client *c, struct desk_box clip)
{
    struct desk_box content=desk_content(c), old={content.x,content.y,(int)c->info.width,(int)c->info.height},b;
    /* The initial native surface is private to its painter until DAMAGE,
     * including while a placeholder is resized. Do not sample it in the
     * scaling path before the ordinary erased-background check. */
    if (desk_client_erased(c)) {
        if (desk_intersect(content,clip,&b)) {
            uint32_t paper=desk_theme ? desk_theme->face : 0xc0c0c0u;
            for (int y=b.y;y<b.y+b.h;y++) {
                uint32_t *dst=d->pixels+(size_t)y*d->width+b.x;
                for (int x=0;x<b.w;x++) dst[x]=paper;
            }
        }
        return;
    }
    /* fx-w32resize: a Win32 window whose frame has gone on ahead of its
     * program (a size drag paced by the program's ACKs, a size its program
     * has not applied yet) shows its last surface unscaled at the top left,
     * the rest of the client area in the window colour, as Windows keeps the
     * old client bits aligned with the upper-left corner of the new client
     * area (Microsoft Learn, WM_NCCALCSIZE) and the program erases the rest
     * with its class brush. Stretching it made every step of a slow program's
     * drag jump between a scaled and an exact image (the flicker of WinRAR,
     * upd12v boot 86). */
    if (c->pixels && content.w>0 && content.h>0 && c->version==DESK_V3_VERSION && c->v3_win32_tid &&
        c->v3_scale<=1 && (content.w!=(int)c->info.width || content.h!=(int)c->info.height)) {
        if (desk_intersect(content,clip,&b)) {
            if (d->play_frame && c->play_dirty) c->play_drawn=1;
            uint32_t paper=desk_theme ? desk_theme->face : 0xc0c0c0u;
            int erased=desk_client_erased(c);   /* fx-bc-ux1: no first frame yet, all paper */
            int sw=erased ? 0 : (int)c->info.width, sh=erased ? 0 : (int)c->info.height;
            for (int y=b.y;y<b.y+b.h;y++) {
                uint32_t *dst=d->pixels+(size_t)y*d->width+b.x;
                int row=y-content.y, from=b.x-content.x, keep=row<sh ? sw-from : 0;
                if (keep<0) keep=0;
                if (keep>b.w) keep=b.w;
                if (keep) xrgb_row(dst,c->pixels+(size_t)row*c->info.width+(size_t)from,keep);
                for (int x=keep;x<b.w;x++) dst[x]=paper;
            }
        }
        return;
    }
    if (c->pixels && content.w>0 && content.h>0 &&
        (content.w!=(int)c->info.width || content.h!=(int)c->info.height)) {
        if (desk_intersect(content,clip,&b)) {
            if (d->play_frame && c->play_dirty) c->play_drawn=1;
            desk_scale_rows(d->pixels+(size_t)b.y*d->width+b.x,d->width,
                c->pixels,c->info.width,c->info.width,c->info.height,(unsigned)content.w,(unsigned)content.h,
                (unsigned)(b.x-content.x),(unsigned)(b.y-content.y),(unsigned)b.w,(unsigned)b.h);
        }
        return;
    }
    if (!c->pixels || !desk_intersect(content,old,&b) || !desk_intersect(b,clip,&b)) return;
    if (d->play_frame && c->play_dirty) c->play_drawn=1;
    /* fx-t23desk: rows composed from the surface are the rows whose cache
     * may be stale (every path that repaints a window's pixels, client
     * damage or not); the cache check compares only those. */
    vram_client_changed(d,(int)(c-d->clients),b);
    struct desk_box region=c->gfx_box, scaled;
    region.x+=content.x; region.y+=content.y;
    int has_scene=c->gfx_width && c->gfx_height && desk_intersect(b,region,&scaled);
    for (int y=b.y;y<b.y+b.h;y++) {
        uint32_t *dst=d->pixels+(size_t)y*d->width+b.x;
        const uint32_t *src=c->pixels+(size_t)(y-content.y)*c->info.width+b.x-content.x;
        if (has_scene && y>=scaled.y && y<scaled.y+scaled.h) {
            int left=scaled.x-b.x, right=left+scaled.w;
            if (left) xrgb_row(dst,src,left);
            if (right<b.w) xrgb_row(dst+right,src+right,b.w-right);
        } else xrgb_row(dst,src,b.w);
    }
    int timed=has_scene && c->gfx_timing && c->gfx_pending && !c->gfx_reply_pending;
    uint64_t begin=timed ? time_now(d) : 0;
    if (has_scene) desk_scale_rows(d->pixels+(size_t)scaled.y*d->width+scaled.x,d->width,
        c->pixels+(size_t)c->gfx_box.y*c->info.width+c->gfx_box.x,c->info.width,
        c->gfx_width,c->gfx_height,(unsigned)region.w,(unsigned)region.h,
        (unsigned)(scaled.x-region.x),(unsigned)(scaled.y-region.y),(unsigned)scaled.w,(unsigned)scaled.h);
    if (timed) c->gfx_stats.convert_ns+=time_now(d)-begin;
}
/* The decorations a window is painted with: window() and the fx-15
 * reconcile share it, so a change of any input is a change of the record. */
/* code: desk_title_code at the pointer (fx-uiperf round 2: desk_scene_reconcile finds it once for every window;
 * it is a pass over the 320 client slots, which the reconcile made once per shown window on every turn). */
static struct desk_frame_style frame_style_at(struct desktop *d, int i, int code)
{
    const struct desk_client *c=&d->clients[i];
    /* Hover and pressed title buttons follow the pointer (input.c tracks
     * the damage): the button under it, held while the left button is down. */
    unsigned hot=code && (code-1)/4==i ? 1u<<((code-1)%4) : 0;
    return (struct desk_frame_style){
        .title=c->closing ? _("Closing...") : c->unresponsive ? _("Not responding") : c->title,
        .icon=desk_shell_window_icon && !c->owned_sub && !(c->v3_style&DESK_V3_NOICON) ? desk_shell_window_icon(d,i,16) : NULL,
        .active=((i==d->focus) != !!(c->flash || c->flash_caption)) && !c->unresponsive, .alert=c->unresponsive, .collapsed=c->collapsed, .maximized=c->zoomed,
        .buttons=(c->v3_style&DESK_V3_CONTEXTHELP) && (c->v3_style&3)==DESK_V3_OVERLAPPED ? DESK_TB_CLOSE|DESK_TB_HELP :
            d->shell && !c->owner_id && (c->v3_style&3)!=DESK_V3_TOOL && !desk_dialog_window(c) ? DESK_TB_CLOSE|(desk_can_minimize(c) ? DESK_TB_MINIMIZE : 0)|(desk_can_zoom(c) ? DESK_TB_COLLAPSE : 0) : DESK_TB_CLOSE,
        .hot=hot, .pressed=hot && code==d->title_down && (d->buttons&1u) ? hot : 0};
}
static struct desk_frame_style frame_style(struct desktop *d, int i)
{ return frame_style_at(d,i,desk_title_code(d,d->mouse_x,d->mouse_y)); }
/* fx-animsmooth: what the desktop draws of a window's frame (frame_style), as
 * a key: the CPU cover compares it with the one its image was drawn with
 * (hold_frame) and stages the caption parts again when it changed before the
 * hold's first frame (the Start menu took the focus, the title changed). */
static uint64_t frame_style_key(struct desktop *d, int i)
{
    struct desk_frame_style st=frame_style(d,i);
    uint64_t h=1469598103934665603ull;
    for (const char *t=st.title ? st.title : "";*t;t++) h=(h^(uint8_t)*t)*1099511628211ull;
    uint64_t v[8]={(uint64_t)(uintptr_t)st.icon,(uint64_t)st.active,(uint64_t)st.alert,(uint64_t)st.collapsed,
                   (uint64_t)st.maximized,st.buttons,st.hot,st.pressed};
    for (unsigned k=0;k<8;k++) h=(h^v[k])*1099511628211ull;
    return h;
}
static void window_draw(struct desktop *d, int i, struct desk_box clip)
{
    /* Every window (programs, the DOS window, the built-in About/Run/Shut
     * Down/message windows) goes through theme.c desk_paint_frame, the
     * painter libdeskui's dialogs use as well. */
    struct desk_client *c = &d->clients[i];
    const struct desk_theme *t = desk_theme;
    struct desk_box outer=desk_outer(c), area, f=c->frame;
    if (!desk_intersect(outer,clip,&area)) return;
    struct desk_paint p=paint_of(d,area);
    if ((c->v3_style&3)==DESK_V3_POPUP) {
        /* fx-bc-w32q round 6: a captionless frame, as Windows 98 USER draws
         * it (Wine 10.0 win32u/defwnd.c draw_nc_frame: WS_BORDER a
         * COLOR_WINDOWFRAME line; WS_DLGFRAME and WS_THICKFRAME the raised
         * EDGE_RAISED edge, filled with the face colour inside). */
        int b=desk_popup_border(c->v3_style);
        if (b && desk_intersect(f,clip,&area)) {
            struct desk_paint q=paint_of(d,area);
            if (b==1) {
                desk_paint_fill(&q,f.x,f.y,f.w,1,t->outline); desk_paint_fill(&q,f.x,f.y+f.h-1,f.w,1,t->outline);
                desk_paint_fill(&q,f.x,f.y,1,f.h,t->outline); desk_paint_fill(&q,f.x+f.w-1,f.y,1,f.h,t->outline);
            } else {
                for (int k=2;k<b;k++) {
                    desk_paint_fill(&q,f.x+k,f.y+k,f.w-2*k,1,t->face); desk_paint_fill(&q,f.x+k,f.y+f.h-1-k,f.w-2*k,1,t->face);
                    desk_paint_fill(&q,f.x+k,f.y+k,1,f.h-2*k,t->face); desk_paint_fill(&q,f.x+f.w-1-k,f.y+k,1,f.h-2*k,t->face);
                }
                desk_paint_fill(&q,f.x,f.y,f.w-1,1,t->light); desk_paint_fill(&q,f.x,f.y,1,f.h-1,t->light);
                desk_paint_fill(&q,f.x+1,f.y+1,f.w-3,1,t->hilite); desk_paint_fill(&q,f.x+1,f.y+1,1,f.h-3,t->hilite);
                desk_paint_fill(&q,f.x,f.y+f.h-1,f.w,1,t->dark); desk_paint_fill(&q,f.x+f.w-1,f.y,1,f.h,t->dark);
                desk_paint_fill(&q,f.x+1,f.y+f.h-2,f.w-2,1,t->shadow); desk_paint_fill(&q,f.x+f.w-2,f.y+1,1,f.h-2,t->shadow);
            }
        }
        client_rows(d,c,clip); return;
    }
    if (t->shadow_size) DESK_PROFILE("shadows", desk_shadow_rows(&p,f.x,f.y,f.w,f.h,t->shadow_size,t->drop_shadow));
    if (!desk_intersect(f,clip,&clip)) return;
    p=paint_of(d,clip);
    struct desk_frame_style s=frame_style(d,i);
    DESK_PROFILE("captions", {
        if (c->internal || c->collapsed) desk_paint_frame(&p,f.x,f.y,f.w,f.h,&s);
        else frame_border(d,&p,i,f,&s);
    });
    struct desk_box content = desk_content(c), b;
    if (c->collapsed) return;
    if (c->internal) {
        if (desk_internal_paint && desk_intersect(content,clip,&b)) desk_internal_paint(d,i,content,b);
        return;
    }
    /* A pending layout scales its retained backing across the entire well. */
    client_rows(d,c,clip);
    /* fx-resize: no grip on the frame. A Windows 98 sizing border has none; the size grip belongs to the window's
     * status bar (libdeskui DU_STATUS, comctl32 SBARS_SIZEGRIP) or its scroll bars' corner, and "Never display the
     * size grip in both locations at the same time" (The Windows Interface Guidelines for Software Design, 1995,
     * chapter 6, Size Grip). The frame corner and the client grip inside it
     * (DESK_BORDER + DESK_CLIENT_GRIP) size the window (input.c desk_resize_hit). */
}
/* fx-followups1: the tooltip fade's steps and alphas (client.c keeps the
 * clocks; window-animations.md section 8). Here, not in client.c, so that every
 * build of the compositor carries them. */
unsigned desk_tip_in_step(const struct desktop *d, uint64_t start)
{
    if (d->now_ns<start) return 1;
    uint64_t step=(d->now_ns-start)/(SH_TIP_FADE_NS/SH_TIP_FADE_STEPS)+1;
    return step>SH_TIP_FADE_STEPS ? SH_TIP_FADE_STEPS : (unsigned)step;
}
unsigned desk_tip_out_step(const struct desktop *d, uint64_t start)
{
    if (d->now_ns<start) return 1;
    uint64_t step=(d->now_ns-start)/(SH_TIP_OUT_NS/SH_TIP_OUT_STEPS)+1;
    return step>SH_TIP_OUT_STEPS ? SH_TIP_OUT_STEPS : (unsigned)step;
}
unsigned desk_tip_alpha(const struct desktop *d, const struct desk_client *c)
{
    if (!c->tip_in_ns) return 256;
    return desk_tip_in_step(d,c->tip_in_ns)*256u/SH_TIP_FADE_STEPS;
}
unsigned desk_tip_ghost_alpha(const struct desktop *d, unsigned slot)
{
    const struct desk_tip_ghost *g=&d->tip_ghost[slot];
    if (!g->pixels) return 0;
    return 256u-desk_tip_out_step(d,g->start_ns)*256u/SH_TIP_OUT_STEPS;
}
int desk_tip_active(const struct desktop *d)
{
    for (unsigned k=0;k<DESK_TIP_GHOSTS;k++) if (d->tip_ghost[k].pixels) return 1;
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].tip_in_ns) return 1;
    return 0;
}
/* fx-followups1: out = under + (over - under) * a / 256 per channel, a in 0..256
 * (the shell tooltip's blend, shell.c draw_tooltip). */
static void blend_rows(uint32_t *dst, const uint32_t *over, int n, uint32_t a)
{
    for (int x=0;x<n;x++) {
        uint32_t p=dst[x], q=over[x];
        uint32_t rb=((p&0xff00ffu)*(256u-a)+(q&0xff00ffu)*a)>>8&0xff00ffu;
        uint32_t g=((p&0x00ff00u)*(256u-a)+(q&0x00ff00u)*a)>>8&0x00ff00u;
        dst[x]=(q&0xff000000u)|rb|g;
    }
}
/* A tooltip window that is fading in is composed over what lies below it:
 * those pixels are saved before the window is drawn and blended back
 * (client.c desk_tip_*; docs/design/window-animations.md section 8). */
static void window(struct desktop *d, int i, struct desk_box clip)
{
    struct desk_client *c=&d->clients[i];
    unsigned a=desk_tip_alpha(d,c);
    struct desk_box b;
    uint32_t *under;
    if (a>=256 || !desk_intersect(desk_outer(c),clip,&b) || !(under=malloc((size_t)b.w*(size_t)b.h*4u))) { window_draw(d,i,clip); return; }
    for (int y=0;y<b.h;y++) memcpy(under+(size_t)y*(size_t)b.w,d->pixels+(size_t)(b.y+y)*d->width+(size_t)b.x,(size_t)b.w*4u);
    window_draw(d,i,clip);
    for (int y=0;y<b.h;y++) blend_rows(under+(size_t)y*(size_t)b.w,d->pixels+(size_t)(b.y+y)*d->width+(size_t)b.x,b.w,a);
    for (int y=0;y<b.h;y++) memcpy(d->pixels+(size_t)(b.y+y)*d->width+(size_t)b.x,under+(size_t)y*(size_t)b.w,(size_t)b.w*4u);
    free(under);
}
/* Tooltips that went (client.c desk_tip_out): their last pixels over the
 * new screen, fading away. The new screen is already composed in clip. */
static void tip_ghosts(struct desktop *d, struct desk_box clip)
{
    for (unsigned k=0;k<DESK_TIP_GHOSTS;k++) {
        const struct desk_tip_ghost *g=&d->tip_ghost[k];
        struct desk_box b;
        unsigned a=desk_tip_ghost_alpha(d,k);
        if (!g->pixels || !a || !desk_intersect(g->box,clip,&b)) continue;
        for (int y=0;y<b.h;y++)
            blend_rows(d->pixels+(size_t)(b.y+y)*d->width+(size_t)b.x,
                       g->pixels+(size_t)(b.y-g->box.y+y)*(size_t)g->box.w+(size_t)(b.x-g->box.x),b.w,a);
    }
}
/* Programs that open a desktop window receive their channel at fd 3. */
int desk_program_graphical(const char *name)
{ return !strcmp(name,"demo") || !strcmp(name,"dosbox") || !strcmp(name,"files") || !strcmp(name,"tasks") || !strcmp(name,"ciuknote") ||
         !strcmp(name,"control") || !strcmp(name,"ciukide") || !strcmp(name,"ciukide-app") || !strcmp(name,"terminal") || desk_catalog_find(name) ||
         desk_application_find(name); }
const char *desk_program_label(const char *name)
{
    const struct desk_catalog_entry *e=desk_catalog_find(name);
    const struct desk_application_entry *a=desk_application_find(name);
    return !strcmp(name,"demo") ? "Ciuki Demo" : !strcmp(name,"files") ? "Files" : !strcmp(name,"tasks") ? _("Task Manager") :   /* l10n-ignore: product names */
           !strcmp(name,"terminal") ? _("Terminal") : !strcmp(name,"ciuknote") ? "CiukNote" : !strcmp(name,"ciukide") ? "CiukIDE" : !strcmp(name,"control") ? _("Control Panel") :   /* l10n-ignore */
           e ? _(e->label) : a ? a->label : name;
}
/* The application record's description ("Web browser"), or NULL. */
const char *desk_program_description(const char *name)
{ const struct desk_application_entry *a=desk_application_find(name); return a ? a->description : NULL; }
int desk_document_takes_file(const char *name, const char *path) { return desk_document_program(name, path); }
int desk_catalog_takes_file(const char *name)
{ const struct desk_catalog_entry *e=desk_catalog_find(name); return e && e->takes_file; }
const char *desk_app_program(int kind) { return kind==DESK_APP_NOTE ? "ciuknote" : "files"; }
int desk_program_kind(const char *name)
{ return !strcmp(name,"files") ? DESK_APP_FILES : !strcmp(name,"ciuknote") ? DESK_APP_NOTE : !strcmp(name,"control") ? DESK_APP_CONTROL :
         !strcmp(name,"ciukide") ? DESK_APP_IDE : !strcmp(name,"terminal") ? DESK_APP_TERMINAL :
         !strcmp(name,"quickview") ? DESK_APP_QUICKVIEW : 0; }
void desk_shell_draw(struct desktop *d, struct desk_box clip)
{
    /* Shared shaded surface; the
     * shell (shell.c) adds the task buttons, the tray, menus and popups.
     * The Ciuki (Start) button lives in the top bar (desk_shell_topbar). */
    if (desk_shell_bar) desk_shell_bar(d,clip);
    if (desk_shell_overlay) desk_shell_overlay(d,clip);
}
_Static_assert(sizeof(desk_cursors)/sizeof(desk_cursors[0])==DESK_CURSOR_PRECISION+1,"generic cursor inventory");
_Static_assert(DESK_CURSOR_ERASER+1==DESK_CURSOR_OPEN_HAND,"paint cursor inventory");
_Static_assert(sizeof(desk_extra_cursors)/sizeof(desk_extra_cursors[0])==DESK_CURSOR_COUNT-DESK_CURSOR_OPEN_HAND,"extra cursor inventory");
/* G25 accessibility overlay on the legacy 32x32 raster: Large uses the
 * pre-fx-13 drawings; Inverted swaps black and white inside the mask. */
static struct desk_cursor_raster scheme_raster(const struct desktop *d, struct desk_cursor_raster r, const struct desk_cursor_raster *large)
{
    unsigned scheme=d->sh.cfg.access.pointer;
    if ((scheme&1u) && large) r=*large;
    if (scheme&2u) for (unsigned y=0;y<32;y++) r.image[y]=r.mask[y]&~r.image[y];
    return r;
}
static unsigned pointer_scheme(const struct desktop *d)
{ return d->pointer_scheme_loaded<0 ? 0u : (unsigned)d->pointer_scheme_loaded; }
static void pointer_poll(struct desktop *d);
static struct desk_cursor_raster shape_raster(const struct desktop *d, unsigned shape);
static struct desk_cursor_raster cursor_raster(const struct desktop *d)
{
    DESK_PROFILE("cursor_raster", (void)0);
    if (d->v3_cursor_id) {
        const struct desk_client *c=&d->clients[d->v3_cursor_slot]; unsigned id=d->v3_cursor_id-1;
        return (struct desk_cursor_raster){.hot_x=c->v3_hot_x[id],.hot_y=c->v3_hot_y[id],.width=32,.height=32};
    }
    return shape_raster(d,d->cursor_shape);
}
/* fx-gamecursor: the system raster of one shape (the lease pointer uses it
 * for the leased program's SetCursor shape), with the scheme options. */
static struct desk_cursor_raster shape_raster(const struct desktop *d, unsigned shape)
{
    const struct desk_cursor_raster *generic=desk_generic_cursor(shape);
    struct desk_cursor_raster raster;
    const struct desk_cursor_raster *large=NULL;
    if(generic) { raster=*generic; large=desk_generic_cursor_large(shape); }
    else if(shape>=DESK_CURSOR_COUNT) { raster=desk_cursors[DESK_CURSOR_ARROW]; large=&desk_cursors_large[DESK_CURSOR_ARROW]; }
    else {
        struct desk_tool_cursor tool=desk_tool_cursor(shape);
        raster=(struct desk_cursor_raster){.hot_x=(unsigned)tool.hot_x,.hot_y=(unsigned)tool.hot_y,.width=32,.height=32};
        memcpy(raster.mask,tool.mask,sizeof(raster.mask)); memcpy(raster.image,tool.image,sizeof(raster.image));
    }
    /* Mouse > Pointers: Standard/Inverted retain the legacy raster;
     * Large and the extended schemes use decoded images. */
    if(d->shell && pointer_scheme(d)==2) {
        for(unsigned y=0;y<32;y++) raster.image[y]^=raster.mask[y];
    }
    /* G25's accessibility options still apply to the legacy raster. */
    return scheme_raster(d,raster,large);
}

/* fx-t31-ui: the Standard scheme's Busy (IDC_WAIT) and Working in
 * Background (IDC_APPSTARTING) roles are the animated Ciuki cursors
 * (assets/cursors/ciuki_*.ani, scripts/cursors/build_ciuki_ani.py), decoded
 * once on first use; a browsed role file or another scheme replaces them,
 * and the accessibility Large/Inverse options keep their static rasters.
 * Every frame is two-colour, so the hardware pointer shows it. */
static struct desk_pointer_image *ciuki_animated[2];
static const struct desk_pointer_image *standard_animated(const struct desktop *d)
{
    unsigned shape=d->cursor_shape;
    if (shape!=DESK_CURSOR_BUSY && shape!=DESK_CURSOR_ARROW_BUSY) return NULL;
    if (d->pointer_scheme_loaded>0 || d->sh.cfg.pointer_scheme || d->sh.cfg.access.pointer) return NULL;
    unsigned k=shape==DESK_CURSOR_ARROW_BUSY;
    if (!ciuki_animated[k])
        ciuki_animated[k]=k ? desk_pointer_decode(desk_ciuki_working_ani,sizeof(desk_ciuki_working_ani),32) :
                              desk_pointer_decode(desk_ciuki_busy_ani,sizeof(desk_ciuki_busy_ani),32);
    return ciuki_animated[k];
}
static const struct desk_pointer_image *pointer_image(const struct desktop *d)
{
    if (d->v3_cursor_id) return d->clients[d->v3_cursor_slot].v3_cursor_image[d->v3_cursor_id-1];
    if (d->shell) for (unsigned r=0;r<CFG_POINTER_ROLES;r++)
        if (cfg_pointer_shapes[r]==d->cursor_shape) return d->pointer_roles[r] ? d->pointer_roles[r] : standard_animated(d);
    return NULL;
}
static unsigned pointer_image_frame(const struct desktop *d,const struct desk_pointer_image *p)
{
    return d->pointer_animation==p && d->pointer_frame<p->animation.frames ? d->pointer_frame : p->animation.sequence[0];
}
void desk_pointer_tick(struct desktop *d)
{
    if (d->pointer_reload_pending) desk_pointer_reload(d);
    pointer_poll(d);
    const struct desk_pointer_image *p=pointer_image(d);
    if (d->v3_cursor_hidden || d->saver_active || (d->v3_lease_state && !d->v3_lease_composed) || d->power.state) p=NULL;
    if (p!=d->pointer_animation) {
        d->pointer_animation=p; d->pointer_started=d->now_ns; d->pointer_frame=0;
        d->cursor_dirty=1; d->cursor_loaded=DESK_CURSOR_COUNT;
    }
    d->pointer_next=0;
    if (p) {
        uint64_t next=0;
        unsigned frame=cursorx_frame(&p->animation,d->now_ns>=d->pointer_started ? d->now_ns-d->pointer_started : 0,&next);
        if (frame!=d->pointer_frame) { d->pointer_frame=frame; d->cursor_dirty=1; d->cursor_loaded=DESK_CURSOR_COUNT; }
        if (next) d->pointer_next=d->now_ns+next;
    }
}
int desk_pointer_install(struct desktop *d,int slot,unsigned id,const void *data,unsigned bytes,unsigned size)
{
    if (slot<0 || slot>=DESK_CLIENTS || !id || id>4) return -EINVAL;
    struct desk_pointer_image *p=desk_pointer_decode(data,bytes,size);
    if (!p) return -EINVAL;
    struct desk_client *c=&d->clients[slot];
    if (d->pointer_animation==c->v3_cursor_image[id-1]) d->pointer_animation=NULL;
    free(c->v3_cursor_image[id-1]); c->v3_cursor_image[id-1]=p;
    c->v3_cursor_valid|=1u<<(id-1); d->cursor_dirty=1; d->cursor_loaded=DESK_CURSOR_COUNT;
    return 0;
}
/* Supplied schemes in cfg_pointer_names order: viewport, inverted (opaque
 * white XORs the scene), 3D bevel, animated busy and working roles.
 * Standard and Inverted keep the legacy raster unless a role is browsed. */
static const struct { uint8_t size, invert, bevel, animated; } pointer_variants[CFG_POINTER_BUILTINS]={
    {32,0,0,0},{48,0,0,0},{32,1,0,0},{64,0,0,0},{48,1,0,0},{64,1,0,0},{32,0,0,1},
    {32,0,1,0},{48,0,1,0},{64,0,1,0},{32,1,1,0},{32,0,1,1},{48,1,1,0},{64,1,1,0}};
static struct desk_pointer_image *pointer_variant(unsigned scheme, unsigned shape)
{
    unsigned size=pointer_variants[scheme].size;
    if (pointer_variants[scheme].animated && (shape==DESK_CURSOR_BUSY || shape==DESK_CURSOR_ARROW_BUSY)) {
        struct desk_pointer_image *p=shape==DESK_CURSOR_BUSY ? desk_pointer_decode(desk_hourglass_ani,sizeof(desk_hourglass_ani),size) :
                                                           desk_pointer_decode(desk_working_ani,sizeof(desk_working_ani),size);
        if (p && pointer_variants[scheme].bevel) {
            for (unsigned f=0;f<p->animation.frames;f++) {
                uint32_t *pixels=p->pixels+(size_t)f*size*size;
                /* Descending order keeps the original neighbour intact. */
                for (unsigned y=size-1;y;y--) for (unsigned x=size-1;x;x--)
                    if (pixels[y*size+x]==0xff000000u && pixels[(y-1)*size+x-1]==0xffffffffu)
                        pixels[y*size+x]=0xff808080u;
            }
        }
        return p;
    }
    const struct desk_cursor_raster *r=desk_generic_cursor(shape);
    struct desk_pointer_image *p=r ? calloc(1,sizeof(*p)+(size_t)size*size*4) : NULL;
    if (!p) return NULL;
    p->invert=pointer_variants[scheme].invert;
    p->size=size; p->hot_x[0]=r->hot_x*size/32; p->hot_y[0]=r->hot_y*size/32;
    p->animation.frames=p->animation.steps=1; p->animation.rate[0]=1;
    for (unsigned y=0;y<size;y++) for (unsigned x=0;x<size;x++) {
        unsigned sy=y*32/size,sx=x*32/size; uint32_t bit=0x80000000u>>sx;
        if (r->mask[sy]&bit) {
            unsigned white=!!(r->image[sy]&bit);
            /* The 3D family shades the inner top-left edge in grey. */
            int bevel=pointer_variants[scheme].bevel && !white && sx && sy && (r->image[sy-1]&(bit<<1));
            p->pixels[y*size+x]=0xff000000u|(bevel ? 0x808080u : p->invert || white ? 0xffffffu : 0);
        }
        else if (r->shadow) p->pixels[y*size+x]=(uint32_t)r->shadow[sy*32+sx]<<24;
    }
    return p;
}
/* The mailbox holds at most one pending snapshot and one completed result.
 * File reads/decodes never hold its lock or inspect live desktop state. */
struct pointer_job {
    uint64_t generation;
    unsigned scheme, mask;
    char paths[CFG_POINTER_ROLES][CFG_PATH_MAX];
    struct desk_pointer_image *images[CFG_POINTER_ROLES];
};
struct desk_pointer_worker {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    pthread_t thread;
    int stop, pending, busy, ready;
    struct pointer_job request, result;
    /* Off the 4 KiB stack: working belongs to the worker thread,
     * taken to the desktop thread that polls the result. */
    struct pointer_job working, taken;
    void (*notify)(void *);
    void *notify_ctx;
};
static void pointer_job_free(struct pointer_job *j)
{ for (unsigned r=0;r<CFG_POINTER_ROLES;r++) { free(j->images[r]); j->images[r]=NULL; } }
static void *pointer_worker_run(void *ctx)
{
    struct desk_pointer_worker *w=ctx;
    desk_worker_role("pointers");
    pthread_mutex_lock(&w->lock);
    while (!w->stop) {
        if (!w->pending) { pthread_cond_wait(&w->changed,&w->lock); continue; }
        struct pointer_job *job=&w->working; *job=w->request;
        w->pending=0; w->busy=1;
        pthread_mutex_unlock(&w->lock);
        for (unsigned r=0;r<CFG_POINTER_ROLES;r++) if (job->mask&(1u<<r)) {
            struct desk_pointer_image *p=job->paths[r][0] ? desk_pointer_read(job->paths[r]) : NULL;
            if (!p && job->scheme!=0 && job->scheme!=2) p=pointer_variant(job->scheme,cfg_pointer_shapes[r]);
            job->images[r]=p;
        }
        pthread_mutex_lock(&w->lock);
        w->busy=0;
        if (!w->stop && job->generation==w->request.generation) {
            pointer_job_free(&w->result); w->result=*job; w->ready=1;
            pthread_mutex_unlock(&w->lock);
            if (w->notify) w->notify(w->notify_ctx);
            pthread_mutex_lock(&w->lock);
        } else pointer_job_free(job);
    }
    pthread_mutex_unlock(&w->lock);
    return NULL;
}
void desk_pointer_release(struct desktop *d)
{
    struct desk_pointer_worker *w=d->pointer_worker;
    if (w) {
        pthread_mutex_lock(&w->lock); w->stop=1; pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock);
        pthread_join(w->thread,NULL);
        pointer_job_free(&w->result);
        pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock); free(w); d->pointer_worker=NULL;
    }
    for (unsigned r=0;r<CFG_POINTER_ROLES;r++) { free(d->pointer_roles[r]); d->pointer_roles[r]=NULL; }
    for (unsigned k=0;k<2;k++) { free(ciuki_animated[k]); ciuki_animated[k]=NULL; }
    memset(d->pointer_paths,0,sizeof(d->pointer_paths)); d->pointer_scheme_loaded=-1;
    d->pointer_animation=NULL; d->pointer_next=0;
}
static void pointer_poll(struct desktop *d)
{
    struct desk_pointer_worker *w=d->pointer_worker;
    if (!w) return;
    struct pointer_job *result=&w->taken;
    if (du_mailbox_trylock(&w->lock,&d->mailbox_retry)) return;
    if (!w->ready) { pthread_mutex_unlock(&w->lock); return; }
    *result=w->result; memset(&w->result,0,sizeof(w->result)); w->ready=0;
    int current=result->generation==w->request.generation;
    pthread_mutex_unlock(&w->lock);
    if (!current) { pointer_job_free(result); return; }
    for (unsigned r=0;r<CFG_POINTER_ROLES;r++) if (result->mask&(1u<<r)) {
        if (d->pointer_animation==d->pointer_roles[r]) d->pointer_animation=NULL;
        free(d->pointer_roles[r]); d->pointer_roles[r]=result->images[r];
        strcpy(d->pointer_paths[r],result->paths[r]);
    }
    d->pointer_scheme_loaded=(int)result->scheme;
    if (result->mask) { d->pointer_next=0; d->cursor_dirty=1; d->cursor_loaded=DESK_CURSOR_COUNT; }
}
int desk_pointer_pending(struct desktop *d)
{
    struct desk_pointer_worker *w=d->pointer_worker;
    if (!w) return 0;
    if (du_mailbox_trylock(&w->lock,&d->mailbox_retry)) return 3;
    int pending=(w->pending || w->ready ? 1 : 0) | (w->busy ? 2 : 0); pthread_mutex_unlock(&w->lock);
    return pending;
}
void desk_pointer_reload(struct desktop *d)
{
    d->pointer_reload_pending=1;
    unsigned scheme=(unsigned)d->sh.cfg.pointer_scheme;
    if (scheme>=CFG_POINTER_BUILTINS) scheme=0;
    struct desk_pointer_worker *w=d->pointer_worker;
    if (!w) {
        int needed=d->pointer_scheme_loaded!=(int)scheme;
        for (unsigned r=0;r<CFG_POINTER_ROLES;r++) needed|=strcmp(d->pointer_paths[r],d->sh.cfg.pointer_file[r])!=0;
        if (!needed) { d->pointer_reload_pending=0; return; }
        w=calloc(1,sizeof(*w)); if (!w) return;
        if (pthread_mutex_init(&w->lock,NULL)) { free(w); return; }
        if (pthread_cond_init(&w->changed,NULL)) { pthread_mutex_destroy(&w->lock); free(w); return; }
        w->notify=d->wake; w->notify_ctx=d->wake_ctx;
        if (pthread_create(&w->thread,NULL,pointer_worker_run,w)) {
            pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock); free(w); return;
        }
        d->pointer_worker=w;
    }
    if (du_mailbox_trylock(&w->lock,&d->mailbox_retry)) return;
    d->pointer_reload_pending=0;
    int same=w->request.generation && scheme==w->request.scheme;
    for (unsigned r=0;r<CFG_POINTER_ROLES;r++)
        if (strcmp(w->request.paths[r],d->sh.cfg.pointer_file[r])) same=0;
    if (same) {
        pthread_mutex_unlock(&w->lock); return;
    }
    w->request.generation++; w->request.scheme=scheme; w->request.mask=0;
    for (unsigned r=0;r<CFG_POINTER_ROLES;r++) {
        if (d->pointer_scheme_loaded!=(int)scheme || strcmp(d->pointer_paths[r],d->sh.cfg.pointer_file[r]))
            w->request.mask|=1u<<r;
        strcpy(w->request.paths[r],d->sh.cfg.pointer_file[r]);
    }
    pointer_job_free(&w->result); w->ready=0; w->pending=1;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock);
}
static uint32_t cursor_background(void)
{ return desk_cursors[0].shadow ? 0 : 0x101010u; }
static uint32_t cursor_display_rgb(const struct desktop *d, uint32_t rgb)
{
    const struct ciuki_framebuffer_info *f=&d->command_format;
    const unsigned sizes[]={f->blue_size,f->green_size,f->red_size};
    if (f->generation!=d->accel_generation) return rgb;
    uint32_t out=0;
    for (unsigned i=0;i<3;i++) {
        unsigned n=sizes[i]; if (!n || n>8) return rgb;
        unsigned m=(1u<<n)-1, v=((rgb>>(i*8))&255)>>(8-n);
        out|=((255*v+m/2)/m)<<(i*8);
    }
    return out;
}
static struct desk_box pointer_box(const struct desktop *d)
{
    const struct desk_pointer_image *p=pointer_image(d);
    if (p) {
        unsigned f=pointer_image_frame(d,p);
        return (struct desk_box){d->mouse_x-(int)p->hot_x[f],d->mouse_y-(int)p->hot_y[f],(int)p->size,(int)p->size};
    }
    struct desk_cursor_raster r=cursor_raster(d);
    return (struct desk_box){d->mouse_x-(int)r.hot_x,d->mouse_y-(int)r.hot_y,(int)r.width,(int)r.height};
}
/* Exact horizontal opaque-region sweep. At most N+1 spans survive N
 * occluders on a row; geometry boundaries join rows into bands. No region
 * fragmentation can force painting beneath an opaque window. */
static void visible_paint(struct desktop *d, struct desk_box clip,
                          const int *windows, unsigned count,
                          void (*paint)(struct desktop *, int, struct desk_box), int index)
{
    for (int y=clip.y; y<clip.y+clip.h;) {
        int bottom=clip.y+clip.h;
        struct desk_dirty_row spans[DESK_CLIENTS+1]={{clip.x,clip.x+clip.w}};
        unsigned n=1;
        for (unsigned k=0;k<count;k++) {
            struct desk_client *c=&d->clients[windows[k]];
            if ((!c->internal && !c->collapsed && !c->pixels) || desk_web_client(c)) continue;
            struct desk_box f=c->frame;
            int boundaries[3]={f.y,f.y+desk_theme->radius,f.y+f.h};
            for (unsigned j=0;j<3;j++) if (boundaries[j]>y && boundaries[j]<bottom) bottom=boundaries[j];
            if (y<f.y || y>=f.y+f.h) continue;
            int pad=y<f.y+desk_theme->radius ? desk_theme->radius+1 : 0;
            int left=f.x+pad, right=f.x+f.w-pad;
            if (left>=right) continue;
            for (unsigned j=0;j<n;) {
                struct desk_dirty_row a=spans[j];
                if (right<=a.left || left>=a.right) { j++; continue; }
                if (left>a.left && right<a.right) {
                    memmove(spans+j+2,spans+j+1,(n-j-1)*sizeof(*spans));
                    spans[j].right=left; spans[j+1]=(struct desk_dirty_row){right,a.right};
                    n++; j+=2;
                } else if (left>a.left) { spans[j++].right=left; }
                else if (right<a.right) { spans[j++].left=right; }
                else { memmove(spans+j,spans+j+1,(--n-j)*sizeof(*spans)); }
            }
        }
        for (unsigned k=0;k<n;k++) paint(d,index,(struct desk_box){spans[k].left,y,spans[k].right-spans[k].left,bottom-y});
        y=bottom;
    }
}
static void paint_background(struct desktop *d, int index, struct desk_box clip)
{
    (void)index;
    if (d->shell && desk_shell_background) DESK_PROFILE("background_rows", desk_shell_background(d,clip));
    else { fill(d,clip,clip,desk_theme->desktop); portrait(d,clip); }
}
static void damage_visible(struct desktop *d, int index, struct desk_box clip)
{
    (void)index;
    /* Split only at actual opaque bodies. Unlike their bounding shadows,
     * these pixels do not depend on the foreign surface below them. */
    if(d->shell && desk_shell_occluders) {
        struct desk_box boxes[SH_OVERLAYS];unsigned n=desk_shell_occluders(d,boxes);
        struct desk_damage list={.count=1,.boxes={clip}};
        for(unsigned k=0;k<n;k++) {
            struct desk_damage next={0};
            for(unsigned j=0;j<list.count;j++) {
                struct desk_box a=list.boxes[j],b;
                if(!desk_intersect(a,boxes[k],&b)) { desk_damage_add(&next,a,d->width,d->height);continue; }
                struct desk_box parts[]={{a.x,a.y,a.w,b.y-a.y},{a.x,b.y+b.h,a.w,a.y+a.h-b.y-b.h},
                    {a.x,b.y,b.x-a.x,b.h},{b.x+b.w,b.y,a.x+a.w-b.x-b.w,b.h}};
                for(unsigned p=0;p<4;p++)desk_damage_add(&next,parts[p],d->width,d->height);
            }
            list=next;
        }
        for(unsigned i=0;i<list.count;i++)desk_damage_add(&d->damage,list.boxes[i],d->width,d->height);
        return;
    }
    desk_damage_add(&d->damage,clip,d->width,d->height);
}
/* DAMAGE describes a client's backing store, not an instruction to upload
 * the covering window again. Retained pixels are used when it is exposed.
 * Keep shadow/corner pixels: they depend on the surface underneath them. */
static int window_damage(struct desktop *d, int index, struct desk_box box)
{
    struct desk_client *c=&d->clients[index];
    /* fx-15: windows are painted over the top bar (scene() draws it first;
     * v3 windows and popups may be placed there) and under the taskbar
     * and its overlays (drawn after the windows). Updates in the top-bar
     * rows were dropped and stayed stale on screen. */
    if (!desk_scene_visible(d,c) ||
        !desk_intersect(box,(struct desk_box){0,0,(int)d->width,
            (int)d->height},&box)) return 0;
    int windows[DESK_CLIENTS]; unsigned count=0;
    for (int i=0;i<DESK_CLIENTS;i++) if (i!=index && desk_scene_visible(d,&d->clients[i]) && desk_layer_above(&d->clients[i],c)) windows[count++]=i;
    /* Determine visibility independently of the accumulated damage: a
     * synchronous PRESENT can be covered while another window is dirty. */
    struct desk_damage saved=d->damage;
    d->damage.count=0;
    visible_paint(d,box,windows,count,damage_visible,index);
    struct desk_damage visible=d->damage;
    d->damage=saved;
    for (unsigned i=0;i<visible.count;i++) desk_damage_add(&d->damage,visible.boxes[i],d->width,d->height);
    /* fx-uiperf round 3 (review finding 2): the scene staged ahead behind a
     * window (pre: an opening hold's seed, the idle prestage of the focused
     * window) is the scene without that window. A change of a window it
     * covers is no change on the screen, so the screen's damage leaves it
     * out, but it is a change of that scene: noted with the staged window
     * left out of the occluders. Without it the close or minimise that took
     * the staged scene (desk_hold_adopt_prestage) showed what the window
     * behind painted before (deskaccel anim3d close-after-open-repaint-
     * behind: an installer's progress behind a window opened over it). */
    int behind=-1;
    if (pre.d==d && pre.next && pre.client>=0 && pre.client!=index && !d->animation.hold.mute)
        for (unsigned i=0;i<count;i++) if (windows[i]==pre.client) { behind=(int)i; break; }
    if (behind>=0) {
        /* damage_visible's desk_damage_add notes each box for the staged
         * scene (prestage_note); the screen's hold is left out (the staged
         * window covers these parts on the screen and in its scene). */
        windows[behind]=windows[--count];
        struct desk_damage now=d->damage;
        struct desktop *owner=hold_owner; hold_owner=NULL;
        d->damage.count=0;
        visible_paint(d,box,windows,count,damage_visible,index);
        d->damage=now; hold_owner=owner;
    }
    return visible.count!=0;
}
int desk_client_damage(struct desktop *d,int index,struct desk_box box)
{
    struct desk_client *c=&d->clients[index];
    if(c->collapsed || !desk_intersect(box,desk_content(c),&box))return 0;
    /* Legacy/full-surface presents can repeat an identical frame. Prove
     * equality against the completed opaque RAM scene, stopping at the
     * first changed row. Overlays, scaling and pending geometry retain the
     * ordinary conservative damage path. The saved scene under a software
     * pointer is read without changing its ownership or drawing code. */
    struct desk_box content=desk_content(c),ignored;
    int comparable=d->frame_valid && !d->damage.count && !d->move_damage.count && !d->copy_pending &&
        !d->present_damage.count && c->pixels && !c->gfxdemo &&
        !c->awaiting_frame && !c->launch_frame_pending &&
        content.w==(int)c->info.width && content.h==(int)c->info.height &&
        box.x>=0 && box.y>=0 && box.x+box.w<=(int)d->width && box.y+box.h<=(int)d->height;
    for(int i=0;i<DESK_CLIENTS && comparable;i++)if(i!=index && desk_scene_visible(d,&d->clients[i]) && d->clients[i].order>c->order &&
        desk_intersect(box,desk_outer(&d->clients[i]),&ignored))comparable=0;
    /* fx-doswin3 round 3: the RAM frame is older than the scanout where a
     * DOS window was presented straight from its surface (direct_stale):
     * a frame that returns to those older pixels is a change on screen. */
    for(unsigned i=0;i<d->direct_stale.count && comparable;i++)
        if(desk_intersect(box,d->direct_stale.boxes[i],&ignored))comparable=0;
    if(comparable && desk_accel_stale_hit && desk_accel_stale_hit(d,box))comparable=0;   /* fx-deskaccel */
    if(comparable && d->shell) {
        struct desk_box boxes[SH_OVERLAYS];unsigned n=desk_shell_occluders ? desk_shell_occluders(d,boxes) : 0;
        for(unsigned i=0;i<n;i++) {
            struct desk_box b=boxes[i];b.x-=6;b.y-=16;b.w+=12;b.h+=32;
            if(desk_intersect(box,b,&ignored))comparable=0;
        }
        if(desk_shell_chrome_intersects(d,box))comparable=0;
    }
    if(comparable) {
        int same=1;
        for(int y=box.y;y<box.y+box.h && same;y++) {
            const uint32_t *src=c->pixels+(size_t)(y-content.y)*c->info.width+(unsigned)(box.x-content.x);
            const uint32_t *old=d->pixels+(size_t)y*d->width+(unsigned)box.x;
            struct desk_box pointer;
            int covered=d->cursor_valid && desk_intersect((struct desk_box){box.x,y,box.w,1},d->cursor_box,&pointer);
            if(!covered && !memcmp(src,old,(size_t)box.w*4))continue;
            for(int x=0;x<box.w;x++) {
                d->stats.compare_px++;
                uint32_t previous=covered && box.x+x>=pointer.x && box.x+x<pointer.x+pointer.w ?
                    d->cursor_under[(y-d->cursor_box.y)*64+box.x+x-d->cursor_box.x] : old[x];
                if((src[x]&0xffffffu)!=previous) { same=0;break; }
            }
        }
        if(same)return 0;
    }
    /* fx-animsmooth: the window an open or sheet moves on the CPU path, whose
     * held scene took it from its image (desk_hold_cpu_cover, prefill): its own
     * paint is compared with the image, row by row from its surface. Equal: the
     * image already shows it (the paint that opened it, or the same pixels
     * again); different: a change the image does not show, staged and
     * presented with the commit whatever the turn (hold_note cover_change). */
    struct desk_hold *ch=&d->animation.hold;
    int covered=ch->active && (ch->cpu_cover || ch->prefill==1) && index==d->animation.client && d->animation.sprite.img &&
        c->pixels && content.w==(int)c->info.width && content.h==(int)c->info.height;
    if (covered) {
        const struct desk_sprite *sp=&d->animation.sprite;
        struct desk_box f=c->frame, in;
        int same=desk_intersect(box,f,&in) && in.x==box.x && in.y==box.y && in.w==box.w && in.h==box.h &&
                 f.w==sp->img_w && f.h==sp->img_h;
        for (int y=box.y;y<box.y+box.h && same;y++) {
            const uint32_t *src=c->pixels+(size_t)(y-content.y)*c->info.width+(unsigned)(box.x-content.x);
            const uint32_t *img=sp->img+(size_t)(y-f.y)*(size_t)sp->img_w+(size_t)(box.x-f.x);
            for (int x=0;x<box.w;x++) if ((src[x]&0xffffffu)!=(img[x]&0xffffffu)) { same=0; break; }
        }
        d->stats.compare_px+=(uint64_t)box.w*(uint64_t)box.h;
        if (same) { vram_client_changed(d,index,box); return 1; }   /* visible, and shown by the image and by `next` (a deferred prefill: by the slice that copies it, hold_stage_part) */
        cover_change=1;
    }
    vram_client_changed(d,index,box);
    /* fx-anim3d round 3: the window's own paint (inside its content) is no
     * change of the scene behind it (desk_damage_owner). */
    int was=damage_owner; struct desk_box was_frame=damage_owner_frame; uint32_t was_id=damage_owner_id;
    desk_damage_owner(d,index);
    int visible=window_damage(d,index,box);
    damage_owner=was; damage_owner_frame=was_frame; damage_owner_id=was_id;
    cover_change=0;
    if (visible && d->play_frame) c->play_dirty=1;
    return visible;
}
/* fx-2, the Windows 9x SetWindowPos rule: a change of stacking order
 * invalidates what the change uncovers. Every path that reorders windows
 * (focus raise, v3 restack of owned/topmost/internal bands, Alt+Tab, v3
 * window order) is reconciled here against the order the screen shows, so
 * a window that became higher is repainted above its new lower neighbours
 * before any of its own updates can reach those pixels. */
void desk_stack_damage(struct desktop *d)
{
    /* Compare the taskbar with each window in the previous painted stack. */
    for (int i=0;d->shell && i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i]; struct desk_box overlap;
        if (desk_scene_visible(d,c) && d->stack_window[i]==c->window_id &&
            (d->stack_order[i]<d->stack_bar_order)!=desk_taskbar_above(d,i)) {
            if (desk_intersect(desk_outer(c),desk_taskbar(d),&overlap))
                desk_damage_add(&d->damage,overlap,d->width,d->height);
            if (desk_intersect(desk_outer(c),(struct desk_box){0,0,(int)d->width,DESK_TOPBAR},&overlap))
                desk_damage_add(&d->damage,overlap,d->width,d->height);
            if (desk_intersect(desk_outer(c),desk_start_bounds(d),&overlap))
                desk_damage_add(&d->damage,overlap,d->width,d->height);
        }
    }
    d->stack_bar_order=d->sh.bar_order;
    /* fx-uiperf round 2: the pairs of windows shown in both frames, from their list (one pass over the 320
     * slots, not one more pass for each such window on every turn; same pairs, same order). */
    uint16_t kept[DESK_CLIENTS]; unsigned kept_count=0;
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *a=&d->clients[i];
        if (desk_scene_visible(d,a) && a->window_id && d->stack_window[i]==a->window_id) kept[kept_count++]=(uint16_t)i;
    }
    for (unsigned ka=0;ka<kept_count;ka++) {
        int i=kept[ka]; const struct desk_client *a=&d->clients[i];
        for (unsigned kb=ka+1;kb<kept_count;kb++) {
            int j=kept[kb]; const struct desk_client *b=&d->clients[j]; struct desk_box overlap;
            if ((d->stack_order[i]<d->stack_order[j])==(a->order<b->order)) continue;
            if (desk_intersect(desk_outer(a),desk_outer(b),&overlap)) {
                desk_damage_add(&d->damage,overlap,d->width,d->height);
                /* fx-animoff: a raise (focus, Alt+Tab, a restack) paints
                 * what it uncovers in Windows' order within the refresh:
                 * the frames there with the change (WM_NCPAINT), the
                 * client area from its top as debt (WM_PAINT). */
                desk_completion_owe_framed(d,overlap,a->order>b->order ? i : j,-1);
            }
            /* fx-animoff: one of the two is carried by the screen copy in
             * this refresh. The screen still shows it at its old place in
             * the old order (its frame and drop shadow over the window now
             * above it), and the copy moves what is shown there: the
             * overlap at the old place is repainted, and so is that overlap
             * where the copy puts it. The overlap at the new place alone
             * left the old shadow over the raised window (a stale strip as
             * wide as the step) once the raise no longer damaged the raised
             * window whole (input.c desk_focus). */
            int moved=d->copy_pending && (i==d->copy_client || j==d->copy_client) ? d->copy_client : -1;
            if (moved>=0) {
                int dx=d->copy_rect.dst_x-d->copy_rect.src_x, dy=d->copy_rect.dst_y-d->copy_rect.src_y;
                struct desk_box was=desk_outer(&d->clients[moved]), shown, screen={0,0,(int)d->width,(int)d->height};
                was.x-=dx; was.y-=dy;
                if (desk_intersect(was,desk_outer(moved==i ? b : a),&shown)) {
                    struct desk_box carried=shown, part;
                    carried.x+=dx; carried.y+=dy;
                    if (desk_intersect(shown,screen,&part)) {
                        desk_damage_add(&d->damage,part,d->width,d->height);
                        desk_completion_owe_framed(d,part,a->order>b->order ? i : j,-1);
                    }
                    if (desk_intersect(carried,screen,&part)) {
                        desk_damage_add(&d->damage,part,d->width,d->height);
                        desk_completion_owe_framed(d,part,a->order>b->order ? i : j,-1);
                    }
                }
            }
        }
    }
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        d->stack_window[i]=desk_scene_visible(d,c) ? c->window_id : 0;
        d->stack_order[i]=c->order;
    }
}
/* fx-15: the Windows 9x invalidation rules, applied to the state the last
 * composed frame showed rather than to each call site (the effect of
 * EndDeferWindowPos for every change of the frame). A window that appears,
 * disappears (close, crash, minimise, hide) or changes its outer box
 * invalidates its old and new outer boxes; a caption whose text, icon,
 * activation, alert, shade, zoom or buttons change is repainted (frame
 * edges with it, the content of a built-in window whose focus indicators
 * follow its activation); a hovered or pressed title button repaints only
 * itself. A move the compositor is copying (copy_pending) is already
 * described by its move damage. Runs before every frame decision. */
static void caption_parts(struct desktop *d, struct desk_box f)
{
    struct desk_box parts[4]={{f.x,f.y,f.w,DESK_TITLE},
        {f.x,f.y+DESK_TITLE,DESK_BORDER,f.h-DESK_TITLE},
        {f.x+f.w-DESK_BORDER,f.y+DESK_TITLE,DESK_BORDER,f.h-DESK_TITLE},
        {f.x,f.y+f.h-DESK_BORDER,f.w,DESK_BORDER}};
    for (unsigned k=0;k<4;k++) desk_damage_add(&d->damage,parts[k],d->width,d->height);
}
extern void desk_shell_reconcile(struct desktop *) __attribute__((weak));
/* fx-sessionend (session_screen.c, desktop binary only): the session-end
 * card follows the session and power state before every frame decision. */
extern void desk_sescreen_reconcile(struct desktop *) __attribute__((weak));
void desk_scene_reconcile(struct desktop *d)
{
    if (desk_sescreen_reconcile) desk_sescreen_reconcile(d);
    /* fx-q3msg: nothing is composed while a program holds the screen. The
     * window, stack and taskbar damage of the lease waits for its end (the
     * revoke damages the whole screen and invalidates the scanout), instead
     * of 3K+5 client-table scans on every turn (T23 Quake III). */
    if ((d->v3_lease_state!=1 || d->v3_lease_composed)) {
    int title_code=desk_title_code(d,d->mouse_x,d->mouse_y);   /* fx-uiperf round 2: once, not per window */
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        struct desk_shown *s=&d->shown[i];
        int shown=desk_scene_visible(d,c);
        struct desk_box outer=shown ? desk_outer(c) : (struct desk_box){0,0,0,0};
        int moving=d->copy_pending && d->copy_client==i, framed=shown && (c->v3_style&3)!=DESK_V3_POPUP;
        struct desk_frame_style st=framed ? frame_style_at(d,i,title_code) : (struct desk_frame_style){0};
        if (s->window_id!=c->window_id || s->shown!=shown ||
            (shown && !moving && memcmp(&s->outer,&outer,sizeof(outer)))) {
            /* fx-anim3d round 3: a window's disappearance changes nothing of
             * the scene behind it inside its old outer box (its shadow is its
             * own too): the scene staged ahead behind it, and the hold that
             * took it, compose nothing there again (desk_damage_owner). */
            if (s->shown) {
                int was=damage_owner; struct desk_box was_frame=damage_owner_frame; uint32_t was_id=damage_owner_id;
                damage_owner=i; damage_owner_frame=s->outer; damage_owner_id=s->window_id;
                desk_damage_add(&d->damage,s->outer,d->width,d->height);
                damage_owner=was; damage_owner_frame=was_frame; damage_owner_id=was_id;
            }
            if (shown) {
                /* fx-uiperf round 3: so is its appearance (an open's first
                 * frame): the scene staged behind it (an opening hold's seed,
                 * desk_hold_seed_prestage) is unchanged inside its frame.
                 * Noted whole, it recomposed the whole box behind the window
                 * (deskaccel anim3d: 738,688 px over 8 frames of the 3D open's
                 * preparation) instead of the click-time copy. */
                int was=damage_owner; struct desk_box was_frame=damage_owner_frame; uint32_t was_id=damage_owner_id;
                damage_owner=i; damage_owner_frame=c->frame; damage_owner_id=c->window_id;
                desk_damage_add(&d->damage,outer,d->width,d->height);
                damage_owner=was; damage_owner_frame=was_frame; damage_owner_id=was_id;
            }
        } else if (framed) {
            int whole=strcmp(s->title,st.title ? st.title : "") || s->icon!=st.icon || s->buttons!=st.buttons ||
                s->active!=st.active || s->alert!=st.alert || s->collapsed!=st.collapsed || s->maximized!=st.maximized;
            if (whole) {
                desk_damage_owner(d,i);   /* fx-anim3d round 3: its own restyle */
                caption_parts(d,c->frame);
                desk_damage_owner(d,-1);
                if (c->internal && s->active!=st.active)
                    desk_damage_add(&d->damage,desk_content(c),d->width,d->height);
            } else if (s->hot!=st.hot || s->pressed!=st.pressed) {
                unsigned buttons=s->hot|st.hot|s->pressed|st.pressed;
                for (unsigned b=DESK_TB_CLOSE;b<=DESK_TB_HELP;b<<=1) if (buttons&b)
                    desk_damage_add(&d->damage,title_box(c,b),d->width,d->height);
            }
        }
        s->window_id=c->window_id; s->shown=shown; s->outer=outer;
        if (framed) {
            snprintf(s->title,sizeof(s->title),"%s",st.title ? st.title : "");
            s->icon=st.icon; s->buttons=st.buttons; s->hot=st.hot; s->pressed=st.pressed;
            s->active=st.active; s->alert=st.alert; s->collapsed=st.collapsed; s->maximized=st.maximized;
        } else { s->title[0]=0; s->icon=NULL; s->buttons=s->hot=s->pressed=0; s->active=s->alert=s->collapsed=s->maximized=0; }
    }
    desk_stack_damage(d);
    if (d->shell && desk_shell_reconcile) desk_shell_reconcile(d);
    }
    if (desk_access_reconcile) desk_access_reconcile(d);
}
void desk_caption_damage(struct desktop *d,int index)
{
    struct desk_box b=d->clients[index].frame;b.h=DESK_TITLE;
    window_damage(d,index,b);
    if(d->shell)desk_damage_add(&d->damage,desk_task_button(d,index),d->width,d->height);
}
static void visible_window(struct desktop *d, int index, struct desk_box clip)
{ DESK_PROFILE("windows", window(d,index,clip)); }
static void cursor(struct desktop *, struct desk_box);
static void saver_scene(struct desktop *d, struct desk_box clip)
{
    fill(d,clip,clip,0);
    uint64_t frame=d->now_ns/50000000ull;
    if (d->saver_kind==1 && d->portrait) {
        struct desk_saver_sprite logo=desk_saver_logo(d->width,d->height,frame);
        unsigned size=logo.size,x=(unsigned)logo.x,y=(unsigned)logo.y;
        /* Nearest-neighbour size conversion of the pinned approved raster. */
        struct desk_box b;
        if (size && desk_intersect((struct desk_box){(int)x,(int)y,(int)size,(int)size},clip,&b))
            for (int yy=b.y;yy<b.y+b.h;yy++) for (int xx=b.x;xx<b.x+b.w;xx++)
                d->pixels[(size_t)yy*d->width+xx]=d->portrait[((unsigned)yy-y)*DESK_PORTRAIT_SIZE/size*DESK_PORTRAIT_SIZE+
                    ((unsigned)xx-x)*DESK_PORTRAIT_SIZE/size];
    } else if (d->saver_kind==2 && d->width && d->height) {
        /* Fixed seeds, bounded integer projection; no allocations or FPU. */
        for (unsigned i=0;i<96;i++) {
            struct desk_saver_sprite star=desk_saver_star(d->width,d->height,frame,i);
            fill(d,clip,(struct desk_box){star.x,star.y,(int)star.size,(int)star.size},star.colour);
        }
    }
}
/* The client whose opaque backing store alone shows in CLIP (on screen,
 * inside its content, no higher window, shadow, shell overlay or chrome
 * over it), or -1. */
/* Component surfaces participate only in the desktop background pass. */
int desk_web_paint(struct desktop *d,struct desk_box clip)
{
    if(d->sh.user_gate || d->sh.gate) return 0;
    int any=0;uint64_t last=0;
    for(unsigned n=0;n<DESK_CLIENTS;n++) {
        int next=-1;
        for(int i=0;i<DESK_CLIENTS;i++) {
            struct desk_client *c=&d->clients[i];
            if(desk_scene_visible(d,c) && desk_web_client(c) && c->order>last &&
                (next<0 || c->order<d->clients[next].order)) next=i;
        }
        if(next<0) break;
        any=1;last=d->clients[next].order;
        if(clip.w && clip.h) client_rows(d,&d->clients[next],clip);
    }
    return any;
}
/* fx-uiperf round 4: a frame's painter repeatedly checked all 320 sparse
 * slots for each damage box. Keep only occupied window slots for this draw.
 * Visibility/layer predicates remain live: a hold can release/minimise a
 * window during the frame. IPC cannot create a new window during drawing.
 * Out-of-frame scene/oracle callers retain the ordinary full-table walk. */
struct painter_walk {
    struct desktop *owner;
    unsigned count;
    int slots[DESK_CLIENTS], front[DESK_CLIENTS];
};
static struct painter_walk *painter;
static unsigned painter_count(const struct desktop *d)
{ return painter && painter->owner==d ? painter->count : DESK_CLIENTS; }
static int painter_slot(struct desktop *d,unsigned n)
{
    d->frame_stats.painter_slots++;
    return painter && painter->owner==d ? painter->slots[n] : (int)n;
}
static int painter_candidate(struct desktop *d,unsigned n)
{
    d->frame_stats.painter_slots++;
    return painter && painter->owner==d ? painter->front[n] : (int)n;
}
/* Called after the frame's lease/pointer transitions and reconciliation:
 * they may restore visibility or restack windows before painting begins. */
static void painter_prepare(struct desktop *d)
{
    struct painter_walk *walk=painter;
    if (!walk) return;
    walk->owner=d; walk->count=0;
    for (int i=0;i<DESK_CLIENTS;i++) if (d->clients[i].window) walk->slots[walk->count++]=i;
    /* Stable merge passes keep preparation O(n log n), including a table
     * full of windows whose slot order no longer matches their stacking. */
    for (unsigned span=1;span<walk->count;span*=2) {
        for (unsigned lo=0;lo<walk->count;lo+=2*span) {
            unsigned mid=lo+span<walk->count ? lo+span : walk->count;
            unsigned end=mid+span<walk->count ? mid+span : walk->count, a=lo,b=mid;
            for (unsigned n=lo;n<end;n++) {
                int left=a<mid ? walk->slots[a] : -1, right=b<end ? walk->slots[b] : -1;
                if (right<0 || (left>=0 && d->clients[left].order<=d->clients[right].order)) {
                    walk->front[n]=left; a++;
                } else { walk->front[n]=right; b++; }
            }
        }
        memcpy(walk->slots,walk->front,walk->count*sizeof(walk->slots[0]));
    }
    /* Try the highest window first for client-only progress damage. Equal
     * orders retain slot order, exactly as the original full-table proof. */
    unsigned front=0;
    for (unsigned end=walk->count;end;) {
        unsigned start=end-1;
        while (start && d->clients[walk->slots[start-1]].order==d->clients[walk->slots[start]].order) start--;
        for (unsigned n=start;n<end;n++) walk->front[front++]=walk->slots[n];
        end=start;
    }
}
static int client_only(struct desktop *d, struct desk_box clip)
{
    if (desk_tip_active(d) || d->geometry_outline || d->v3_outline_window || d->animation.active || d->menu_open || d->sh.levels || d->sh.volume_open || d->sh.network_open || d->sh.media_open || d->sh.power_open || d->sh.osd_until_ns || d->sh.tooltip || (d->sh.text_editor && d->sh.text_editor->popup) || desk_shell_chrome_intersects(d,clip) || d->sh.switcher ||
        clip.y<DESK_TOPBAR || (d->shell && !(clip.x+clip.w<=desk_taskbar(d).x || clip.x>=desk_taskbar(d).x+desk_taskbar(d).w || clip.y+clip.h<=desk_taskbar(d).y || clip.y>=desk_taskbar(d).y+desk_taskbar(d).h)))
        return -1;
    for (unsigned n=0;n<painter_count(d);n++) {
        int i=painter_candidate(d,n);
        const struct desk_client *c=&d->clients[i];
        if (!desk_scene_visible(d,c) || c->collapsed || c->internal || !c->pixels || desk_web_client(c) || desk_client_erased(c)) continue;
        struct desk_box content=desk_content(c), b;
        if (c->info.width<(unsigned)content.w || c->info.height<(unsigned)content.h ||
            !desk_intersect(content,clip,&b) || memcmp(&b,&clip,sizeof(b))) continue;
        int clear=1;
        for (unsigned m=0;m<painter_count(d);m++) {
            int j=painter_slot(d,m);
            if (desk_scene_visible(d,&d->clients[j]) && desk_layer_above(&d->clients[j],c) &&
                desk_intersect(desk_outer(&d->clients[j]),clip,&b)) { clear=0; break; }
        }
        if (clear) return i;
    }
    return -1;
}
static void paint_bars(struct desktop *d, struct desk_box clip)
{
    const struct desk_theme *t=desk_theme;
    struct desk_paint p=paint_of(d,clip);
    desk_paint_topbar(&p,(int)d->width,DESK_TOPBAR,t,d->lfb_bytes_per_pixel==2);
    /* fx-startbar: one baseline centring the cap height on the bar's face rows. */
    int baseline=(DESK_TOPBAR-1+desk_font_cap(t->font_bold))/2;
    if (d->shell && desk_shell_topbar) DESK_PROFILE("bars_menus", desk_shell_topbar(d,clip));
    else {
        portrait_at(d,clip,6,(DESK_TOPBAR-1-18)/2,18);
        desk_paint_text(&p,t->font_bold,30,baseline,"CiukiOS",t->topbar_text);   /* no tagline in the top bar (owner, 2026-10-12) */
    }
    char clock[24];
    uint64_t s = d->now_ns / 1000000000ull;
    snprintf(clock,sizeof(clock),"%02u:%02u:%02u",(unsigned)(s/3600%100),(unsigned)(s/60%60),(unsigned)(s%60));
    if (!d->shell) desk_paint_text(&p,t->font_ui,(int)d->width-12-desk_text_measure(t->font_ui,clock),baseline,clock,t->topbar_text);
    if (d->shell && desk_shell_bar) desk_shell_bar(d,clip);
}
static void visible_start(struct desktop *d, int index, struct desk_box clip)
{
    (void)index;
    if (desk_shell_start) desk_shell_start(d,clip);
}
/* fx-animfluid round 2: the caption bands are gone (docs/design/window-animations.md
 * section 12); the window's own image (desk_sprite_paint) is the animation.
 * Kept for callers that ask for the old elements: there are none. */
int desk_animation_outline(const struct desktop *d, unsigned k, struct desk_box *out, uint32_t *dark, uint32_t *light)
{
    (void)d; (void)k; (void)out; (void)dark; (void)light;
    return 0;
}
/* fx-deskopen: set while the hold composes the next scene off screen
 * (hold_stage): d->pixels is then not the RAM frame. */
static int hold_staging;
/* fx-animfluid round 2: the window image's measured cost a drawn pixel
 * (scaling and row present, smoothed over frames of at least 65,536 pixels);
 * DESK_SPRITE_RATE_PS is also the measured hardware floor. */
static uint64_t sprite_learned_ps;
static uint64_t sprite_rate_ps(void)
{ return sprite_learned_ps>DESK_SPRITE_RATE_PS ? sprite_learned_ps : DESK_SPRITE_RATE_PS; }
/* fx-animfluid round 3: the filtered (upscaled) image's rate, learned apart:
 * a maximise must not teach the plain rate a dearer pixel, nor the reverse. */
static uint64_t sprite_filter_learned_ps;
static int sprite_frame_filtered;   /* this frame's image was drawn filtered */
static uint64_t sprite_filter_rate_ps(void)
{ return sprite_filter_learned_ps>DESK_SPRITE_FILTER_RATE_PS ? sprite_filter_learned_ps : DESK_SPRITE_FILTER_RATE_PS; }
static void scene_body(struct desktop *d, struct desk_box clip);
/* The pixels this frame composes and presents (its damage and moves). */
static uint64_t frame_damage_px(const struct desktop *d)
{
    uint64_t px=0;
    for (unsigned i=0;i<d->damage.count;i++) px+=(uint64_t)d->damage.boxes[i].w*(uint64_t)d->damage.boxes[i].h;
    for (unsigned i=0;i<d->move_damage.count;i++) px+=(uint64_t)d->move_damage.boxes[i].w*(uint64_t)d->move_damage.boxes[i].h;
    return px;
}
static void region_load(struct desktop *,pixman_region32_t *,const struct desk_damage *);
static void damage_cut(struct desktop *d, struct desk_damage *damage, struct desk_box cut);
static void completion_abandon(struct desktop *d, struct desk_box box);   /* fx-animhw2 round 6 */
static void completion_settle(struct desktop *d);   /* fx-animhw2 round 7 */
/* ---- fx-animfluid round 2: the window's image carried along the path ----
 * (owner 2026-11-21: "quando chiudo la finestra non si smaterializza seguendo
 * l'animazione"; lead decision of 12:10: the image scaled along the path, the
 * alpha fade by the CPU once the remaining area is small, a reduced snapshot
 * on adapters without a stretch engine.) The S3 Savage's 2D engine has no
 * stretch command (xf86-video-savage 2.3.9 src/savage_bci.h 52-61: RECT,
 * SCANLINE, LINE, TEXT only; src/savage_exa.c 174 "Composite not implemented
 * yet"), and no other adapter driver of this tree implements the kernel's
 * stretch_rect (CIUKI_CAP_STRETCH), so the image is scaled by the CPU here:
 * nearest sampling from the frame-box snapshot, or from its half-size box
 * filtered copy once the image is drawn at under half size (the "reduced
 * snapshot": half the reads, no aliasing of text at small sizes), blended per
 * channel over the scene below while alpha < 256 (blend_rows' rule). */
int desk_sprite_active(const struct desktop *d)
{
    const struct desk_sprite *s=&d->animation.sprite;
    return d->animation.active && !d->animation.hold.preparing && s->img && d->animation.box.w>0 && d->animation.box.h>0 && s->alpha>0;
}
/* The pixels the sprite draws in clip (its box, or for a sheet the part below
 * its edge); 0 when it draws none there. */
static int sprite_area(const struct desktop *d, struct desk_box clip, struct desk_box *out)
{
    if (!desk_sprite_active(d) || d->saver_active) return 0;   /* the saver replaces the whole scene */
    struct desk_box b=d->animation.box;
    if (d->animation.sprite.slide) {
        /* A sheet's image is its frame's on-screen part, top-left aligned. */
        if (b.w>d->animation.sprite.img_w) b.w=d->animation.sprite.img_w;
        if (b.h>d->animation.sprite.img_h) b.h=d->animation.sprite.img_h;
        if (b.y<d->animation.sprite.edge_y) {
            int cut=d->animation.sprite.edge_y-b.y;
            b.y+=cut; b.h-=cut;
            if (b.h<=0) return 0;
        }
    }
    return desk_intersect(b,clip,out);
}
/* The box an opaque sprite covers (nothing for a translucent one): the
 * scene below it is not seen. */
int desk_sprite_cover(const struct desktop *d, struct desk_box *out)
{
    if (d->animation.sprite.alpha<256) return 0;
    return sprite_area(d,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},out);
}
/* Optional host accounting of completed reduction work, not allocation. */
void (*desk_sprite_reduce_hook)(uint64_t outputs);
static int sprite_half_end(struct desktop *d, uint64_t begin, int ready)
{
    if (d->animation.hold.preparing && d->time_ns) {
        uint64_t end=d->time_ns(), spent=end>=begin ? end-begin : 0;
        d->animation.hold.frame_stage_ns+=spent;
        d->animation.stats.hold_ns+=spent;
    }
    return ready;
}
static int sprite_half(struct desktop *d, uint64_t until)
{
    struct desk_sprite *s=&d->animation.sprite;
    if (s->half || !s->img || s->slide || s->img_w<4 || s->img_h<4) return 1;
    uint64_t begin=d->time_ns ? d->time_ns() : d->now_ns;
    int w=s->img_w/2, h=s->img_h/2;
    if (!s->half_pending) {
        s->half_pending=malloc((size_t)w*(size_t)h*4u);
        if (!s->half_pending) return sprite_half_end(d,begin,1); /* the full snapshot remains usable */
    }
    for (int y=s->half_rows;y<h;y++) {
        if (d->time_ns && d->time_ns()>=until) return sprite_half_end(d,begin,0);
        const uint32_t *a=s->img+(size_t)(2*y)*(size_t)s->img_w, *b=a+s->img_w;
        uint32_t *row=s->half_pending+(size_t)y*(size_t)w;
        for (int x=0;x<w;x++) {
            uint32_t p=a[2*x], q=a[2*x+1], r=b[2*x], t=b[2*x+1];
            uint32_t rb=((p&0xff00ffu)+(q&0xff00ffu)+(r&0xff00ffu)+(t&0xff00ffu)+0x020002u)>>2&0xff00ffu;
            uint32_t g=((p&0x00ff00u)+(q&0x00ff00u)+(r&0x00ff00u)+(t&0x00ff00u)+0x000200u)>>2&0x00ff00u;
            row[x]=rb|g;
        }
        DESK_TRACE(d,DT_REDUCE,w);
        s->half_rows=y+1;
        if (desk_sprite_reduce_hook) desk_sprite_reduce_hook((unsigned)w);
    }
    s->half=s->half_pending; s->half_pending=NULL; s->half_w=w; s->half_h=h;
    return sprite_half_end(d,begin,1);
}
/* Reduction reads the entire snapshot, even for a tiny first image. It
 * belongs to preparation, never to a receive handler or playback frame.
 * A hold drains it in row slices; only a completed buffer is published. */
void desk_sprite_prepare(struct desktop *d)
{
    if (!d->animation.hold.active ||
        (!d->animation.hold.preparing && d->animation.stats.frames)) {
        /* A geometry replacement can arrive in the first IPC request.
         * The full image is valid while its private reduction is pending. */
        uint64_t now=d->time_ns ? d->time_ns() : d->now_ns;
        (void)sprite_half(d,now+DESK_FRAME_NS/8u);
    }
}
/* Draws the sprite into d->pixels inside clip. Source column of destination
 * column x: (x-box.x)*src_w/box.w (16.16 steps); a sheet slides: its image
 * rows map one to one, its bottom row at the box's bottom. */
/* compositor.c is linked without client.c by some host tests (logon frames,
 * v3): the motion's own entry points fall back to "no motion" there. */
__attribute__((weak)) void desk_animation_reframe(struct desktop *d) { (void)d; }
__attribute__((weak)) void desk_animation_hold_back(struct desktop *d) { (void)d; }
__attribute__((weak)) int desk_animation_place_next(const struct desktop *d, struct desk_box *b, int *a) { (void)d; (void)b; (void)a; return 0; }
__attribute__((weak)) int desk_animation_place_ahead(const struct desktop *d, unsigned n, struct desk_box *b, int *a) { (void)d; (void)n; (void)b; (void)a; return 0; }
__attribute__((weak)) int desk_animations_enabled(const struct desktop *d) { (void)d; return 0; }
static int64_t reveal_ease(int64_t t) { return t<=0 ? 0 : t>=4096 ? 4096 : (3*t*t*4096-2*t*t*t)/(4096ll*4096ll); }
static uint64_t time_now(struct desktop *d);
static uint64_t sprite_frame_ns;   /* this frame's image work: scaling and its row present */
static uint64_t ring_frame_px;   /* fx-animfluid round 4: this frame's engine copies of a ring hold (present_ring) */
/* fx-animfluid round 3 (lead decision 3 on round 2): an image drawn larger than
 * its snapshot (a maximise, a restore from maximise growing again) is
 * filtered instead of nearest-sampled, so the title text is not blocky while
 * it grows. Bilinear on pixel centres (src = (dst + 0.5) * src_w / dst_w -
 * 0.5, edges clamped), 8-bit weights: each destination row blends its two
 * source rows once into a row of the snapshot's width (the vertical pass,
 * src_w pixels), then every destination pixel blends two neighbours of it
 * (the horizontal pass). Opaque images only (a maximise never fades); the
 * cost is measured by the same sprite rate that caps the motion
 * (sprite_learned_ps), so a slower filter draws a shorter part of the path
 * instead of a slower frame. 0: no memory for the row, nearest sampling. */
static inline uint32_t sprite_lerp(uint32_t p, uint32_t q, unsigned w)
{
    uint32_t rb=((p&0xff00ffu)*(256u-w)+(q&0xff00ffu)*w)>>8&0xff00ffu;
    uint32_t g=((p&0x00ff00u)*(256u-w)+(q&0x00ff00u)*w)>>8&0x00ff00u;
    return (p&0xff000000u)|rb|g;
}
static int sprite_paint_bilinear(struct desktop *d, const uint32_t *src, int sw, int sh, struct desk_box b, struct desk_box a)
{
    uint32_t *mid=malloc((size_t)sw*4u);
    if (!mid) return 0;
    int64_t stepx=((int64_t)sw<<16)/b.w;
    int64_t fx0=(((int64_t)(2*(a.x-b.x)+1)*sw<<16)/(2*b.w))-32768;
    for (int y=a.y;y<a.y+a.h;y++) {
        int64_t fy=(((int64_t)(2*(y-b.y)+1)*sh<<16)/(2*b.h))-32768;
        if (fy<0) fy=0;
        int y0=(int)(fy>>16), y1=y0+1<sh ? y0+1 : sh-1;
        unsigned wy=(unsigned)(fy>>8&255);
        const uint32_t *r0=src+(size_t)y0*(size_t)sw, *r1=src+(size_t)y1*(size_t)sw;
        if (wy) for (int x=0;x<sw;x++) mid[x]=sprite_lerp(r0[x],r1[x],wy);
        const uint32_t *row=wy ? mid : r0;
        uint32_t *dst=d->pixels+(size_t)y*d->width+(size_t)a.x;
        int64_t fx=fx0;
        for (int x=0;x<a.w;x++,fx+=stepx) {
            int64_t f=fx<0 ? 0 : fx;
            int x0=(int)(f>>16); if (x0>=sw) x0=sw-1;
            int x1=x0+1<sw ? x0+1 : sw-1;
            dst[x]=sprite_lerp(row[x0],row[x1],(unsigned)(f>>8&255));
        }
    }
    free(mid);
    /* RAM traffic: two source reads and a write a pixel, plus the vertical
     * pass (two reads and a write a snapshot pixel a row). */
    d->frame_stats.copy_bytes+=(uint64_t)a.w*(uint64_t)a.h*12u+(uint64_t)sw*(uint64_t)a.h*12u;
    return 1;
}
static void sprite_paint(struct desktop *d, struct desk_box clip)
{
    struct desk_sprite *s=&d->animation.sprite;
    struct desk_box b=d->animation.box, a;
    if (hold_staging || !sprite_area(d,clip,&a)) return;
    /* fx-anim3d: this frame's image is the 3D engine's (anim3d.c). */
    if (desk_anim3d_owned(d,NULL)) return;
    uint64_t t0=time_now(d);
    const uint32_t *src=s->img; int sw=s->img_w, sh=s->img_h;
    if (!s->slide && b.w*2<=s->img_w && b.h*2<=s->img_h) {
        if (s->half) { src=s->half; sw=s->half_w; sh=s->half_h; }
    }
    unsigned alpha=(unsigned)(s->alpha>256 ? 256 : s->alpha);
    if (!s->slide && alpha>=256 && (b.w>sw || b.h>sh) && sprite_paint_bilinear(d,src,sw,sh,b,a)) {
        s->px+=(uint64_t)a.w*(uint64_t)a.h; sprite_frame_filtered=1;
        sprite_frame_ns+=time_now(d)-t0;
        return;
    }
    uint32_t step=s->slide ? 65536u : (uint32_t)(((uint64_t)sw<<16)/(uint64_t)b.w);
    uint32_t x0=s->slide ? (uint32_t)(a.x-b.x)<<16 : (uint32_t)(((uint64_t)(a.x-b.x)*(uint64_t)sw<<16)/(uint64_t)b.w);
    for (int y=a.y;y<a.y+a.h;y++) {
        int sy=s->slide ? y-b.y : (int)((int64_t)(y-b.y)*sh/b.h);
        if (sy<0 || sy>=sh) continue;
        const uint32_t *row=src+(size_t)sy*(size_t)sw;
        uint32_t *dst=d->pixels+(size_t)y*d->width+(size_t)a.x;
        uint32_t fx=x0;
        if (alpha>=256) {
            if (s->slide) { memcpy(dst,row+(a.x-b.x),(size_t)a.w*4u); continue; }
            for (int x=0;x<a.w;x++,fx+=step) { uint32_t sx=fx>>16; dst[x]=row[sx<(uint32_t)sw ? sx : (uint32_t)sw-1u]; }
            continue;
        }
        for (int x=0;x<a.w;x++,fx+=step) {
            uint32_t sx=fx>>16, q=row[sx<(uint32_t)sw ? sx : (uint32_t)sw-1u], p=dst[x];
            uint32_t rb=((p&0xff00ffu)*(256u-alpha)+(q&0xff00ffu)*alpha)>>8&0xff00ffu;
            uint32_t g=((p&0x00ff00u)*(256u-alpha)+(q&0x00ff00u)*alpha)>>8&0x00ff00u;
            dst[x]=(p&0xff000000u)|rb|g;
        }
    }
    s->px+=(uint64_t)a.w*(uint64_t)a.h;
    /* RAM traffic of the scaling (a source read and a write a pixel, plus the
     * scene's pixel read when blended); the sprite is no composition. */
    d->frame_stats.copy_bytes+=(uint64_t)a.w*(uint64_t)a.h*(alpha>=256 ? 8u : 12u);
    sprite_frame_ns+=time_now(d)-t0;
}
void desk_sprite_drop(struct desktop *d)
{
    struct desk_sprite *s=&d->animation.sprite;
    /* fx-animhw2 round 7: a capture still copying this image takes it over
     * (its worker reads and frees it) instead of losing the sample. */
    if (!s->img || !d->workload_trace || !desk_trace_adopt(d,s->img)) free(s->img);
    free(s->half); free(s->half_pending);
    s->img=s->half=s->half_pending=NULL; s->img_w=s->img_h=s->half_w=s->half_h=s->half_rows=0; s->alpha=0;
    s->shown=(struct desk_box){0,0,0,0};
}
/* The window's image for the motion: its frame box as the screen shows it at
 * the full-size end. from_screen: the pixels the screen shows now (a close or
 * minimise: the hold's frozen image, or the RAM frame, which is the screen
 * between frames); otherwise the window drawn alone over the frozen image (an
 * open, restore or maximise: its first content, its new size), so that its
 * rounded corners show what is behind them at the end. 1: taken. */
int desk_sprite_take(struct desktop *d, int i, int from_screen)
{
    desk_sprite_drop(d);
    if (i<0 || i>=DESK_CLIENTS || !d->clients[i].window || !d->pixels) return 0;
    struct desk_client *c=&d->clients[i];
    struct desk_box f, o=desk_outer(c);
    if (!desk_intersect(c->frame,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&f)) return 0;
    struct desk_sprite *s=&d->animation.sprite;
    const struct desk_hold *h=&d->animation.hold;
    uint32_t *img=malloc((size_t)f.w*(size_t)f.h*4u);
    if (!img) return 0;
    struct desk_box in;
    int held=h->active && h->under && desk_intersect(f,h->box,&in) && in.x==f.x && in.y==f.y && in.w==f.w && in.h==f.h;
    if (from_screen) {
        for (int y=0;y<f.h;y++)
            memcpy(img+(size_t)y*(size_t)f.w, held ? h->under+(size_t)(f.y-h->box.y+y)*(size_t)h->box.w+(size_t)(f.x-h->box.x) :
                   d->pixels+(size_t)(f.y+y)*d->width+(size_t)f.x,(size_t)f.w*4u);
    } else {
        /* window_draw paints at screen coordinates into d->pixels: a scratch
         * frame of the rows down to the box (as hold_begin's next). */
        struct desk_box ob;
        if (!desk_intersect(o,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&ob)) { free(img); return 0; }
        uint32_t *scratch=anim_buffer_get(d);   /* fx-animsmooth: a screen's rows, kept for the next motion */
        size_t scratch_bytes=anim_screen_bytes(d);
        if (!scratch) { free(img); return 0; }
        for (int y=f.y;y<f.y+f.h;y++)
            memcpy(scratch+(size_t)y*d->width+(size_t)f.x, held ? h->under+(size_t)(y-h->box.y)*(size_t)h->box.w+(size_t)(f.x-h->box.x) :
                   d->pixels+(size_t)y*d->width+(size_t)f.x,(size_t)f.w*4u);
        uint32_t *ram=d->pixels; int staging=hold_staging;
        render_cache_prepare(d);
        d->pixels=scratch; hold_staging=1;   /* no sprite, no fresh-RAM notes: not the RAM frame */
        /* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 5): the
         * frame's rounded top corners blend with their underlay (frame_border:
         * strips of radius + 1 pixels by radius at both top corners), which
         * must be what is behind the window at the end. The frozen image is the
         * screen at the start: where the window already covered its new frame
         * (a maximise of a window at the maximised frame, its surface already
         * that size), it holds the window's own old corner pixels, which an
         * opening motion's exact last frame through the 3D engine showed (the
         * commit presents only what that image does not cover: a wrong pixel
         * at 1,24). Those strips are composed first as the scene without the
         * window (prestage_skip, as the scene staged behind a window). */
        {
            int pad=desk_theme->radius+1, skip=prestage_skip;
            struct desk_box fr=c->frame, corners[2]={{fr.x,fr.y,pad,desk_theme->radius},{fr.x+fr.w-pad,fr.y,pad,desk_theme->radius}}, b;
            prestage_skip=i;
            for (unsigned k=0;k<2;k++) if (desk_theme->radius>0 && desk_intersect(corners[k],f,&b)) scene_body(d,b);
            prestage_skip=skip;
        }
        window_draw(d,i,f);
        d->pixels=ram; hold_staging=staging;
        for (int y=0;y<f.h;y++) memcpy(img+(size_t)y*(size_t)f.w,scratch+(size_t)(f.y+y)*d->width+(size_t)f.x,(size_t)f.w*4u);
        anim_buffer_put(scratch,scratch_bytes);
        d->frame_stats.copy_bytes+=(uint64_t)f.w*(uint64_t)f.h*8u;
    }
    s->img=img; s->img_w=f.w; s->img_h=f.h; s->alpha=256;
    if (d->workload_trace) desk_trace_image(d,-2,img,(uint32_t)f.w,(uint32_t)f.h,(uint32_t)f.w*4u);
    return 1;
}
/* The image of a box of the screen (a close, minimise or maximise: what the
 * screen shows there now: the hold's frozen image, or the RAM frame). */
int desk_sprite_take_screen(struct desktop *d, struct desk_box box)
{
    desk_sprite_drop(d);
    struct desk_box f;
    if (d->completion_repair) return 0;   /* fx-animoff: the RAM frame is not the screen yet */
    if (!d->pixels || !desk_intersect(box,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&f)) return 0;
    const struct desk_hold *h=&d->animation.hold;
    uint32_t *img=malloc((size_t)f.w*(size_t)f.h*4u);
    if (!img) return 0;
    struct desk_box in;
    int held=h->active && h->under && desk_intersect(f,h->box,&in) && in.x==f.x && in.y==f.y && in.w==f.w && in.h==f.h;
    for (int y=0;y<f.h;y++)
        memcpy(img+(size_t)y*(size_t)f.w, held ? h->under+(size_t)(f.y-h->box.y+y)*(size_t)h->box.w+(size_t)(f.x-h->box.x) :
               d->pixels+(size_t)(f.y+y)*d->width+(size_t)f.x,(size_t)f.w*4u);
    struct desk_sprite *s=&d->animation.sprite;
    s->img=img; s->img_w=f.w; s->img_h=f.h; s->alpha=256;
    if (d->workload_trace) desk_trace_image(d,-2,img,(uint32_t)f.w,(uint32_t)f.h,(uint32_t)f.w*4u);
    return 1;
}
/* The motion ended or was replaced: what the image showed is composed again
 * with the next frame, and the image is released. */
void desk_sprite_damage_clear(struct desktop *d)
{
    struct desk_sprite *s=&d->animation.sprite;
    d->animation.hold.mute=1;
    if (s->shown.w>0 && s->shown.h>0) desk_damage_add(&d->damage,s->shown,d->width,d->height);
    d->animation.hold.mute=0;
    desk_sprite_drop(d);
}
/* A box of the damage that needs no composition (the screen shows it as it
 * is): cut without noting the rest for the hold again. */
void desk_damage_cut_box(struct desktop *d, struct desk_box b)
{
    struct desktop *owner=hold_owner; hold_owner=NULL;
    damage_cut(d,&d->damage,b);
    hold_owner=owner;
}
/* Damage of a moved sprite: where it was and where it is (the hold notes
 * neither: the sprite is no change of the scene behind it). */
void desk_sprite_damage(struct desktop *d)
{
    struct desk_sprite *s=&d->animation.sprite;
    struct desk_box now={0,0,0,0};
    (void)sprite_area(d,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&now);
    d->animation.hold.mute=1;
    if (s->shown.w>0 && s->shown.h>0) desk_damage_add(&d->damage,s->shown,d->width,d->height);
    if (now.w>0 && now.h>0) desk_damage_add(&d->damage,now,d->width,d->height);
    d->animation.hold.mute=0;
    s->shown=now;
    if ((uint64_t)now.w*(uint64_t)now.h>s->px_max) s->px_max=(uint64_t)now.w*(uint64_t)now.h;
}
/* fx-deskopen: inside an active hold the scene is the frozen image with the
 * bands over it (the screen shows nothing else there until the commit);
 * everywhere else the ordinary scene. Any target (the RAM frame, an
 * oracle's frame) gets the same pixels. */
static void scene_inner(struct desktop *d, struct desk_box clip);
/* fx-animfluid round 2: pixels scene() wrote without composing them (the
 * staged scene copied, the window image), counted apart from scene_px
 * (region_each); their RAM traffic is in copy_bytes. */
static uint64_t uncomposed_px;
/* fx-animfluid round 2: what an opaque window image covers is not composed
 * (sprite_paint overwrites it); every target (RAM frame, oracle) gets the
 * same pixels. */
static void scene(struct desktop *d, struct desk_box clip)
{
    struct desk_box c, in;
    /* fx-anim3d round 3: the RAM frame changes here (the resident strips over it go stale). */
    if (!hold_staging) desk_anim3d_ram_changed(d,clip);
    if (hold_staging || !desk_sprite_cover(d,&c) || !desk_intersect(clip,c,&in)) { scene_inner(d,clip); return; }
    struct desk_box rest[4]={{clip.x,clip.y,clip.w,in.y-clip.y},{clip.x,in.y+in.h,clip.w,clip.y+clip.h-in.y-in.h},
                             {clip.x,in.y,in.x-clip.x,in.h},{in.x+in.w,in.y,clip.x+clip.w-in.x-in.w,in.h}};
    for (unsigned k=0;k<4;k++) if (rest[k].w>0 && rest[k].h>0) scene_inner(d,rest[k]);
    struct desk_hold *h=&d->animation.hold;
    if (h->committed && h->clean && desk_intersect(in,h->box,&c)) memset(h->clean+(c.y-h->box.y),0,(size_t)c.h);
    if (desk_accel_fresh) desk_accel_fresh(d,in);
    sprite_paint(d,in);
    uncomposed_px+=(uint64_t)in.w*(uint64_t)in.h;
}
static void scene_inner(struct desktop *d, struct desk_box clip)
{
    struct desk_hold *h=&d->animation.hold; struct desk_box in;
    /* Rows composed after a commit (the bands of a close) are not the rows
     * the hold left in video memory any more. */
    if (h->committed && h->clean && !hold_staging && desk_intersect(clip,h->box,&in))
        memset(h->clean+(in.y-h->box.y),0,(size_t)in.h);
    if (!h->active || hold_staging || d->saver_active || !h->under ||
        !desk_intersect(clip,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&clip) ||
        !desk_intersect(clip,h->box,&in)) { scene_body(d,clip); return; }
    struct desk_box rest[4]={{clip.x,clip.y,clip.w,in.y-clip.y},{clip.x,in.y+in.h,clip.w,clip.y+clip.h-in.y-in.h},
                             {clip.x,in.y,in.x-clip.x,in.h},{in.x+in.w,in.y,clip.x+clip.w-in.x-in.w,in.h}};
    for (unsigned k=0;k<4;k++) if (rest[k].w>0 && rest[k].h>0) scene_body(d,rest[k]);
    struct desk_box live, frozen[8];
    if (h->finishing && in.y<h->finish_y) {
        struct desk_box released=in;
        if (released.y+released.h>h->finish_y) released.h=h->finish_y-released.y;
        scene_body(d,released);
    }
    if (h->finishing && h->finish_x>h->box.x) {
        struct desk_box prefix={h->box.x,h->finish_y,h->finish_x-h->box.x,1}, released;
        if (desk_intersect(in,prefix,&released)) scene_body(d,released);
    }
    if (h->live.w>0 && desk_intersect(in,h->live,&live)) scene_body(d,live);   /* released by a drag */
    unsigned n=hold_frozen(h,in,frozen);
    for (unsigned k=0;k<n;k++) {
        struct desk_box f=frozen[k];
        if (desk_accel_fresh) desk_accel_fresh(d,f);
        if (h->sprite && h->next && h->revealed) {
            /* fx-animfluid round 2: the scene after the close where the screen
             * shows it (the image uncovered it: h->revealed, always staged
             * there unless under the opaque image, sprite_hold_frame); the
             * frozen window elsewhere. */
            pixman_region32_t staged, due;
            pixman_region32_init_rect(&due,f.x,f.y,(unsigned)f.w,(unsigned)f.h);
            pixman_region32_init(&staged);
            pixman_region32_intersect(&staged,&due,(pixman_region32_t *)h->revealed);
            pixman_region32_subtract(&due,&due,&staged);
            int m; const pixman_box32_t *r=pixman_region32_rectangles(&staged,&m);
            for (int j=0;j<m;j++) {
                struct desk_box p=box_region(r[j]);
                for (int y=p.y;y<p.y+p.h;y++)
                    memcpy(d->pixels+(size_t)y*d->width+(size_t)p.x,h->next+(size_t)y*d->width+(size_t)p.x,(size_t)p.w*4u);
                d->frame_stats.copy_bytes+=(uint64_t)p.w*(uint64_t)p.h*DESK_COPY_BYTES_PX;
                uncomposed_px+=(uint64_t)p.w*(uint64_t)p.h;
            }
            r=pixman_region32_rectangles(&due,&m);
            for (int j=0;j<m;j++) {
                struct desk_box p=box_region(r[j]);
                for (int y=p.y;y<p.y+p.h;y++)
                    memcpy(d->pixels+(size_t)y*d->width+(size_t)p.x,h->under+(size_t)(y-h->box.y)*(size_t)h->box.w+(size_t)(p.x-h->box.x),(size_t)p.w*4u);
                h->frozen_px+=(uint64_t)p.w*(uint64_t)p.h;
            }
            pixman_region32_fini(&staged); pixman_region32_fini(&due);
        } else {
            for (int y=f.y;y<f.y+f.h;y++)
                memcpy(d->pixels+(size_t)y*d->width+(size_t)f.x,h->under+(size_t)(y-h->box.y)*(size_t)h->box.w+(size_t)(f.x-h->box.x),(size_t)f.w*4u);
            h->frozen_px+=(uint64_t)f.w*(uint64_t)f.h;
        }
        sprite_paint(d,f);
    }
}
static void scene_body(struct desktop *d, struct desk_box clip)
{
    DESK_TRACE(d,DT_REPAINT,clip.x,clip.y,clip.w,clip.h);
    if (d->saver_active) { saver_scene(d,clip); return; }
    if (!desk_intersect(clip,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&clip)) return;
    if (desk_accel_fresh && !hold_staging) desk_accel_fresh(d,clip);   /* fx-deskaccel: RAM is current here again */
    if (d->system_paint) { d->system_paint(d,clip); return; }
    /* A client-only update writes its opaque backing store directly. Higher
     * windows' shadows and shell overlays still need the ordinary painter. */
    int only=prestage_skip>=0 ? -1 : client_only(d,clip);
    if (only>=0) { DESK_PROFILE("windows",client_rows(d,&d->clients[only],clip)); return; }
    int windows[DESK_CLIENTS]; unsigned count=0;
    uint64_t last=0;
    if (painter && painter->owner==d) {
        /* The frame's occupied slots are already in the painter's order.
         * Retain live visibility and the old strict-order/tie semantics. */
        for (unsigned n=0;n<painter->count;n++) {
            int i=painter_slot(d,n); const struct desk_client *c=&d->clients[i];
            if (i!=prestage_skip && desk_scene_visible(d,c) && !desk_web_client(c) && c->order>last) {
                last=c->order; windows[count++]=i;
            }
        }
    } else {
        for (unsigned n=0; n<DESK_CLIENTS; n++) {
            int next=-1;
            /* fx-anim3d round 3: prestage_skip, the window whose scene behind is staged ahead */
            for (unsigned m=0; m<painter_count(d); m++) {
                int i=painter_slot(d,m);
                if (i!=prestage_skip && desk_scene_visible(d,&d->clients[i]) && !desk_web_client(&d->clients[i]) && d->clients[i].order>last &&
                (next<0 || d->clients[i].order<d->clients[next].order)) next=i;
            }
            if (next<0) break;
            last=d->clients[next].order; windows[count++]=next;
        }
    }
    /* Cache maintenance does not write pixels, even with a covered desktop. */
    if (d->shell && desk_shell_background) desk_shell_background(d,(struct desk_box){0,0,0,0});
    visible_paint(d,clip,windows,count,paint_background,-1);
    if (!d->shell) paint_bars(d,clip);
    int bar_painted=0;
    for (unsigned n=0; n<count; n++) {
        if (d->shell && !bar_painted && !desk_taskbar_above(d,windows[n])) {
            paint_bars(d,clip);
            bar_painted=1;
        }
        visible_paint(d,clip,windows+n+1,count-n-1,visible_window,windows[n]);
    }
    if (d->shell && !bar_painted) paint_bars(d,clip);
    if (d->shell && desk_shell_overlay) desk_shell_overlay(d,clip);
    tip_ghosts(d,clip);   /* fx-followups1: tooltips fading out */
    if (!hold_staging) sprite_paint(d,clip);   /* fx-animfluid: the staged scene is the one after the animation */
    if(d->shell && d->sh.cfg.mouse_trails>1 && !d->v3_cursor_id && !d->v3_cursor_hidden) {
        int x=d->mouse_x,y=d->mouse_y;
        for(unsigned k=d->pointer_trail_count;k;k--) {
            d->mouse_x=d->pointer_trail[k-1].x;d->mouse_y=d->pointer_trail[k-1].y;
            cursor(d,clip);
        }
        d->mouse_x=x;d->mouse_y=y;
    }
    for(int outline=0;outline<2;outline++) {
        if(outline ? !d->v3_outline_window : !d->geometry_outline)continue;
        struct desk_box b=outline ? d->v3_outline : d->geometry_preview;
        /* fx-w32resize: the moving frame inverts what is under it, as
         * Windows draws it (Wine 10.0 dlls/win32u/defwnd.c draw_moving_frame:
         * PatBlt PATINVERT with GRAY_BRUSH over a frame-wide band; four
         * disjoint bands, so no pixel is inverted twice). The scene under it
         * was composed in this same pass (scene_body), so the inversion is
         * applied exactly once. */
        if (b.w<=0 || b.h<=0) continue;
        int t=DESK_OUTLINE_W<b.h ? DESK_OUTLINE_W : b.h, side=DESK_OUTLINE_W<b.w ? DESK_OUTLINE_W : b.w;
        struct desk_box bands[4]={{b.x,b.y,b.w,t},{b.x,b.y+b.h-t,b.w,b.h>t ? t : 0},
                                  {b.x,b.y+t,side,b.h-2*t},{b.x+b.w-side,b.y+t,b.w>side ? side : 0,b.h-2*t}};
        for (unsigned k=0;k<4;k++) {
            struct desk_box r;
            if (bands[k].w<=0 || bands[k].h<=0 || !desk_intersect(bands[k],clip,&r)) continue;
            for (int y=r.y;y<r.y+r.h;y++) {
                uint32_t *row=d->pixels+(size_t)y*d->width+(size_t)r.x;
                for (int x=0;x<r.w;x++) row[x]^=0x808080u;
            }
        }
    }
    if (d->shell && desk_shell_start) {
        int above[DESK_CLIENTS]; unsigned n=0;
        for (unsigned k=0;k<count;k++) if (!desk_taskbar_above(d,windows[k])) above[n++]=windows[k];
        struct desk_box b;
        if (desk_intersect(clip,desk_start_bounds(d),&b))
            visible_paint(d,b,above,n,visible_start,-1);
    }
}
struct pointer_render {
    struct desk_box box;
    struct desk_cursor_raster raster;
    const struct desk_pointer_image *image;
    unsigned frame;
    int inverted;
};
static struct pointer_render pointer_render_state(const struct desktop *d)
{
    DESK_PROFILE("cursor_state", (void)0);
    struct pointer_render state={.image=pointer_image(d)};
    const struct desk_pointer_image *p=state.image;
    if (p) {
        state.frame=pointer_image_frame(d,p);
        state.box=(struct desk_box){d->mouse_x-(int)p->hot_x[state.frame],d->mouse_y-(int)p->hot_y[state.frame],(int)p->size,(int)p->size};
    } else {
        state.raster=cursor_raster(d);
        state.box=(struct desk_box){d->mouse_x-(int)state.raster.hot_x,d->mouse_y-(int)state.raster.hot_y,(int)state.raster.width,(int)state.raster.height};
    }
    state.inverted=d->shell && !d->v3_cursor_id && pointer_scheme(d)==2;
    return state;
}
static void cursor_draw(struct desktop *d, struct desk_box clip, const struct pointer_render *state)
{
    struct desk_box b, box=state->box;
    if (d->saver_active || d->hw_cursor || d->v3_cursor_hidden || !desk_intersect(box,clip,&b)) return;
    const struct desk_pointer_image *p=state->image;
    unsigned frame=state->frame;
    const struct desk_cursor_raster r=state->raster;
    int inverted=state->inverted;
    if (!p && !d->v3_cursor_id && !inverted && !r.shadow && du_commands) {
        uint8_t planes[256]={0}; unsigned stride=(r.width+7)/8, extent=stride*r.height;
        for (unsigned y=0;y<r.height;y++) for (unsigned x=0;x<r.width;x++) {
            unsigned bit=0x80000000u>>x;
            if (r.mask[y]&bit) planes[(r.image[y]&bit ? 0 : extent)+y*stride+x/8]|=128u>>(x%8);
        }
        struct ciuki_batch_record records[2];
        for (unsigned i=0;i<2;i++) records[i]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_MONO,.record_bytes=128,
            .flags=CIUKI_CMD_TRANSPARENT_BG,.dx=box.x,.dy=box.y,.dw=r.width,.dh=r.height,.sw=r.width,.sh=r.height,
            .foreground=i ? cursor_background() : 0xffffffu,.data_offset=i*extent,.data_bytes=extent,.stride=stride};
        struct du_canvas canvas={d->pixels,(int)d->width,(int)d->height,{b.x,b.y,b.w,b.h}};
        if (!du_commands(&canvas,records,2,planes,NULL,0,0)) return;
    }
    uint32_t *first_dst=d->pixels+(size_t)b.y*d->width+b.x;
    int stride=(int)d->width;
    for (int y=0; y<b.h; y++) {
        uint32_t *dst=first_dst+(size_t)y*stride;
        for (int x=0; x<b.w; x++) {
            if (p || d->v3_cursor_id) {
                unsigned px=(unsigned)(b.x+x-box.x), py=(unsigned)(b.y+y-box.y);
                uint32_t colour=p ? p->pixels[(size_t)frame*p->size*p->size+py*p->size+px] :
                    d->clients[d->v3_cursor_slot].v3_cursor_pixels[d->v3_cursor_id-1][py*32+px];
                unsigned alpha=colour>>24, inv=255-alpha;
                if (p && p->invert && colour==0xffffffffu) { dst[x]^=0xffffffu; continue; }
                if (!alpha) continue;
                /* fx-t31-ui: as the raster shadow below, blend over the colour
                 * the display shows (16 bpp: quantised), so a translucent
                 * image pixel is the same on every redraw path. */
                uint32_t under=alpha==255 ? 0 : cursor_display_rgb(d,dst[x]);
                unsigned red=(((colour>>16)&255)*alpha+((under>>16)&255)*inv+127)/255;
                unsigned green=(((colour>>8)&255)*alpha+((under>>8)&255)*inv+127)/255;
                unsigned blue=((colour&255)*alpha+(under&255)*inv+127)/255;
                dst[x]=(red<<16)|(green<<8)|blue; continue;
            }
            unsigned column=(unsigned)(b.x+x-box.x);
            uint32_t bit=0x80000000u>>column;
            unsigned row=(unsigned)(b.y+y-box.y);
            if (r.mask[row]&bit) {
                if(inverted)dst[x]^=0xffffffu;
                else dst[x]=r.image[row]&bit ? 0xffffffu : cursor_background();
            }
            else if (r.shadow) {
                unsigned alpha=r.shadow[row*32+column], inv=255-alpha;
                if (!alpha) continue;
                uint32_t under=cursor_display_rgb(d,dst[x]);
                unsigned red=(((under>>16)&255)*inv+127)/255;
                unsigned green=(((under>>8)&255)*inv+127)/255;
                unsigned blue=((under&255)*inv+127)/255;
                dst[x]=(red<<16)|(green<<8)|blue;
            }
        }
    }
}
static void cursor(struct desktop *d, struct desk_box clip)
{
    const struct pointer_render state=pointer_render_state(d);
    cursor_draw(d,clip,&state);
}
/* f2-99: a stationary software pointer only touches scene damage. Row bits
 * union overlapping rectangles before alpha blending, so a shadow is never
 * blended twice. A moved/changed pointer or a RAM copy restores the entire
 * old footprint before the copy and draws the entire new one afterwards. */
static void pointer_rows(struct desk_box box, int full, const pixman_region32_t *damage,
                         const pixman_region32_t *move, uint64_t rows[64])
{
    memset(rows,0,64*sizeof(*rows));
    if (full) {
        uint64_t bits=UINT64_MAX>>(64-box.w);
        for (int y=0;y<box.h;y++) rows[y]=bits;
        return;
    }
    const pixman_region32_t *regions[]={damage,move};
    for (unsigned k=0;k<2;k++) {
        int count; const pixman_box32_t *rects=pixman_region32_rectangles(regions[k],&count);
        for (int i=0;i<count;i++) {
            struct desk_box b;
            if (!desk_intersect(box,box_region(rects[i]),&b)) continue;
            uint64_t bits=(UINT64_MAX>>(64-b.w))<<(b.x-box.x);
            for (int y=b.y-box.y;y<b.y-box.y+b.h;y++) rows[y]|=bits;
        }
    }
}
static void pointer_under(struct desktop *d, struct desk_box box, const uint64_t rows[64], int save)
{
    struct pointer_render state={0};
    if (save) state=pointer_render_state(d);
    for (int y=0;y<box.h;y++) {
        uint64_t bits=rows[y];
        for (int x=0;x<box.w;) {
            if (!(bits&(1ull<<x))) { x++; continue; }
            int left=x;
            do { x++; } while (x<box.w && (bits&(1ull<<x)));
            uint32_t *dst=d->pixels+(size_t)(box.y+y)*d->width+box.x+left;
            uint32_t *under=d->cursor_under+y*64+left;
            size_t bytes=(size_t)(x-left)*4;
            if (save) {
                memcpy(under,dst,bytes);
                DESK_PROFILE("cursor",cursor_draw(d,((struct desk_box){box.x+left,box.y+y,x-left,1}),&state));
            } else memcpy(dst,under,bytes);
        }
    }
}
/* G25 Magnifier: the panel docked at the top or bottom edge shows the part of the screen around the pointer (or
 * the keyboard focus) at an integer magnification, nearest neighbour, optionally inverted. It is painted last,
 * after the software pointer, so what it reads is what the screen shows; the hardware pointer is not in RAM,
 * so it is drawn into the panel at the same magnification. access_desktop.c decides when the panel is stale. */
static void magnifier_compose(struct desktop *d)
{
    struct desk_access *x=&d->acc;
    if (!x->mag_shown || !x->mag_pending || !access_mag_paint) return;
    x->mag_pending=0;
    struct access_mag_box p=x->mag_panel, s=x->mag_source;
    if (p.x<0 || p.y<0 || p.x+p.w>(int)d->width || p.y+p.h>(int)d->height || s.x<0 || s.y<0 ||
        s.x+s.w>(int)d->width || s.y+s.h>(int)d->height) return;
    access_mag_paint(d->pixels,d->width,p,d->pixels,d->width,s,x->mag_level,0,desk_theme->desktop);
    if (d->hw_cursor && !d->v3_cursor_hidden && !d->v3_cursor_id) {
        /* The pointer exactly as cursor() draws it at 1x (shadow, then the black and white silhouette), every
         * pixel magnified: a software pointer in RAM and this give the same panel. */
        struct desk_cursor_raster r=cursor_raster(d);
        unsigned level=x->mag_level;
        int ox=p.x+(d->mouse_x-(int)r.hot_x-s.x)*(int)level, oy=p.y+(d->mouse_y-(int)r.hot_y-s.y)*(int)level;
        uint32_t dark=cursor_background();
        for (unsigned ry=0;ry<32;ry++) for (unsigned rx=0;rx<32;rx++) {
            uint32_t bit=0x80000000u>>rx, colour=0;
            unsigned alpha=0;
            if (r.mask[ry]&bit) colour=r.image[ry]&bit ? 0xffffffu : dark;
            else if (r.shadow && r.shadow[ry*32+rx]) alpha=r.shadow[ry*32+rx];
            else continue;
            for (unsigned yy=0;yy<level;yy++) for (unsigned xx=0;xx<level;xx++) {
                int px=ox+(int)(rx*level+xx), py=oy+(int)(ry*level+yy);
                if (px<p.x || px>=p.x+p.w || py<p.y || py>=p.y+p.h) continue;
                if ((px-p.x)/(int)level>=s.w || (py-p.y)/(int)level>=s.h) continue;
                uint32_t *dst=&d->pixels[(size_t)py*d->width+(size_t)px];
                if (!alpha) { *dst=colour; continue; }
                uint32_t under=cursor_display_rgb(d,*dst); unsigned inv=255-alpha;
                *dst=((((under>>16)&255)*inv+127)/255)<<16|((((under>>8)&255)*inv+127)/255)<<8|(((under&255)*inv+127)/255);
            }
        }
    }
    if (x->mag_invert)   /* the whole magnified picture, pointer included */
        for (int py=p.y;py<p.y+p.h;py++) for (int px=p.x;px<p.x+p.w;px++)
            if ((px-p.x)/(int)x->mag_level<s.w && (py-p.y)/(int)x->mag_level<s.h) d->pixels[(size_t)py*d->width+(size_t)px]^=0xffffffu;
    /* A two-pixel rule on the edge that faces the screen. */
    struct desk_paint pt=paint_of(d,(struct desk_box){p.x,p.y,p.w,p.h});
    int top=p.y+p.h/2<(int)d->height/2;
    desk_paint_fill(&pt,p.x,top ? p.y+p.h-2 : p.y,p.w,2,desk_theme->accent);
}
/* Reference/capture renderer: the runtime keeps the pointer out of the scene. */
void desk_composite(struct desktop *d, struct desk_box clip)
{
    if (!desk_intersect(clip,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&clip)) return;
    render_cache_prepare(d);
    scene(d,clip); DESK_PROFILE("cursor", cursor(d,clip));
    d->acc.mag_pending=d->acc.mag_shown;   /* a full reference frame always draws the panel */
    magnifier_compose(d);
}
void desk_render_release(struct desktop *d)
{
    desk_hold_drop(d);   /* fx-deskopen: nothing on the screen is kept any more */
    completion_settle(d);   /* fx-animhw2 round 7: the whole frame is repainted */
    d->animation.active=0; desk_sprite_drop(d);   /* fx-animfluid: nor the window image of a motion */
    if (pre.d==d) prestage_drop();
    for (unsigned i=0;i<DESK_ANIM_POOL;i++) {
        struct anim_surface *s=anim_surface_find(anim_pool[i]);
        if (s && s->owner==d) { anim_buffer_free(anim_pool[i]); anim_pool[i]=NULL; }
    }
    anim_warm_refused=0;   /* fx-uiperf round 2: the idle turns refill the pool (anim_pool_warm) */
    free(d->command_old_pixels); d->command_old_pixels=NULL;
    free(d->render_cache); d->render_cache=NULL; d->render_cache_prepared=0;
    d->scanout_valid=d->frame_valid=0;
    d->copy_pending=0; d->move_damage.count=0;
    free(d->sh.background); d->sh.background=NULL; d->sh.background_valid=0;
    d->cursor_valid=0; d->cursor_dirty=1; d->present_damage.count=0;
    for (unsigned i=0;i<DESK_VRAM_ENTRIES;i++) { free(d->vram[i].shadow); memset(&d->vram[i],0,sizeof(d->vram[i])); }
    d->vram_first=d->vram_end=0;
    /* fx-deskaccel round 3: the mode set or the lease shows row 0 (the
     * kernel homes the display); the next frame repaints page 0. */
    if (d->flip_front && desk_accel_flip) (void)desk_accel_flip(d,0,0);
    d->flip_front=d->flip_frame=d->flip_raw=0; d->flip_rows=0; d->flip_page=0;
    d->flip_written.count=d->flip_behind.count=0;
    if (desk_accel_release) desk_accel_release(d);   /* fx-deskaccel */
}
/* f2-95: continuous small damage without user input (an application's
 * clock, position label, meter, progress bar or throbber) is composed at
 * most every DESK_SMALL_FRAME_NS. Input within DESK_INPUT_ACTIVE_NS, the
 * pointer, window moves, launches, frame-paced presenters (gfx demo, DOS
 * windows through DESK_GFX_FRAME) and damage over a sixteenth of the screen
 * keep the display rate; an isolated update is never delayed (the cap only
 * spaces a frame from the previous completed one). */
int desk_small_damage(const struct desktop *d, uint64_t now)
{
    /* fx-deskmotion: an animation runs at the refresh rate, not at 30 fps. */
    if (d->animation.active || d->animation.hold.active || d->completion_slicing ||
        d->cursor_dirty || d->move_damage.count || d->present_damage.count || d->copy_pending ||
        d->frame_input_ns || (d->last_input_ns && now-d->last_input_ns<DESK_INPUT_ACTIVE_NS) || !d->damage.count)
        return 0;
    uint64_t area=0;
    for (unsigned i=0;i<d->damage.count;i++) area+=(uint64_t)d->damage.boxes[i].w*(uint64_t)d->damage.boxes[i].h;
    if (area*16>(uint64_t)d->width*d->height) return 0;
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (c->gfx_pending || c->gl_present_request || (c->awaiting_frame && !c->launch_feedback_remote) || c->launch_frame_pending ||
            (c->dosbox && desk_scene_visible(d,c) && !c->collapsed)) return 0;
    }
    return 1;
}
uint64_t desk_frame_time(const struct desktop *d, uint64_t now)
{
    uint64_t due=d->next_frame_ns;
    if (d->last_frame_ns && desk_small_damage(d,now) && d->last_frame_ns+DESK_SMALL_FRAME_NS>due)
        due=d->last_frame_ns+DESK_SMALL_FRAME_NS;
    return due;
}
int desk_frame_due(const struct desktop *d, uint64_t now)
{
    /* fx-animhw: a zoom waiting at its end for its last slices runs a
     * frame a refresh without damage (hold_frame composes the slice). */
    return (d->damage.count || d->move_damage.count || d->present_damage.count || d->cursor_dirty ||
            (!d->animation.active && d->animation.hold.active) ||
            (d->animation.active && desk_hold_pending(d))) &&
        now>=desk_frame_time(d,now);
}
static uint64_t time_now(struct desktop *d) { return d->time_ns ? d->time_ns() : 0; }
static int animation_timing(const struct desktop *d)
{
    return !d->animation.stats.ready && (d->animation.active ||
        d->animation.hold.active || d->animation.stats.closing);
}
/* fx-fsload: a display that keeps refusing frames (a full-screen DOS VM owns
 * the adapter; Windows 98's display driver is disabled for that time and
 * GDI draws nothing) is retried at DESK_REFUSED_NS once DESK_REFUSED_FRAMES
 * frames in a row failed. Each retry runs a whole service turn and composes
 * the retained damage again: at 60 a second that was desktop#46's 65-79
 * permille beside Duke Nukem 3D in T23 trial 712f000a. display_poll resets
 * it when the display changes hands; input and client messages still wake
 * the loop at once. */
static uint64_t refused_frame_time(struct desktop *d, uint64_t from)
{
    if (d->refused_frames<DESK_REFUSED_FRAMES) d->refused_frames++;
    return from+(d->refused_frames>=DESK_REFUSED_FRAMES ? DESK_REFUSED_NS : DESK_FRAME_NS);
}
/* fx-picfreeze round 3: the last refused drawing request of the frame.
 * DISPLAY_ACCEL and BATCH answer -errno and leave errno as it was (libciuki
 * posix.c ciuki_display_accel/ciuki_display_batch), and POSIX: "The value
 * of errno should only be examined when it is indicated to be valid by a
 * function's return value" (XSH errno). The frame's record names this
 * error instead of a stale errno. Queries, the retrace wait and the
 * refresh answer are not drawing: their refusals are expected answers. */
static void engine_note(struct desktop *d, uint32_t op, uint32_t record, int e)
{
    if (e>=0) return;
    if (op==CIUKI_ACCEL_QUERY || op==CIUKI_ACCEL_OFFSCREEN || op==CIUKI_ACCEL_CACHE_EPOCH || op==CIUKI_ACCEL_VBLANK ||
        op==CIUKI_ACCEL_REFRESH || op==CIUKI_ACCEL_QUERY_ENGINE) return;
    d->engine_error=-e; d->engine_op=op; d->engine_record=record;
}
static void animation_call(struct desktop *d, unsigned op, uint64_t before, uint64_t end)
{
    DESK_TRACE(d,DT_CALL,op,before,end);
    if (!animation_timing(d)) return;
    if (end>=before && end-before>d->animation.stats.frame_call_ns) {
        d->animation.stats.frame_call_ns=end-before;
        d->animation.stats.frame_call_op=op;
    }
    if (end>=before && end-before>d->animation.stats.call_max_ns) {
        d->animation.stats.call_max_ns=end-before;
        d->animation.stats.call_op=op;
    }
}
static int accel_call(struct desktop *d, struct ciuki_accel_request *q)
{
    q->size=sizeof(*q); q->generation=d->accel_generation;
    if (q->operation==CIUKI_ACCEL_COPY || q->operation==CIUKI_ACCEL_COPY_MARK || q->operation==CIUKI_ACCEL_WRITE)
        q->background=d->vram_epoch;
    int timed=animation_timing(d) || d->workload_trace;
    uint64_t before=timed ? time_now(d) : 0;
    int e=d->accel ? d->accel(d->display,q) : -ENOSYS;
    int saved_errno=errno;
    uint64_t end=timed ? time_now(d) : 0;
    DESK_TRACE(d,DT_ACCEL,q->operation,q->rect.src_x,q->rect.src_y,q->rect.dst_x,q->rect.dst_y,
        q->rect.width,q->rect.height,q->colour,q->background,q->generation,e);
    animation_call(d,1u+q->operation,before,end); errno=saved_errno;
    if (e<0) engine_note(d,q->operation,0,e);
    return e;
}
/* f2-96: answers that leave the engine and its cursor exactly as they were
 * (fbdev: a mode change or another presenter owns the display, a stale
 * generation, a caught signal). The request is repeated, never treated as
 * an engine loss. */
static int accel_retry(int error) { return error==-EBUSY || error==-EAGAIN || error==-EINTR; }
static int engine_busy_refused(struct desktop *d);   /* fx-gldemo2 (below, with engine_failed) */
/* QUERY; a busy or stale answer keeps the capabilities already known. */
static uint32_t accel_query(struct desktop *d)
{
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_QUERY};
    int caps=accel_call(d,&q);
    if (accel_retry(caps)) return d->accel_caps;
    return caps>0 ? (uint32_t)caps : 0;
}
static void command_query(struct desktop *d)
{
    if (!d->commands || !d->batch || !d->fence) return;
    struct ciuki_command_info info;
    int timed=animation_timing(d) || d->workload_trace;
    uint64_t before=timed ? time_now(d) : 0;
    int e=d->commands(d->display,d->accel_generation,&info);
    int saved_errno=errno;
    uint64_t end=timed ? time_now(d) : 0;
    animation_call(d,0x10000u,before,end); errno=saved_errno;
    if (accel_retry(e)) return;
    d->command_caps=!e && info.version==1 && info.size==sizeof(info) ? info.capabilities : 0;
    d->command_native=!e ? info.native_commands : 0;
    d->colour_cursor_width=!e ? info.cursor_width : 0;
    d->colour_cursor_height=!e ? info.cursor_height : 0;
    if (!e && d->display_info && d->command_format.generation!=d->accel_generation) {
        struct ciuki_framebuffer_info format;
        if (!d->display_info(d->display,&format)) d->command_format=format;
    }
}
/* fx-t31-ui: the current frame of a pointer image as the two-colour
 * AND/XOR raster the hardware cursor takes (every pixel opaque black,
 * opaque white, transparent or a translucent black drop shadow, which the
 * hardware leaves out as it does for the static cursors; at most 32x32), or
 * 0. Windows' display drivers likewise take a monochrome pointer shape in
 * hardware and leave colour shapes to the software pointer (Windows 95/98
 * DDK, display minidriver SetCursor/MoveCursor; Win32 SDK "Cursors"). */
static int image_raster(const struct desktop *d, const struct desk_pointer_image *p, struct desk_cursor_raster *out)
{
    if (!p || p->invert || !p->size || p->size>32) return 0;
    unsigned f=pointer_image_frame(d,p);
    const uint32_t *px=p->pixels+(size_t)f*p->size*p->size;
    memset(out,0,sizeof(*out));
    out->hot_x=p->hot_x[f]; out->hot_y=p->hot_y[f]; out->width=out->height=p->size;
    for (unsigned y=0;y<p->size;y++) for (unsigned x=0;x<p->size;x++) {
        uint32_t v=px[y*p->size+x], bit=0x80000000u>>x;
        if (!(v>>24) || ((v>>24)!=255u && !(v&0xffffffu))) continue;   /* transparent or shadow */
        if ((v>>24)!=255u || ((v&0xffffffu) && (v&0xffffffu)!=0xffffffu)) return 0;
        out->mask[y]|=bit;
        if (v&0xffffffu) out->image[y]|=bit;
    }
    return 1;
}
/* An image the colour (ARGB) hardware cursor takes whole. */
static int image_argb(const struct desktop *d, const struct desk_pointer_image *p)
{
    return p && !p->invert && (d->command_caps&CIUKI_CAP_CURSOR_ARGB) &&
           p->size<=d->colour_cursor_width && p->size<=d->colour_cursor_height;
}
static int pointer_capable(const struct desktop *d)
{
    if (d->shell && (pointer_scheme(d) || d->sh.cfg.mouse_trails>1)) return 0;
    if (!((d->accel_caps&2u) || (d->command_caps&CIUKI_CAP_CURSOR_ARGB))) return 0;
    const struct desk_pointer_image *p=pointer_image(d);
    struct desk_cursor_raster r;
    /* fx-t31-ui: animated and application cursors stay in hardware when
     * their frame fits it, instead of falling back to the software pointer
     * that only moves when the compositor draws a frame. */
    return !p || image_argb(d,p) || ((d->accel_caps&2u) && image_raster(d,p,&r));
}
/* No caller retries a failed admitted batch. The authoritative RAM scene is
 * reconstructed after CPU safety, and unsafe fences suppress presentation. */
static int command_submit_targets(struct desktop *d, const struct ciuki_batch_record *records, unsigned count,
                           const void *payload, unsigned bytes, int video)
{
    unsigned targets=video ? 2 : 1;
    unsigned prefix=64+128*count+32*targets, padded=(bytes+7)&~7u, total=prefix+padded;
    if (!d->batch || !d->fence || d->recovering_fence || count>64 || total>CIUKI_BATCH_MAX_BYTES) return -EOPNOTSUPP;
    uint8_t *blob=calloc(1,total); if (!blob) return -ENOMEM;
    struct ciuki_batch_header *h=(void *)blob;
    *h=(struct ciuki_batch_header){CIUKI_BATCH_MAGIC,1,64,total,count,64,64+128*count,targets,prefix,padded,0,d->accel_generation,{0}};
    struct ciuki_batch_record *out=(void *)(blob+64);
    for (unsigned i=0;i<count;i++) {
        out[i]=records[i]; out[i].record_bytes=128;
        if (out[i].opcode!=CIUKI_CMD_SYNC && !out[i].dst) out[i].dst=1;
        if (out[i].data_bytes) out[i].data_offset+=prefix;
        if (out[i].clip_count) out[i].clip_offset+=prefix;
    }
    struct ciuki_batch_target target={.kind=CIUKI_TARGET_SCANOUT,.generation=d->accel_generation};
    memcpy(blob+h->targets_offset,&target,32);
    if (video) {
        target.kind=CIUKI_TARGET_VIDEO; target.handle=(uint32_t)d->display;
        target.reserved[0]=d->vram_epoch;
        memcpy(blob+h->targets_offset+32,&target,32);
    }
    if (bytes) memcpy(blob+prefix,payload,bytes);
    for (unsigned i=0;i<count;i++)
        if (records[i].opcode==CIUKI_CMD_WRITE && !(d->command_native&(1u<<CIUKI_CMD_WRITE)))
            d->frame_stats.replay_bytes+=(uint64_t)records[i].dw*records[i].dh*4u;
    struct ciuki_batch_reply reply={0};
    int timed=animation_timing(d) || d->workload_trace;
    uint64_t before=timed ? time_now(d) : 0;
    int e=d->batch(d->display,blob,total,&reply);
    int saved_errno=errno;
    uint64_t end=timed ? time_now(d) : 0;
    if (d->workload_trace) desk_trace_bytes(d,DT_BATCH,blob,total);
    DESK_TRACE(d,DT_BATCH_RESULT,e,reply.state,reply.completed,reply.first_uncompleted,reply.error,reply.admitted,reply.fence);
    animation_call(d,0x10001u,before,end); errno=saved_errno;
    free(blob);
    /* fx-picfreeze round 3: the refused record's opcode (+1) when the
     * reply names one (an admitted batch that stopped part way; a refusal
     * at admission publishes an empty reply, display_batch.c submit). */
    if (e<0) engine_note(d,DESK_ENGINE_OP_BATCH,reply.admitted && reply.first_uncompleted<count ?
                         records[reply.first_uncompleted].opcode+1u : 0u,e);
    if (reply.fence) {
        if (!(reply.flags&CIUKI_FENCE_CPU_SAFE)) d->recovering_fence=reply.fence;
        else {
            struct ciuki_batch_reply released;
            before=(animation_timing(d) || d->workload_trace) ? time_now(d) : 0;
            (void)d->fence(d->display,reply.fence,CIUKI_FENCE_RELEASE,0,&released);
            saved_errno=errno;
            end=timed ? time_now(d) : 0;
            animation_call(d,0x10002u,before,end); errno=saved_errno;
        }
    }
    return e;
}
static int command_submit(struct desktop *d, const struct ciuki_batch_record *records, unsigned count,
                           const void *payload, unsigned bytes)
{ return command_submit_targets(d,records,count,payload,bytes,0); }
/* Keep the frame's engine operations ordered. A CPU present is an access
 * boundary: retire the queued stream before it touches scanout. Each batch
 * retains its video targets and synchronizes once before returning. */
static int frame_flush(struct desktop *d)
{
    unsigned n=d->frame_command_count;
    if (!n) return 0;
    d->frame_command_count=d->frame_command_samples=0;
    int video=d->frame_command_video; d->frame_command_video=0;
    d->presents++; d->frame_stats.presents++;
    return command_submit_targets(d,d->frame_commands,n,NULL,0,video);
}
/* fx-deskaccel round 3: page flipping. While a flip frame is composed every
 * screen write goes to the page not shown: rows offset by flip_rows (page 1
 * in the off-screen rows, or 0 for page 0) and noted in flip_written; reads
 * of the screen read that page too (it was brought up to date first). */
static void flip_note(struct desktop *d, int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    if (d->flip_frame && !d->flip_raw)
        desk_damage_add(&d->flip_written,(struct desk_box){x,y,(int32_t)w,(int32_t)h},d->width,d->height);
}
/* RAM frame rows r (src) to absolute rows (dst) through the engine's WRITE:
 * the CPU present and the legacy FILL request reach visible rows only. */
static int flip_upload(struct desktop *d, const struct ciuki_rect *r)
{
    int e=frame_flush(d);
    if (e) return e;
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_WRITE,.rect=*r};
    uintptr_t at=(uintptr_t)d->pixels;
    q.write.pixels_lo=(uint32_t)at; q.write.pixels_hi=(uint32_t)((uint64_t)at>>32);
    q.write.stride=d->width*4u; q.write.source_width=d->width; q.write.source_height=d->height;
    e=accel_call(d,&q);
    return e<0 ? e : 0;
}
static int frame_accel(struct desktop *d, struct ciuki_accel_request *q)
{
    if (d->flip_frame && !d->flip_raw) {
        struct ciuki_rect *m=&q->rect;
        if (m->dst_y<(int32_t)d->height) { flip_note(d,m->dst_x,m->dst_y,m->width,m->height); m->dst_y+=d->flip_rows; }
        if (q->operation==CIUKI_ACCEL_COPY && m->src_y<(int32_t)d->height) m->src_y+=d->flip_rows;
        if (q->operation==CIUKI_ACCEL_FILL && d->flip_rows &&
            !(d->frame_queueing && (d->command_native&(1u<<CIUKI_CMD_FILL)))) {
            /* Solid RAM rows (present_box_raw): their pixels instead. */
            struct ciuki_rect w={m->dst_x,m->dst_y-d->flip_rows,m->dst_x,m->dst_y,m->width,m->height};
            return flip_upload(d,&w);
        }
    }
    unsigned op=q->operation==CIUKI_ACCEL_COPY ? CIUKI_CMD_COPY : CIUKI_CMD_FILL;
    if (!d->frame_queueing || !(d->command_native&(1u<<op))) {
        int e=frame_flush(d);
        if (e) return e;
        d->presents++; d->frame_stats.presents++;
        return accel_call(d,q);
    }
    uint64_t samples=(uint64_t)q->rect.width*q->rect.height;
    if (d->frame_command_count==64 || samples+d->frame_command_samples>CIUKI_BATCH_MAX_SAMPLES) {
        int e=frame_flush(d); if (e) return e;
    }
    struct ciuki_batch_record r={.opcode=(uint16_t)op,.dst=1,
        .dx=q->rect.dst_x,.dy=q->rect.dst_y,.dw=q->rect.width,.dh=q->rect.height};
    if (op==CIUKI_CMD_FILL) r.foreground=q->colour;
    else {
        r.src=1; r.sx=q->rect.src_x; r.sy=q->rect.src_y;
        if (r.sy>=(int)d->vram_first && d->vram_end>d->vram_first) {
            r.src=2; r.sy-=(int)d->vram_first; d->frame_command_video=1;
        }
    }
    /* fx-deskaccel: a banded move's staging rows, and (round 3) page 1 of
     * the page flip, are a video target too. */
    if (r.dy>=(int)d->vram_first && d->vram_end>d->vram_first) {
        r.dst=2; r.dy-=(int)d->vram_first; d->frame_command_video=1;
    }
    d->frame_commands[d->frame_command_count++]=r;
    d->frame_command_samples+=(unsigned)samples;
    return 0;
}
/* f2-96: one pointer on screen. CURSOR_SET hides the hardware cursor before
 * loading the shape (native cursor_set), so a loaded cursor is hidden
 * until the frame's MOVE and SHOW. */
static int pointer_load(struct desktop *d)
{
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_CURSOR_SET,.colour=0xffffff,.background=cursor_background()};
    const struct desk_pointer_image *p=pointer_image(d);
    struct desk_cursor_raster r=cursor_raster(d);
    if (p && image_argb(d,p)) {
        /* fx-t31-ui: the image's current frame, alpha and all. */
        unsigned f=pointer_image_frame(d,p);
        struct ciuki_batch_record record={.opcode=CIUKI_CMD_CURSOR_ARGB_SET,.dw=p->size,.dh=p->size,
            .origin_x=(int)p->hot_x[f],.origin_y=(int)p->hot_y[f],.stride=p->size*4,.data_bytes=p->size*p->size*4};
        int error=command_submit(d,&record,1,p->pixels+(size_t)f*p->size*p->size,record.data_bytes);
        if (!error) { d->hw_colour_cursor=1; d->hw_cursor=1; d->hw_cursor_shown=0; d->cursor_loaded=d->cursor_shape; d->cursor_dirty=1; }
        return error;
    }
    if (p && !image_raster(d,p,&r)) return -EOPNOTSUPP;
    if ((d->command_caps&CIUKI_CAP_CURSOR_ARGB) && r.width<=d->colour_cursor_width && r.height<=d->colour_cursor_height) {
        uint32_t *argb=calloc((size_t)r.width*r.height,4); if (!argb) return -ENOMEM;
        for (unsigned y=0;y<r.height;y++) for (unsigned x=0;x<r.width;x++) {
            uint32_t bit=0x80000000u>>x;
            if (r.mask[y]&bit) argb[y*r.width+x]=r.image[y]&bit ? 0xffffffffu : 0xff000000u|cursor_background();
            else if (r.shadow) argb[y*r.width+x]=(uint32_t)r.shadow[y*32+x]<<24;
        }
        struct ciuki_batch_record record={.opcode=CIUKI_CMD_CURSOR_ARGB_SET,.dw=r.width,.dh=r.height,
            .origin_x=(int)r.hot_x,.origin_y=(int)r.hot_y,.stride=r.width*4,.data_bytes=r.width*r.height*4};
        int error=command_submit(d,&record,1,argb,record.data_bytes); free(argb);
        if (!error) { d->hw_colour_cursor=1; d->hw_cursor=1; d->hw_cursor_shown=0; d->cursor_loaded=d->cursor_shape; d->cursor_dirty=1; }
        return error;
    }
    memcpy(q.cursor_mask,r.mask,sizeof(q.cursor_mask)); memcpy(q.cursor_image,r.image,sizeof(q.cursor_image));
    /* fx-t31-ui review: a shown legacy cursor (an animation frame, a hover
     * shape) is replaced and shown in one request; the scanout has no
     * software pointer then (never both pointers, f2-96). */
#ifdef CIUKI_CURSOR_SET_SHOW
    int replace=d->hw_cursor && d->hw_cursor_shown && !d->hw_colour_cursor;
    if (replace) {
        struct desk_box box=pointer_box(d);
        q.rect=(struct ciuki_rect){0,0,box.x,box.y,CIUKI_CURSOR_SET_SHOW,0};
    }
#else
    int replace=0;   /* an SDK sysroot older than the fx-t31-ui review ABI */
#endif
    int error=accel_call(d,&q);
    if (!error) { d->hw_colour_cursor=0; d->hw_cursor=1; d->hw_cursor_shown=replace; d->cursor_loaded=d->cursor_shape; d->cursor_dirty=1; }
    return error;
}
/* Hide a hardware cursor that no longer owns the pointer. A refusal other
 * than busy/stale means the engine is gone, and the kernel hides the cursor
 * whenever it stops or quarantines the engine (native stop/fault). */
static void pointer_hide(struct desktop *d)
{
    if (d->hw_cursor || !d->hw_cursor_shown) return;
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_CURSOR_SHOW,.colour=0};
    int error=d->hw_colour_cursor ? 0 : accel_call(d,&q);
    if (d->hw_colour_cursor) {
        struct ciuki_batch_record record={.opcode=CIUKI_CMD_CURSOR_SHOW};
        error=command_submit(d,&record,1,NULL,0);
    }
    if (d->recovering_fence) return;
    if (!error || !accel_retry(error)) d->hw_cursor_shown=0;
    else d->hw_cursor_retries++;
    d->cursor_dirty=1; /* draw the software pointer, or ask again next frame */
}
/* A cursor request failed for good: the software pointer takes over after
 * the hardware cursor is hidden; the engine is offered it again later. */
static void pointer_software(struct desktop *d, uint64_t now)
{
    d->hw_cursor=0; d->cursor_dirty=1; d->cursor_loaded=DESK_CURSOR_COUNT;
    d->hw_cursor_fallbacks++; d->hw_cursor_retry_ns=now+DESK_POINTER_RETRY_NS;
    pointer_hide(d);
}
/* f2-92: offscreen caches. Video memory below the scanout holds unchanged
 * surfaces; uploads go through the engine's host-to-screen write and each
 * use is an engine copy, after an exact comparison with the RAM frame. */
#define DESK_VRAM_MIN_W 64
#define DESK_VRAM_STEP_ROWS 16u /* about 64 KiB per idle turn at 1024 pixels */
#define DESK_VRAM_CHECK_NS 500000000ull
static void vram_free(struct desk_vram_entry *e)
{
    if (e->kind!=DESK_VRAM_HOLD) free(e->shadow);   /* a hold's rows are its own buffer */
    memset(e,0,sizeof(*e));
}
static int vram_query(struct desktop *d)
{
    d->vram_queries++;
    struct ciuki_accel_request epoch={.operation=CIUKI_ACCEL_CACHE_EPOCH};
    int current=accel_call(d,&epoch);
    if (current>=0 && (uint32_t)current!=d->vram_epoch) {
        for (unsigned i=0;i<DESK_VRAM_ENTRIES;i++) vram_free(&d->vram[i]);
        d->vram_first=d->vram_end=0; d->vram_epoch=(uint32_t)current;
        /* fx-deskaccel round 3: page 1 went with the off-screen rows; the
         * kernel showed row 0 before handing them over (fbdev.c
         * scanout_home_locked), which holds an older frame. */
        if (d->flip_front) {
            d->flip_front=0; d->scanout_valid=0;
            desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
        }
        d->flip_page=0; d->flip_behind.count=0;
        desk_damage_add(&d->flip_behind,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    }
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_OFFSCREEN};
    int rows=accel_call(d,&q);
    uint32_t first=rows>0 ? (uint32_t)rows&0xffffu : 0, end=rows>0 ? (uint32_t)rows>>16 : 0;
    if (end>first && first>=d->height) { d->vram_first=first; d->vram_end=end; }
    d->command_video_valid=0;
    if (end>first && first>=d->height && (d->command_caps&CIUKI_CAP_KEYED) &&
        (d->command_native&(1u<<CIUKI_CMD_WRITE))) {
        d->command_video_row=end-first-1; d->command_video_valid=1;
        d->vram_end=end-1; /* reserve one row, disjoint from legacy caches */
    }
    if (desk_accel_offscreen_reset) desk_accel_offscreen_reset(d);   /* fx-deskaccel */
    return rows;   /* fx-gldemo2: -EBUSY while another claim holds the engine */
}
static void vram_reset(struct desktop *d)
{
    for (unsigned i=0;i<DESK_VRAM_ENTRIES;i++) vram_free(&d->vram[i]);
    d->command_video_valid=0;
    d->vram_first=d->vram_end=0; d->vram_check_ns=d->vram_query_ns=0; d->vram_queries=d->vram_failures=0;
    if (d->accel && (d->accel_caps&1u)) vram_query(d);
}
void desk_accel_reset(struct desktop *d, uint32_t generation)
{
    /* img34 (T23 netlog): the first frame of every display generation, the
     * very first one included, is one full CPU present. Accelerated frames
     * never reach the kernel's present path, so without it the kernel never
     * saw a desktop frame: no Last Known Good completion, no pager start, no
     * entropy/DOS-image milestones, and the trial boot watchdog panicked a
     * working desktop after 300 s. */
    if (generation!=d->accel_generation) d->restore_cpu_frame=d->generation_frame=1;
    /* fx-picfreeze round 3: a new generation, an engine that came back or
     * the watchdog's reset start from a fresh engine: no quiet window
     * (engine_recover sets its own after calling this). */
    d->engine_quiet_ns=0;
    d->scanout_valid=0; d->move_damage.count=0;
    d->hw_cursor=0; d->cursor_dirty=1; d->copy_pending=0;
    /* f2-96: a new generation follows a stopped engine (fbdev_change_begin)
     * or a display lease (display_present), both of which hide the cursor. */
    if (generation!=d->accel_generation) d->hw_cursor_shown=0;
    /* fx-deskmotion2: a new display may have another driver: learn its markers again. */
    if (generation!=d->accel_generation) d->accel_markers=0;
    d->frame_marker=0; d->copy_marking=0;
    d->accel_generation=generation;
    command_query(d);
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_QUERY};
    int caps=accel_call(d,&q);
    d->accel_caps=caps>0 ? (uint32_t)caps : 0;
    /* fx-accellost: same generation, no cursor any more: ask the kernel to
     * hide it (a 3D quarantine can leave it enabled) instead of assuming. */
    if (!(d->accel_caps&2u) && !(d->command_caps&CIUKI_CAP_CURSOR_ARGB) && !accel_retry(caps)) pointer_hide(d);
    vram_reset(d);
    d->cursor_loaded=DESK_CURSOR_COUNT;
    if (pointer_capable(d) && !d->v3_cursor_id && !d->v3_cursor_hidden) (void)pointer_load(d);
    /* fx-animfluid round 5: a frame composed while concealed is presented, not composed again. */
    desk_damage_add(desk_reveal_presentable(d) ? &d->present_damage : &d->damage,
                    (struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},d->width,d->height);
}
void desk_cursor_motion(struct desktop *d)
{
    d->cursor_dirty=1;
}
static void ram_copy(struct desktop *d, const struct ciuki_rect *r)
{
    d->frame_stats.copy_bytes+=(uint64_t)r->width*r->height*DESK_COPY_BYTES_PX;
    for (uint32_t n=0; n<r->height; n++) {
        uint32_t y=r->dst_y>r->src_y ? r->height-1-n : n;
        memmove(d->pixels+((uint32_t)r->dst_y+y)*d->width+(uint32_t)r->dst_x,
                d->pixels+((uint32_t)r->src_y+y)*d->width+(uint32_t)r->src_x,r->width*4);
    }
}
static int frame_accel(struct desktop *d, struct ciuki_accel_request *q);
/* fx-deskmotion2: one move copy queued with CIUKI_ACCEL_COPY_MARK (abi.h),
 * after the frame's queued stream: the kernel returns the marker without
 * waiting for the engine (EXA exaMarkSync), or 0 when the copy completed
 * before the return. A kernel without the operation (-EINVAL) is never
 * asked again: the copy goes the synchronous way. */
static int marked_copy(struct desktop *d, struct ciuki_accel_request *q)
{
    int e=frame_flush(d);
    if (e) return e;
    struct ciuki_accel_request m=*q; m.operation=CIUKI_ACCEL_COPY_MARK;
    e=accel_call(d,&m);
    if (e==-EINVAL || e==-EOPNOTSUPP || e==-ENOSYS) { d->accel_markers=-1; return frame_accel(d,q); }
    d->presents++; d->frame_stats.presents++;
    if (e<0) return e;
    if (e>0) {
        if (!d->frame_marker) d->marker_start_ns=time_now(d);
        d->frame_marker=(uint32_t)e; d->accel_markers=1; d->frame_stats.marked_copies++;
        d->marker_px+=(uint64_t)q->rect.width*q->rect.height;
    }
    return 0;
}
/* fx-deskmotion2: EXA exaWaitSync before the frame's next access to the
 * screen (a CPU present, a batch, the hardware cursor) or its end: the
 * kernel's WaitMarker. A wait that found the engine still copying times it
 * (the engine rate of the page-flip decision). -1: the engine failed. */
static int marker_wait(struct desktop *d)
{
    uint32_t m=d->frame_marker;
    if (!m) return 0;
    d->frame_marker=0;
    uint64_t begin=time_now(d);
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_WAIT_MARKER,.colour=m};
    int e=accel_call(d,&q);
    uint64_t end=time_now(d);
    d->frame_stats.marker_wait_ns+=end-begin;
    if (e==-EINVAL || e==-EOPNOTSUPP || e==-ENOSYS) { d->accel_markers=-1; e=0; }   /* nothing to wait for there */
    else if (e>0 && desk_accel_engine_rate && d->marker_px && end>d->marker_start_ns)
        desk_accel_engine_rate(d,end-d->marker_start_ns,d->marker_px);
    d->marker_px=0;
    return e<0 ? -1 : 0;
}
static int screen_copy(struct desktop *d, const struct ciuki_rect *r)
{
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_COPY,.rect=*r};
    if (d->copy_marking && !d->flip_frame ? marked_copy(d,&q) : frame_accel(d,&q)) {
        if (engine_busy_refused(d)) return -1;   /* fx-gldemo2 */
        d->frame_stats.accel_fallback++;
        d->scanout_valid=0;
        d->restore_cpu_frame=1; d->engine_refused=1;   /* fx-picfreeze round 3: engine_failed's CPU frame */
        d->accel_caps=accel_query(d);
        if (!pointer_capable(d)) { d->hw_cursor=0; pointer_hide(d); } /* engine loss: hide, then software */
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},d->width,d->height);
        return -1;
    }
    d->frame_stats.accel_copies++;
    return 0;
}
static int region_cut(pixman_region32_t *region, struct desk_box b)
{
    if (b.w<=0 || b.h<=0) return 1;
    pixman_region32_t cut;
    pixman_region32_init_rect(&cut,b.x,b.y,(unsigned)b.w,(unsigned)b.h);
    int ok=pixman_region32_subtract(region,region,&cut);
    pixman_region32_fini(&cut);
    return ok;
}
/* Opaque frame interiors only; shadows and rounded corners still need
 * the retained surfaces below them. dx/dy translate a source clip into
 * destination coordinates. */
static int region_uncovered(struct desktop *d,pixman_region32_t *region,int index,int dx,int dy)
{
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (i==index || !desk_scene_visible(d,c) || !desk_layer_above(c,&d->clients[index]) ||
            (!c->internal && !c->collapsed && !c->pixels)) continue;
        struct desk_box f=c->frame; f.x+=dx;f.y+=dy;
        int radius=desk_theme->radius;
        if (!region_cut(region,(struct desk_box){f.x+radius+1,f.y,f.w-2*(radius+1),radius}) ||
            !region_cut(region,(struct desk_box){f.x,f.y+radius,f.w,f.h-radius})) return 0;
    }
    if(d->shell && desk_shell_occluders) {
        struct desk_box boxes[SH_OVERLAYS];unsigned n=desk_shell_occluders(d,boxes);
        for(unsigned i=0;i<n;i++) {
            struct desk_box b=boxes[i];b.x+=dx;b.y+=dy;
            if(!region_cut(region,b))return 0;
        }
    }
    {   /* G25: neither the SoundSentry flash nor the Magnifier panel may be carried or covered */
        struct desk_box access[2];unsigned n=desk_access_overlay ? desk_access_overlay(d,access) : 0;
        for(unsigned i=0;i<n;i++) {
            struct desk_box b=access[i];b.x+=dx;b.y+=dy;
            if(!region_cut(region,b))return 0;
        }
    }
    return 1;
}
static int copy_cut(pixman_region32_t *region,const struct ciuki_rect *r,struct desk_box b)
{
    struct desk_box source=b;source.x+=r->dst_x-r->src_x;source.y+=r->dst_y-r->src_y;
    return region_cut(region,b) && region_cut(region,source);
}
/* Everything a copy of window `index` may neither carry nor cover, in
 * destination coordinates; the copy also excludes each box translated to
 * its source (copy_cut). Order is irrelevant: the cuts are a set
 * difference. Returns the count, or -1 when no copy is allowed at all. */
#define DESK_COPY_OCCLUDERS (DESK_CLIENTS+SH_OVERLAYS+16)
static int copy_occluders(struct desktop *d,int index,struct desk_box *out)
{
    int n=0;
    if(d->pointer_trail_count) return -1;
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (i==index || !desk_scene_visible(d,c) || !desk_layer_above(c,&d->clients[index])) continue;
        /* A higher shadow is translucent: recompute it rather than moving
         * its old blend along with the window underneath. */
        out[n++]=desk_outer(c);
    }
    /* fx-15: everything scene() paints above the windows: the taskbar and
     * its overlays, the zoom/minimise outline, the Start orb, notifications.
     * A copy may neither carry those pixels away nor cover them. */
    if(d->geometry_outline) out[n++]=d->geometry_preview;
    if(d->v3_outline_window) out[n++]=d->v3_outline;
    for (unsigned k=0;d->animation.active && k<DESK_ANIM_TRAIL;k++) {
        struct desk_box a; uint32_t dark, light;
        if (desk_animation_outline(d,k,&a,&dark,&light)) out[n++]=a;
    }
    if(d->shell) {
        struct desk_box boxes[SH_OVERLAYS];unsigned count=desk_shell_occluders ? desk_shell_occluders(d,boxes) : 0;
        out[n++]=desk_taskbar(d);
        out[n++]=(struct desk_box){0,0,(int)d->width,DESK_TOPBAR};
        for(unsigned i=0;i<count;i++) {
            struct desk_box b=boxes[i];
            if(desk_theme->shadow_size) { b.x-=6;b.y-=6;b.w+=12;b.h+=12; }
            out[n++]=b;
        }
        struct desk_box access[2];unsigned access_n=desk_access_overlay ? desk_access_overlay(d,access) : 0;
        for(unsigned i=0;i<access_n;i++) out[n++]=access[i];
        if(d->sh.dnd.active && d->sh.dnd.image.w) out[n++]=d->sh.dnd.image;
        out[n++]=desk_start_bounds(d);
        struct desk_box notice=desk_shell_notification_bounds ? desk_shell_notification_bounds(d) : (struct desk_box){0};
        if(notice.w>0) out[n++]=notice;
    }
    return n;
}
/* clip (optional): the caller's own intersection, applied before the cuts.
 * (R-cuts)&clip equals (R&clip)-cuts, and pixman's banded form is
 * canonical, so the result is the same region (fx-t23desk: scroll_plan). */
static int copy_region_boxes(pixman_region32_t *region,const struct ciuki_rect *r,const struct desk_box *cuts,int n,
                             const pixman_region32_t *clip)
{
    pixman_region32_init_rect(region,r->dst_x,r->dst_y,r->width,r->height);
    if(n<0) {pixman_region32_clear(region);return 0;}
    if(clip && (!pixman_region32_intersect(region,region,clip) || !pixman_region32_not_empty(region))) {
        pixman_region32_clear(region);return 0;
    }
    for (int k=0;k<n;k++) if (!copy_cut(region,r,cuts[k])) { pixman_region32_clear(region);return 0; }
    return pixman_region32_not_empty(region);
}
static int copy_region(struct desktop *d,pixman_region32_t *region,const struct ciuki_rect *r,int index)
{
    static struct desk_box cuts[DESK_COPY_OCCLUDERS+2];
    int n=copy_occluders(d,index,cuts);
    /* fx-animoff: a motion's window image is drawn over every window: the
     * copy neither carries its pixels (its place now, at the source) nor
     * covers them (its next place), as for the bands and any window above
     * (copy_cut: at the destination and at the translated source). Those
     * pixels are left in the move's own damage and composed with the
     * frame, the image drawn over them. fx-animfluid round 2 dropped the
     * whole copy instead whenever either end met the image, and the moved
     * window was composed at both places during another window's motion
     * (445,002 px, 45 ms for a 766x545 window). */
    if (n>=0 && d->animation.active && d->animation.sprite.img) {
        struct desk_box nb;
        if (d->animation.sprite.shown.w>0 && d->animation.sprite.shown.h>0) cuts[n++]=d->animation.sprite.shown;
        if (sprite_area(d,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&nb)) cuts[n++]=nb;
    }
    return copy_region_boxes(region,r,cuts,n,NULL);
}
/* ---- fx-glwindow: GPU-owned window regions (DRI1 drawables) ----
 * The visible part of a client's GPU region, in screen pixels: the region
 * minus everything a window copy may neither carry nor cover (windows above
 * with their shadows, the taskbar, menus, notifications, outlines, the
 * Start orb, accessibility overlays) and minus a software pointer, whose
 * save-under is RAM. X.Org gives DRI1 the window's clipList the same way:
 * what the window shows of itself after every sibling above. Nothing is
 * visible while the region is not swapping yet, the window is hidden,
 * minimised, collapsed or scaled, a screen saver or text recovery owns the
 * screen, or the flip page 1 is shown (the GPU writes page 0). */
static void gpu_visible(struct desktop *d, int i, struct ciuki_present_drawable *r)
{
    static struct desk_box cuts[DESK_COPY_OCCLUDERS];
    struct desk_client *c=&d->clients[i];
    struct desk_box content=desk_content(c);
    *r=(struct ciuki_present_drawable){.version=CIUKI_DRAWABLE_VERSION,.size=sizeof(*r),
        .x=content.x+c->gpu_box.x,.y=content.y+c->gpu_box.y,
        .width=(uint32_t)c->gpu_box.w,.height=(uint32_t)c->gpu_box.h};
    if (c->gpu_state!=2 || !desk_scene_visible(d,c) || c->collapsed || c->minimized || c->closing ||
        d->saver_active || d->monitor_off || (d->v3_lease_state && !d->v3_lease_composed) || d->flip_front ||
        d->display_recovery_state==CIUKI_DISPLAY_RECOVERY_TEXT || (uint32_t)content.w!=c->info.width) return;
    struct desk_box view;
    if (!desk_intersect((struct desk_box){r->x,r->y,c->gpu_box.w,c->gpu_box.h},content,&view) ||
        !desk_intersect(view,(struct desk_box){0,0,(int)d->width,(int)d->height},&view)) return;
    int n=copy_occluders(d,i,cuts);
    if (n<0) return;
    pixman_region32_t region;
    pixman_region32_init_rect(&region,view.x,view.y,(unsigned)view.w,(unsigned)view.h);
    int ok=1;
    for (int k=0;k<n && ok;k++) ok=region_cut(&region,cuts[k]);
    if (ok && !d->hw_cursor && !d->hw_cursor_shown) ok=region_cut(&region,pointer_box(d));
    int count=0; const pixman_box32_t *b=pixman_region32_rectangles(&region,&count);
    /* More boxes than the drawable holds: the region is withheld (frozen)
     * until it is simpler; the desktop keeps presenting it from RAM. */
    if (ok && count>0 && count<=(int)CIUKI_DRAWABLE_BOXES) {
        for (int k=0;k<count;k++) r->boxes[k]=(struct ciuki_drawable_box){b[k].x1,b[k].y1,b[k].x2,b[k].y2};
        r->count=(uint32_t)count;
    }
    pixman_region32_fini(&region);
}
int desk_gpu_publish(struct desktop *d, int i, int force)
{
    struct desk_client *c=&d->clients[i];
    if (!c->gpu_state || !c->gpu_published || !d->drawable) return -EINVAL;
    struct ciuki_present_drawable r;
    gpu_visible(d,i,&r);
    struct ciuki_present_drawable *old=c->gpu_published;
    uint32_t generation=d->accel_generation;
    if (!force && c->gpu_handle && generation==c->gpu_generation && old->x==r.x && old->y==r.y &&
        old->width==r.width && old->height==r.height && old->count==r.count &&
        !memcmp(old->boxes,r.boxes,r.count*sizeof(r.boxes[0]))) return 0;
    struct ciuki_w32_display_args a={.header={1,sizeof(a),W32_DISPLAY,0},.action=W32_DISPLAY_DRAWABLE,
        .pid=c->pid,.token=c->gpu_handle,.generation=generation};
    int e=generation ? d->drawable(d,&a,&r) : -ENODEV;
    d->gpu_publishes++;
    if (e) { d->gpu_publish_errors++; return e; }
    int regenerated=c->gpu_handle && generation!=c->gpu_generation;
    c->gpu_handle=a.token; c->gpu_generation=generation;
    r.stamp=a.count; *old=r;
    /* A mode change: the client learns the new framebuffer generation. */
    if (regenerated) desk_gpu_window_regenerated(d,i);
    return 0;
}
/* The desktop's client.c overrides this; toolkit-only programs keep the no-op. */
__attribute__((weak)) void desk_gpu_window_regenerated(struct desktop *d, int i) { (void)d; (void)i; }
void desk_gpu_publish_all(struct desktop *d)
{
    if (!d->gpu_windows) return;
    for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (!c->gpu_state) continue;
        int e=desk_gpu_publish(d,i,0);
        /* The drawable is gone (a refused update cannot leave stale boxes
         * in the kernel): the region returns to RAM composition. */
        if (e && e!=-ENODEV) desk_gpu_release(d,i,"publish");
    }
}
void desk_gpu_release(struct desktop *d, int i, const char *why)
{
    struct desk_client *c=&d->clients[i];
    if (c->gpu_handle && d->drawable) {
        struct ciuki_w32_display_args a={.header={1,sizeof(a),W32_DISPLAY,0},.action=W32_DISPLAY_DRAWABLE,
            .pid=c->pid,.token=c->gpu_handle,.first=CIUKI_DRAWABLE_DESTROY};
        (void)d->drawable(d,&a,NULL);
    }
    /* The boxes the GPU owned are RAM-composed again. */
    if (c->gpu_published) for (unsigned k=0;k<c->gpu_published->count && k<CIUKI_DRAWABLE_BOXES;k++) {
        struct ciuki_drawable_box b=c->gpu_published->boxes[k];
        desk_damage_add(&d->damage,(struct desk_box){b.x1,b.y1,b.x2-b.x1,b.y2-b.y1},d->width,d->height);
    }
    if (c->gpu_state && d->gpu_windows) d->gpu_windows--;
    if (c->gpu_state) fprintf(stderr,"[desktop] gpu_window=release pid=%u handle=%u reason=%s\n",c->pid,c->gpu_handle,why);
    free(c->gpu_published);
    c->gpu_published=NULL; c->gpu_state=0; c->gpu_handle=c->gpu_generation=0; c->gpu_box=(struct desk_box){0};
}
/* The screen pixels the GPU owns now: never presented from RAM. */
static int gpu_owned(const struct desktop *d, pixman_region32_t *out)
{
    pixman_region32_init(out);
    int any=0;
    for (int i=0;d->gpu_windows && i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (c->gpu_state!=2 || !c->gpu_published) continue;
        for (unsigned k=0;k<c->gpu_published->count && k<CIUKI_DRAWABLE_BOXES;k++) {
            struct ciuki_drawable_box b=c->gpu_published->boxes[k];
            pixman_region32_union_rect(out,out,b.x1,b.y1,(unsigned)(b.x2-b.x1),(unsigned)(b.y2-b.y1));
            any=1;
        }
    }
    return any;
}
/* Banded regions are sorted top-to-bottom, left-to-right. Reverse them
 * when moving down/right so no rectangle overwrites another one's source. */
static int copy_each(struct desktop *d,const pixman_region32_t *region,const struct ciuki_rect *copy,int engine)
{
    int n;const pixman_box32_t *boxes=pixman_region32_rectangles(region,&n);
    int down=copy->dst_y>copy->src_y, right=copy->dst_x>copy->src_x;
    for (int done=0;done<n;) {
        int first=down ? n-done-1 : done, last=first+1;
        if (down) { while (first && boxes[first-1].y1==boxes[last-1].y1) first--; }
        else { while (last<n && boxes[last].y1==boxes[first].y1) last++; }
        for (int k=first;k<last;k++) {
            struct desk_box b=box_region(boxes[right ? last-1-(k-first) : k]);
            struct ciuki_rect r={b.x+copy->src_x-copy->dst_x,b.y+copy->src_y-copy->dst_y,
                b.x,b.y,(uint32_t)b.w,(uint32_t)b.h};
            if (engine) { if (screen_copy(d,&r)) return -1; }
            else ram_copy(d,&r);
        }
        done+=last-first;
    }
    return 0;
}
/* The shell background is the cached image itself; a window has its own
 * shadow (the masked client pixels that were uploaded). */
static const uint32_t *vram_source(struct desktop *d, const struct desk_vram_entry *e, uint32_t *stride)
{
    if (e->kind==DESK_VRAM_BACKGROUND) {
        if (!d->shell || !d->sh.background || !d->sh.background_valid || e->serial!=d->sh.background_serial ||
            e->width!=d->width || e->height!=d->height) return NULL;
        *stride=d->width; return d->sh.background;
    }
    if (e->kind==DESK_VRAM_HOLD) {   /* fx-deskopen */
        const struct desk_hold *h=&d->animation.hold;
        if (!h->next || !h->vram_slot || &d->vram[h->vram_slot]!=e) return NULL;
        *stride=d->width; return h->next+(size_t)h->box.y*d->width+(size_t)h->box.x;
    }
    *stride=e->width; return e->shadow;
}
void desk_box_list_add(struct desk_box *list, unsigned *count, struct desk_box b)
{
    if (b.w<=0 || b.h<=0) return;
    for (int joined=1;joined;) {   /* a union may now touch another box: join until none does */
        joined=0;
        for (unsigned i=0;i<*count;i++) {
            struct desk_box o=list[i];
            if (b.x>o.x+o.w || o.x>b.x+b.w || b.y>o.y+o.h || o.y>b.y+b.h) continue;
            int32_t x0=b.x<o.x ? b.x : o.x, y0=b.y<o.y ? b.y : o.y;
            int32_t x1=b.x+b.w>o.x+o.w ? b.x+b.w : o.x+o.w, y1=b.y+b.h>o.y+o.h ? b.y+b.h : o.y+o.h;
            b=(struct desk_box){x0,y0,x1-x0,y1-y0};
            list[i]=list[--*count]; joined=1; break;
        }
    }
    if (*count<DESK_DIRTY_BOXES) { list[(*count)++]=b; return; }
    struct desk_box *o=&list[DESK_DIRTY_BOXES-1];
    int32_t x0=b.x<o->x ? b.x : o->x, y0=b.y<o->y ? b.y : o->y;
    int32_t x1=b.x+b.w>o->x+o->w ? b.x+b.w : o->x+o->w, y1=b.y+b.h>o->y+o->h ? b.y+b.h : o->y+o->h;
    *o=(struct desk_box){x0,y0,x1-x0,y1-y0};
}
/* fx-deskselect: background pixels an icon repaint changed and the engine
 * has not written again (desk_accel_cache_step): the RAM image a cached
 * row is compared with is already the new one, so those pixels are not
 * served. A span (x, w) of row y; w 0: anywhere on the row. */
static int vram_background_stale(const struct desk_vram_entry *e, int32_t y, int32_t x, int32_t w)
{
    if (e->kind!=DESK_VRAM_BACKGROUND) return 0;
    for (unsigned i=0;i<e->stale_boxes;i++) {
        const struct desk_box *b=&e->stale_box[i];
        if (y>=b->y && y<b->y+b->h && (!w || (x<b->x+b->w && b->x<x+w))) return 1;
    }
    return 0;
}
/* A cached window: an ordinary, unscaled application surface whose composed
 * content is exactly its pixels without the X byte (client_rows). */
static int vram_window_ok(const struct desktop *d, const struct desk_client *c)
{
    if(desk_web_client(c)) return 0;
    struct desk_box b=desk_content(c);
    return desk_scene_visible(d,c) && !desk_client_erased(c) && !c->collapsed && !c->internal && c->pixels &&
        (c->v3_style&3)!=DESK_V3_POPUP && !c->gfx_width && !c->gfx_height &&
        b.w==(int)c->info.width && b.h==(int)c->info.height && b.w>=DESK_VRAM_MIN_W && b.h>0 &&
        (uint32_t)b.w<=d->width;
}
/* Row y of box b served by one cache: entry index, source x and row. */
static int vram_lookup(struct desktop *d, struct desk_box b, int y, int32_t *sx, int32_t *sy)
{
    if (!d->vram_end || b.w<DESK_VRAM_MIN_W) return -1;
    const uint32_t *row=d->pixels+(size_t)y*d->width+b.x;
    for (int i=0;i<DESK_VRAM_ENTRIES;i++) {
        struct desk_vram_entry *e=&d->vram[i];
        uint32_t stride; const uint32_t *src;
        if (!e->valid || !(src=vram_source(d,e,&stride))) continue;
        int32_t ox=0, oy=0;
        if (e->kind==DESK_VRAM_WINDOW) {
            const struct desk_client *c=&d->clients[e->client];
            if (!vram_window_ok(d,c) || c->info.width!=e->width || c->info.height!=e->height) continue;
            struct desk_box cb=desk_content(c);
            ox=cb.x; oy=cb.y;
        }
        if (e->kind==DESK_VRAM_HOLD) { ox=d->animation.hold.box.x; oy=d->animation.hold.box.y; }
        if (y<oy || y>=oy+(int)e->height || b.x<ox || b.x+b.w>ox+(int)e->width) continue;
        if (e->kind==DESK_VRAM_HOLD && !d->animation.hold.clean[y-oy]) continue;
        if (vram_background_stale(e,y-oy,b.x-ox,b.w)) continue;   /* fx-deskselect */
        if (memcmp(row,src+(size_t)(y-oy)*stride+(b.x-ox),(size_t)b.w*4)) continue;
        *sx=b.x-ox; *sy=(int32_t)e->row+(y-oy);
        return i;
    }
    return -1;
}
static int vram_written(struct desktop *, int);
static int vram_write(struct desktop *d, const uint32_t *src, uint32_t stride, uint32_t width, uint32_t height,
                      uint32_t first, uint32_t rows, uint32_t dst_row)
{
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_WRITE,
        .rect={0,(int32_t)first,0,(int32_t)dst_row,width,rows}};
    uintptr_t at=(uintptr_t)src;
    q.write.pixels_lo=(uint32_t)at; q.write.pixels_hi=(uint32_t)((uint64_t)at>>32);
    q.write.stride=stride*4u; q.write.source_width=width; q.write.source_height=height;
    return vram_written(d,accel_call(d,&q));
}
/* The answer of an upload request (vram_write, vram_background_boxes). */
static int vram_written(struct desktop *d, int e)
{
    /* fx-gldemo2: refused because another claim holds the engine (a
     * windowed 3D client's): no failure, the rows wait for a later idle
     * turn. Counted as failures, three refusals beside Graphics Demo ended
     * the caches for the session. */
    if (e==-EBUSY) return -EBUSY;
    if (e) {
        /* Three failed uploads in a row end the caches until the next
         * accelerator reset; a quarantine also clears the capability. */
        d->stats.accel_fallback++;
        if (++d->vram_failures>=3) {
            for (unsigned i=0;i<DESK_VRAM_ENTRIES;i++) vram_free(&d->vram[i]);
            d->vram_first=d->vram_end=0;
        }
        return -1;
    }
    d->vram_failures=0; d->stats.accel_writes++;
    return 0;
}
/* Upload the next rows of an entry; a changed source restarts it. */
static int vram_upload(struct desktop *d, struct desk_vram_entry *e)
{
    uint32_t stride; const uint32_t *src=vram_source(d,e,&stride);
    if (!src) { e->valid=0; e->uploaded=0; e->stale_boxes=0; return 0; }
    uint32_t rows=e->height-e->uploaded;
    if (rows>DESK_VRAM_STEP_ROWS) rows=DESK_VRAM_STEP_ROWS;
    int w=vram_write(d,src+(size_t)e->uploaded*stride,stride,e->width,rows,0,rows,e->row+e->uploaded);
    if (w) {
        if (e->kind && w!=-EBUSY) { e->valid=0; e->uploaded=0; e->stale_boxes=0; }   /* fx-gldemo2: a busy engine keeps the rows uploaded */
        return 0;
    }
    e->uploaded+=rows;
    e->valid=e->uploaded==e->height;
    return !e->valid;
}
/* fx-deskselect: the background boxes an icon repaint changed, written
 * again: one engine request per idle turn of at most the pixels of the
 * upload's step above (DESK_VRAM_STEP_ROWS whole rows). Returns 1 while
 * boxes remain. */
static int vram_background_boxes(struct desktop *d, struct desk_vram_entry *e)
{
    uint32_t stride; const uint32_t *src=vram_source(d,e,&stride);
    if (!src) { e->valid=0; e->uploaded=0; e->stale_boxes=0; return 0; }
    struct desk_box *b=&e->stale_box[0];
    uint32_t rows=DESK_VRAM_STEP_ROWS*e->width/(uint32_t)b->w;
    if (rows>(uint32_t)b->h) rows=(uint32_t)b->h;
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_WRITE,
        .rect={b->x,b->y,b->x,(int32_t)e->row+b->y,(uint32_t)b->w,rows}};
    uintptr_t at=(uintptr_t)src;
    q.write.pixels_lo=(uint32_t)at; q.write.pixels_hi=(uint32_t)((uint64_t)at>>32);
    q.write.stride=stride*4u; q.write.source_width=e->width; q.write.source_height=e->height;
    int w=vram_written(d,accel_call(d,&q));
    if (w) {
        if (w!=-EBUSY) { e->valid=0; e->uploaded=0; e->stale_boxes=0; }
        return 0;
    }
    b->y+=(int32_t)rows; b->h-=(int32_t)rows;
    if (b->h<=0) *b=e->stale_box[--e->stale_boxes];
    return e->stale_boxes!=0;
}
/* fx-t23desk: window caches follow client damage, as X.Org's offscreen
 * pixmap cache follows writes; nothing re-reads an unchanged window. Before,
 * every DESK_VRAM_CHECK_NS the UI thread converted and compared every cached
 * window in full (two 760x520 windows: about 8.7 MB of memory traffic, some
 * 20 ms of a Pentium III, twice a second) and re-uploaded a changed window
 * from its first row. Now client damage marks rows, each idle turn compares
 * at most DESK_VRAM_CHECK_PX pixels of them and only rows that differ are
 * uploaded again. A row compared late is harmless: vram_lookup serves a
 * row only after an exact comparison with the composed RAM frame. The turn
 * budget is DESK_VRAM_CHECK_PX pixels (about 2.6 ms of the trial machine at
 * 16 bytes of memory traffic per pixel), at least one row. */
#define DESK_VRAM_CHECK_PX 65536u
static void range_add(uint32_t *first, uint32_t *end, uint32_t a, uint32_t b)
{
    if (a>=b) return;
    if (*first>=*end) { *first=a; *end=b; return; }
    if (a<*first) *first=a;
    if (b>*end) *end=b;
}
static void vram_client_changed(struct desktop *d, int index, struct desk_box box)
{
    const struct desk_client *c=&d->clients[index];
    struct desk_box content=desk_content(c);
    for (int k=1;k<DESK_VRAM_ENTRIES;k++) {
        struct desk_vram_entry *e=&d->vram[k];
        if (e->kind!=DESK_VRAM_WINDOW || e->client!=index || box.w<=0 || box.h<=0) continue;
        int64_t first=(int64_t)box.y-content.y, end=first+box.h;
        int64_t left=(int64_t)box.x-content.x, right=left+box.w;
        if (first<0) first=0;
        if (end>(int64_t)e->height) end=e->height;
        if (left<0) left=0;
        if (right>(int64_t)e->width) right=e->width;
        if (first>=end || left>=right) continue;
        if (e->check_first>=e->check_end) { e->check_left=(uint32_t)left; e->check_right=(uint32_t)right; }
        else {
            if ((uint32_t)left<e->check_left) e->check_left=(uint32_t)left;
            if ((uint32_t)right>e->check_right) e->check_right=(uint32_t)right;
        }
        range_add(&e->check_first,&e->check_end,(uint32_t)first,(uint32_t)end);
    }
}
static int vram_window_step(struct desktop *d, struct desk_vram_entry *e, uint64_t now)
{
    const struct desk_client *c=&d->clients[e->client];
    if (!vram_window_ok(d,c) || c->info.width!=e->width || c->info.height!=e->height || c->pixels!=e->source)
        return 0; /* vram_check replaces or frees it */
    uint32_t w=e->width;
    if (e->check_first<e->check_end) {
        uint32_t left=e->check_left, right=e->check_right>w ? w : e->check_right;
        uint32_t span=right>left ? right-left : 0, budget=span ? DESK_VRAM_CHECK_PX/span : 1;
        uint32_t end=e->check_first+(budget ? budget : 1); int changed=0;
        if (end>e->check_end) end=e->check_end;
        for (uint32_t y=e->check_first;y<end && span;y++) {
            uint32_t *dst=e->shadow+(size_t)y*w; const uint32_t *src=c->pixels+(size_t)y*w;
            uint32_t x=left;
            while (x<right && (src[x]&0xffffffu)==dst[x]) x++;
            if (x<right) { xrgb_row(dst+x,src+x,(int)(right-x)); range_add(&e->stale_first,&e->stale_end,y,y+1); changed=1; }
        }
        d->stats.cache_check_px+=(uint64_t)(end-e->check_first)*span;
        e->check_first=end;
        if (e->check_first>=e->check_end) e->check_first=e->check_end=0;
        if (changed) { e->valid=0; e->dirty_ns=now; }
        return 1;
    }
    if (e->stale_first<e->stale_end) {
        /* Content still changing waits, as before, so a busy window is
         * not uploaded over and over. */
        if (e->dirty_ns+DESK_VRAM_CHECK_NS>now) return 0;
        uint32_t rows=e->stale_end-e->stale_first;
        if (rows>DESK_VRAM_STEP_ROWS) rows=DESK_VRAM_STEP_ROWS;
        if (vram_write(d,e->shadow+(size_t)e->stale_first*w,w,w,rows,0,rows,e->row+e->stale_first)) {
            e->valid=0; return 0;
        }
        e->stale_first+=rows;
        if (e->stale_first>=e->stale_end) e->stale_first=e->stale_end=0;
        e->valid=e->stale_first>=e->stale_end && e->check_first>=e->check_end;
        return !e->valid;
    }
    e->valid=1;
    return 0;
}
static void vram_check(struct desktop *, uint64_t, uint32_t);
static void flip_reset(struct desktop *);
static void flip_behind_all(struct desktop *);
static int flip_land(struct desktop *, uint64_t);
static int prestage_step(struct desktop *d);   /* fx-anim3d round 3 */
/* fx-anim3d round 3 (anim3d.h): the 3D device closed outside an idle turn
 * (a motion the 3D engine does not carry closed the resident strips'
 * device): the rows are back as a new cache epoch, learnt now, before the
 * caller chooses the hold. */
void desk_accel_rows_back(struct desktop *d)
{
    if (d->accel && (d->accel_caps&1u)) vram_query(d);
}
/* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1, anim3d.h): the
 * off-screen rows the 2D path needs while `candidate`, a maximised window
 * whose strips the desktop's 3D client keeps resident, is on the screen,
 * computed from the caches this file and accel_backend.c place, as X.Org
 * gives EXA the video memory its DRI buffers leave (xf86-video-savage 2.3.9
 * savage_accel.c SavageInitAccel; X takes a constant 2 MiB, here the real
 * need):
 * - the window caches vram_check places (DESK_VRAM_ENTRIES - 1 slots,
 *   front-most windows first), each its surface's rows, except the
 *   candidate's own: the strips are its image, and its surface cache, at
 *   its size, would take most of what the strips leave;
 * - not the wallpaper's locked screen of rows: a maximised window covers
 *   the work area, so no wallpaper pixel is on the screen while the
 *   strips are resident (the close or minimise that uncovers it stages the
 *   scene in RAM and presents it as rows);
 * - a banded move's staging (accel_backend.c band_area: 2 k rows for a move
 *   of k rows; the first move's timed copy, desk_accel_flip_wanted, asks
 *   2 x DESK_ACCEL_CALIBRATE_ROWS = 128, the most any move asks below that);
 * - the keyed WRITE command row vram_query reserves.
 * Page 1 (a flip, a whole screen of rows) is no part of it: a move that
 * wants it evicts the device (present_move). */
#define DESK_KEEP_STAGING_ROWS 128u   /* accel_backend.h: 2 x DESK_ACCEL_CALIBRATE_ROWS */
uint32_t desk_accel_keep_rows(const struct desktop *d, int candidate)
{
    if (!d->accel || !(d->accel_caps&1u) || !d->pixels || !d->height) return 0;
    uint32_t rows=DESK_KEEP_STAGING_ROWS;
    if ((d->command_caps&CIUKI_CAP_KEYED) && (d->command_native&(1u<<CIUKI_CMD_WRITE))) rows++;
    int seen=0; uint64_t last=UINT64_MAX;
    while (seen<DESK_VRAM_ENTRIES-1) {
        int best=-1;
        for (int i=0;i<DESK_CLIENTS;i++) if (vram_window_ok(d,&d->clients[i]) && d->clients[i].order<last &&
            (best<0 || d->clients[i].order>d->clients[best].order)) best=i;
        if (best<0) break;
        last=d->clients[best].order; seen++;
        if (best!=candidate) rows+=d->clients[best].info.height;
    }
    return rows;
}
int desk_accel_cache_step(struct desktop *d, uint64_t now)
{
    /* A motion/hold owns its preparation and completion phases. An idle
     * service turn must neither fence its queued frame early nor spend its
     * spare time recreating a cache borrowed by the hold. */
    if (d->animation.active || d->animation.hold.active) return 0;
    /* fx-anim3d round 3: a 3D frame or load left work queued (the claim
     * parked): it completes before any request below touches the engine. */
    (void)desk_anim3d_fence(d);
    /* A busy first answer (the kernel's write self-test needs the display)
     * is asked again twice, 2 s apart; none at all is final. */
    if (d->accel && (d->accel_caps&1u) && !d->vram_end && d->vram_queries && d->vram_queries<3 &&
        now>=d->vram_query_ns) { d->vram_query_ns=now+2000000000ull; vram_query(d); }
    /* fx-deskaccel round 3: moves stopped: page 0 is shown again; page 1's
     * area returns to the caches after a few idle seconds. */
    if (d->flip_front && now>=d->flip_land_ns) { if (flip_land(d,now)) flip_reset(d); return 1; }
    if (d->flip_page && !d->flip_front && now>=d->flip_release_ns && desk_accel_page) {
        (void)desk_accel_page(d,0); d->flip_page=0; flip_behind_all(d);
    }
    if (desk_accel_idle && d->pixels) {
        /* fx-deskaccel: recompose RAM rows an engine move left older than
         * the scanout, one bounded slice per idle turn. */
        struct desk_box slice;
        if (desk_accel_idle(d,now,&slice)) { render_cache_prepare(d); scene(d,slice); return 1; }
    }
    /* fx-picfreeze round 3: no engine work while a refused engine's quiet
     * window runs (engine_recover); the caches are rebuilt after it. */
    if (d->engine_quiet_ns && now<d->engine_quiet_ns) return 0;
    /* fx-anim3d: this machine's 3D rate, measured once before a large close
     * depends on it (anim3d.c desk_anim3d_idle); while its device is open
     * the off-screen rows are the 3D heap: no cache step below. Once it
     * closed the device, the rows came back as a new cache (its epoch):
     * learnt now, not at the next frame, so the idle turns rebuild it. */
    int gpu_idle=desk_anim3d_idle(d,now);
    if (gpu_idle==2 && d->accel && (d->accel_caps&1u)) vram_query(d);
    if (gpu_idle) return 1;
    /* fx-anim3d round 3: the scene behind the focused large window, ahead. */
    if (prestage_step(d)) return 1;
    if (anim_pool_warm(d)) return 1;   /* fx-uiperf round 2 */
    /* fx-uiperf round 2 (lead decision D1): the retrace anchor a motion's
     * first frames need (accel_backend.c desk_accel_prepare_timing: once
     * anchored it returns at once) is taken in an idle turn; the click's turn
     * waited up to a refresh for it (host model, deskaccel animhw2 32 bpp:
     * 10.1 ms of a 22.8 ms click turn). The click still anchors when no idle
     * turn came before it. */
    if (desk_accel_prepare_timing && d->frame_valid && d->scanout_valid && !d->v3_lease_state && desk_animations_enabled(d))
        desk_accel_prepare_timing(d);
    if (!d->accel || !(d->accel_caps&1u) || d->vram_end<=d->vram_first || !d->pixels) return 0;
    uint32_t next=d->vram_first;
    /* The background needs one full screen of rows; stale serials restart.
     * fx-deskaccel: with the EXA off-screen manager its rows are a locked area. */
    struct desk_vram_entry *bg=&d->vram[0];
    uint32_t bg_row=next;
    if (desk_accel_place && d->shell && d->sh.background && d->sh.background_valid)
        bg_row=desk_accel_place(d,0,d->height,bg->kind==DESK_VRAM_BACKGROUND);
    if (d->shell && d->sh.background && d->sh.background_valid && bg_row!=UINT32_MAX &&
        (desk_accel_place || d->vram_end-next>=d->height)) {
        struct desk_shell *s=&d->sh;
        if (bg->kind==DESK_VRAM_BACKGROUND && bg->serial!=s->background_serial && bg->row==bg_row &&
            bg->width==d->width && bg->height==d->height && bg->serial==s->background_dirty_base &&
            s->background_dirty_count) {
            /* fx-deskselect: only icons were repainted in place since this
             * copy's serial (a selection, a focus move): their boxes are
             * written again; the rest of the copy stays. Before, every icon
             * a rubber band or Ctrl+click marked restarted the whole
             * screen's upload (768 rows, 48 idle turns on the T23). */
            for (unsigned i=0;i<s->background_dirty_count;i++) {
                struct desk_box b;
                if (desk_intersect(s->background_dirty[i],(struct desk_box){0,0,(int)d->width,(int)d->height},&b))
                    desk_box_list_add(bg->stale_box,&bg->stale_boxes,b);
            }
            bg->serial=s->background_serial;
            s->background_dirty_count=0;
        } else if (bg->kind!=DESK_VRAM_BACKGROUND || bg->serial!=s->background_serial || bg->row!=bg_row) {
            vram_free(bg);
            *bg=(struct desk_vram_entry){.kind=DESK_VRAM_BACKGROUND,.row=bg_row,.width=d->width,
                .height=d->height,.serial=s->background_serial};
            s->background_dirty_count=0;   /* the new copy has every change */
        }
        next+=d->height;
        if (!bg->valid) return vram_upload(d,bg);
        if (bg->stale_boxes) return vram_background_boxes(d,bg);
    } else if (bg->kind) vram_free(bg);
    /* Windows, front-most first, while they fit; placement is reviewed at
     * most twice a second (no pixel is read there), contents by damage. */
    if (now>=d->vram_check_ns) vram_check(d,now,next);
    for (int i=1;i<DESK_VRAM_ENTRIES;i++)
        if (d->vram[i].kind==DESK_VRAM_WINDOW && vram_window_step(d,&d->vram[i],now)) return 1;
    return 0;
}
static void vram_check(struct desktop *d, uint64_t now, uint32_t next)
{
    d->vram_check_ns=now+DESK_VRAM_CHECK_NS;
    int order[DESK_VRAM_ENTRIES-1], count=0; uint64_t last=UINT64_MAX;
    while (count<DESK_VRAM_ENTRIES-1) {
        int best=-1;
        for (int i=0;i<DESK_CLIENTS;i++) if (vram_window_ok(d,&d->clients[i]) && d->clients[i].order<last &&
            (best<0 || d->clients[i].order>d->clients[best].order)) best=i;
        if (best<0) break;
        last=d->clients[best].order; order[count++]=best;
    }
    for (int k=1;k<DESK_VRAM_ENTRIES;k++) {
        struct desk_vram_entry *e=&d->vram[k];
        if (e->kind==DESK_VRAM_HOLD) continue;   /* fx-deskopen: a hold's rows until it is released */
        int want=k-1<count ? order[k-1] : -1;
        const struct desk_client *c=want>=0 ? &d->clients[want] : NULL;
        if (c && desk_accel_place) {
            /* fx-deskaccel: EXA exaOffscreenAlloc places (and evicts) windows. */
            next=desk_accel_place(d,k,c->info.height,e->kind==DESK_VRAM_WINDOW && e->client==want &&
                e->width==c->info.width && e->height==c->info.height);
            if (next==UINT32_MAX) { if (e->kind) vram_free(e); continue; }
        }
        if (!c || next+c->info.height>d->vram_end) { if (e->kind) vram_free(e); continue; }
        uint32_t w=c->info.width, h=c->info.height;
        if (e->kind!=DESK_VRAM_WINDOW || e->client!=want || e->width!=w || e->height!=h || e->row!=next) {
            vram_free(e);
            /* Zeroed, then filled by the bounded row checks below: a new
             * window is converted over several idle turns, not in one. */
            uint32_t *shadow=calloc((size_t)w*h,4);
            if (!shadow) { next+=h; continue; }
            *e=(struct desk_vram_entry){.kind=DESK_VRAM_WINDOW,.client=want,.row=next,.width=w,.height=h,
                .shadow=shadow,.dirty_ns=now,.order=c->order,.check_first=0,.check_end=h,
                .check_left=0,.check_right=w,.stale_first=0,.stale_end=h,.source=c->pixels};
        } else if (e->source!=c->pixels) {
            /* A replaced surface of the same size: compare every pixel once. */
            e->source=c->pixels; e->check_first=0; e->check_end=h; e->check_left=0; e->check_right=w; e->dirty_ns=now;
        }
        next+=h;
    }
}
/* A scroll is accelerated only after comparing every translated client pixel
 * with the last completed RAM frame. Samples merely reject candidates early. */
static void region_load(struct desktop *,pixman_region32_t *,const struct desk_damage *);
/* fx-deskaccel round 2: DESK_SCROLL (protocol.h), the ScrollWindowEx/ScrollDC
 * hint. Two in one frame on the same rectangle add up (the second scroll
 * moves what the first left there); a different rectangle replaces the
 * hint. Either way the plan below proves every copied row, so the stored
 * translation is only a candidate. */
void desk_client_scroll_hint(struct desktop *d, int index, struct desk_box dest, int32_t dx, int32_t dy)
{
    struct desk_client *c=&d->clients[index];
    if (c->scroll_hint>0 && c->scroll_dest.x==dest.x && c->scroll_dest.y==dest.y &&
        c->scroll_dest.w==dest.w && c->scroll_dest.h==dest.h) {
        /* The plan clips the rectangle to the rows and columns whose summed
         * source is still inside the surface (the rest is composed). */
        int64_t sx=(int64_t)dx+c->scroll_dx, sy=(int64_t)dy+c->scroll_dy;
        if ((!sx && !sy) || sx<=-(int64_t)dest.w || sx>=(int64_t)dest.w || sy<=-(int64_t)dest.h || sy>=(int64_t)dest.h)
            { c->scroll_hint=-1; return; }
        c->scroll_dx=(int32_t)sx; c->scroll_dy=(int32_t)sy;
        return;
    }
    c->scroll_hint=1; c->scroll_dest=dest; c->scroll_dx=dx; c->scroll_dy=dy;
}
static void scroll_hints_clear(struct desktop *d)
{
    for (unsigned i=0;i<DESK_CLIENTS;i++) d->clients[i].scroll_hint=0;
}
/* The hinted candidate of window i: the rectangle translated on screen,
 * clipped as the search below clips its candidates. Each row of it is
 * proved against the client's surface (a memcmp first, the XRGB compare
 * when that differs: the surface may carry a high byte), because the
 * desktop reads the shared surface while the client draws: pixels composed
 * after the client's scroll began, pending damage and anything a hint gets
 * wrong fail the proof and are composed instead of copied. */
static int scroll_hint_plan(struct desktop *d, int i, const pixman_region32_t *dirty,
                            struct ciuki_rect *out, pixman_region32_t *copied)
{
    struct desk_client *c=&d->clients[i];
    struct desk_box b=desk_content(c), h=c->scroll_dest;
    int32_t dx=c->scroll_dx, dy=c->scroll_dy;
    if (c->scroll_hint<=0 || !desk_scene_visible(d,c) || desk_client_erased(c) || c->internal || c->collapsed || !c->pixels ||
        b.x<0 || b.y<0 || b.x+b.w>(int32_t)d->width || b.y+b.h>(int32_t)d->height ||
        b.w!=(int32_t)c->info.width || b.h!=(int32_t)c->info.height) return 0;
    /* Only where the source lies inside the surface (combined hints). */
    struct desk_box source_ok={dx,dy,b.w,b.h};
    if (!desk_intersect(h,(struct desk_box){0,0,b.w,b.h},&h) || !desk_intersect(h,source_ok,&h)) return 0;
    static struct desk_box cuts[DESK_COPY_OCCLUDERS];
    int ncuts=copy_occluders(d,i,cuts);
    struct ciuki_rect r={b.x+h.x-dx,b.y+h.y-dy,b.x+h.x,b.y+h.y,(uint32_t)h.w,(uint32_t)h.h};
    pixman_region32_t candidate, bad;
    if (!copy_region_boxes(&candidate,&r,cuts,ncuts,dirty) ||
        !pixman_region32_intersect(&candidate,&candidate,dirty) || !pixman_region32_not_empty(&candidate)) {
        pixman_region32_fini(&candidate); return 0;
    }
    pixman_region32_init(&bad);
    int n; const pixman_box32_t *boxes=pixman_region32_rectangles(&candidate,&n);
    for (int k=0;k<n;k++) {
        struct desk_box part=box_region(boxes[k]);
        for (int y=part.y;y<part.y+part.h;y++) {
            const uint32_t *now=c->pixels+(size_t)(y-b.y)*c->info.width+(unsigned)(part.x-b.x);
            const uint32_t *old=d->pixels+(size_t)(y-dy)*d->width+(unsigned)(part.x-dx);
            if (!memcmp(now,old,(size_t)part.w*4)) continue;
            int same=1;
            for (int x=0;x<part.w && same;x++) { d->frame_stats.compare_px++; same=(now[x]&0xffffffu)==old[x]; }
            if (!same) pixman_region32_union_rect(&bad,&bad,part.x,y,(unsigned)part.w,1);
        }
    }
    int ok=pixman_region32_subtract(&candidate,&candidate,&bad) && pixman_region32_not_empty(&candidate) &&
           pixman_region32_copy(copied,&candidate);
    pixman_region32_fini(&bad); pixman_region32_fini(&candidate);
    if (!ok) return 0;
    if (d->play_frame && c->play_dirty) c->play_drawn=1;
    d->frame_stats.scroll_hinted++;
    *out=r;
    return 1;
}
static int scroll_plan(struct desktop *d, struct ciuki_rect *out, pixman_region32_t *copied)
{
    /* fx-doswin3 round 3: no plan while any RAM pixels are older than the
     * scanout (direct_stale): a candidate's translated source could match
     * them and copy different scanout pixels. */
    /* A CPU frame (restore_cpu_frame: fx-picfreeze's quiet window,
     * fx-gldemo2's engine held by another claim) is excluded by the caller. */
    if (!(d->accel_caps&1u) || !d->hw_cursor || !d->scanout_valid ||
        !d->damage.count || d->power.state || d->direct_stale.count || d->completion_slicing) return 0;
    pixman_region32_t dirty;region_load(d,&dirty,&d->damage);
    /* fx-deskaccel round 2: a window that sent DESK_SCROLL names its
     * translation; no search, rows proved. */
    for (unsigned i=0; i<DESK_CLIENTS; i++)
        if (d->clients[i].scroll_hint>0 && scroll_hint_plan(d,(int)i,&dirty,out,copied)) {
            pixman_region32_fini(&dirty); return 1;
        }
    for (unsigned i=0; i<DESK_CLIENTS; i++) {
        struct desk_client *c=&d->clients[i];
        struct desk_box b=desk_content(c), ignored;
        if (!desk_scene_visible(d,c) || desk_client_erased(c) || c->internal || c->collapsed || !c->pixels ||
            b.w<64 || b.h<32 || b.x<0 || b.y<0 || b.x+b.w>(int32_t)d->width || b.y+b.h>(int32_t)d->height ||
            b.w!=(int32_t)c->info.width || b.h!=(int32_t)c->info.height) continue;
        int damaged=0;
        for (unsigned j=0; j<d->damage.count; j++) if (desk_intersect(d->damage.boxes[j],b,&ignored)) damaged=1;
        if (!damaged) continue;
        /* fx-t23desk: the occluders depend on the window, not on the
         * candidate translation: collect them once per window. */
        static struct desk_box cuts[DESK_COPY_OCCLUDERS];
        int ncuts=copy_occluders(d,(int)i,cuts);
        for (int horizontal=0;horizontal<2;horizontal++)
        for (int delta=1; delta<=64 && delta<(horizontal ? b.w : b.h)/2; delta++) for (int dir=-1; dir<=1; dir+=2) {
            int sy=!horizontal && dir<0 ? delta : 0, dy=!horizontal && dir>0 ? delta : 0;
            int sx=horizontal && dir<0 ? delta : 0, dx=horizontal && dir>0 ? delta : 0, same=1, changed=0;
            struct ciuki_rect r={b.x+sx,b.y+sy,b.x+dx,b.y+dy,
                (uint32_t)(b.w-(horizontal ? delta : 0)),(uint32_t)(b.h-(horizontal ? 0 : delta))};
            pixman_region32_t candidate;
            /* fx-t23desk: clip to the damage first. Up to 256 candidates a
             * frame each cut the whole content rectangle by every higher
             * window and shell overlay: a 2x16 caret update cost about
             * 400 copy_region calls and over a million host cycles, about
             * three quarters of them in those cuts. */
            if (!copy_region_boxes(&candidate,&r,cuts,ncuts,&dirty)) { pixman_region32_fini(&candidate);continue; }
            if(!pixman_region32_intersect(&candidate,&candidate,&dirty) || !pixman_region32_not_empty(&candidate)) {
                pixman_region32_fini(&candidate);continue;
            }
            int n;const pixman_box32_t *boxes=pixman_region32_rectangles(&candidate,&n);
            /* Reject mismatched translations before walking every visible
             * pixel. Hidden rows and shadows never supply a copy source. */
            struct desk_box sample=box_region(boxes[0]);
            const uint32_t *a=c->pixels+(size_t)(sample.y-b.y)*c->info.width+(unsigned)(sample.x-b.x);
            const uint32_t *old=d->pixels+(size_t)(sample.y+sy-dy)*d->width+(unsigned)(sample.x+sx-dx);
            const uint32_t *at=d->pixels+(size_t)sample.y*d->width+(unsigned)sample.x;
            if ((a[0]&0xffffffu)==at[0] && (a[sample.w/2]&0xffffffu)==at[sample.w/2] &&
                (a[sample.w-1]&0xffffffu)==at[sample.w-1]) {
                pixman_region32_fini(&candidate);continue;
            }
            if ((a[0]&0xffffffu)!=old[0] || (a[sample.w/2]&0xffffffu)!=old[sample.w/2] ||
                (a[sample.w-1]&0xffffffu)!=old[sample.w-1]) same=0;
            for (int k=0;k<n && same;k++) {
                struct desk_box part=box_region(boxes[k]);
                for (int y=part.y;y<part.y+part.h && same;y++) for (int x=part.x;x<part.x+part.w;x++) {
                    d->frame_stats.compare_px++;
                    uint32_t v=c->pixels[(size_t)(y-b.y)*c->info.width+(unsigned)(x-b.x)]&0xffffffu;
                    if (v!=d->pixels[(size_t)(y+sy-dy)*d->width+(unsigned)(x+sx-dx)]) { same=0;break; }
                    if (v!=d->pixels[(size_t)y*d->width+(unsigned)x]) changed=1;
                }
            }
            if (same && changed && pixman_region32_copy(copied,&candidate)) {
                if (d->play_frame && c->play_dirty) d->clients[i].play_drawn=1;
                pixman_region32_fini(&candidate);pixman_region32_fini(&dirty);*out=r;return 1;
            }
            pixman_region32_fini(&candidate);
        }
    }
    pixman_region32_fini(&dirty);return 0;
}
/* Present the composite surface directly. There is no second frame to copy
 * or compare. COPY's exact destination is excluded from upload rows by the
 * caller; FILL is used only after checking every pixel in its span. */
/* fx-gldemo2 (T23 upd12q boot 70): a request or batch refused at its
 * admission because another claim holds the engine (EBUSY: a windowed 3D
 * client's, fbdev accel_inflight) did not run: the screen holds what the
 * frame presented before it, all of it composed RAM pixels. The frame's
 * damage is kept and presented again, by the CPU (restore_cpu_frame: the
 * retry draws nothing through the engine), as Windows 9x's display driver
 * falls back to the DIB engine for what its accelerator does not take. The
 * whole-screen recovery frame (engine_failed, screen_copy) made every
 * refusal a 786,432-pixel composition that the client's next request
 * refused again: the desktop composed 15 whole screens a second and showed
 * none while Graphics Demo's cube spun. A window move (its copy may have run
 * on the scanout only) and a flip keep the recovery frame. 1: handled. */
static int engine_busy_refused(struct desktop *d)
{
    if (d->engine_error!=EBUSY || d->copy_pending || d->flip_frame || d->flip_front) return 0;
    /* Merge with fx-picfreeze round 3: the same CPU frame path as its
     * admission refusals (present_box_raw, the queued stream's flush):
     * restore_cpu_frame, and engine_refused for frame_outcome's
     * engine_recover (its record and quiet window; EBUSY is never hard). */
    d->busy_refusals++; d->restore_cpu_frame=1; d->engine_refused=1;
    return 1;
}
static int engine_failed(struct desktop *d)
{
    if (engine_busy_refused(d)) return -1;
    /* A failed engine may have changed part of scanout. Retain a full
     * software recovery frame rather than trusting it. */
    d->frame_stats.accel_fallback++;
    d->scanout_valid=0;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    flip_reset(d);   /* fx-deskaccel round 3: the recovery frame draws page 0 */
    /* fx-picfreeze round 3 (upd12q, three stalls while dragging and opening
     * windows): the recovery frame is a CPU frame. Without restore_cpu_frame
     * it took the same batch/cache/flip path again, which the kernel refused
     * again, every frame, until the display watchdog's reset 3 s later (on
     * upd12o/upd12p, without the watchdog, for good). EXA's contract for a
     * refused engine operation: "Failure results in a fallback to software
     * rendering" (xorg-server 1.7.7 exa.h, PrepareSolid/PrepareCopy).
     * frame_outcome records the refusal and keeps the next frames on the CPU
     * for a quiet window (engine_recover). */
    d->restore_cpu_frame=1; d->engine_refused=1;
    return -1;
}
/* fx-deskaccel round 3: page flipping (lead decision 2026-11-19: remove
 * tearing where the engine is slower than the beam). A window-move frame is
 * composed into the page the display does not show and shown with
 * CIUKI_ACCEL_FLIP, which the kernel serves with the DDX's AdjustFrame
 * followed by its vertical retrace wait (xf86-video-savage 2.3.9
 * SavageDoAdjustFrame; the DGA flip order of xf86-video-i810 1.7.4
 * I810_SetViewport): no write ever reaches the scanned page, whatever the
 * engine's speed. Page 0 is the visible frame, page 1 an off-screen area
 * (accel_backend.c desk_accel_page). The page not shown differs from the
 * shown one only in flip_behind: what the previous flip frame wrote (the
 * whole screen when unknown). A flip frame first copies flip_behind minus
 * the moved window from the shown page (engine copies the display does not
 * scan), then the window from its old place on the shown page to its new
 * place on the other one (two pages: no overlap, no direction), then
 * presents the frame's other damage there (flip_rows); its own writes are
 * the next flip_behind. Frames that are not flip frames write page 0 while
 * it is shown, so page 1 becomes unknown; while page 1 is shown, every
 * frame is a flip frame, and an idle turn returns to page 0 (flip_land). */
static void flip_behind_all(struct desktop *d)
{
    d->flip_behind.count=0;
    desk_damage_add(&d->flip_behind,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
}
static void flip_reset(struct desktop *d)
{
    d->flip_frame=d->flip_raw=0; d->flip_rows=0; d->flip_written.count=0;
    if (d->flip_front) {
        /* Page 0 is shown again (the kernel or the driver's fault and stop
         * paths already did, best effort here) but holds an older frame. */
        if (desk_accel_flip) (void)desk_accel_flip(d,0,0);
        d->flip_front=0; d->scanout_valid=0;
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    }
    flip_behind_all(d);
}
/* Absolute-row engine copies of `region` (screen coordinates) from the page
 * at row `from` to the page at row `to`, shifted by (dx, dy). */
static int flip_copy(struct desktop *d, const pixman_region32_t *region, int32_t from, int32_t to, int dx, int dy,
                     uint64_t *px)
{
    int n; const pixman_box32_t *b=pixman_region32_rectangles(region,&n);
    d->flip_raw=1;
    for (int k=0;k<n;k++) {
        struct ciuki_accel_request q={.operation=CIUKI_ACCEL_COPY,.rect={b[k].x1-dx,b[k].y1-dy+from,b[k].x1,b[k].y1+to,
            (uint32_t)(b[k].x2-b[k].x1),(uint32_t)(b[k].y2-b[k].y1)}};
        if (frame_accel(d,&q)) { d->flip_raw=0; return -1; }
        d->frame_stats.accel_copies++;
        if (px) *px+=(uint64_t)q.rect.width*q.rect.height;
    }
    d->flip_raw=0;
    return 0;
}
/* The page not shown made equal to the shown one, except `except`. */
static int flip_sync(struct desktop *d, const pixman_region32_t *except, int32_t shown, int32_t hidden, uint64_t *px)
{
    pixman_region32_t sync; region_load(d,&sync,&d->flip_behind);
    if (except) pixman_region32_subtract(&sync,&sync,(pixman_region32_t *)except);
    int e=flip_copy(d,&sync,shown,hidden,0,0,px);
    pixman_region32_fini(&sync);
    return e;
}
static uint64_t flip_sync_px;
/* Start a flip frame. moving: `copied` (destination coordinates) moves by
 * copy's translation. 1: the frame composes into the page not shown;
 * 0: an ordinary frame (page 0 shown). */
static int flip_begin(struct desktop *d, int moving, const pixman_region32_t *copied, const struct ciuki_rect *copy)
{
    if (!desk_accel_page || !desk_accel_flip) return 0;
    /* fx-glwindow: GPU swaps write page 0; no flip while a region swaps. */
    if (d->gpu_windows && !d->flip_front) return 0;
    int want=1;
    if (!d->flip_front) {
        int width=0, height=0;
        if (moving) {
            const pixman_box32_t *e=pixman_region32_extents((pixman_region32_t *)copied);
            width=e->x2-e->x1; height=e->y2-e->y1;
        }
        if (!moving || !desk_accel_flip_wanted || !(want=desk_accel_flip_wanted(d,width,height))) return 0;
    }
    uint32_t page=desk_accel_page(d,want);
    if (page==UINT32_MAX || page<d->height || page>(uint32_t)INT32_MAX-d->height) return 0;
    if (!d->flip_front && (!desk_accel_flip_probe || !desk_accel_flip_probe(d))) {
        (void)desk_accel_page(d,0); d->flip_page=0;   /* no CIUKI_ACCEL_FLIP here: the bands */
        return 0;
    }
    if (page!=d->flip_page) {
        if (d->flip_front) return 0;   /* the shown page moved: flip_reset below */
        d->flip_page=page; flip_behind_all(d);
    }
    int32_t shown=d->flip_front ? (int32_t)page : 0, hidden=d->flip_front ? 0 : (int32_t)page;
    flip_sync_px=0;
    if (flip_sync(d,moving ? copied : NULL,shown,hidden,&flip_sync_px)) return -1;
    d->flip_written.count=0; d->flip_frame=1; d->flip_rows=hidden;
    if (moving) {
        int n; const pixman_box32_t *b=pixman_region32_rectangles((pixman_region32_t *)copied,&n);
        for (int k=0;k<n;k++) flip_note(d,b[k].x1,b[k].y1,(uint32_t)(b[k].x2-b[k].x1),(uint32_t)(b[k].y2-b[k].y1));
        /* The window copy is timed (engine rate for desk_accel_flip_wanted). */
        uint64_t px=0;
        if (frame_flush(d)) return -1;
        uint64_t start=time_now(d);
        if (flip_copy(d,copied,shown,hidden,copy->dst_x-copy->src_x,copy->dst_y-copy->src_y,&px) || frame_flush(d)) return -1;
        if (desk_accel_engine_rate) desk_accel_engine_rate(d,time_now(d)-start,px);
    }
    return 1;
}
/* Show the composed page; flip_behind becomes what it wrote. */
static int flip_show(struct desktop *d, uint64_t now)
{
    uint32_t row=(uint32_t)d->flip_rows;
    d->flip_frame=0; d->flip_rows=0;
    if (frame_flush(d)) return -1;
    if (desk_accel_flip(d,row,flip_sync_px)<0) return -1;
    d->flip_front=row!=0;
    d->flip_behind=d->flip_written; d->flip_written.count=0;
    d->flip_land_ns=now+150000000ull; d->flip_release_ns=now+3000000000ull;
    return 0;
}
/* Page 1 shown and no flip frame now: page 0 brought up to date and shown. */
static int flip_land(struct desktop *d, uint64_t now)
{
    if (!d->flip_front) return 0;
    uint64_t px=0;
    if (d->accel && (d->accel_caps&1u) && !flip_sync(d,NULL,(int32_t)d->flip_page,0,&px) && !frame_flush(d) &&
        desk_accel_flip && desk_accel_flip(d,0,px)>=0) {
        d->flip_front=0; d->flip_behind.count=0;   /* the pages are equal */
        d->flip_release_ns=now+3000000000ull;
        return 0;
    }
    d->frame_command_count=d->frame_command_samples=0;
    return -1;
}
/* fx-deskaccel round 2: a window move on the engine, synchronised with the
 * vertical blank as the DDX does. A tall downward move is written top-down
 * through a staging area (accel_backend.c desk_accel_band_plan), so the copy
 * front runs ahead of the beam instead of against it; the staging copies
 * before the first visible write run before the wait. The queued stream is
 * flushed at once, so the copy starts at the blank, not at the next CPU
 * present. 0 done, -1 failed (screen_copy/engine_failed recovered). */
/* fx-deskmotion2: room for a 660-row window's bands over the boxes of its
 * rounded corners (T23 model, 1000x640 drag: 512 steps overflowed and the
 * move fell back to one bottom-up copy the beam overtook). The backend's
 * DESK_ACCEL_BAND_STEPS, as a literal: the backend header is optional. */
#define DESK_MOVE_STEPS 1024
static int move_copy(struct desktop *d, const pixman_region32_t *region, const struct ciuki_rect *copy)
{
    static struct desk_box boxes[64];
    static struct ciuki_rect steps[DESK_MOVE_STEPS];
    int n; const pixman_box32_t *b=pixman_region32_rectangles(region,&n);
    int count=0, first=0, top=n>0 ? b[0].y1 : 0;
    if (n<=0) return 0;
    if (desk_accel_band_plan && n<=64) {
        for (int i=0;i<n;i++) boxes[i]=box_region(b[i]);
        count=desk_accel_band_plan(d,boxes,n,copy,steps,DESK_MOVE_STEPS,&first);
    }
    uint64_t start=0, px=0;
    /* fx-deskaccel round 6: the wait is scheduled against the beam
     * (desk_accel_copy_wait): the rows the copy writes, and the pixels the
     * engine writes before its front first reaches the top row: all of a
     * bottom-up copy (a downward move), one row of a top-down one; for
     * bands, the steps up to the first that writes the top row. */
    const pixman_box32_t *e=pixman_region32_extents((pixman_region32_t *)region);
    if (count<=0) {
        for (int i=0;i<n;i++) px+=(uint64_t)(b[i].x2-b[i].x1)*(uint64_t)(b[i].y2-b[i].y1);
        if (desk_accel_copy_wait)
            desk_accel_copy_wait(d,e->y1,e->y2,copy->dst_y>copy->src_y ? px : (uint64_t)(e->x2-e->x1));
        else if (desk_accel_vblank) desk_accel_vblank(d,top);
        start=time_now(d); px=0;
        /* fx-deskmotion2: queued with a marker, the frame composes meanwhile. */
        d->copy_marking=d->accel_markers>=0 && (d->accel_caps&CIUKI_ACCEL_CAP_MARKERS);
        int failed=copy_each(d,region,copy,1);
        d->copy_marking=0;
        if (failed) return -1;
        for (int i=0;i<n;i++) px+=(uint64_t)(b[i].x2-b[i].x1)*(uint64_t)(b[i].y2-b[i].y1);
    } else for (int k=0;k<count;k++) {
        if (k==first) {
            if (frame_flush(d)) return engine_failed(d);
            uint64_t lead=0;
            for (int j=first;j<count;j++) {
                lead+=(uint64_t)steps[j].width*steps[j].height;
                if (steps[j].dst_y<=top && steps[j].dst_y+(int32_t)steps[j].height>top) break;
            }
            if (desk_accel_copy_wait) desk_accel_copy_wait(d,e->y1,e->y2,lead);
            else if (desk_accel_vblank) desk_accel_vblank(d,top);
            start=time_now(d);
        }
        /* fx-deskmotion2: from the first visible step on, every step (the
         * stashes too) is queued with a marker, in the engine's order. */
        d->copy_marking=k>=first && d->accel_markers>=0 && (d->accel_caps&CIUKI_ACCEL_CAP_MARKERS);
        int failed=screen_copy(d,&steps[k]);
        d->copy_marking=0;
        if (failed) return -1;
        if (k>=first) px+=(uint64_t)steps[k].width*steps[k].height;
    }
    if (desk_accel_vblank && frame_flush(d)) return engine_failed(d);
    /* fx-deskaccel round 3: the engine's rate, for the page-flip decision
     * (a marked copy is timed by its marker wait instead). */
    if (desk_accel_engine_rate && desk_accel_vblank && !d->frame_marker) desk_accel_engine_rate(d,time_now(d)-start,px);
    return 0;
}
/* Batch only when a native command family is advertised. Legacy adapters
 * retain their existing fill/copy/cache paths. Binary rows (including text)
 * use MONO; coverage/photographic rows retain exact XRGB uploads. */
static const uint32_t *command_previous(const struct desktop *d, struct desk_box b, int y)
{
    struct desk_box old=d->command_old_box;
    if (!d->command_old_pixels || b.x<old.x || b.x+b.w>old.x+old.w || y<old.y || y>=old.y+old.h) return NULL;
    return d->command_old_pixels+(size_t)(y-old.y)*old.w+b.x-old.x;
}
static int invert_spans(const uint32_t *old, const uint32_t *row, int width, int x, int y,
                        struct ciuki_batch_clip clips[16], unsigned *count)
{
    *count=0;
    for (int i=0;i<width;) {
        if (((old[i]^row[i])&0xffffffu)==0) { i++; continue; }
        if (((old[i]^row[i])&0xffffffu)!=0xffffffu || *count==16) return 0;
        int start=i++;
        while (i<width && ((old[i]^row[i])&0xffffffu)==0xffffffu) i++;
        clips[(*count)++]=(struct ciuki_batch_clip){x+start,y,(unsigned)(i-start),1};
    }
    return 1;
}
static int row_key(const struct desktop *d, const uint32_t *old, const uint32_t *row, int width, uint32_t *key)
{
    const struct ciuki_framebuffer_info *f=&d->command_format;
    unsigned r=f->red_size,g=f->green_size,b=f->blue_size;
    if (f->generation!=d->accel_generation || !r || !g || !b || r>8 || g>8 || b>8) return 0;
    unsigned palette=1u<<(r+g+b);
    for (unsigned candidate=0;candidate<palette && candidate<=(unsigned)width;candidate++) {
        unsigned red=(candidate>>(g+b))&((1u<<r)-1), green=(candidate>>b)&((1u<<g)-1), blue=candidate&((1u<<b)-1);
        uint32_t rgb=red<<(24-r)|green<<(16-g)|blue<<(8-b); int found=0;
        for (int x=0;x<width;x++) if (((row[x]^old[x])&0xffffffu) &&
            ((row[x]>>(24-r))&((1u<<r)-1))==red && ((row[x]>>(16-g))&((1u<<g)-1))==green &&
            ((row[x]>>(8-b))&((1u<<b)-1))==blue) { found=1; break; }
        if (!found) { *key=rgb; return 1; }
    }
    return 0;
}
static void command_capture_previous(struct desktop *d)
{
    free(d->command_old_pixels); d->command_old_pixels=NULL;
    if (!(d->command_caps&(CIUKI_CAP_INVERT|CIUKI_CAP_KEYED)) || !d->hw_cursor || !d->scanout_valid ||
        d->copy_pending || d->move_damage.count || d->damage.count!=1 || d->direct_settling) return;
    struct desk_box b;
    if (!desk_intersect(d->damage.boxes[0],(struct desk_box){0,0,(int)d->width,(int)d->height},&b) ||
        (uint64_t)b.w*b.h*4>65536) return;
    d->command_old_pixels=malloc((size_t)b.w*b.h*4); if (!d->command_old_pixels) return;
    d->command_old_box=b;
    for (int y=0;y<b.h;y++) memcpy(d->command_old_pixels+(size_t)y*b.w,d->pixels+(size_t)(b.y+y)*d->width+b.x,(size_t)b.w*4);
}
/* The whole output, from the desktop's own surface, as the kernel tests it. */
static int present_whole(const struct desktop *d, int surface, const struct ciuki_rect *r)
{
    return surface==d->output && !r->src_x && !r->src_y && !r->dst_x && !r->dst_y && r->width==d->width && r->height==d->height;
}
/* fx-picfreeze: every CPU present of the desktop goes through here, so a
 * refused present leaves its errno for the frame's outcome (desk_redraw ->
 * frame_outcome): EBUSY/EINTR/EAGAIN are another owner or a retry, anything
 * else is checked (desk_present_recover). */
static int present_one(struct desktop *d, int surface, const struct ciuki_rect *r)
{
    int timed=animation_timing(d) || d->workload_trace;
    uint64_t before=timed ? time_now(d) : 0;
    int e=d->ops.present(d->display,surface,r);
    int saved_errno=errno;
    uint64_t end=timed ? time_now(d) : 0;
    DESK_TRACE(d,DT_CALL,0x30000u,before,end,e,surface,
        r->src_x,r->src_y,r->dst_x,r->dst_y,r->width,r->height);
    animation_call(d,0,before,end); errno=saved_errno;
    if (e) d->present_error=e<-1 ? -e : errno ? errno : EIO;   /* -1 and errno (the SDK), or a direct -errno */
    else if (present_whole(d,surface,r)) d->generation_frame=0;   /* fx-animhw2 round 10: the kernel has this generation's frame */
    return e;
}
static int present_call(struct desktop *d, int surface, const struct ciuki_rect *r)
{
    /* Limit the payload of the very first syscall too. This is a work
     * bound, not a wall-clock guarantee: preemption/driver waits remain
     * visible in the trace. Keep complete-frame/error semantics. */
    if (!d->animation.active && !d->animation.hold.active) return present_one(d,surface,r);
    /* fx-animhw2 round 10: a rectangle that covers the whole output is one
     * call, whatever is in motion. The kernel takes a desktop frame only so
     * (src/kernel/proc/grants.c grant_present, full_frame: one call whose
     * surface and clipped rectangle are the whole framebuffer). After a mode
     * set it waits 10 s for that call and restores the previous mode without
     * it (src/kernel/core/display.c display_frame_complete and
     * display_watchdog_poll); the 3D probe of the generation and the boot
     * milestones start from it too. Cut into 64 KiB pieces, the recovery
     * frame of a colour-depth or refresh change made while a window opened,
     * minimised or closed was 86 calls at 1280x1024 and none of them whole. */
    if (present_whole(d,surface,r)) return present_one(d,surface,r);
    const uint32_t max_pixels=16384u; /* 64 KiB XRGB8888 per native call */
    for (uint32_t x=0;x<r->width;) {
        uint32_t width=r->width-x; if (width>max_pixels) width=max_pixels;
        uint32_t rows=max_pixels/width;
        for (uint32_t y=0;y<r->height;) {
            uint32_t height=r->height-y; if (height>rows) height=rows;
            struct ciuki_rect part=*r;
            part.src_x+=(int32_t)x; part.dst_x+=(int32_t)x;
            part.src_y+=(int32_t)y; part.dst_y+=(int32_t)y;
            part.width=width; part.height=height;
            int e=present_one(d,surface,&part);
            if (e) return e;
            y+=height;
        }
        x+=width;
    }
    return 0;
}
/* A DOS window's own surface descriptor that the kernel no longer knows:
 * the number is not this desktop's any more and is never closed by it; the
 * window keeps its mapping (c->pixels), so direct_client composes it. */
static void direct_surface_lost(struct desktop *d, int index)
{
    struct desk_client *c=&d->clients[index];
    fprintf(stderr,"[desktop] present-recover direct pid=%u surface=%d error=%d action=composed\n",c->pid,c->surface,EBADF);
    c->surface=-1;
}
/* fx-deskaccel round 3: the CPU present of RAM rows, or in a flip frame
 * whose back page is page 1 the same rows through the engine's WRITE. */
static int screen_present(struct desktop *d, const struct ciuki_rect *r)
{
    flip_note(d,r->dst_x,r->dst_y,r->width,r->height);
    if (!d->flip_frame || !d->flip_rows) return present_call(d,d->output,r);
    struct ciuki_rect w=*r; w.dst_y+=d->flip_rows;
    /* fx-picfreeze round 3: page 1's rows go through the engine (WRITE): a
     * refusal there is the engine's, recovered as one (a CPU frame on page 0). */
    return flip_upload(d,&w) ? engine_failed(d) : 0;
}
#define DESK_SPAN_MIN 64
#define DESK_SPAN_ROW_PX 256u
#define DESK_SPAN_MAX 8
#define DESK_SPAN_SAMPLES 128   /* rows up to 4,096 pixels */
int desk_span_match_disabled;   /* host tests: 1 = whole-row cache matches only */
struct desk_span { int32_t x, w, entry, sx, sy; };
static int row_spans(struct desktop *, int x0, int w, int y, struct desk_span *);
/* fx-deskaccel round 3: one row's spans (row_spans below) as batch records:
 * cached runs are COPY records from the video target (merged with the same
 * columns of the rows above when their cache rows continue), the rest WRITE
 * records of those pixels only. */
static unsigned command_spans(struct desktop *d, const struct desk_span *s, int count, int y, const uint32_t *row,
                              int x0, struct ciuki_batch_record *records, unsigned n, uint8_t *payload, unsigned *bytes)
{
    for (int k=0;k<count;k++) {
        unsigned w=(unsigned)s[k].w;
        if (s[k].entry>=0) {
            int sy=s[k].sy-(int)d->vram_first, merged=0;
            for (unsigned j=n;j-- && !merged && j+DESK_SPAN_MAX*2>=n;) {
                struct ciuki_batch_record *r=&records[j];
                if (r->opcode==CIUKI_CMD_COPY && r->src==2 && r->dx==s[k].x && r->dw==w && r->sx==s[k].sx &&
                    r->dy+(int)r->dh==y && r->sy+(int)r->dh==sy) { r->dh++; merged=1; }
            }
            if (!merged) records[n++]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_COPY,.src=2,.sx=s[k].sx,.sy=sy,
                .dx=s[k].x,.dy=y,.dw=w,.dh=1};
            d->frame_stats.cache_rows++;
            continue;
        }
        /* fx-deskaccel round 6: the same columns uploaded on the row above
         * continue that WRITE record. Its rows need not be contiguous: the
         * other spans of a row lie between them, at the same distance from
         * one row to the next while the rows share their span layout, which
         * becomes the record's stride (swdib_validate: stride >= the row). */
        int merged=0;
        for (unsigned j=n;j-- && !merged && j+DESK_SPAN_MAX*2>=n;) {
            struct ciuki_batch_record *r=&records[j];
            if (r->opcode!=CIUKI_CMD_WRITE || r->dst!=0 || r->dx!=s[k].x || r->dw!=w || r->dy+(int)r->dh!=y ||
                r->dh>=CIUKI_BATCH_MAX_DIMENSION || *bytes<=r->data_offset) continue;
            unsigned stride=r->dh==1 ? *bytes-r->data_offset : r->stride;
            if (stride<w*4 || r->data_offset+r->dh*stride!=*bytes) continue;
            r->stride=stride; r->dh++; r->sh++; r->data_bytes=(r->sh-1)*stride+w*4; merged=1;
        }
        if (!merged) records[n++]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_WRITE,.dx=s[k].x,.dy=y,.dw=w,.dh=1,.sw=w,.sh=1,
            .data_offset=*bytes,.data_bytes=w*4,.stride=w*4};
        memcpy(payload+*bytes,row+(s[k].x-x0),(size_t)w*4); *bytes+=(w*4+7)&~7u;
    }
    return n;
}
/* fx-deskaccel round 4: the batched path in a flip frame. Its rows go to
 * the page not shown: page 0 is the scanout target as in any frame; page 1
 * lies in the engine-only rows, the video target (rows from vram_first).
 * The kernel's video target has no CPU mapping (fbdev.c
 * video_target_snapshot), so a record there that the driver refuses has no
 * software replay: a page-1 batch is used only when every opcode it can
 * emit there is native (MONO/INVERT/KEYED are advertised only when native,
 * fbdev_command_info; FILL and WRITE checked here, COPY for the spans).
 * Returns 1 when the batch may compose this flip frame's box, and sets the
 * target and row offset of its screen records. */
static int flip_batch_target(const struct desktop *d, uint32_t *target, int32_t *offset)
{
    *target=1; *offset=0;
    if (!d->flip_frame || d->flip_raw || !d->flip_rows) return 1;
    uint32_t need=(1u<<CIUKI_CMD_FILL)|(1u<<CIUKI_CMD_WRITE);
    if ((d->command_native&need)!=need || d->vram_end<=d->vram_first || d->flip_rows<(int32_t)d->vram_first ||
        (uint64_t)(uint32_t)d->flip_rows+d->height>d->vram_end) return 0;
    *target=2; *offset=d->flip_rows-(int32_t)d->vram_first;
    return 1;
}
/* fx-deskaccel round 6: row records of one box merge. The kernel's batch
 * executor finishes and syncs every record before the next (batch.c: one
 * engine sync per record, plus validation and, for a WRITE the driver does
 * not take natively, the swdib replay between two syncs), so a box presented
 * as one record per row paid that per row: the 6-pixel shadow sides of a
 * dragged window are two boxes of a few hundred one-row records. A row joins
 * the previous record when it continues it (same columns, next row): FILL of
 * the same colour, MONO of the same two colours (a one-colour row is a MONO
 * row of either), or WRITE; a one- or two-colour row no wider than
 * DESK_ROW_MERGE_PX also joins a WRITE (its bytes cost less than a record),
 * and such a narrow row whose colours differ from the MONO row above starts
 * a WRITE record (a shadow's edge over the wallpaper: other colours on every
 * row), so the rows below join it instead of each being a MONO record.
 * Merged rows are contiguous in the payload at the record's stride
 * (swdib_validate: data_bytes = (sh-1)*stride + row). */
#define DESK_BATCH_PAYLOAD 65536u
#define DESK_ROW_MERGE_PX 256
#define DESK_THIN_PX 8     /* fx-deskselect: a box this narrow and */
#define DESK_THIN_ROWS 32  /* at least this tall is one WRITE record (present_box_commands) */
static int row_merge(struct ciuki_batch_record *r, uint8_t *payload, unsigned *bytes, const uint32_t *row, int w, int y,
                     unsigned colours, uint32_t fg, uint32_t bg, int mono)
{
    if (r->dy+(int)r->dh!=y || r->dw!=(unsigned)w || r->dh>=CIUKI_BATCH_MAX_DIMENSION || r->clip_count) return 0;
    unsigned at=r->data_offset+r->data_bytes;
    if (r->opcode==CIUKI_CMD_FILL) {
        if (colours!=1 || (r->foreground&0xffffffu)!=fg) return 0;
        r->dh++; return 1;
    }
    if (r->opcode==CIUKI_CMD_MONO) {
        uint32_t f=r->foreground&0xffffffu, g=r->background&0xffffffu;
        if (colours>2 || (fg!=f && fg!=g) || (colours==2 && bg!=f && bg!=g)) return 0;
        for (int x=0;x<w;x++) if ((row[x]&0xffffffu)==f) payload[at+(unsigned)x/8]|=(uint8_t)(128u>>(x%8));
    } else if (r->opcode==CIUKI_CMD_WRITE) {
        if (colours<3 && w>DESK_ROW_MERGE_PX && (colours==1 || mono)) return 0;
        memcpy(payload+at,row,(size_t)w*4);
    } else return 0;
    r->dh++; r->sh++; r->data_bytes+=r->stride;
    *bytes=(r->data_offset+r->data_bytes+7)&~7u;
    return 1;
}
static int present_box_commands(struct desktop *d, struct desk_box b)
{
    uint32_t page_target; int32_t page_dy;
    if (!flip_batch_target(d,&page_target,&page_dy)) return 1;
    /* fx-deskaccel round 4: queued engine operations (the flip frame's page
     * sync, a move's copy) complete before this batch writes over them. */
    if (frame_flush(d)) return -EIO;
    flip_note(d,b.x,b.y,(uint32_t)b.w,(uint32_t)b.h);
    /* fx-deskaccel round 6: rows of one kind merge into one record (below),
     * so a narrow box (a shadow side, an exposed strip) takes more rows per
     * batch: DESK_BATCH_PAYLOAD bytes, at least 32 rows as before. */
    unsigned row_bytes=(((unsigned)b.w*4+7)&~7u), per_row=row_bytes>256 ? row_bytes : 256;
    unsigned batch_rows=per_row*32>=DESK_BATCH_PAYLOAD ? 32u : DESK_BATCH_PAYLOAD/per_row, capacity=per_row*batch_rows;
    uint8_t *payload=calloc(1,capacity);
    struct ciuki_batch_record *records=calloc(64,sizeof(*records));
    if (!payload || !records) { free(payload); free(records); return -ENOMEM; }
    /* fx-deskaccel round 3: partial-row cache matches, as present_box_raw's
     * spans; a batch keeps room for one row of them. Round 4: on page 1 the
     * span copies are video-to-video records, native COPY only. */
    int spans_ok=!desk_span_match_disabled && (d->accel_caps&1u) && d->accel && d->vram_end>d->vram_first &&
                 b.w>=DESK_VRAM_MIN_W && b.w>=DESK_SPAN_MIN &&
                 (page_target==1 || (d->command_native&(1u<<CIUKI_CMD_COPY)));
    for (int y=b.y;y<b.y+b.h;) {
        memset(payload,0,capacity);
        unsigned n=0, bytes=0; int video=0, last=-1;
        for (unsigned rows=0;rows<batch_rows && y<b.y+b.h;rows++,y++) {
            if (n>64-DESK_SPAN_MAX-2) break;
            /* Round 6: a row's payload is at most its pixels plus the 8-byte
             * padding of each span; the batch ends before it could overflow. */
            if (bytes+row_bytes+DESK_SPAN_MAX*8u>capacity) break;
            const uint32_t *row=d->pixels+(size_t)y*d->width+b.x, *old=command_previous(d,b,y);
            /* fx-deskselect: a box at most DESK_THIN_PX wide and at least
             * DESK_THIN_ROWS tall (a rubber band's or an outline's side: one
             * pixel, hundreds of rows) is one WRITE record whose rows join
             * it, whatever their colours. Before, every row was a record of
             * its own (an INVERT of the band's dotted pixel, or a FILL the
             * next row's colour could not join): a 650-row band was 1,300
             * records a frame, some 30 ms of the T23 at 25 us a record
             * (deskaccel deskselect). As the moving image's thin strips
             * (present_sprite, fx-deskaccel round 6). A short box (a caret)
             * keeps its per-row records: at most DESK_THIN_ROWS of them. */
            if (b.w<=DESK_THIN_PX && b.h>=DESK_THIN_ROWS) {
                if (last>=0 && (unsigned)last==n-1 && records[last].opcode==CIUKI_CMD_WRITE &&
                    row_merge(&records[last],payload,&bytes,row,b.w,y,3,0,0,0)) continue;
                last=(int)n;
                records[n++]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_WRITE,.dx=b.x,.dy=y,.dw=b.w,.dh=1,
                    .sw=b.w,.sh=1,.data_offset=bytes,.data_bytes=(unsigned)b.w*4,.stride=(unsigned)b.w*4};
                memcpy(payload+bytes,row,(size_t)b.w*4);
                bytes+=row_bytes;
                continue;
            }
            /* A preceding WRITE/MONO in this batch completes before STRETCH.
             * Keep this selection when a driver also advertises other DM2
             * commands; clipping/composition already produced these rows. */
            if (page_target==1 && (d->command_caps&CIUKI_CAP_STRETCH) &&
                (d->command_native&(1u<<CIUKI_CMD_SCALED)) && b.w>=64 && y>b.y &&
                !memcmp(row,row-d->width,(size_t)b.w*4)) {
                int bottom=y+1;
                while (bottom<b.y+b.h && !memcmp(row,d->pixels+(size_t)bottom*d->width+b.x,(size_t)b.w*4)) bottom++;
                records[n++]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_SCALED,.src=1,
                    .sx=b.x,.sy=y-1,.sw=(unsigned)b.w,.sh=1,.dx=b.x,.dy=y,
                    .dw=(unsigned)b.w,.dh=(unsigned)(bottom-y),.filter=CIUKI_FILTER_NEAREST_EDGE};
                y=bottom-1;
                continue;
            }
            struct ciuki_batch_clip clips[16]; unsigned count=0; uint32_t key;
            if (old && (d->command_caps&CIUKI_CAP_INVERT) && invert_spans(old,row,b.w,b.x,y,clips,&count)) {
                if (count) {
                    records[n++]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_INVERT,.dx=b.x,.dy=y,.dw=b.w,.dh=1,
                        .clip_offset=bytes,.clip_count=count};
                    memcpy(payload+bytes,clips,count*16); bytes+=count*16;
                }
                continue;
            }
            uint32_t fg=row[0]&0xffffffu, bg=fg; unsigned colours=1;
            for (int x=1;x<b.w;x++) if ((row[x]&0xffffffu)!=fg) {
                if (colours==1) { bg=row[x]&0xffffffu; colours=2; }
                else if ((row[x]&0xffffffu)!=bg) { colours=3; break; }
            }
            struct desk_span spans[DESK_SPAN_MAX]; int span_count;
            if (colours==3 && spans_ok && (span_count=row_spans(d,b.x,b.w,y,spans))>0) {
                n=command_spans(d,spans,span_count,y,row,b.x,records,n,payload,&bytes);
                video=1;
                continue;
            }
            if (old && d->command_video_valid && (d->command_caps&CIUKI_CAP_KEYED) && row_key(d,old,row,b.w,&key)) {
                records[n++]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_WRITE,.dst=2,.dy=(int)d->command_video_row,
                    .dw=b.w,.dh=1,.sw=b.w,.sh=1,.data_offset=bytes,.data_bytes=(unsigned)b.w*4,.stride=(unsigned)b.w*4};
                for (int x=0;x<b.w;x++) {
                    uint32_t value=((row[x]^old[x])&0xffffffu) ? row[x]&0xffffffu : key;
                    memcpy(payload+bytes+x*4,&value,4);
                }
                bytes+=row_bytes; video=1;
                records[n++]=(struct ciuki_batch_record){.opcode=CIUKI_CMD_KEYED,.src=2,.sy=(int)d->command_video_row,
                    .dx=b.x,.dy=y,.dw=b.w,.dh=1,.key=key};
                continue;
            }
            /* fx-deskaccel round 6 (T23 a92b2aa0: 33 requests a frame while
             * dragging About, the batch executor syncing the engine after
             * every one-row record of the shadow ring): a row continues the
             * previous row's record when it has the same kind. */
            if (last>=0 && (unsigned)last==n-1 && row_merge(&records[last],payload,&bytes,row,b.w,y,colours,fg,bg,
                                                           (d->command_caps&CIUKI_CAP_MONO)!=0)) continue;
            /* A narrow row whose two colours differ from the MONO row above
             * (a shadow's edge over a gradient: new colours on every row)
             * starts a WRITE record, which the next such rows join. */
            int varying=b.w<=DESK_ROW_MERGE_PX && last>=0 && (unsigned)last==n-1 &&
                        records[last].opcode==CIUKI_CMD_MONO && records[last].dy+(int)records[last].dh==y;
            last=(int)n;
            struct ciuki_batch_record *r=&records[n++];
            *r=(struct ciuki_batch_record){.dx=b.x,.dy=y,.dw=b.w,.dh=1};
            if (colours==1) { r->opcode=CIUKI_CMD_FILL; r->foreground=fg; continue; }
            r->sw=b.w; r->sh=1; r->data_offset=bytes;
            if (colours==2 && (d->command_caps&CIUKI_CAP_MONO) && !varying) {
                r->opcode=CIUKI_CMD_MONO; r->foreground=fg; r->background=bg;
                r->stride=r->data_bytes=((unsigned)b.w+7)/8;
                for (int x=0;x<b.w;x++) if ((row[x]&0xffffffu)==fg) payload[bytes+x/8]|=128u>>(x%8);
            } else {
                r->opcode=CIUKI_CMD_WRITE; r->stride=r->data_bytes=(unsigned)b.w*4;
                memcpy(payload+bytes,row,(size_t)b.w*4);
            }
            bytes+=(r->data_bytes+7)&~7u;
        }
        /* fx-deskaccel round 4: a flip frame's page 1 is the video target;
         * the KEYED staging row (already dst 2) and cache sources stay. */
        if (page_target==2) for (unsigned i=0;i<n;i++) {
            if (records[i].dst==2) continue;
            records[i].dst=2; records[i].dy+=page_dy; video=1;
            if (records[i].src==1) records[i].sy+=page_dy, records[i].src=2;
        }
        int e=n ? command_submit_targets(d,records,n,payload,bytes,video) : 0;
        if (e) { free(payload); free(records); return e<0 ? e : -EIO; }
        if (n) { d->presents++; d->frame_stats.presents++; }
    }
    free(payload); free(records); return 0;
}
/* fx-deskaccel round 2: partial-row cache matching. A row no cache supplies
 * whole (vram_lookup) is split into spans: runs of at least DESK_SPAN_MIN
 * pixels equal to a valid off-screen cache (the wallpaper or a window's
 * content; video memory equals its source) become engine copies from video
 * memory, the rest is uploaded. Consecutive rows with the same spans (same
 * columns, consecutive cache rows) share one copy or upload per span. This
 * serves the wallpaper behind the minimise/restore outline, whose lines
 * cross every exposed row so that whole-row matches fail there. A row with
 * fewer than DESK_SPAN_ROW_PX cached pixels, or more than DESK_SPAN_MAX
 * spans, is uploaded whole: its extra requests would cost more than the
 * pixels they save. Returns 0 when the rows were presented, 1 when span
 * matching is off (the caller uploads them as before), -1 on a present
 * failure, -2 on an engine failure. */
/* Where cache entry i lies on screen (its content box); 0 when unusable. */
static int span_entry(struct desktop *d, int i, int y, const uint32_t **row, int32_t *ox, int32_t *oy)
{
    struct desk_vram_entry *e=&d->vram[i];
    uint32_t stride; const uint32_t *src;
    if (!e->valid || !(src=vram_source(d,e,&stride))) return 0;
    *ox=0; *oy=0;
    if (e->kind==DESK_VRAM_WINDOW) {
        const struct desk_client *c=&d->clients[e->client];
        if (!vram_window_ok(d,c) || c->info.width!=e->width || c->info.height!=e->height) return 0;
        struct desk_box cb=desk_content(c);
        *ox=cb.x; *oy=cb.y;
    }
    if (e->kind==DESK_VRAM_HOLD) { *ox=d->animation.hold.box.x; *oy=d->animation.hold.box.y; }   /* fx-deskopen */
    if (y<*oy || y>=*oy+(int)e->height) return 0;
    if (e->kind==DESK_VRAM_HOLD && !d->animation.hold.clean[y-*oy]) return 0;
    if (vram_background_stale(e,y-*oy,0,0)) return 0;   /* fx-deskselect: spans are matched across the row */
    *row=src+(size_t)(y-*oy)*stride;
    return 1;
}
static int row_spans(struct desktop *d, int x0, int w, int y, struct desk_span *out)
{
    const uint32_t *row=d->pixels+(size_t)y*d->width;
    int n=0, end=x0+w, samples=(w+DESK_SPAN_MIN/2-1)/(DESK_SPAN_MIN/2); uint32_t cached=0;
    /* A run of DESK_SPAN_MIN (64) pixels holds two consecutive samples 32
     * pixels apart (x0+32k, x0+32(k+1)). pair[k]: some cache matches both.
     * Without any pair the row has no span; otherwise a span can only start
     * in the 32 pixels before a pair, so the scan skips everything else. */
    uint8_t pair[DESK_SPAN_SAMPLES]; int any=0;
    if (samples>DESK_SPAN_SAMPLES) return -1;
    memset(pair,0,sizeof(pair));
    for (int i=0;i<DESK_VRAM_ENTRIES;i++) {
        const uint32_t *src; int32_t ox, oy;
        if (!span_entry(d,i,y,&src,&ox,&oy)) continue;
        int previous=0;
        for (int k=0;k<samples;k++) {
            int x=x0+k*(DESK_SPAN_MIN/2);
            int match=x>=ox && x<ox+(int)d->vram[i].width && row[x]==src[x-ox];
            d->frame_stats.compare_px++;
            if (match && previous) { pair[k-1]=1; any=1; }
            previous=match;
        }
    }
    if (!any) return -1;
    for (int x=x0;x<end;) {
        int best=0, best_entry=-1; int32_t bsx=0, bsy=0;
        for (int i=0;i<DESK_VRAM_ENTRIES;i++) {
            const uint32_t *src; int32_t ox, oy;
            if (!span_entry(d,i,y,&src,&ox,&oy) || x<ox || x>=ox+(int)d->vram[i].width) continue;
            int limit=(ox+(int)d->vram[i].width<end ? ox+(int)d->vram[i].width : end)-x, run=0;
            const uint32_t *from=src+(x-ox);
            d->frame_stats.compare_px++;
            if (row[x]!=from[0]) continue;
            /* Whole 32-pixel chunks by memcmp, the last one pixel by pixel. */
            while (run<limit) {
                int chunk=limit-run<32 ? limit-run : 32;
                if (!memcmp(row+x+run,from+run,(size_t)chunk*4)) { run+=chunk; continue; }
                while (row[x+run]==from[run]) run++;
                break;
            }
            if (run>best) { best=run; best_entry=i; bsx=x-ox; bsy=(int32_t)d->vram[i].row+(y-oy); }
        }
        if (best>=DESK_SPAN_MIN) {
            if (n==DESK_SPAN_MAX) return -1;
            out[n++]=(struct desk_span){x,best,best_entry,bsx,bsy};
            cached+=(uint32_t)best; x+=best; continue;
        }
        /* No span here: go on at the next pixel that can start one. */
        int step=best>0 ? best : 1, k=(x+step-x0+DESK_SPAN_MIN/2-1)/(DESK_SPAN_MIN/2);
        while (k<samples && !pair[k]) k++;
        int next=k<samples ? x0+(k-1)*(DESK_SPAN_MIN/2)+1 : end;
        if (next<x+step) next=x+step;
        if (next>end) next=end;
        if (n && out[n-1].entry<0) out[n-1].w+=next-x;
        else { if (n==DESK_SPAN_MAX) return -1; out[n++]=(struct desk_span){x,next-x,-1,0,0}; }
        x=next;
    }
    return cached>=DESK_SPAN_ROW_PX ? n : -1;
}
static int span_emit(struct desktop *d, const struct desk_span *s, int n, int top, int rows)
{
    for (int i=0;i<n;i++) {
        if (s[i].entry>=0) {
            struct ciuki_accel_request q={.operation=CIUKI_ACCEL_COPY,
                .rect={s[i].sx,s[i].sy,s[i].x,top,(uint32_t)s[i].w,(uint32_t)rows}};
            if (frame_accel(d,&q)) return -2;
            d->frame_stats.accel_copies++; d->frame_stats.cache_rows+=(uint64_t)rows;
            continue;
        }
        struct ciuki_rect r={s[i].x,top,s[i].x,top,(uint32_t)s[i].w,(uint32_t)rows};
        if (frame_flush(d)) return -2;
        if (screen_present(d,&r)) return -1;
        d->frame_stats.lfb_bytes+=(uint64_t)r.width*r.height*(d->lfb_bytes_per_pixel ? d->lfb_bytes_per_pixel : 4);
        d->presents++; d->frame_stats.presents++;
    }
    return 0;
}
static int present_spans(struct desktop *d, int x0, int w, int y0, int y1)
{
    if (desk_span_match_disabled || w<DESK_SPAN_MIN || y1<=y0) return 1;
    struct desk_span a[DESK_SPAN_MAX], b[DESK_SPAN_MAX], *cur=a, *next=b;
    int count=0, top=y0;
    for (int y=y0;y<=y1;y++) {
        int n=0;
        if (y<y1 && (n=row_spans(d,x0,w,y,next))<0) { next[0]=(struct desk_span){x0,w,-1,0,0}; n=1; }
        if (y>y0) {
            int same=y<y1 && n==count;
            for (int i=0;same && i<n;i++)
                same=next[i].x==cur[i].x && next[i].w==cur[i].w && next[i].entry==cur[i].entry &&
                     (cur[i].entry<0 || (next[i].sx==cur[i].sx && next[i].sy==cur[i].sy+(y-top)));
            if (same) continue;
            int e=span_emit(d,cur,count,top,y-top);
            if (e) return e;
        }
        struct desk_span *t=cur; cur=next; next=t; count=n; top=y;
    }
    return 0;
}
static int present_box_raw(struct desktop *d, struct desk_box b);
/* fx-deskopen: the rows a hold committed this frame are, in video memory,
 * exactly the RAM rows it just copied: they reach the screen as one engine
 * copy, without the row comparisons a cache row needs. 1: b was presented
 * this way (with its other parts through the ordinary path). */
/* fx-animfluid round 3: b (inside the hold's box) as the kernel's row
 * present of the RAM frame (T23 6.33 ns a byte), not batch WRITE records the
 * Savage's kernel replays on the CPU (32 ns a byte, fx-animhw). Not during a
 * flip frame (its records name the page not shown). */
static int present_rows(struct desktop *d, struct desk_box b)
{
    if (b.w<=0 || b.h<=0) return 0;
    if (d->flip_frame) return present_box_raw(d,b);
    if (frame_flush(d)) return engine_failed(d);
    struct ciuki_rect r={b.x,b.y,b.x,b.y,(uint32_t)b.w,(uint32_t)b.h};
    if (screen_present(d,&r)) return -1;
    d->frame_stats.lfb_bytes+=(uint64_t)b.w*(uint64_t)b.h*(d->lfb_bytes_per_pixel ? d->lfb_bytes_per_pixel : 4);
    d->presents++; d->frame_stats.presents++;
    return 0;
}
/* The part of b inside the hold's box as rows (present_rows), the rest
 * through the ordinary path. */
static int present_rows_in(struct desktop *d, struct desk_box b, struct desk_box box)
{
    struct desk_box in;
    if (!desk_intersect(b,box,&in)) return present_box_raw(d,b);
    int e=present_rows(d,in);
    struct desk_box rest[4]={{b.x,b.y,b.w,in.y-b.y},{b.x,in.y+in.h,b.w,b.y+b.h-in.y-in.h},
                             {b.x,in.y,in.x-b.x,in.h},{in.x+in.w,in.y,b.x+b.w-in.x-in.w,in.h}};
    for (unsigned k=0;k<4 && !e;k++) if (rest[k].w>0 && rest[k].h>0) e=present_box_raw(d,rest[k]);
    return e;
}
static int present_hold(struct desktop *d, struct desk_box b, int *result)
{
    const struct desk_hold *h=&d->animation.hold;
    if (!h->committed || !h->vram_slot || !h->clean || d->vram[h->vram_slot].kind!=DESK_VRAM_HOLD || !(d->accel_caps&1u) ||
        !d->accel || d->restore_cpu_frame) return 0;
    const struct desk_vram_entry *e=&d->vram[h->vram_slot];
    struct desk_box in, piece[8];
    if (!desk_intersect(b,(struct desk_box){h->box.x,h->box.y,h->box.w,(int)e->height},&in)) return 0;
    /* fx-deskopen round 2: only the frozen pieces (a part a drag released
     * is the live scene, not the rows in video memory). */
    unsigned n=hold_frozen(h,in,piece);
    int any=0;
    for (unsigned k=0;k<n && !any;k++)
        for (int y=piece[k].y;y<piece[k].y+piece[k].h && !any;y++) any=h->clean[y-h->box.y];
    if (!any) return 0;
    *result=0;
    pixman_region32_t rest; pixman_region32_init_rect(&rest,b.x,b.y,(unsigned)b.w,(unsigned)b.h);
    /* Runs of clean rows by engine copy; the other rows (recomposed since,
     * a close's bands) through the ordinary path. */
    for (unsigned k=0;k<n && !*result;k++) {
        struct desk_box p=piece[k];
        pixman_region32_t cut; pixman_region32_init_rect(&cut,p.x,p.y,(unsigned)p.w,(unsigned)p.h);
        pixman_region32_subtract(&rest,&rest,&cut); pixman_region32_fini(&cut);
        for (int y=p.y;y<p.y+p.h && !*result;) {
            int clean=h->clean[y-h->box.y], end=y+1;
            while (end<p.y+p.h && h->clean[end-h->box.y]==clean) end++;
            struct desk_box run={p.x,y,p.w,end-y};
            if (clean==2) { y=end; continue; }   /* copied early (hold_commit_early): on the screen already */
            if (clean) {
                struct ciuki_accel_request q={.operation=CIUKI_ACCEL_COPY,
                    .rect={p.x-h->box.x,(int32_t)e->row+(y-h->box.y),p.x,y,(uint32_t)p.w,(uint32_t)(end-y)}};
                if (frame_accel(d,&q)) { pixman_region32_fini(&rest); *result=engine_failed(d); return 1; }
                d->frame_stats.accel_copies++; d->frame_stats.cache_rows+=(uint64_t)(end-y);
            } else *result=present_rows(d,run);   /* fx-animfluid round 3: rows, not CPU-replayed WRITE records */
            y=end;
        }
    }
    int m; const pixman_box32_t *r=pixman_region32_rectangles(&rest,&m);
    for (int k=0;k<m && !*result;k++) *result=present_rows_in(d,box_region(r[k]),h->box);
    pixman_region32_fini(&rest);
    return 1;
}
static int present_sprite(struct desktop *d, struct desk_box b, int *result);
/* fx-animfluid round 4: the part of clip that a ring hold shows from its
 * off-screen rows: what its image has uncovered (h->revealed) whose staged
 * scene is there (staged: not in todo; inside the rows it has), less the
 * image's own box (drawn into RAM this frame), a part a drag released
 * (composed live) and the software pointer (RAM carries it, video memory does
 * not). Empty when the hold is not a ring hold. */
static pixman_region32_t ring_early;   /* this frame's copies queued by ring_queue_early */
static int ring_early_valid;
static int ring_usable(const struct desktop *d)
{
    const struct desk_hold *h=&d->animation.hold;
    return h->active && h->sprite && h->ring && h->revealed && h->vram_slot>0 && h->vram_slot<DESK_VRAM_ENTRIES &&
        d->vram[h->vram_slot].kind==DESK_VRAM_HOLD && (d->accel_caps&1u) && d->accel && !d->restore_cpu_frame;
}
static void ring_region(struct desktop *d, struct desk_box clip, pixman_region32_t *out)
{
    const struct desk_hold *h=&d->animation.hold;
    pixman_region32_init(out);
    if (!ring_usable(d)) return;
    const struct desk_vram_entry *e=&d->vram[h->vram_slot];
    struct desk_box rows={h->box.x,h->box.y,h->box.w,(int)e->height}, in, a;
    if (!desk_intersect(clip,rows,&in)) return;
    pixman_region32_t cut;
    pixman_region32_fini(out); pixman_region32_init_rect(out,in.x,in.y,(unsigned)in.w,(unsigned)in.h);
    pixman_region32_intersect(out,out,(pixman_region32_t *)h->revealed);
    region_load(d,&cut,&h->todo); pixman_region32_subtract(out,out,&cut); pixman_region32_fini(&cut);
    /* fx-uiperf round 2: nor rows still to upload (desk_hold_adopt_prestage) */
    if (h->upload.count) { region_load(d,&cut,&h->upload); pixman_region32_subtract(out,out,&cut); pixman_region32_fini(&cut); }
    if (h->live.w>0 && h->live.h>0) {
        pixman_region32_init_rect(&cut,h->live.x,h->live.y,(unsigned)h->live.w,(unsigned)h->live.h);
        pixman_region32_subtract(out,out,&cut); pixman_region32_fini(&cut);
    }
    if (sprite_area(d,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&a)) {
        pixman_region32_init_rect(&cut,a.x,a.y,(unsigned)a.w,(unsigned)a.h);
        pixman_region32_subtract(out,out,&cut); pixman_region32_fini(&cut);
    }
    if (!d->hw_cursor) {
        struct desk_box p=pointer_box(d);
        if (p.w>0 && p.h>0) {
            pixman_region32_init_rect(&cut,p.x,p.y,(unsigned)p.w,(unsigned)p.h);
            pixman_region32_subtract(out,out,&cut); pixman_region32_fini(&cut);
        }
        if (d->cursor_valid && d->cursor_box.w>0 && d->cursor_box.h>0) {
            pixman_region32_init_rect(&cut,d->cursor_box.x,d->cursor_box.y,(unsigned)d->cursor_box.w,(unsigned)d->cursor_box.h);
            pixman_region32_subtract(out,out,&cut); pixman_region32_fini(&cut);
        }
    }
}
static void ring_copy(struct desktop *d, pixman_region32_t *region, int marked, int *failed)
{
    const struct desk_hold *h=&d->animation.hold;
    const struct desk_vram_entry *e=&d->vram[h->vram_slot];
    int n; const pixman_box32_t *r=pixman_region32_rectangles(region,&n);
    for (int k=0;k<n && !*failed;k++) {
        struct desk_box p=box_region(r[k]);
        struct ciuki_accel_request q={.operation=CIUKI_ACCEL_COPY,
            .rect={p.x-h->box.x,(int32_t)e->row+(p.y-h->box.y),p.x,p.y,(uint32_t)p.w,(uint32_t)p.h}};
        if (marked ? marked_copy(d,&q) : frame_accel(d,&q)) { *failed=1; break; }
        d->frame_stats.accel_copies++; d->frame_stats.cache_rows+=(uint64_t)p.h;
        ring_frame_px+=(uint64_t)p.w*(uint64_t)p.h;
    }
}
/* fx-animfluid round 4: at the end of a ring hold's frame step, what the
 * image uncovers this frame (fresh) goes to the screen at once as EXA-marked
 * engine copies (exaMarkSync), before the frame composes: the engine copies
 * while the CPU gives the RAM frame the same pixels and draws the image, and
 * the frame waits for the marker before its first CPU access to the screen
 * (redraw_frame marker_wait), as hold_commit_early. Without markers the
 * copies go with the frame's present (present_ring). */
static void ring_queue_early(struct desktop *d, pixman_region32_t *fresh)
{
    if (ring_early_valid) { pixman_region32_fini(&ring_early); ring_early_valid=0; }
    if (!ring_usable(d) || d->accel_markers<0 || !(d->accel_caps&CIUKI_ACCEL_CAP_MARKERS) || !d->frame_valid ||
        !d->scanout_valid || d->flip_front || d->flip_page || d->flip_frame || !pixman_region32_not_empty(fresh)) return;
    pixman_region32_t eligible;
    pixman_box32_t *x=pixman_region32_extents(fresh);
    ring_region(d,(struct desk_box){x->x1,x->y1,x->x2-x->x1,x->y2-x->y1},&eligible);
    pixman_region32_intersect(&eligible,&eligible,fresh);
    if (!pixman_region32_not_empty(&eligible)) { pixman_region32_fini(&eligible); return; }
    int failed=0;
    ring_copy(d,&eligible,1,&failed);
    if (failed) { pixman_region32_fini(&eligible); engine_failed(d); return; }
    ring_early=eligible; ring_early_valid=1;
}
/* fx-animfluid round 4: b inside a ring hold. Its part shown from the
 * off-screen rows (ring_region) is on the screen already when
 * ring_queue_early queued it, otherwise it is copied now (xf86-video-savage
 * SavagePrepareCopy/SavageCopy through the kernel's COPY, savage_exa.c); the
 * RAM frame was given the same pixels by scene_inner. The image's box goes
 * through present_sprite (its measured rate), the box's other rows (below the
 * off-screen rows, under the pointer, staged late) as the kernel's row
 * present (never CPU-replayed WRITE records), the rest through the other
 * paths. 1: b was presented this way. */
static int present_ring(struct desktop *d, struct desk_box b, int *result)
{
    const struct desk_hold *h=&d->animation.hold;
    struct desk_box in, a;
    if (!ring_usable(d) || !desk_intersect(b,h->box,&in)) return 0;
    pixman_region32_t ring, rest, image;
    ring_region(d,b,&ring);
    *result=0;
    if (pixman_region32_not_empty(&ring)) {
        pixman_region32_t late; pixman_region32_init(&late);
        pixman_region32_copy(&late,&ring);
        if (ring_early_valid) pixman_region32_subtract(&late,&late,&ring_early);
        int failed=0;
        ring_copy(d,&late,0,&failed);
        pixman_region32_fini(&late);
        if (failed) { pixman_region32_fini(&ring); *result=engine_failed(d); return 1; }
    }
    pixman_region32_init_rect(&rest,b.x,b.y,(unsigned)b.w,(unsigned)b.h);
    pixman_region32_subtract(&rest,&rest,&ring);
    pixman_region32_fini(&ring);
    pixman_region32_init(&image);
    if (sprite_area(d,b,&a)) {
        pixman_region32_t box; pixman_region32_init_rect(&box,a.x,a.y,(unsigned)a.w,(unsigned)a.h);
        pixman_region32_intersect(&image,&rest,&box); pixman_region32_subtract(&rest,&rest,&box);
        pixman_region32_fini(&box);
    }
    int n; const pixman_box32_t *r=pixman_region32_rectangles(&image,&n);
    for (int k=0;k<n && !*result;k++) {
        int held=0; struct desk_box p=box_region(r[k]);
        *result=present_sprite(d,p,&held) ? held : present_rows_in(d,p,h->box);
    }
    r=pixman_region32_rectangles(&rest,&n);
    for (int k=0;k<n && !*result;k++) *result=present_rows_in(d,box_region(r[k]),h->box);
    pixman_region32_fini(&image); pixman_region32_fini(&rest);
    return 1;
}
/* fx-animfluid round 2: the window image of an animation is photographic
 * rows the CPU scaled: no fill, copy or colour expansion can carry them, and
 * batch WRITE records are replayed by the kernel's CPU anyway on an engine
 * without a native WRITE (the Savage, fx-deskmotion section 1). They go as the
 * kernel's own row present (T23: 6.33 ns a byte, `[display] present ...
 * us=6078 bytes=960000`), the rest of b through the ordinary path. 1: b was
 * presented this way. */
static int present_sprite(struct desktop *d, struct desk_box b, int *result)
{
    struct desk_box a;
    const struct desk_hold *h=&d->animation.hold;
    /* Incremental completion already prepared these RAM rows. Sending
     * them through generic batch replay can capture/replay a whole cached
     * window after a GPU replacement (106 ms in the recovery probe). */
    if (h->finishing && (h->active || h->committed) && desk_intersect(b,h->box,&a)) {
        *result=present_rows_in(d,b,h->box);
        return 1;
    }
    /* fx-anim3d: while the 3D engine carries the motion (present_box leaves
     * the box it draws out), what the CPU presents is the staged scene the
     * image uncovers (and the image itself once it fades): the kernel's row
     * present, never CPU-replayed WRITE records (128 ns a pixel on the T23
     * against 25). */
    if (!d->restore_cpu_frame && !d->flip_frame && desk_anim3d_carried(d)) {
        /* The CPU image's rows (the fade) count in its measured rate, as in
         * the path below. Everything else of the frame (a minimise's path
         * over the taskbar) goes as rows too while the motion runs. */
        struct desk_box img; uint64_t t0=time_now(d);
        *result=present_rows(d,b);
        if (sprite_area(d,b,&img) && !desk_anim3d_owned(d,NULL)) sprite_frame_ns+=time_now(d)-t0;
        return 1;
    }
    if (!d->restore_cpu_frame && h->committed && h->rows_commit && desk_intersect(b,h->box,&a) && (uint64_t)a.w*(uint64_t)a.h>=4096u) {
        /* The commit of an image motion: the box's rows as the kernel's row present. */
        *result=0;
        if (frame_flush(d)) { *result=engine_failed(d); return 1; }
        struct ciuki_rect r={a.x,a.y,a.x,a.y,(uint32_t)a.w,(uint32_t)a.h};
        if (screen_present(d,&r)) { *result=-1; return 1; }
        d->frame_stats.lfb_bytes+=(uint64_t)a.w*(uint64_t)a.h*(d->lfb_bytes_per_pixel ? d->lfb_bytes_per_pixel : 4);
        d->presents++; d->frame_stats.presents++;
        struct desk_box rest[4]={{b.x,b.y,b.w,a.y-b.y},{b.x,a.y+a.h,b.w,b.y+b.h-a.y-a.h},
                                 {b.x,a.y,a.x-b.x,a.h},{a.x+a.w,a.y,b.x+b.w-a.x-a.w,a.h}};
        for (unsigned k=0;k<4 && !*result;k++) if (rest[k].w>0 && rest[k].h>0) *result=present_box_raw(d,rest[k]);
        return 1;
    }
    if (d->restore_cpu_frame || !d->animation.active || !d->animation.sprite.img) return 0;
    /* fx-uiperf round 2: the whole output (a recovery frame, a lost screen
     * repainted while a motion plays) is one present of the RAM frame, the
     * image's rows with the rest; split around the image, the part above it
     * went as 60 strips of 12 rows (host replay deskopen round9-loss-restore,
     * a restore out of its taskbar button in playback; the parent did the
     * same once its preparation ended). */
    if (b.x==0 && b.y==0 && (uint32_t)b.w==d->width && (uint32_t)b.h==d->height) return 0;
    if (!sprite_area(d,b,&a) || (uint64_t)a.w*(uint64_t)a.h<4096u) {
        /* The thin strips the moving image left (a few pixels wide, hundreds
         * of rows): one row present, not a batch record a row (T23: 25 us a
         * record, fx-deskaccel round 6). */
        if (b.w>=64 && b.h>=16) return 0;
        *result=0;
        if (frame_flush(d)) { *result=engine_failed(d); return 1; }
        struct ciuki_rect r={b.x,b.y,b.x,b.y,(uint32_t)b.w,(uint32_t)b.h};
        if (screen_present(d,&r)) { *result=-1; return 1; }
        d->frame_stats.lfb_bytes+=(uint64_t)b.w*(uint64_t)b.h*(d->lfb_bytes_per_pixel ? d->lfb_bytes_per_pixel : 4);
        d->presents++; d->frame_stats.presents++;
        return 1;
    }
    *result=0;
    if (frame_flush(d)) { *result=engine_failed(d); return 1; }
    struct ciuki_rect r={a.x,a.y,a.x,a.y,(uint32_t)a.w,(uint32_t)a.h};
    uint64_t t0=time_now(d);
    if (screen_present(d,&r)) { *result=-1; return 1; }
    d->frame_stats.lfb_bytes+=(uint64_t)a.w*(uint64_t)a.h*(d->lfb_bytes_per_pixel ? d->lfb_bytes_per_pixel : 4);
    d->presents++; d->frame_stats.presents++;
    sprite_frame_ns+=time_now(d)-t0;
    struct desk_box rest[4]={{b.x,b.y,b.w,a.y-b.y},{b.x,a.y+a.h,b.w,b.y+b.h-a.y-a.h},
                             {b.x,a.y,a.x-b.x,a.h},{a.x+a.w,a.y,b.x+b.w-a.x-a.w,a.h}};
    for (unsigned k=0;k<4 && !*result;k++) if (rest[k].w>0 && rest[k].h>0) *result=present_box_raw(d,rest[k]);
    return 1;
}
static int present_box_raw(struct desktop *d, struct desk_box b)
{
    int held;
    if (present_hold(d,b,&held)) return held;
    if (present_ring(d,b,&held)) return held;   /* fx-animfluid round 4 */
    if (present_sprite(d,b,&held)) return held;
    /* fx-deskaccel round 4: flip frames too; their records name the page
     * not shown (present_box_commands). 1: page 1 without the native
     * opcodes it needs: the plain path below, whose writes map. */
    if (!d->restore_cpu_frame && d->batch && (d->command_caps&(CIUKI_CAP_MONO|CIUKI_CAP_INVERT|CIUKI_CAP_KEYED))) {
        int e=present_box_commands(d,b);
        if (e<0 && accel_retry(e) && !d->flip_frame) {
            /* fx-picfreeze round 3: the kernel refused this box's batch at
             * admission (EBUSY: another process's 3D claim holds the engine,
             * fbdev accel_inflight; EAGAIN, EINTR): the refused batch did not
             * run, the queued stream before it completed (present_box_commands
             * flushed it first). The box goes to the screen by the CPU now,
             * and so does the rest of this frame (EXA: "Failure results in a
             * fallback to software rendering"), instead of failing the frame
             * and retrying the same batch on the next one (upd12q, third
             * stall: a GL demo's render3d claim, the desktop refused for 3 s).
             * Rows of the box an earlier batch of this call drew are written
             * again with the same RAM pixels. */
            d->restore_cpu_frame=1; d->engine_refused=1; d->frame_stats.accel_fallback++;
        } else if (e<0) return engine_failed(d);
        else if (!e) { if (d->flip_frame) d->frame_stats.flip_batch++; return 0; }
        else d->frame_stats.flip_batch_refused++;
    }

    int engine=(d->accel_caps&1u) && d->accel;
    /* 101-b: fills need no old pixels. Duplicate rows copy only a source
     * completed earlier in this call, so the first frame is eligible too.
     * Lease-generation recovery still takes its dedicated full-present path. */
    int cached=engine && d->vram_end && b.w>=DESK_VRAM_MIN_W;
    if (!engine || d->restore_cpu_frame) {
        struct ciuki_rect r={b.x,b.y,b.x,b.y,(uint32_t)b.w,(uint32_t)b.h};
        if (frame_flush(d)) return engine_failed(d);
        if (screen_present(d,&r)) return -1;
        d->frame_stats.lfb_bytes+=(uint64_t)b.w*b.h*(d->lfb_bytes_per_pixel ? d->lfb_bytes_per_pixel : 4);
        d->presents++; d->frame_stats.presents++; return 0;
    }
    int32_t hit_x=0, hit_y=0;
    int hit=cached ? vram_lookup(d,b,b.y,&hit_x,&hit_y) : -1;
    for (int y=b.y;y<b.y+b.h;) {
        const uint32_t *row=d->pixels+(size_t)y*d->width+b.x;
        int solid=b.w>=64;
        for (int x=1;solid && x<b.w;x++) if (row[x]!=row[0]) solid=0;
        if (!solid && hit>=0) {
            /* Consecutive rows served by the same cache: one engine copy. */
            int bottom=y+1; int32_t nx=0, ny=0;
            int next=-1;
            while (bottom<b.y+b.h && (next=vram_lookup(d,b,bottom,&nx,&ny))==hit &&
                   nx==hit_x && ny==hit_y+(bottom-y)) { bottom++; next=-1; }
            struct ciuki_accel_request q={.operation=CIUKI_ACCEL_COPY,
                .rect={hit_x,hit_y,b.x,y,(uint32_t)b.w,(uint32_t)(bottom-y)}};
            if (frame_accel(d,&q)) return engine_failed(d);
            d->frame_stats.accel_copies++;
            d->frame_stats.cache_rows+=(uint64_t)(bottom-y);
            y=bottom;
            if (y<b.y+b.h) {
                if (next>=0 || (next=vram_lookup(d,b,y,&nx,&ny))>=0) { hit=next; hit_x=nx; hit_y=ny; }
                else hit=-1;
            }
            continue;
        }
        /* Composition is complete, and the preceding span was presented in
         * this call. Equal non-solid rows can copy that scanout span without
         * retaining another RAM frame. A failure uses the normal full retry. */
        if (!solid && b.w>=64 && y>b.y &&
            !memcmp(row,row-d->width,(size_t)b.w*4)) {
            if (d->batch && !d->flip_frame && (d->command_caps&CIUKI_CAP_STRETCH) &&
                (d->command_native&(1u<<CIUKI_CMD_SCALED))) {
                int bottom=y+1;
                while (bottom<b.y+b.h && !memcmp(row,d->pixels+(size_t)bottom*d->width+b.x,(size_t)b.w*4)) bottom++;
                struct ciuki_batch_record r={.opcode=CIUKI_CMD_SCALED,.src=1,
                    .sx=b.x,.sy=y-1,.sw=(unsigned)b.w,.sh=1,.dx=b.x,.dy=y,
                    .dw=(unsigned)b.w,.dh=(unsigned)(bottom-y),.filter=CIUKI_FILTER_NEAREST_EDGE};
                if (frame_flush(d) || command_submit(d,&r,1,NULL,0)) return engine_failed(d);
                d->presents++; d->frame_stats.presents++;
                y=bottom;
                if (cached && y<b.y+b.h) hit=vram_lookup(d,b,y,&hit_x,&hit_y);
                continue;
            }
            struct ciuki_rect r={b.x,y-1,b.x,y,(uint32_t)b.w,1};
            if (screen_copy(d,&r)) return -1;
            y++;
            if (cached && y<b.y+b.h) hit=vram_lookup(d,b,y,&hit_x,&hit_y);
            continue;
        }
        int bottom=y+1;
        hit=-1;
        if (solid) {
            for (;bottom<b.y+b.h;bottom++) {
                const uint32_t *next=d->pixels+(size_t)bottom*d->width+b.x;
                int same=1;
                for (int x=0;x<b.w;x++) if (next[x]!=row[0]) { same=0; break; }
                if (!same) break;
            }
        } else {
            /* Upload distinct rows together, stopping before a duplicate so
             * its now-presented predecessor can supply a screen copy, and
             * before a row an offscreen cache can supply. */
            for (;bottom<b.y+b.h;bottom++) {
                const uint32_t *next=d->pixels+(size_t)bottom*d->width+b.x;
                if (b.w>=64 && !memcmp(next,next-d->width,(size_t)b.w*4)) break;
                if (cached && (hit=vram_lookup(d,b,bottom,&hit_x,&hit_y))>=0) break;
            }
        }
        if (bottom<b.y+b.h && hit<0 && cached && solid) hit=vram_lookup(d,b,bottom,&hit_x,&hit_y);
        struct ciuki_rect r={b.x,y,b.x,y,(uint32_t)b.w,(uint32_t)(bottom-y)};
        int filled=0;
        if (solid) {
            struct ciuki_accel_request q={.operation=CIUKI_ACCEL_FILL,.colour=row[0],.rect=r};
            if (frame_accel(d,&q)) return engine_failed(d);
            filled=1; d->frame_stats.accel_fills++;
        }
        if (!filled && cached) {
            /* fx-deskaccel round 2: rows partly equal to an off-screen cache. */
            int e=present_spans(d,b.x,b.w,y,bottom);
            if (e==-2) return engine_failed(d);
            if (e<0) return -1;
            if (!e) { y=bottom; continue; }
        }
        if (!filled) {
            if (frame_flush(d)) return engine_failed(d);
            if (screen_present(d,&r)) return -1;
            d->frame_stats.lfb_bytes+=(uint64_t)r.width*r.height*(d->lfb_bytes_per_pixel ? d->lfb_bytes_per_pixel : 4);
        }
        if (!filled) { d->presents++; d->frame_stats.presents++; }
        y=bottom;
    }
    return 0;
}
/* Attribute actual present calls intersecting each outstanding demo window.
 * A merged upload can include other damaged pixels; never estimate PCI time
 * from bytes or count that duration as additional compositor work. */
static int present_box_unowned(struct desktop *d, struct desk_box b);
static int present_box(struct desktop *d, struct desk_box b);
/* fx-anim3d: b composed and presented now, after the frame's own presents
 * (anim3d.c: the box a failed 3D frame did not show). */
void desk_present_now(struct desktop *d, struct desk_box b)
{
    struct desk_box in;
    if (!d->pixels || !desk_intersect(b,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&in)) return;
    scene(d,in);
    if (present_box(d,in)) d->scanout_valid=0;
    (void)frame_flush(d);
}
static int present_box(struct desktop *d, struct desk_box b)
{
    /* fx-animhw2 round 10: the first frame of a display generation (a mode
     * set, the return of a full-screen session or of a display lease:
     * desk_accel_reset) repaints a screen that holds nothing of the
     * desktop, and the kernel waits for it as one present call of the
     * whole framebuffer (present_call). So the whole output is presented
     * here as the RAM frame's rows in one call, before anything can cut it:
     * the box the 3D engine draws a window image into (its frame follows
     * this one's presents and draws over it, desk_anim3d_frame), the boxes
     * a GL window's swaps own (the new generation has none of their frames;
     * the program draws again for it, desk_gpu_window_regenerated), a
     * hold's rows in video memory (vram_reset freed them) and the moving
     * image's own present. Not in a flip frame (never a generation's first:
     * restore_cpu_frame keeps it on page 0). */
    if (d->generation_frame && !d->flip_frame && !b.x && !b.y && b.w==(int32_t)d->width && b.h==(int32_t)d->height)
        return present_rows(d,b);
    /* fx-anim3d: the window image the 3D engine copies to the screen this
     * frame (desk_anim3d_frame) is never presented from RAM, which holds the
     * scene there. */
    struct desk_box gpu, in;
    if (desk_anim3d_owned(d,&gpu) && desk_intersect(b,gpu,&in)) {
        struct desk_box rest[4]={{b.x,b.y,b.w,in.y-b.y},{b.x,in.y+in.h,b.w,b.y+b.h-in.y-in.h},
                                 {b.x,in.y,in.x-b.x,in.h},{in.x+in.w,in.y,b.x+b.w-in.x-in.w,in.h}};
        int result=0;
        for (unsigned k=0;k<4 && !result;k++) if (rest[k].w>0 && rest[k].h>0) result=present_box(d,rest[k]);
        return result;
    }
    /* fx-glwindow: the GPU-owned boxes keep the client's swapped frame. */
    if (d->gpu_windows) {
        pixman_region32_t owned;
        if (gpu_owned(d,&owned)) {
            pixman_region32_t rest;
            pixman_region32_init_rect(&rest,b.x,b.y,(unsigned)b.w,(unsigned)b.h);
            int result=0;
            if (pixman_region32_subtract(&rest,&rest,&owned)) {
                int n; const pixman_box32_t *r=pixman_region32_rectangles(&rest,&n);
                for (int k=0;k<n && !result;k++) result=present_box_unowned(d,box_region(r[k]));
            } else result=present_box_unowned(d,b);
            pixman_region32_fini(&rest); pixman_region32_fini(&owned);
            return result;
        }
        pixman_region32_fini(&owned);
    }
    return present_box_unowned(d,b);
}
static int present_box_unowned(struct desktop *d, struct desk_box b)
{
    /* One bit per client slot (fx-bc-w32q round 4: more than 64 slots). */
    uint64_t mask[(DESK_CLIENTS+63)/64]={0}; int any=0;
    for (unsigned n=0;n<painter_count(d);n++) {
        int i=painter_slot(d,n);
        struct desk_client *c=&d->clients[i];struct desk_box cut;
        if (c->gfx_timing && c->gfx_pending && !c->gfx_reply_pending &&
            !c->minimized && !c->collapsed && desk_intersect(b,desk_content(c),&cut)) { mask[i/64]|=1ull<<(i%64); any=1; }
    }
    uint64_t begin=any ? time_now(d) : 0;
    int result=present_box_raw(d,b);
    if (any) {
        uint64_t elapsed=time_now(d)-begin;
        for (int i=0;i<DESK_CLIENTS;i++) if (mask[i/64]&(1ull<<(i%64))) d->clients[i].gfx_stats.copy_ns+=elapsed;
    }
    return result;
}
/* f2-95: a frame's damage as an X11 region: the list's union clipped to
 * the screen. Should the pool be exhausted, the list's covering box is used
 * (it needs no storage): a frame is never refused for region memory. */
static void region_load(struct desktop *d, pixman_region32_t *region, const struct desk_damage *list)
{
    pixman_box32_t boxes[DESK_DAMAGE_MAX], all={0,0,0,0}; unsigned n=0;
    for (unsigned i=0;i<list->count && i<DESK_DAMAGE_MAX;i++) {
        struct desk_box b;
        if (!desk_intersect(list->boxes[i],(struct desk_box){0,0,(int)d->width,(int)d->height},&b)) continue;
        boxes[n]=region_box(b);
        if (!n) all=boxes[0];
        else {
            if (boxes[n].x1<all.x1) all.x1=boxes[n].x1;
            if (boxes[n].y1<all.y1) all.y1=boxes[n].y1;
            if (boxes[n].x2>all.x2) all.x2=boxes[n].x2;
            if (boxes[n].y2>all.y2) all.y2=boxes[n].y2;
        }
        n++;
    }
    if (!pixman_region32_init_rects(region,boxes,(int)n))
        pixman_region32_init_rect(region,all.x1,all.y1,(unsigned)(all.x2-all.x1),(unsigned)(all.y2-all.y1));
}
/* Compose (present=0) or present (present=1) every rectangle of a region
 * except the cut, a destination the engine or the RAM copy already holds.
 * Without memory for the subtraction the whole region is used: the cut
 * holds the same composed pixels, so the superset is only redundant. */
static int region_each(struct desktop *d, const pixman_region32_t *region, const pixman_region32_t *cut, int present)
{
    pixman_region32_t clipped; const pixman_region32_t *use=region;
    pixman_region32_init(&clipped);
    if (cut && pixman_region32_subtract(&clipped,region,cut)) use=&clipped;
    int n, result=0; const pixman_box32_t *r=pixman_region32_rectangles(use,&n);
    for (int k=0;k<n && !result;k++) {
        struct desk_box b=box_region(r[k]);
        if (present) { d->frame_stats.damage_px+=(uint64_t)b.w*b.h; result=present_box(d,b); }
        else {
            /* fx-deskopen: frozen rows are a copy of the held image, not a composition. */
            uint64_t frozen=d->animation.hold.frozen_px, copied=uncomposed_px;
            scene(d,b);
            frozen=d->animation.hold.frozen_px-frozen; copied=uncomposed_px-copied;
            uint64_t area=(uint64_t)b.w*b.h, skip=frozen+copied;
            d->frame_stats.scene_px+=area>skip ? area-skip : 0; d->frame_stats.copy_bytes+=frozen*DESK_COPY_BYTES_PX;
        }
    }
    pixman_region32_fini(&clipped);
    return result;
}
static int region_covers(const pixman_region32_t *region, struct desk_box box)
{
    pixman_box32_t b=region_box(box);
    return pixman_region32_contains_rectangle(region,&b)==PIXMAN_REGION_IN;
}
/* ---- fx-doswin3 round 3: direct presentation of an unobscured DOS window ----
 * A DOS game window's frame changes hundreds of full-width rows of the DOS
 * Box surface (DOOM: about 346 a frame, Wolfenstein 3-D 213). Composing
 * them into the RAM frame (client_rows) and presenting that frame row by
 * row (present_box_raw alternates a one-row upload and a one-row engine
 * copy for each line-doubled pair) cost the T23 about 50 us of desktop time
 * per row (trial 5bb73dba). When every damaged box shows only that window
 * (client_only: on top, no shadow, overlay, menu, chrome or other window
 * over it), the surface is 1:1 with the content and nothing else needs the
 * RAM frame this frame, the damage is presented straight from the
 * window's own surface: one present request per damaged run of rows, the
 * kernel's ordinary surface-to-scanout path (grants.c grant_present, as for
 * the desktop's own surface). The RAM frame keeps older pixels there
 * (direct_stale) until a frame that composes, presents, copies or reads
 * those pixels recomposes them first (direct_settle_damage), or
 * desk_direct_settle does before a screen capture. */
/* 1: eligible; 0: frame state; -1: pointer (fx-doswin counts them apart). */
static int direct_frame_eligible(struct desktop *d)
{
    if (!d->damage.count || d->move_damage.count || d->present_damage.count || d->copy_pending ||
        !d->frame_valid || !d->scanout_valid || d->restore_cpu_frame || d->recovering_fence || d->saver_active) return 0;
    struct desk_box access[2];
    if (desk_access_overlay && desk_access_overlay(d,access)) return 0;  /* the Magnifier mirrors the RAM frame */
    /* The hardware pointer, or a software pointer that no damaged box
     * touches (its save-under is the RAM frame's). */
    if (d->hw_cursor_shown && !d->hw_cursor) return -1;
    if (!d->hw_cursor && (!d->cursor_valid || d->cursor_dirty || d->v3_cursor_hidden || d->v3_cursor_id)) return -1;
    return 1;
}
/* fx-doswin: a frame whose damage meets a visible DOS window's content. */
static int direct_dos_damaged(const struct desktop *d)
{
    for (int i=0;i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (!c->dosbox || !desk_scene_visible(d,c) || c->collapsed) continue;
        struct desk_box content=desk_content(c), b;
        for (unsigned k=0;k<d->damage.count;k++) if (desk_intersect(d->damage.boxes[k],content,&b)) return 1;
    }
    return 0;
}
static int direct_refuse(struct desktop *d, uint64_t *reason)
{
    if (d->damage.count && direct_dos_damaged(d)) (*reason)++;
    return -1;
}
static int direct_client(struct desktop *d)
{
    struct desk_frame_stats *s=&d->frame_stats;
    int eligible=direct_frame_eligible(d);
    if (eligible<=0) return direct_refuse(d,eligible ? &s->direct_refused_cursor : &s->direct_refused_frame);
    int index=-1;
    for (unsigned i=0;i<d->damage.count;i++) {
        struct desk_box b, ignored;
        if (!desk_intersect(d->damage.boxes[i],(struct desk_box){0,0,(int)d->width,(int)d->height},&b)) continue;
        int only=client_only(d,b);
        if (only<0 || (index>=0 && only!=index)) return direct_refuse(d,&s->direct_refused_damage);
        if (!d->hw_cursor && d->cursor_valid && desk_intersect(b,d->cursor_box,&ignored)) return direct_refuse(d,&s->direct_refused_cursor);
        index=only;
    }
    if (index<0) return -1;
    const struct desk_client *c=&d->clients[index];
    struct desk_box content=desk_content(c);
    if (!c->dosbox || c->surface<0 || content.w!=(int)c->info.width || content.h!=(int)c->info.height ||
        c->gfx_width || c->gfx_height) return c->dosbox ? direct_refuse(d,&s->direct_refused_geometry) : -1;
    return index;
}
static int direct_present(struct desktop *d, int index)
{
    const struct desk_client *c=&d->clients[index];
    struct desk_box content=desk_content(c);
    pixman_region32_t region; region_load(d,&region,&d->damage);
    int n, result=0; const pixman_box32_t *r=pixman_region32_rectangles(&region,&n);
    for (int k=0;k<n && !result;k++) {
        struct desk_box b=box_region(r[k]);
        struct ciuki_rect rect={b.x-content.x,b.y-content.y,b.x,b.y,(uint32_t)b.w,(uint32_t)b.h};
        desk_damage_add(&d->direct_stale,b,d->width,d->height);
        if (present_call(d,c->surface,&rect)) {
            /* fx-picfreeze: a window surface that is no longer this
             * desktop's descriptor (EBADF) is never presented straight
             * again; its mapping still feeds the composed path. */
            if (d->present_error==EBADF) direct_surface_lost(d,index);
            result=-1; break;
        }
        uint64_t px=(uint64_t)b.w*b.h;
        d->frame_stats.damage_px+=px; d->frame_stats.direct_px+=px;
        d->frame_stats.lfb_bytes+=px*(d->lfb_bytes_per_pixel ? d->lfb_bytes_per_pixel : 4);
        d->presents++; d->frame_stats.presents++;
    }
    pixman_region32_fini(&region);
    if (!result && n && d->play_frame && c->play_dirty) d->clients[index].play_drawn=1;
    return result;
}
/* A frame that is not direct recomposes the stale boxes (and presents them
 * again) before anything reads the RAM frame there: when it moves or copies
 * windows, draws a software pointer, shows the Magnifier, or its damage
 * touches them. Scroll and old-pixel command plans, which compare the RAM
 * frame with the scanout, are skipped in that frame. */
static void direct_settle_damage(struct desktop *d)
{
    if (!d->direct_stale.count) return;
    int settle=d->copy_pending || d->move_damage.count || !d->frame_valid || !d->scanout_valid;
    int soft=!d->hw_cursor && !d->hw_cursor_shown;
    struct desk_box access[2];
    if (desk_access_overlay && desk_access_overlay(d,access)) settle=1;
    for (unsigned i=0;!settle && i<d->direct_stale.count;i++) {
        struct desk_box ignored;
        if (soft && ((d->cursor_valid && desk_intersect(d->direct_stale.boxes[i],d->cursor_box,&ignored)) ||
                     desk_intersect(d->direct_stale.boxes[i],pointer_box(d),&ignored))) settle=1;
        for (unsigned j=0;!settle && j<d->damage.count;j++) if (desk_intersect(d->direct_stale.boxes[i],d->damage.boxes[j],&ignored)) settle=1;
        for (unsigned j=0;!settle && j<d->present_damage.count;j++) if (desk_intersect(d->direct_stale.boxes[i],d->present_damage.boxes[j],&ignored)) settle=1;
    }
    if (!settle) return;
    for (unsigned i=0;i<d->direct_stale.count;i++) desk_damage_add(&d->damage,d->direct_stale.boxes[i],d->width,d->height);
    d->direct_stale.count=0; d->direct_settling=1;
}
/* Before a reader of the RAM frame (Print Screen, the graphics benchmark):
 * one composed frame first (direct_settling forces it), which also resolves
 * a pending move, whose copy source is the RAM frame of the old geometry,
 * and presents the recomposed boxes. If that frame cannot run now (a
 * leased display, monitor off), the boxes stay damaged for the scanout and,
 * without a pending move, are composed for the reader. */
void desk_direct_settle(struct desktop *d)
{
    /* fx-deskaccel: RAM rows an engine move left older than the scanout. */
    int accel=desk_accel_stale_hit && desk_accel_settle_all &&
        desk_accel_stale_hit(d,(struct desk_box){0,0,(int)d->width,(int)d->height});
    if (accel) desk_accel_settle_all(d);
    if (!d->direct_stale.count && !d->copy_pending && !accel) return;
    struct desk_damage stale=d->direct_stale;
    for (unsigned i=0;i<stale.count;i++) desk_damage_add(&d->damage,stale.boxes[i],d->width,d->height);
    d->direct_stale.count=0; d->direct_settling=1;
    (void)desk_redraw(d);
    if (!d->copy_pending && d->damage.count)
        for (unsigned i=0;i<stale.count;i++) scene(d,stale.boxes[i]);
    if (accel && !d->copy_pending && d->damage.count) scene(d,(struct desk_box){0,0,(int)d->width,(int)d->height});
}
static void latency_record(struct desktop *d, uint64_t latency)
{
    struct desk_frame_stats *s=&d->stats;
    uint64_t bucket=latency/1000000ull;
    if (bucket>=DESK_LATENCY_BUCKETS) bucket=DESK_LATENCY_BUCKETS-1;
    d->latency_buckets[bucket]++; s->completed++;
    if (latency>s->frame_max_ns) s->frame_max_ns=latency;
    uint64_t rank=s->completed-s->completed/20, count=0;
    for (unsigned i=0;i<DESK_LATENCY_BUCKETS;i++) {
        count+=d->latency_buckets[i];
        if (count>=rank) {
            s->frame_p95_ns=i==DESK_LATENCY_BUCKETS-1 ? s->frame_max_ns : (i+1)*1000000ull;
            break;
        }
    }
}
/* All fields are uint64_t counters (desktop.h): summed as an array, the two
 * maxima kept as maxima. */
static void stats_add(struct desk_frame_stats *sum, const struct desk_frame_stats *s)
{
    _Static_assert(sizeof(struct desk_frame_stats)%sizeof(uint64_t)==0,"frame stats are uint64_t counters");
    uint64_t p95=sum->frame_p95_ns>s->frame_p95_ns ? sum->frame_p95_ns : s->frame_p95_ns;
    uint64_t max=sum->frame_max_ns>s->frame_max_ns ? sum->frame_max_ns : s->frame_max_ns;
    uint64_t a[sizeof(*sum)/sizeof(uint64_t)], b[sizeof(*s)/sizeof(uint64_t)];
    memcpy(a,sum,sizeof(a)); memcpy(b,s,sizeof(b));
    for (size_t k=0;k<sizeof(a)/sizeof(a[0]);k++) a[k]+=b[k];
    memcpy(sum,a,sizeof(a));
    sum->frame_p95_ns=p95; sum->frame_max_ns=max;
}
void desk_stats_total(const struct desktop *d, struct desk_frame_stats *out)
{
    *out=d->stats_sum;
    stats_add(out,&d->stats);
}
/* fx-doswin: 0 (no record) when no DOS window was damaged in the sample. */
int desk_dos_direct_line(const struct desk_frame_stats *s,char *line,size_t size)
{
    uint64_t refused=s->direct_refused_frame+s->direct_refused_cursor+s->direct_refused_damage+s->direct_refused_geometry;
    if (!s->direct_px && !refused) return 0;
    int n=snprintf(line,size,"[desktop] dos-direct direct_px=%llu composed_frames=%llu frame=%llu cursor=%llu damage=%llu geometry=%llu\n",
        (unsigned long long)s->direct_px,(unsigned long long)refused,(unsigned long long)s->direct_refused_frame,
        (unsigned long long)s->direct_refused_cursor,(unsigned long long)s->direct_refused_damage,
        (unsigned long long)s->direct_refused_geometry);
    return n>0 && (size_t)n<size ? n : 0;
}
void desk_stats_sample(struct desktop *d)
{
    stats_add(&d->stats_sum,&d->stats);   /* fx-endtask: the totals never go backwards */
    d->sample=d->stats;
    memset(&d->stats,0,sizeof(d->stats));
    memset(d->latency_buckets,0,sizeof(d->latency_buckets));
}
extern void desk_v3_present_complete(struct desktop *) __attribute__((weak));
/* Control-panel previews also link the compositor without the v3 server. */
extern void desk_v3_restore_frame(struct desktop *,uint64_t) __attribute__((weak));
int desk_pointer_sync(struct desktop *d)
{
    if (d->pointer_resync && d->pointer_position) {
        int e=d->pointer_position(d,0);
        if (e) return e;
        d->pointer_resync=0;
        /* Another owner may have left a hardware cursor, even without a
         * mode change. Hide it through the ordinary retry/fence path before
         * software can draw. Never assume it is hidden on activation. */
        d->hw_cursor=0; d->hw_cursor_shown=d->accel!=NULL;
        d->hw_colour_cursor=0;
        d->cursor_loaded=DESK_CURSOR_COUNT; d->cursor_dirty=1;
        /* fx-animfluid round 5: a frame composed while concealed stays (the RAM
         * frame is the desktop's own memory): only the screen is presented again. */
        if (desk_reveal_presentable(d)) {
            d->scanout_valid=0;
            desk_damage_add(&d->present_damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
        } else d->frame_valid=d->scanout_valid=0;
    }
    return 0;
}
/* fx-t31-ui: publish the state the kernel's motion-time hardware pointer
 * follows (drivers/pointer_track.c, INPUT_POINTER_TRACK). Armed only while
 * a two-colour hardware cursor of the current shape is shown and the
 * desktop moves it by the plain speed/clip arithmetic the kernel repeats;
 * every other pointer (software, colour, hidden, captured, relative, saver,
 * power, lease) disarms it, so the desktop alone moves that pointer. Sent
 * only when it changes; a refusal disarms. */
/* fx-t31-ui review: programs linking the compositor without the shell's
 * settings (LOGON) get this default (1:1); settings.c's definition wins
 * elsewhere. A weak default definition, never an undefined weak symbol
 * (sdk/tests/check_sdk.py refuses those in app ELFs). */
__attribute__((weak)) int cfg_mouse_numerator(int speed) { (void)speed; return 8; }
static void pointer_track_state(struct desktop *d)
{
#ifndef INPUT_POINTER_TRACK
    (void)d;   /* an SDK sysroot older than the fx-t31-ui ABI: the desktop moves the pointer alone */
#else
    if (!d->pointer_track) return;
    struct ciuki_pointer_track t={.size=sizeof(t)};
    const struct desk_client *v=d->v3_pointer_window>0 && d->v3_pointer_window<=DESK_CLIENTS ?
        &d->clients[d->v3_pointer_window-1] : NULL;
    /* The hotspot is the current shape's, also just before it replaces the
     * loaded one (pointer_load with SET_SHOW at the tracker's position). */
    int armed=d->accel && d->hw_cursor && d->hw_cursor_shown && !d->hw_colour_cursor &&
        !d->v3_cursor_hidden && !d->v3_cursor_id &&
        !d->power.state && !d->recovering_fence && !d->v3_lease_state && !d->saver_active &&
        d->input_sequence && !(v && (v->v3_pointer&(DESK_V3_RELATIVE|DESK_V3_HIDDEN))) &&
        !(d->shell && d->sh.cfg.mouse_trails>1);
    struct desk_box clip={0,0,(int)d->width,(int)d->height};
    if (armed && v && (v->v3_pointer&DESK_V3_CLIP) && !desk_intersect(v->v3_clip,clip,&clip)) armed=0;
    if (armed) {
        struct desk_box b=pointer_box(d);
        t.generation=d->accel_generation; t.flags=CIUKI_POINTER_TRACK_ARMED; t.sequence=d->input_sequence;
        t.x=d->mouse_x; t.y=d->mouse_y; t.hot_x=d->mouse_x-b.x; t.hot_y=d->mouse_y-b.y;
        t.threshold1=d->shell ? (uint32_t)d->sh.cfg.mouse_threshold1 : 6u;
        t.threshold2=d->shell ? (uint32_t)d->sh.cfg.mouse_threshold2 : 10u;
        t.acceleration=d->shell ? (uint32_t)d->sh.cfg.mouse_acceleration : 1u;
        t.speed=d->shell ? (uint32_t)cfg_mouse_numerator((d->sh.cfg.mouse_spi_speed+1)/2) : 8u;
        t.rx=d->shell ? d->sh.motion_rx : 0; t.ry=d->shell ? d->sh.motion_ry : 0;
        if (v && (v->v3_pointer&DESK_V3_CLIP)) {
            t.flags|=CIUKI_POINTER_TRACK_CLIP; t.clip_x=clip.x; t.clip_y=clip.y; t.clip_w=clip.w; t.clip_h=clip.h;
        }
    }
    /* fx-gamecursor: during a lease, the leased program's shown pointer on
     * the lease's generation (desk_lease_pointer_tick), clipped to the
     * leased screen where the desktop confines its pointer (input.c
     * desk_lease_pointer_confine) and to the holder's ClipCursor. */
    const struct desk_lease_pointer *lp=&d->lease_pointer;
    /* fx-hlmenu4 (T23 upd13r boot 151): armed from the turn the pointer is
     * to be shown, not only once shown, so the SET_SHOW or MOVE+SHOW that
     * shows it (a new lease, ShowCursor back to 0, a DirectInput release)
     * takes the kernel's position (fbdev.c: the tracker's position wins):
     * while the lease route carries the mouse, mouse_x/mouse_y are where
     * the route was armed, and the pointer appeared there (the centre) for
     * a turn before the tracker moved it to where the mouse is. */
    if ((d->v3_lease_state==1 && !d->v3_lease_composed && !d->v3_mode_hold_until) && lp->generation && (lp->shown || lp->wanted) && lp->tracked &&
        d->input_sequence && !d->power.state) {
        struct desk_box lc=lp->clip;
        if (!(v && v->pid==d->v3_lease_pid && (v->v3_pointer&DESK_V3_CLIP) && !desk_intersect(v->v3_clip,lp->clip,&lc))) {
            armed=1;
            t=(struct ciuki_pointer_track){.size=sizeof(t),.generation=lp->generation,
                .flags=CIUKI_POINTER_TRACK_ARMED|CIUKI_POINTER_TRACK_CLIP,.sequence=d->input_sequence,
                .x=d->mouse_x,.y=d->mouse_y,.hot_x=lp->hot_x,.hot_y=lp->hot_y,
                .threshold1=d->shell ? (uint32_t)d->sh.cfg.mouse_threshold1 : 6u,
                .threshold2=d->shell ? (uint32_t)d->sh.cfg.mouse_threshold2 : 10u,
                .acceleration=d->shell ? (uint32_t)d->sh.cfg.mouse_acceleration : 1u,
                .speed=d->shell ? (uint32_t)cfg_mouse_numerator((d->sh.cfg.mouse_spi_speed+1)/2) : 8u,
                .rx=d->shell ? d->sh.motion_rx : 0,.ry=d->shell ? d->sh.motion_ry : 0,
                .clip_x=lc.x,.clip_y=lc.y,.clip_w=lc.w,.clip_h=lc.h};
#ifdef CIUKI_POINTER_TRACK_MAP
            /* fx-gamecursor2: the desktop's space and its map onto the
             * leased mode (lease_pointer_mapping). */
            t.flags|=CIUKI_POINTER_TRACK_MAP;
            t.map_x=lp->map_x; t.map_y=lp->map_y; t.origin_x=lp->origin_x; t.origin_y=lp->origin_y;
            t.divisor=lp->divisor>0 ? (uint32_t)lp->divisor : 1u; t.scale=lp->scale>0 ? (uint32_t)lp->scale : 1u;
            t.space_width=d->width; t.space_height=d->height;
#endif
        }
    }
    _Static_assert(sizeof(t)==sizeof(d->pointer_published),"pointer track record");
    struct ciuki_pointer_track was; memcpy(&was,d->pointer_published,sizeof(was));
    if (!memcmp(&t,&was,sizeof(t))) return;
    if (!armed && !(was.flags&CIUKI_POINTER_TRACK_ARMED) && was.size) return;
    int saved=errno, e=d->pointer_track(d,&t);
    if (e) {
        /* fx-t31-ui review: a kernel without the tracker stops the
         * publications for good; another refusal disarms once and the
         * refused state is remembered, so it is not sent again every frame
         * (the first image sent two failing calls per frame). */
        d->pointer_track_errors++;
        if (e==-ENOTTY || e==-ENOSYS || e==-EOPNOTSUPP) { d->pointer_track=NULL; errno=saved; return; }
        if (armed && (was.flags&CIUKI_POINTER_TRACK_ARMED)) {
            struct ciuki_pointer_track off={.size=sizeof(off)};
            (void)d->pointer_track(d,&off);
        }
    }
    memcpy(d->pointer_published,&t,sizeof(t));
    errno=saved;
#endif
}
/* --- fx-gamecursor (begin): the leased program's pointer ---
 * Windows 98 keeps the system pointer over an exclusive full-screen program:
 * the display driver's cursor (Windows 95 DDK "Cursor Support": hardware
 * cursor, else the DIB engine's software cursor) is shown while the
 * program's display count is >= 0 (Microsoft ShowCursor: "displayed only if
 * the display count is greater than or equal to 0"; SetCursor(NULL) removes
 * it; Wine 10.0 server/queue.c set_cursor: new_cursor = cursor_count < 0 ? 0
 * : cursor), with the shape of its last SetCursor, whatever surface is on
 * screen: DirectDraw never hides it (Wine 10.0 ddraw.c
 * ddraw_set_cooperative_level only clips it), an exclusive DirectInput
 * SysMouse removes it until unacquired (IDirectInputDevice8::
 * SetCooperativeLevel remarks; user32 sends DESK_V3_HIDDEN), and programs
 * that draw their own pointer hide it with ShowCursor(FALSE).
 * USER sends that state with every DESK_SET_CURSOR (shape, bitmap id, the
 * thread's effective count; icons.c publish). While a lease suspends the
 * desktop's display grant the kernel admits only the three cursor requests
 * on the lease's framebuffer generation (proc/grants.c grant_lease_cursor):
 * the newest SetCursor of the holder (any of its windows; a native holder
 * only once it set a pointer during the lease) is loaded as a two-colour
 * hardware cursor and moved with the desktop's pointer; the kernel's
 * motion-time tracker moves it between frames when the leased screen is
 * the desktop's coordinate box (pointer_track_state). fx-gamecursor2: a mode
 * without a hardware cursor gets the kernel's software pointer, colour and
 * animated shapes go as CIUKI_ACCEL_CURSOR_ARGB, and the tracker maps the
 * desktop's space onto scaled leases; only an older kernel's -EOPNOTSUPP
 * ends the pointer for that lease. One bounded record per lease:
 * [desktop] lease-pointer. */
static int lease_pointer_source(const struct desktop *d)
{
    int best=-1; uint32_t serial=0;
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *c=&d->clients[k];
        if (!c->pid || c->pid!=d->v3_lease_pid || !c->cursor_serial) continue;
        if (best<0 || (int32_t)(c->cursor_serial-serial)>0) { best=k; serial=c->cursor_serial; }
    }
    if (best>=0) return best;
    /* A Win32 holder that never set one shows the system's (count 0 with
     * a mouse: Microsoft ShowCursor). */
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *c=&d->clients[k];
        if (c->window && c->window_id && c->window_id==d->v3_lease_window && c->pid==d->v3_lease_pid &&
            c->version==DESK_V3_VERSION) return k;
    }
    return -1;
}
/* An image's opaque pixels (alpha >= 128) in black or white by luminance:
 * the leased mode's cursor is the two-colour one. */
static void lease_raster_threshold(const uint32_t *px, unsigned size, unsigned hot_x, unsigned hot_y,
                                   struct desk_cursor_raster *r)
{
    memset(r,0,sizeof(*r)); r->width=r->height=32;
    unsigned n=size>32 ? 32 : size;
    for (unsigned y=0;y<n;y++) for (unsigned x=0;x<n;x++) {
        unsigned sx=size>32 ? x*size/32 : x, sy=size>32 ? y*size/32 : y;
        uint32_t v=px[sy*size+sx], bit=0x80000000u>>x;
        if ((v>>24)<128u) continue;
        r->mask[y]|=bit;
        if ((((v>>16)&255u)*299u+((v>>8)&255u)*587u+(v&255u)*114u)/1000u>=128u) r->image[y]|=bit;
    }
    r->hot_x=size>32 ? hot_x*32/size : hot_x; r->hot_y=size>32 ? hot_y*32/size : hot_y;
    if (r->hot_x>31) r->hot_x=31;
    if (r->hot_y>31) r->hot_y=31;
}
/* fx-gamecursor2: an image frame that the two-colour cursor shows exactly
 * (opaque black or white, transparent, the translucent black drop shadow
 * left out), as image_raster decides for the desktop's own pointer. */
static int lease_frame_raster(const uint32_t *px, unsigned size, unsigned hot_x, unsigned hot_y,
                              struct desk_cursor_raster *r)
{
    if (!size || size>32) return 0;
    memset(r,0,sizeof(*r)); r->width=r->height=32; r->hot_x=hot_x; r->hot_y=hot_y;
    for (unsigned y=0;y<size;y++) for (unsigned x=0;x<size;x++) {
        uint32_t v=px[y*size+x], bit=0x80000000u>>x;
        if (!(v>>24) || ((v>>24)!=255u && !(v&0xffffffu))) continue;
        if ((v>>24)!=255u || ((v&0xffffffu) && (v&0xffffffu)!=0xffffffu)) return 0;
        r->mask[y]|=bit;
        if (v&0xffffffu) r->image[y]|=bit;
    }
    return 1;
}
/* fx-gamecursor2: the colour frame sent with CIUKI_ACCEL_CURSOR_ARGB
 * (straight-alpha ARGB, at most 32x32 as SM_CXCURSOR; larger images are
 * sampled down as lease_raster_threshold does). */
static uint32_t lease_argb[32*32];
static void lease_frame_argb(const uint32_t *px, unsigned size, unsigned hot_x, unsigned hot_y,
                             struct desk_cursor_raster *r, unsigned *edge)
{
    unsigned n=size>32 ? 32 : size;
    for (unsigned y=0;y<n;y++) for (unsigned x=0;x<n;x++)
        lease_argb[y*n+x]=px[(size>32 ? y*size/32 : y)*size+(size>32 ? x*size/32 : x)];
    memset(r,0,sizeof(*r)); r->width=r->height=n;
    r->hot_x=size>32 ? hot_x*32/size : hot_x; r->hot_y=size>32 ? hot_y*32/size : hot_y;
    if (r->hot_x>=n) r->hot_x=n-1;
    if (r->hot_y>=n) r->hot_y=n-1;
    *edge=n;
}
/* The holder's shape now. Returns 1 when lease_argb holds a colour frame
 * (*edge pixels square), 0 for the two-colour raster r. An animated image
 * (.ani) runs on the lease's own clock: *frame is its current frame and
 * *next the time to the next one (0: static), as the desktop animates its
 * own pointer (cursorx_frame, jiffies of 1/60 s). Images with inverting
 * pixels and colour shapes a kernel refused keep the two-colour reduction. */
static int lease_pointer_shape(struct desktop *d, const struct desk_client *c, struct desk_cursor_raster *r,
                               unsigned *edge, unsigned *frame, uint64_t *next)
{
    struct desk_lease_pointer *lp=&d->lease_pointer;
    unsigned id=c->version==DESK_V3_VERSION ? c->v3_cursor : 0;
    *frame=0; *next=0; *edge=32;
    if (id && id<=4 && (c->v3_cursor_valid&(1u<<(id-1)))) {
        const struct desk_pointer_image *p=c->v3_cursor_image[id-1];
        if (p && p->size) {
            if (lp->anim!=p) { lp->anim=p; lp->anim_started_ns=d->now_ns; }
            unsigned f=cursorx_frame(&p->animation,d->now_ns>=lp->anim_started_ns ? d->now_ns-lp->anim_started_ns : 0,next);
            if (f>=p->animation.frames && p->animation.frames) f=0;
            *frame=f;
            const uint32_t *px=p->pixels+(size_t)f*p->size*p->size;
            if (lease_frame_raster(px,p->size,p->hot_x[f],p->hot_y[f],r)) return 0;
            if (p->invert || lp->colour_refused) { lease_raster_threshold(px,p->size,p->hot_x[f],p->hot_y[f],r); return 0; }
            lease_frame_argb(px,p->size,p->hot_x[f],p->hot_y[f],r,edge);
            return 1;
        }
        lp->anim=NULL;
        if (c->v3_cursor_pixels) {
            const uint32_t *px=c->v3_cursor_pixels[id-1];
            if (lease_frame_raster(px,32,c->v3_hot_x[id-1],c->v3_hot_y[id-1],r)) return 0;
            if (lp->colour_refused) { lease_raster_threshold(px,32,c->v3_hot_x[id-1],c->v3_hot_y[id-1],r); return 0; }
            lease_frame_argb(px,32,c->v3_hot_x[id-1],c->v3_hot_y[id-1],r,edge);
            return 1;
        }
    }
    lp->anim=NULL;
    *r=shape_raster(d,c->cursor<DESK_CURSOR_COUNT ? c->cursor : DESK_CURSOR_ARROW);
    return 0;
}
/* The leased screen's point for the desktop's (x, y): the lease window's
 * client position times the lease scale, inside the centred surface
 * (display_present.c band origin): ox + ((x - client.x) / vs) * n, the
 * map the kernel's tracker applies (CIUKI_POINTER_TRACK_MAP). 1 when that
 * is the identity. */
struct lease_map { int32_t ox, oy, bx, by, vs, n; };
static int lease_pointer_mapping(const struct desktop *d, struct lease_map *m)
{
    const struct desk_lease_tuple *t=&d->v3_lease_tuple;
    const struct desk_client *w=NULL;
    for (int k=0;k<DESK_CLIENTS;k++)
        if (d->clients[k].window && d->clients[k].window_id && d->clients[k].window_id==d->v3_lease_window) w=&d->clients[k];
    int32_t vs=w && w->v3_scale ? (int32_t)w->v3_scale : 1, n=t->scale ? (int32_t)t->scale : 1, ox=0, oy=0;
    struct desk_box b=w ? desk_content(w) : (struct desk_box){0,0,0,0};
    if (t->native_width && t->surface.width && t->surface.width*(uint32_t)n<=t->native_width)
        ox=(int32_t)(t->native_width-t->surface.width*(uint32_t)n)/2;
    if (t->native_height && t->surface.height && t->surface.height*(uint32_t)n<=t->native_height)
        oy=(int32_t)(t->native_height-t->surface.height*(uint32_t)n)/2;
    *m=(struct lease_map){ox,oy,b.x,b.y,vs,n};
    return vs==1 && n==1 && !ox && !oy && !b.x && !b.y;
}
static void lease_map_apply(const struct lease_map *m, int32_t *x, int32_t *y)
{ *x=m->ox+((*x-m->bx)/m->vs)*m->n; *y=m->oy+((*y-m->by)/m->vs)*m->n; }
/* fx-hlcursor: the desktop is USER here. Windows 98 moves the cursor for
 * every mouse event it takes (Windows 3.1 DDK MoveCursor; Win32 SDK
 * mouse_event, SetCursorPos), whatever else may also move it. Until this
 * change the desktop sent no CURSOR_MOVE while its own published tracker
 * record said "armed" (that record is kept even after a refusal), trusting
 * the kernel's motion-time mover alone: no T23 log ever has a
 * "[pointer] track" record (fx-nsresponsive), and every lease record of
 * upd12o/upd12p has desktop moves=0 and kernel tracked=0, so the leased
 * pointer stood where the lease began (Half-Life's 640x480 menu: at the
 * leased screen's edge when the desktop pointer was outside it). The
 * desktop now publishes the tracker state first (lease_pointer_publish:
 * fbdev substitutes the tracker's position, which is then this turn's or a
 * newer motion's, never an older one) and sends a MOVE whenever the
 * position it shows changes; a working mover only makes it redundant. */
static int lease_pointer_screen(const struct desktop *d, struct desk_box *out);
static void lease_pointer_publish(struct desktop *d, const struct desk_cursor_raster *r)
{
    struct desk_lease_pointer *lp=&d->lease_pointer;
    struct desk_box screen;
    struct lease_map map;
    (void)lease_pointer_mapping(d,&map);
    lp->hot_x=(int32_t)r->hot_x; lp->hot_y=(int32_t)r->hot_y;
    lp->tracked=lease_pointer_screen(d,&screen);
    lp->clip=lp->tracked ? screen : (struct desk_box){0,0,0,0};
    lp->map_x=map.ox; lp->map_y=map.oy; lp->origin_x=map.bx; lp->origin_y=map.by; lp->divisor=map.vs; lp->scale=map.n;
    pointer_track_state(d);
}
/* The leased screen in the desktop's coordinates: input.c desk_lease_screen,
 * repeated here because Control and LOGON link the compositor without
 * input.c. */
static int lease_pointer_screen(const struct desktop *d, struct desk_box *out)
{
    if ((d->v3_lease_state!=1 || d->v3_lease_composed || d->v3_mode_hold_until) || !d->v3_lease_w || !d->v3_lease_h || !d->width || !d->height) return 0;
    uint32_t scale=1;
    for (int k=0;k<DESK_CLIENTS;k++) {
        const struct desk_client *c=&d->clients[k];
        if (c->window && c->window_id && c->window_id==d->v3_lease_window && c->v3_scale) { scale=c->v3_scale; break; }
    }
    uint64_t w=(uint64_t)d->v3_lease_w*scale, h=(uint64_t)d->v3_lease_h*scale;
    if (w>d->width) w=d->width;
    if (h>d->height) h=d->height;
    *out=(struct desk_box){0,0,(int)w,(int)h};
    return 1;
}
static int lease_cursor_call(struct desktop *d, struct ciuki_accel_request *q)
{
    q->size=sizeof(*q); q->generation=d->lease_pointer.generation;
    return d->accel ? d->accel(d->display,q) : -ENOSYS;
}
/* A refusal: busy/stale answers retry after 100 ms (an older kernel, or a
 * lease transaction, answers EBUSY for every turn); anything else (a kernel
 * before fx-gamecursor2 without a hardware cursor in the leased mode) ends
 * the pointer for this lease. */
static void lease_pointer_refused(struct desktop *d, int e)
{
    struct desk_lease_pointer *lp=&d->lease_pointer;
    lp->errors++; lp->last_error=e;
    /* fx-hlmenu4 round 4: -ESTALE, the pointer the kernel accepted (kept
     * during the accelerator's start after the grant) did not reach the
     * screen when it was applied (drivers/fbdev.c lsc_resend_check): the
     * shape goes again at once, in this turn (desk_lease_pointer_turn), and
     * its own answer decides as any other. */
    if (e==-ESTALE) { lp->loaded=0; lp->retry_ns=0; lp->resend=1; return; }
    if (accel_retry(e)) { lp->refused++; lp->retry_ns=d->now_ns+100000000ull; return; }
    lp->unsupported=1; lp->loaded=lp->tracked=0;
    /* A hard replacement failure also gives no proof that the old cursor
     * is hidden. Retain shown, and pace any owed HIDE retries. */
    if (lp->shown) lp->retry_ns=d->now_ns+100000000ull;
}
static void lease_pointer_record(struct desktop *d)
{
    struct desk_lease_pointer *lp=&d->lease_pointer;
    /* fx-gamecursor2: colour= shapes sent in colour, frames= animation
     * frames; cursor=shown means the kernel showed it (hardware cursor, or
     * its software pointer: the [display] lease-cursor record says which). */
    fprintf(stderr,"[desktop] lease-pointer pid=%u generation=%u cursor=%s shows=%u hides=%u shapes=%u colour=%u frames=%u "
        "moves=%u tracked=%d count=%d hidden=%d errors=%u refused=%u last_error=%d\n",
        lp->pid,lp->generation,lp->unsupported ? "none" : lp->shapes ? "shown" : "unused",lp->shows,lp->hides,
        lp->shapes,lp->colours,lp->frames,lp->moves,lp->tracked,lp->visibility,lp->hidden,lp->errors,lp->refused,lp->last_error);
    /* A native program asks again in its next lease. */
    for (int k=0;k<DESK_CLIENTS;k++)
        if (d->clients[k].pid==lp->pid && d->clients[k].version!=DESK_V3_VERSION) d->clients[k].cursor_serial=0;
    memset(lp,0,sizeof(*lp));
}
void desk_lease_pointer_retire(struct desktop *d)
{
    if (d->lease_pointer.generation) lease_pointer_record(d);
}
void desk_lease_pointer_tick(struct desktop *d)
{
    if (d->v3_mode_hold_until) return;
    struct desk_lease_pointer *lp=&d->lease_pointer;
    uint32_t generation=(d->v3_lease_state==1 && !d->v3_lease_composed) && d->v3_lease_pid ? d->v3_lease_tuple.generation : 0;
    if (lp->generation && lp->generation!=generation) {
        /* The kernel hides it when the lease ends; a revoke the desktop must
         * retry leaves the lease active, so hide it now (EBUSY once ended). */
        if (lp->shown) { struct ciuki_accel_request q={.operation=CIUKI_ACCEL_CURSOR_SHOW,.colour=0}; (void)lease_cursor_call(d,&q); }
        lease_pointer_record(d);
    }
    if (!generation) return;
    if (!lp->generation) { lp->generation=generation; lp->pid=d->v3_lease_pid; lp->visibility=-1; }
    int i=lease_pointer_source(d);
    const struct desk_client *c=i>=0 ? &d->clients[i] : NULL;
    const struct desk_client *v=d->v3_pointer_window>0 && d->v3_pointer_window<=DESK_CLIENTS ?
        &d->clients[d->v3_pointer_window-1] : NULL;
    if (v && v->pid!=d->v3_lease_pid) v=NULL;
    lp->hidden=v && (v->v3_pointer&DESK_V3_HIDDEN);
    lp->visibility=c ? (c->version==DESK_V3_VERSION ? c->v3_visibility : 0) : -1;
    int want=c && lp->visibility>=0 && !lp->hidden && !lp->unsupported;
    lp->wanted=want;   /* fx-hlmenu4: pointer_track_state */
    if (lp->retry_ns && d->now_ns<lp->retry_ns) return;
    lp->retry_ns=0;
    if (!want) {
        lp->tracked=0; lp->next_ns=0;
        if (!lp->shown) return;
        struct ciuki_accel_request q={.operation=CIUKI_ACCEL_CURSOR_SHOW,.colour=0};
        int e=lease_cursor_call(d,&q);
        if (e) { lease_pointer_refused(d,e); return; }
        lp->shown=0; lp->hides++;
        return;
    }
    struct desk_cursor_raster r;
    unsigned edge=32, frame=0;
    uint64_t next=0;
    int colour=lease_pointer_shape(d,c,&r,&edge,&frame,&next);
    /* fx-gamecursor2: the next animation frame wakes the desktop (desktop.c). */
    lp->next_ns=next ? d->now_ns+next : 0;
    uint32_t key=(uint32_t)(i+1)|(c->version==DESK_V3_VERSION ? c->v3_cursor<<8 : 0)|((c->cursor&0xffffu)<<16);
    int32_t x=d->mouse_x, y=d->mouse_y;
    struct lease_map map;
    (void)lease_pointer_mapping(d,&map);
    lease_map_apply(&map,&x,&y);
    x-=(int32_t)r.hot_x; y-=(int32_t)r.hot_y;
    int e=0;
    /* fx-hlcursor: the kernel learns this turn's position and hotspot
     * before the request it may substitute its own position into. */
    lease_pointer_publish(d,&r);
    if (!lp->loaded || lp->key!=key || lp->images!=d->cursor_images || lp->frame!=frame || lp->colour!=colour) {
        int animation=lp->loaded && lp->key==key && lp->images==d->cursor_images && lp->frame!=frame;
#ifdef CIUKI_ACCEL_CURSOR_ARGB
        if (colour) {
            /* fx-gamecursor2: a colour shape (.cur with colour, a colour
             * .ani frame) goes to the kernel whole; it draws it in software
             * over the leased picture, as the Windows 98 DIB engine draws the
             * colour cursors a display driver leaves to it. */
            struct ciuki_accel_request q={.operation=CIUKI_ACCEL_CURSOR_ARGB,.colour=CIUKI_CURSOR_ARGB_SHOW,
                .rect={0,0,x,y,edge,edge}};
            uintptr_t at=(uintptr_t)lease_argb;   /* pixels_hi: zero on i386, the host tests' upper half */
            q.write.pixels_lo=(uint32_t)at; q.write.pixels_hi=(uint32_t)((uint64_t)at>>32); q.write.stride=edge*4u;
            e=lease_cursor_call(d,&q);
            if (e && !accel_retry(e)) {
                /* An older kernel: the two-colour reduction from now on. */
                lp->colour_refused=1; lp->errors++; lp->last_error=e;
                colour=lease_pointer_shape(d,c,&r,&edge,&frame,&next);
                x=d->mouse_x; y=d->mouse_y; lease_map_apply(&map,&x,&y);
                x-=(int32_t)r.hot_x; y-=(int32_t)r.hot_y;
                lease_pointer_publish(d,&r);   /* fx-hlcursor: the reduction's hotspot */
                e=0;
            }
            /* Refused admission leaves the old shape visible. Keep that
             * possibility until HIDE succeeds, even if the next turn no
             * longer wants a pointer. The replacement still needs retry. */
            if (e) { lp->loaded=0; lease_pointer_refused(d,e); return; }
        }
#else
        colour=0;
#endif
        if (!colour) {
            struct ciuki_accel_request q={.operation=CIUKI_ACCEL_CURSOR_SET,.colour=0xffffff,.background=cursor_background()};
            memcpy(q.cursor_mask,r.mask,sizeof(q.cursor_mask)); memcpy(q.cursor_image,r.image,sizeof(q.cursor_image));
#ifdef CIUKI_CURSOR_SET_SHOW
            q.rect=(struct ciuki_rect){0,0,x,y,CIUKI_CURSOR_SET_SHOW,0};
            e=lease_cursor_call(d,&q);
#else
            e=lease_cursor_call(d,&q);
            if (!e) { struct ciuki_accel_request m={.operation=CIUKI_ACCEL_CURSOR_MOVE,.rect={0,0,x,y,0,0}}; e=lease_cursor_call(d,&m); }
            if (!e) { struct ciuki_accel_request s={.operation=CIUKI_ACCEL_CURSOR_SHOW,.colour=1}; e=lease_cursor_call(d,&s); }
#endif
            if (e) { lp->loaded=0; lease_pointer_refused(d,e); return; }
        }
        if (!lp->shown) lp->shows++;
        lp->loaded=lp->shown=1; lp->key=key; lp->images=d->cursor_images; lp->frame=frame; lp->colour=colour;
        if (animation) lp->frames++; else lp->shapes++;
        if (colour) lp->colours++;
    } else if (!lp->shown) {
        struct ciuki_accel_request m={.operation=CIUKI_ACCEL_CURSOR_MOVE,.rect={0,0,x,y,0,0}};
        e=lease_cursor_call(d,&m);
        if (!e) { struct ciuki_accel_request s={.operation=CIUKI_ACCEL_CURSOR_SHOW,.colour=1}; e=lease_cursor_call(d,&s); }
        if (e) { lease_pointer_refused(d,e); return; }
        lp->shown=1; lp->shows++;
    } else if (x!=lp->x || y!=lp->y) {   /* fx-hlcursor: never left to the tracker alone */
        struct ciuki_accel_request m={.operation=CIUKI_ACCEL_CURSOR_MOVE,.rect={0,0,x,y,0,0}};
        e=lease_cursor_call(d,&m);
        if (e) { lease_pointer_refused(d,e); return; }
        lp->moves++;
    }
    lp->x=x; lp->y=y;
    /* fx-gamecursor2: motion-time moves on every lease. The tracker keeps
     * the desktop's own coordinates (its clamps, its tablet scaling to the
     * desktop's size, a relative reader's clamped position, the lease
     * route's position) and maps them onto the leased mode as above, so a
     * scaled or centred lease follows each motion too, not once a turn
     * (lease_pointer_publish set tracked, clip, map and hotspot above; the
     * turn's pointer_track_state publishes the shown state). */
}
/* fx-gamecursor2: the lease pointer between frames: the main loop runs it on
 * every turn of a lease (an animation frame, a new shape or count) and
 * publishes the tracker state with it. */
/* fx-hlmenu4 round 4: a pointer the kernel lost (-ESTALE) is sent again in
 * the same turn, once. */
static void lease_pointer_tick_resend(struct desktop *d)
{
    desk_lease_pointer_tick(d);
    if (d->lease_pointer.resend) { d->lease_pointer.resend=0; d->lease_pointer.resends++; desk_lease_pointer_tick(d); }
}
void desk_lease_pointer_turn(struct desktop *d)
{
    if (d->v3_mode_hold_until) return;
    lease_pointer_tick_resend(d);
    pointer_track_state(d);
}
/* --- fx-gamecursor (end) --- */
/* fx-t23desk: what the trial log needs to price a drag or a menu on the
 * hardware: frames, their rate and worst cost, the longest gap between two
 * frames (the desktop not scheduled, or blocked), the worst input-to-screen
 * latency, and the stage split. Accumulated by completed frames only. */
static int interaction_kind(const struct desktop *d)
{ return d->drag>=0 ? 1 : (d->menu_open || (d->shell && d->sh.levels)) ? 2 : 0; }
static void interaction_frame(struct desktop *d, uint64_t begin, uint64_t end)
{
    int kind=interaction_kind(d);
    struct desk_interaction *x=&d->interaction;
    if (!kind || (x->kind && x->kind!=kind)) return; /* the line reports the old one first */
    const struct desk_frame_stats *s=&d->frame_stats;
    if (!x->kind) { memset(x,0,sizeof(*x)); x->kind=kind; x->start_ns=begin; }
    else if (begin>x->last_end_ns && begin-x->last_end_ns>x->interval_max_ns) x->interval_max_ns=begin-x->last_end_ns;
    x->frames++; x->composite_ns+=s->composite_ns; x->present_ns+=s->present_ns;
    if (end-begin>x->frame_max_ns) x->frame_max_ns=end-begin;
    if (s->frame_ns>x->input_lag_max_ns) x->input_lag_max_ns=s->frame_ns;
    x->requests+=s->presents; x->engine_ops+=s->accel_fills+s->accel_copies;
    x->lfb_bytes+=s->lfb_bytes; x->scene_px+=s->scene_px;
    x->move_ns+=s->move_ns; x->expose_ns+=s->expose_ns; x->damage_ns+=s->damage_ns; x->flush_ns+=s->flush_ns;
    x->replay_bytes+=s->replay_bytes; x->lag_sum_ns+=s->frame_ns;
    x->marker_wait_ns+=s->marker_wait_ns; x->marked_copies+=s->marked_copies;   /* fx-deskmotion2 */
    x->last_end_ns=x->end_ns=end;
}
/* fx-animhw: the process's CPU time (desktop.c: CLOCK_PROCESS_CPUTIME_ID),
 * so the record separates the desktop's own work from time it was not
 * scheduled; 0 without the hook. */
static uint64_t process_cpu_ns(const struct desktop *d) { return d->cpu_ns ? d->cpu_ns() : 0; }
/* fx-animfluid round 2: the window image's measured cost a drawn pixel (the
 * frame's work beside its staging, over the image's pixels, smoothed), and the
 * largest image that fits the reserved CPU budget (client.c caps the motion). */
uint64_t desk_sprite_budget_px(const struct desktop *d)
{
    if (!d->time_ns) return UINT64_MAX;
    return DESK_SPRITE_CPU_FRAME_NS*1000ull/sprite_rate_ps();
}
/* The rate of this frame's image: filtered when it is drawn larger than its
 * snapshot (sprite_paint), the plain rate otherwise. */
static uint64_t sprite_frame_rate_ps(const struct desktop *d)
{
    const struct desk_sprite *s=&d->animation.sprite;
    struct desk_box b=d->animation.box;
    if (s->img && !s->slide && s->alpha>=256 && (b.w>s->img_w || b.h>s->img_h)) return sprite_filter_rate_ps();
    return sprite_rate_ps();
}
/* fx-animsmooth: the largest image of a motion whose whole path does not fit
 * (a capped path, client.c animation_cap): DESK_SPRITE_CPU_FRAME_NS, so its
 * largest frames leave room for what no plan sees; filtered: its upscaled
 * rate. Whole paths use the same reserve; a small full image still needs
 * native turn work and polling beside its draw. */
uint64_t desk_sprite_cap_px(const struct desktop *d, int filtered)
{
    if (!d->time_ns) return UINT64_MAX;
    return DESK_SPRITE_CPU_FRAME_NS*1000ull/(filtered ? sprite_filter_rate_ps() : sprite_rate_ps());
}
uint64_t desk_sprite_budget_filtered_px(const struct desktop *d)
{
    if (!d->time_ns) return UINT64_MAX;
    return DESK_SPRITE_CPU_FRAME_NS*1000ull/sprite_filter_rate_ps();
}
/* fx-deskmotion: an animation's frames (desk_animation_line). */
static void animation_frame(struct desktop *d, uint64_t begin, uint64_t end)
{
    __typeof__(d->animation.stats) *a=&d->animation.stats;
    if (!a->kind || a->ready || d->animation.hold.preparing || (!d->animation.active && !a->closing)) return;
    const struct desk_frame_stats *s=&d->frame_stats;
    if (!a->frames) { a->start_ns=begin; a->cpu_start_ns=process_cpu_ns(d); }
    else if (begin>a->end_ns && begin-a->end_ns>a->gap_max_ns) a->gap_max_ns=begin-a->end_ns;   /* fx-animhw */
    if (a->frames && end>a->end_ns && end-a->end_ns>a->interval_max_ns) a->interval_max_ns=end-a->end_ns;
    if (a->cpu_start_ns) { uint64_t c=process_cpu_ns(d); a->cpu_ns=c>a->cpu_start_ns ? c-a->cpu_start_ns : 0; }
    if (d->animation.hold.committed) a->commit_ns=end-begin;   /* fx-deskopen */
    {   /* fx-animfluid round 2: the image's pixels this frame and its cost a pixel */
        static uint64_t px_before;
        struct desk_sprite *sp=&d->animation.sprite;
        uint64_t px=sp->px>=px_before ? sp->px-px_before : sp->px;
        px_before=sp->px;
        if (px>a->sprite_px_max) a->sprite_px_max=px;
        if (px>=65536u && d->time_ns) {
            uint64_t sample=sprite_frame_ns*1000ull/px;
            uint64_t *rate=sprite_frame_filtered ? &sprite_filter_learned_ps : &sprite_learned_ps;
            *rate=*rate ? (*rate*3u+sample)/4u : sample;
        }
        {   /* fx-animsmooth: this frame's time attributed (desk_animation_time_line) */
            uint64_t dur=end>begin ? end-begin : 0, stage=d->animation.hold.frame_stage_ns, waited=s->marker_wait_ns;
            uint64_t accel=desk_accel_waited_ns(d);
            if (accel>=accel_waited_before) waited+=accel-accel_waited_before;
            accel_waited_before=accel;
            a->busy_ns+=dur; a->stage_ns+=stage; a->sprite_ns+=sprite_frame_ns; a->wait_ns+=waited;
            if (stage>a->stage_max_ns) a->stage_max_ns=stage;
            if (sprite_frame_ns>a->sprite_max_ns) a->sprite_max_ns=sprite_frame_ns;
            if (dur>DESK_FRAME_NS) a->late++;
            if (dur>a->frame_max_ns) {
                a->worst_composite_ns=s->composite_ns; a->worst_present_ns=s->present_ns; a->worst_stage_ns=stage;
                a->worst_sprite_ns=sprite_frame_ns; a->worst_wait_ns=waited;
                a->worst_begin_ns=begin;
                uint64_t cpu=process_cpu_ns(d);
                a->worst_cpu_ns=cpu>=a->frame_cpu_ns ? cpu-a->frame_cpu_ns : 0;
                a->worst_call_ns=a->frame_call_ns; a->worst_call_op=a->frame_call_op;
                a->worst_scene_px=s->scene_px; a->worst_copy_bytes=s->copy_bytes; a->worst_lfb_bytes=s->lfb_bytes;
            }
        }
        sprite_frame_ns=0; sprite_frame_filtered=0;
        if (ring_frame_px>a->ring_px_max) a->ring_px_max=ring_frame_px;   /* fx-animfluid round 4 */
        ring_frame_px=0;
    }
    if (!a->moved_ns && d->animation.step) a->moved_ns=end;   /* fx-anim3d round 2: the first frame that moved the image */
    a->frames++; a->end_ns=end; a->composite_ns+=s->composite_ns; a->present_ns+=s->present_ns;
    if (end-begin>a->frame_max_ns) a->frame_max_ns=end-begin;
    a->scene_px+=s->scene_px; a->engine_ops+=s->accel_fills+s->accel_copies; a->replay_bytes+=s->replay_bytes;
    /* A late invalidation may leave bounded completion slices after the
     * decoration ends. Do not publish the record before the real commit. */
    if (a->closing && !d->animation.hold.active) a->ready=1;
}
/* fx-animsmooth: the attribution of the record desk_animation_line just
 * wrote, as its own line (one write to the console carries at most 1024
 * bytes, devnodes.c device_write; the animate record is about 700).
 * busy_us: the frames' own wall time (span less busy: between frames);
 * stage_us/stage_max_us: staging inside frames (the scene behind a closing
 * image, the opened window's scene), sprite_us/sprite_max_us: the image's
 * scaling and present, wait_us: retrace, beam, flip and engine-marker waits,
 * late: frames longer than a refresh (16,667 us), worst_us: the longest
 * frame's composite/present/stage/sprite/wait, prep_us: the click's turn
 * (image taken, hold begun, 3D device prepared), boost: the compositor's
 * frame boost granted (abi.h CIUKI_PRIORITY_FRAME), clock_mhz: the
 * sub-millisecond clock's calibrated counter rate (0: the 1 ms clock). */
static char animation_time[640];
static char animation_worst[512];
/* (desktop.c defines it; a weak default, never an undefined weak reference:
 * libdeskui programs link this file, sdk/tests/check_sdk.py) */
__attribute__((weak)) unsigned desk_clock_mhz(void) { return 0; }
int desk_animation_time_line(struct desktop *d, char *line, size_t size)
{
    (void)d;
    size_t n=strlen(animation_time);
    if (!n || n>=size) { animation_time[0]=0; return 0; }
    memcpy(line,animation_time,n+1); animation_time[0]=0;
    return (int)n;
}
int desk_animation_worst_line(struct desktop *d, char *line, size_t size)
{
    (void)d;
    size_t n=strlen(animation_worst);
    if (!n || n>=size) { animation_worst[0]=0; return 0; }
    memcpy(line,animation_worst,n+1); animation_worst[0]=0;
    return (int)n;
}
int desk_animation_line(struct desktop *d, char *line, size_t size)
{
    __typeof__(d->animation.stats) *a=&d->animation.stats;
    if (!a->ready) return 0;
    int w=snprintf(animation_worst,sizeof(animation_worst),
        "[desktop] animate-worst tick_us=%llu span_us=%llu process_cpu_us=%llu call_us=%llu op=%u "
        "scene_px=%llu copy_bytes=%llu lfb_bytes=%llu\n",
        (unsigned long long)(a->worst_begin_ns/1000u),(unsigned long long)(a->frame_max_ns/1000u),
        (unsigned long long)(a->worst_cpu_ns/1000u),(unsigned long long)(a->worst_call_ns/1000u),a->worst_call_op,
        (unsigned long long)a->worst_scene_px,(unsigned long long)a->worst_copy_bytes,(unsigned long long)a->worst_lfb_bytes);
    if (w<=0 || (size_t)w>=sizeof(animation_worst)) animation_worst[0]=0;
    {
        static const char *const kinds[]={"zoom","zoom","open","close","sheet","minimise","restore","maximise"};
        int m=snprintf(animation_time,sizeof(animation_time),"[desktop] animate-time kind=%s frames=%llu busy_us=%llu stage_us=%llu "
            "stage_max_us=%llu sprite_us=%llu sprite_max_us=%llu wait_us=%llu late=%u worst_us=%llu/%llu/%llu/%llu/%llu prep_us=%llu "
            "boost=%u clock_mhz=%u interval_max_us=%llu call_max_us=%llu call_op=%u receive_max_us=%llu receive_type=%u "
            "prep_split_us=%llu/%llu/%llu/%llu/%llu/%llu\n",
            kinds[a->kind>=0 && a->kind<8 ? a->kind : 0],(unsigned long long)a->frames,(unsigned long long)(a->busy_ns/1000u),
            (unsigned long long)(a->stage_ns/1000u),(unsigned long long)(a->stage_max_ns/1000u),(unsigned long long)(a->sprite_ns/1000u),
            (unsigned long long)(a->sprite_max_ns/1000u),(unsigned long long)(a->wait_ns/1000u),a->late,
            (unsigned long long)(a->worst_composite_ns/1000u),(unsigned long long)(a->worst_present_ns/1000u),
            (unsigned long long)(a->worst_stage_ns/1000u),(unsigned long long)(a->worst_sprite_ns/1000u),
            (unsigned long long)(a->worst_wait_ns/1000u),(unsigned long long)(a->prep_ns/1000u),a->boosted,
            desk_clock_mhz(),(unsigned long long)(a->interval_max_ns/1000u),
            (unsigned long long)(a->call_max_ns/1000u),a->call_op,
            (unsigned long long)(a->receive_max_ns/1000u),a->receive_type,
            /* fx-uiperf: click/timing/hold/take/cover/seed (desktop.h stats.prep_*_ns) */
            (unsigned long long)(a->prep_click_ns/1000u),(unsigned long long)(a->prep_timing_ns/1000u),
            (unsigned long long)(a->prep_hold_ns/1000u),(unsigned long long)(a->prep_take_ns/1000u),
            (unsigned long long)(a->prep_cover_ns/1000u),(unsigned long long)(a->prep_seed_ns/1000u));
        if (m<=0 || (size_t)m>=sizeof(animation_time)) animation_time[0]=0;
    }
    static const char *const names[]={"zoom","zoom","open","close","sheet","minimise","restore","maximise"};
    uint64_t ms=(a->end_ns-a->start_ns)/1000000ull;
    int n=snprintf(line,size,"[desktop] animate kind=%s frames=%llu ms=%llu fps=%llu frame_max_us=%llu composite_us=%llu "
        "present_us=%llu scene_px=%llu engine_ops=%llu replay_kib=%llu held=%d commit_us=%llu over_window=%d "
        "hold_us=%llu gap_max_us=%llu cpu_us=%llu extend_ms=%llu duration_ms=%llu sprite_px_max=%llu cap=%u held_frames=%u "
        "image=%d ring_px_max=%llu ring_rows=%u path=%s tex_upload_us=%llu gpu_frames=%llu gpu_us_max=%llu "
        "gpu_px_max=%llu gpu=%s gpu_rate_ps=%llu start_us=%llu gpu_start_us=%llu gpu_async=%llu gpu_wait_us_max=%llu "
        "resident=%u/%u prestaged_px=%llu gpu_clears=%u\n",
        names[a->kind>=0 && a->kind<8 ? a->kind : 0],(unsigned long long)a->frames,(unsigned long long)ms,
        (unsigned long long)(ms ? a->frames*1000ull/ms : a->frames),(unsigned long long)(a->frame_max_ns/1000),
        (unsigned long long)(a->composite_ns/1000),(unsigned long long)(a->present_ns/1000),(unsigned long long)a->scene_px,
        (unsigned long long)a->engine_ops,(unsigned long long)(a->replay_bytes/1024),a->held,(unsigned long long)(a->commit_ns/1000),
        a->over_window,(unsigned long long)(a->hold_ns/1000),(unsigned long long)(a->gap_max_ns/1000),
        (unsigned long long)(a->cpu_ns/1000),(unsigned long long)(a->extend_ns/1000000),
        (unsigned long long)(a->duration_ns/1000000),(unsigned long long)a->sprite_px_max,a->cap_permille ? a->cap_permille : 1000u,a->held_frames,
        a->sprite_px_max || a->gpu_px_max ? 1 : 0,(unsigned long long)a->ring_px_max,a->ring_rows,   /* fx-animfluid round 4 */
        /* fx-anim3d: which engine moved the image (3d: the 3D engine drew its large
         * frames; blit: round 4's ring hold; cpu: the CPU path), the device's opening
         * and the strips' upload, the 3D frames and the longest (draw and copy), the
         * measured 3D rate the choice was made with. */
        a->gpu_frames ? "3d" : a->ring_rows ? "blit" : "cpu",(unsigned long long)(a->tex_upload_ns/1000),
        (unsigned long long)a->gpu_frames,(unsigned long long)(a->gpu_ns_max/1000),(unsigned long long)a->gpu_px_max,
        desk_anim3d_reason_name(a->gpu_reason),(unsigned long long)a->gpu_rate_ps,
        /* fx-anim3d round 2: from the click to the end of the first frame that
         * showed the image moved (0: it never moved) */
        (unsigned long long)(a->moved_ns>a->click_ns && a->click_ns ? (a->moved_ns-a->click_ns)/1000u : 0u),
        (unsigned long long)(a->gpu_start_ns/1000u),   /* the 3D motion's predicted start (anim3d.c) */
        /* fx-anim3d round 3: queued (asynchronous) 3D frames and the longest
         * finish, the resident strips found loaded of the image's, and the
         * scene behind staged ahead in idle turns (pixels). */
        (unsigned long long)a->gpu_async,(unsigned long long)(a->gpu_wait_ns_max/1000u),a->resident_strips,a->resident_total,
        (unsigned long long)a->prestaged_px,
        a->gpu_clears);   /* fx-anim3d round 4: engine fills of the front plane (a cold motion) */
    memset(a,0,sizeof(*a));
    return n>0 && (size_t)n<size ? n : 0;
}
int desk_interaction_line(struct desktop *d, char *line, size_t size)
{
    struct desk_interaction *x=&d->interaction;
    if (!x->kind || interaction_kind(d)==x->kind) return 0;
    uint64_t ms=(x->end_ns-x->start_ns)/1000000ull;
    int n=snprintf(line,size,"[desktop] interact kind=%s frames=%llu ms=%llu fps=%llu frame_max_us=%llu interval_max_us=%llu "
        "input_lag_max_us=%llu composite_us=%llu present_us=%llu requests=%llu engine_ops=%llu lfb_bytes=%llu scene_px=%llu "
        "move_us=%llu expose_us=%llu damage_us=%llu flush_us=%llu replay_kib=%llu input_lag_avg_us=%llu "
        "marked=%llu marker_wait_us=%llu\n",
        x->kind==1 ? "drag" : "menu",(unsigned long long)x->frames,(unsigned long long)ms,
        (unsigned long long)(ms ? x->frames*1000ull/ms : x->frames),(unsigned long long)(x->frame_max_ns/1000),
        (unsigned long long)(x->interval_max_ns/1000),(unsigned long long)(x->input_lag_max_ns/1000),
        (unsigned long long)(x->composite_ns/1000),(unsigned long long)(x->present_ns/1000),
        (unsigned long long)x->requests,(unsigned long long)x->engine_ops,(unsigned long long)x->lfb_bytes,
        (unsigned long long)x->scene_px,(unsigned long long)(x->move_ns/1000),(unsigned long long)(x->expose_ns/1000),
        (unsigned long long)(x->damage_ns/1000),(unsigned long long)(x->flush_ns/1000),
        (unsigned long long)(x->replay_bytes/1024),(unsigned long long)(x->frames ? x->lag_sum_ns/x->frames/1000 : 0),
        (unsigned long long)x->marked_copies,(unsigned long long)(x->marker_wait_ns/1000));
    memset(x,0,sizeof(*x));
    return n>0 && (size_t)n<size ? n : 0;
}
/* The present stage's start: the page-flip decision (fx-deskaccel round 3:
 * a move the engine would race the beam with, and every frame while page 1
 * is shown, compose into the page not shown), then the move or scroll copy
 * on the engine. Returns the flip state; clears *complete on a failure.
 * fx-deskmotion2: run before the composition when markers let the copy
 * overlap it, after it otherwise. */
/* fx-anim3d round 5: the move would flip (flip_begin's decision before it
 * asks for page 1): page 1 never fits the rows a resident 3D device leaves. */
static int move_wants_flip(struct desktop *d, pixman_region32_t *copied)
{
    if (!desk_accel_page || !desk_accel_flip || !desk_accel_flip_wanted || d->gpu_windows || d->flip_front) return 0;
    if (!d->accel || !(d->accel_caps&1u) || !d->hw_cursor || !d->scanout_valid || d->restore_cpu_frame) return 0;
    const pixman_box32_t *e=pixman_region32_extents(copied);
    return desk_accel_flip_wanted(d,e->x2-e->x1,e->y2-e->y1)>0;
}
static int present_move(struct desktop *d, int moving, int engine_copy, int scrolling,
                        pixman_region32_t *copied, const struct ciuki_rect *copy, int *complete)
{
    (void)scrolling;
    int flip=0;
    /* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 1): a window
     * move is the 2D path that takes off-screen memory frame by frame (page 1
     * to flip, the staging rows of a banded downward move: accel_backend.c
     * desk_accel_page, desk_accel_band_plan). While the resident strips'
     * device holds those rows as its 3D heap they are evicted first, as EXA's
     * exaOffscreenAlloc evicts a removable area for a new allocation, and the
     * rows are learnt back now (a new cache epoch), before this frame places
     * anything there. Nothing of this frame referenced the old rows: there
     * were none to use. */
    /* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1): a device that
     * leaves the 2D path its own rows (desk_accel_keep_rows) is evicted only
     * when the move wants page 1 (a flip), which never fits them; the staging
     * rows of a banded move are in them. */
    if (moving && engine_copy && *complete && (!desk_anim3d_keeps_rows(d) || move_wants_flip(d,copied)) && desk_anim3d_evict(d))
        desk_accel_rows_back(d);
    uint64_t begin=time_now(d);
    if (desk_accel_page && desk_accel_flip && *complete && (d->flip_front || (moving && engine_copy))) {
        int able=d->accel && (d->accel_caps&1u) && d->hw_cursor && d->scanout_valid && !d->restore_cpu_frame;
        flip=able ? flip_begin(d,moving && engine_copy,copied,copy) : 0;
        if (flip<0) { engine_failed(d); *complete=0; flip=0; }
        if (!flip && d->flip_front) {
            uint32_t page=desk_accel_page(d,1);
            if (!able || page!=d->flip_page || flip_land(d,begin)) flip_reset(d);
        }
    }
    if (!flip && !d->flip_front && d->flip_page) flip_behind_all(d);   /* this frame writes page 0 */
    uint64_t stage=time_now(d);   /* fx-deskmotion: the present stage split */
    if (engine_copy && *complete && (!flip || !moving) &&
        (moving ? move_copy(d,copied,copy) : copy_each(d,copied,copy,1))) *complete=0;   /* fx-deskaccel */
    d->frame_stats.move_ns+=time_now(d)-stage;
    return flip;
}
/* fx-deskopen (owner 2026-11-20, docs/design/window-animations.md section 9):
 * a window is never on the screen half drawn and never before its zoom.
 * fx-deskmotion2 composed a window's own change (its first content, the
 * exposure behind it) in slices over the band frames, so the owner saw the
 * window drawn piece by piece and then the zoom over a window already open.
 * The hold replaces that. desk_hold_begin keeps, inside box, the pixels the
 * screen shows (`under`, a copy of the RAM frame, which is the screen there:
 * no stale engine move, no magnifier); the scene composes that frozen image
 * there with the bands over it (scene()), and the scene after the change is
 * composed off screen into `next`, top first, a bounded slice each frame
 * (hold_frame: the rest divided by the refreshes left, or by
 * DESK_HOLD_ASAP_FRAMES for a close or minimise, at least DESK_HOLD_SLICE_PX). Damage inside the box meanwhile
 * (the program's later paints, the clock) is noted (hold_note) and composed
 * into `next` again; it never reaches the screen early. hold_commit
 * composes what is left, copies `next` into the RAM frame and presents the
 * box in one frame: the window appears complete, at once. */
#define DESK_HOLD_SLICE_PX 32768u
/* Check elapsed time between small CPU/transfer bands. At 1024 columns
 * four rows are about 0.53 ms at the conservative 130 ns staging rate. */
#define DESK_HOLD_BAND_ROWS 4
/* A close or minimise: the bands start over the window, which goes after
 * this many refreshes (what lies behind it composed in as many slices,
 * each within one refresh on the T23 profile: 43 ns a composed pixel). */
#define DESK_HOLD_ASAP_FRAMES 4u
/* fx-animhw (docs/validation/fx-animhw.md): the slices are also bounded by
 * time, measured on this machine. T23 upd12j (dc333585) ran the same slices
 * at 34 fps median: the slice and its upload to video memory (one BCI
 * host-data band a row, each behind the Savage's idle wait) cost there
 * several times the host model's figures and appear in neither composite_us
 * nor present_us. Each frame composes only what fits in DESK_HOLD_FRAME_NS
 * beside the frame's other work (its bands, present and waits, smoothed);
 * a zoom whose slices are not done when its time ends waits at its end
 * position, one frame a refresh, for at most DESK_HOLD_EXTEND_NS
 * (desk_animation_tick), so no frame is longer than a refresh and the
 * commit stays one frame. DESK_HOLD_RATE_PS (picoseconds a pixel) is the
 * first guess before anything is measured: the T23's 95 ns composition plus
 * a 32-bpp host-data write at 40 ns a byte, rounded up. */
#define DESK_HOLD_FRAME_NS (DESK_FRAME_NS*13u/16u)
#define DESK_HOLD_MIN_NS 1000000ull
#define DESK_HOLD_OTHER_NS 4000000ull
#define DESK_HOLD_RATE_PS 260000ull
#define DESK_HOLD_RATE_MIN_PS 2000ull
#define DESK_HOLD_RATE_MAX_PS 4000000ull
#define DESK_HOLD_MEASURED_NS 3000000ull
static uint64_t hold_learned_ps;   /* the last hold's measured rate */
static uint64_t sprite_stage_learned_ps;   /* fx-animfluid: the last sprite hold's staging rate */
static uint64_t ring_stage_learned_ps;     /* fx-animfluid round 4: the last ring hold's (staging and upload) */
/* Measured once the slices took DESK_HOLD_MEASURED_NS (a clock of 1 ms
 * steps, as the T23's, is then within a third) or DESK_HOLD_MEASURED_PX
 * pixels (a fast machine). */
#define DESK_HOLD_MEASURED_PX 131072ull
static int hold_measured(const struct desk_hold *h)
{ return h->rate_px && (h->stage_ns>=DESK_HOLD_MEASURED_NS || h->rate_px>=DESK_HOLD_MEASURED_PX); }
static uint64_t hold_rate(const struct desk_hold *h)
{
    uint64_t r=hold_measured(h) ? h->stage_ns*1000ull/h->rate_px :
        hold_learned_ps ? hold_learned_ps : DESK_HOLD_RATE_PS;
    return r<DESK_HOLD_RATE_MIN_PS ? DESK_HOLD_RATE_MIN_PS : r>DESK_HOLD_RATE_MAX_PS ? DESK_HOLD_RATE_MAX_PS : r;
}
/* The pixels this frame may compose off screen; UINT64_MAX without a clock.
 * The frame's other work is that of the frames measured so far (smoothed);
 * before any, the larger of DESK_HOLD_OTHER_NS and the first frame's own
 * damage at the slices' rate (a minimise or restore: its taskbar button,
 * the bands' first rows). */
/* fx-uiperf round 2 (lead decision D1): a motion that stages its scene in
 * its playback frames composes the repaint outside its box beside the slice
 * (the taskbar's new button, the title bar losing the focus), which the
 * preparation's frames reserved before (hold_frame, fx-animhw2 round 10):
 * never priced cheaper than this machine's frames composed and showed a
 * pixel (completion_learnt_ps). The slice is what may wait (the end waits up
 * to DESK_ANIM_EXTEND_NS for it); the repaint outside is on the screen in
 * its frame. Host replay deskopen round10-plain: a 640x480 open's first
 * frame at 300 ns a pixel took 17.7 ms with the image rate's price. */
static uint64_t completion_learnt_ps(struct desktop *d);
static uint64_t hold_fit_floor(const struct desktop *d, uint64_t other)
{
    const struct desk_hold *h=&d->animation.hold;
    if (!h->playback_staged || !d->time_ns) return other;
    uint64_t learnt=completion_learnt_ps((struct desktop *)d), floor=frame_damage_px(d)*learnt/1000ull+DESK_HOLD_OTHER_NS/4u;
    return floor>other ? floor : other;
}
/* ... and its slice's pixels, before the hold measured its own staging, are
 * not priced cheaper than that either (as hold_frame's preparation does). */
static uint64_t hold_slice_rate(const struct desktop *d)
{
    const struct desk_hold *h=&d->animation.hold;
    uint64_t rate=hold_rate(h);
    if (!h->playback_staged || !d->time_ns || hold_measured(h)) return rate;
    uint64_t learnt=completion_learnt_ps((struct desktop *)d);
    if (learnt>DESK_HOLD_RATE_MAX_PS) learnt=DESK_HOLD_RATE_MAX_PS;
    return learnt>rate ? learnt : rate;
}
static uint64_t hold_fit(const struct desktop *d)
{
    const struct desk_hold *h=&d->animation.hold;
    if (!d->time_ns) return UINT64_MAX;
    uint64_t own=0;
    for (unsigned i=0;i<d->damage.count;i++) own+=(uint64_t)d->damage.boxes[i].w*(uint64_t)d->damage.boxes[i].h;
    for (unsigned i=0;i<d->move_damage.count;i++) own+=(uint64_t)d->move_damage.boxes[i].w*(uint64_t)d->move_damage.boxes[i].h;
    own=own*hold_rate(h)/1000ull;
    uint64_t other=h->other_ns ? h->other_ns : DESK_HOLD_OTHER_NS;
    if (!h->other_ns && own>other) other=own;
    /* fx-animfluid round 2: with a window image the frame's own work is its
     * damage (the image's old and new places: scaling and row present), which
     * the smoothed work of earlier frames does not foresee (an open grows; a
     * motion waiting at its end for its slices draws nothing). */
    if (desk_sprite_active(d)) {
        /* (an image frame that fills the refresh stages nothing: the motion
         * waits at its end for the last slices, desk_animation_tick) */
        other=frame_damage_px(d)*sprite_frame_rate_ps(d)/1000ull+DESK_HOLD_OTHER_NS/4u;
        /* fx-anim3d round 2: an open, restore or maximise whose image the 3D
         * engine draws: its new place at the 3D path's measured rate, the rest
         * of the damage at the CPU image's (as sprite_fit for a close). */
        struct desk_box c;
        if (desk_anim3d_owned(d,&c)) {
            uint64_t img=frame_damage_px(d), now=(uint64_t)c.w*(uint64_t)c.h;
            if (now>img) now=img;
            other=(now*desk_anim3d_rate_ps(d)+(img-now)*sprite_frame_rate_ps(d))/1000ull+DESK_HOLD_OTHER_NS/4u;
        }
        other=hold_fit_floor(d,other);
        return DESK_HOLD_FRAME_NS>other ? (DESK_HOLD_FRAME_NS-other)*1000ull/hold_slice_rate(d) : 0;
    }
    other=hold_fit_floor(d,other);
    uint64_t avail=DESK_HOLD_FRAME_NS>other+DESK_HOLD_MIN_NS ? DESK_HOLD_FRAME_NS-other : DESK_HOLD_MIN_NS;
    return avail*1000ull/hold_slice_rate(d);
}
/* A zoom whose slices are not done waits for them (desk_animation_tick). */
int desk_hold_pending(const struct desktop *d)
{
    const struct desk_hold *h=&d->animation.hold;
    return h->active && (h->preparing || ((h->todo.count || h->upload.count) && d->time_ns));
}
static void damage_cut(struct desktop *d, struct desk_damage *damage, struct desk_box cut)
{
    if (!damage->count) return;
    pixman_region32_t region, hole;
    region_load(d,&region,damage);
    pixman_region32_init_rect(&hole,cut.x,cut.y,(unsigned)(cut.w>0 ? cut.w : 0),(unsigned)(cut.h>0 ? cut.h : 0));
    if (pixman_region32_subtract(&region,&region,&hole)) {
        int n; const pixman_box32_t *r=pixman_region32_rectangles(&region,&n);
        damage->count=0;
        struct desktop *watch=copy_watch; copy_watch=NULL;   /* the same damage, not a new request */
        for (int k=0;k<n;k++) desk_damage_add(damage,box_region(r[k]),d->width,d->height);
        copy_watch=watch;
    }
    pixman_region32_fini(&hole); pixman_region32_fini(&region);
}
uint64_t desk_animation_held_restore(const struct desktop *d, uint32_t *frame, const uint32_t *shown)
{ (void)d; (void)frame; (void)shown; return 0; }
/* fx-hostred: a deferred prefill's copied pixels and their time since the
 * last rate learnt (hold_stage_part, hold_learn) */
static uint64_t hold_fill_px, hold_fill_ns;
void desk_hold_drop(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    hold_fill_px=hold_fill_ns=0;   /* fx-hostred */
    if (hold_measured(h)) {   /* fx-animhw */
        if (h->ring) ring_stage_learned_ps=h->stage_ns*1000ull/h->rate_px;
        else if (h->sprite) sprite_stage_learned_ps=h->stage_ns*1000ull/h->rate_px;
        else hold_learned_ps=hold_rate(h);
    }
    if (h->vram_slot>0 && h->vram_slot<DESK_VRAM_ENTRIES && d->vram[h->vram_slot].kind==DESK_VRAM_HOLD) vram_free(&d->vram[h->vram_slot]);
    free(h->under); anim_buffer_put(h->next,h->next_bytes); free(h->clean);
    if (h->revealed) { pixman_region32_fini((pixman_region32_t *)h->revealed); free(h->revealed); h->revealed=NULL; }
    h->under=h->next=NULL; h->next_bytes=0; h->clean=NULL; h->vram_slot=0; h->active=h->committed=0; h->todo.count=h->bands.count=0; h->mute=0;
    h->live=(struct desk_box){0,0,0,0}; h->sprite=0; h->ring=0; h->rows_commit=0; h->partial=0; h->changed.count=0;
    h->gpu_cover=(struct desk_box){0,0,0,0}; h->gpu_shown.count=h->gpu_changed.count=0; h->gpu_armed=0;   /* fx-anim3d round 2 */
    h->cpu_cover=0; h->prefill=0; h->preparing=0; h->fill_defer=0;   /* fx-animsmooth; fx-hostred */
    h->upload.count=0; h->stage_deadline_ns=0;
    h->finishing=h->completing=0; h->late.count=0;   /* fx-animhw2 round 6 */
    adopted_client=-1;   /* fx-anim3d round 3 */
    if (ring_early_valid) { pixman_region32_fini(&ring_early); ring_early_valid=0; }
    if (hold_owner==d) hold_owner=NULL;
}
/* fx-deskopen: the composed rows also go to video memory as they are
 * composed (a WRITE of the slice: the cost the commit would otherwise pay
 * at once), so the commit is presented by engine copies. Off when the
 * engine or its off-screen manager is not there, or a write fails. */
static void hold_upload(struct desktop *d, struct desk_box part)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->vram_slot || d->vram[h->vram_slot].kind!=DESK_VRAM_HOLD || !h->clean) return;
    struct desk_vram_entry *e=&d->vram[h->vram_slot];
    if (part.y-h->box.y>=(int)e->height) return;   /* below the rows it has */
    if (part.y+part.h-h->box.y>(int)e->height) part.h=(int)e->height-(part.y-h->box.y);
    struct ciuki_accel_request q={.operation=CIUKI_ACCEL_WRITE,
        .rect={0,0,part.x-h->box.x,(int32_t)e->row+(part.y-h->box.y),(uint32_t)part.w,(uint32_t)part.h}};
    uintptr_t at=(uintptr_t)(h->next+(size_t)part.y*d->width+(size_t)part.x);
    q.write.pixels_lo=(uint32_t)at; q.write.pixels_hi=(uint32_t)((uint64_t)at>>32);
    q.write.stride=d->width*4u; q.write.source_width=(uint32_t)part.w; q.write.source_height=(uint32_t)part.h;
    if (accel_call(d,&q)) { d->stats.accel_fallback++; vram_free(e); h->vram_slot=0; return; }
    d->stats.accel_writes++;
    /* A row is clean (video memory equals next in its frozen columns, the
     * only ones present_hold copies) once no part of it is left to compose. */
    for (int y=part.y;y<part.y+part.h;y++) {
        int due=0;
        for (unsigned i=0;i<h->todo.count && !due;i++) due=y>=h->todo.boxes[i].y && y<h->todo.boxes[i].y+h->todo.boxes[i].h;
        for (unsigned i=0;i<h->upload.count && !due;i++) due=y>=h->upload.boxes[i].y && y<h->upload.boxes[i].y+h->upload.boxes[i].h;
        h->clean[y-h->box.y]=(uint8_t)!due;
    }
}
/* A capped opening image is already in next. Transfer its cache rows in
 * spare frame time instead of uploading the whole image before frame one.
 * A row is publishable only after both composition and transfer are done. */
static void hold_upload_pending(struct desktop *d, int bounded)
{
    struct desk_hold *h=&d->animation.hold;
    while (h->upload.count && h->vram_slot) {
        if (bounded && d->time_ns && h->stage_deadline_ns && time_now(d)>=h->stage_deadline_ns) break;
        struct desk_box b=h->upload.boxes[0];
        if (bounded && b.h>DESK_HOLD_BAND_ROWS) b.h=DESK_HOLD_BAND_ROWS;
        damage_cut(d,&h->upload,b);
        hold_upload(d,b);
    }
    if (!h->vram_slot) h->upload.count=0;
}
/* The off-screen rows the hold may use: its box's top rows, as many as the
 * manager can place (the locked wallpaper takes a screen of rows; window
 * caches give way and come back), in eighths, at least three of them. */
static void hold_vram(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    const int slot=DESK_VRAM_ENTRIES-1;
    if (!d->accel || !(d->accel_caps&1u) || !desk_accel_place || !d->vram_end || h->box.w<DESK_VRAM_MIN_W ||
        (uint32_t)h->box.w>d->width) return;
    if (!(h->clean=calloc((size_t)h->box.h,1))) return;
    if (d->vram[slot].kind) vram_free(&d->vram[slot]);
    /* fx-animhw: in steps of 16 rows, not eighths (an 800x600 window's box
     * kept 480 of the 512 rows beside the wallpaper; every row left out is
     * presented by the CPU in the commit frame). */
    uint32_t row=UINT32_MAX, rows=(uint32_t)h->box.h, least=(uint32_t)h->box.h*3u/8u;
    for (;row==UINT32_MAX && rows && rows>=least;rows=rows>16u ? rows-16u : 0u) {
        row=desk_accel_place(d,slot,rows,0);
        if (row!=UINT32_MAX && row+rows>d->vram_end) row=UINT32_MAX;
        if (row!=UINT32_MAX) break;
    }
    if (row==UINT32_MAX) { free(h->clean); h->clean=NULL; return; }
    /* fx-animfluid round 5: then as many of the 15 rows above it as still fit
     * (a maximised box, 722 rows beside the T23 model's 512 free ones, kept 498:
     * the 14 left out cost its commit 0.43 ms of CPU present, 16.77 -> 16.34 ms). */
    for (uint32_t lo=rows, hi=rows+16u<(uint32_t)h->box.h ? rows+16u : (uint32_t)h->box.h; hi>lo+1u;) {
        uint32_t mid=lo+(hi-lo)/2u, at=desk_accel_place(d,slot,mid,0);
        if (at!=UINT32_MAX && at+mid<=d->vram_end) { lo=mid; row=at; rows=mid; } else hi=mid;
    }
    row=desk_accel_place(d,slot,rows,1);   /* the largest fit's area (a failed last try freed it) */
    if (row==UINT32_MAX || row+rows>d->vram_end) { free(h->clean); h->clean=NULL; return; }
    d->vram[slot]=(struct desk_vram_entry){.kind=DESK_VRAM_HOLD,.client=-1,.valid=1,.row=row,
        .width=(uint32_t)h->box.w,.height=rows};
    h->vram_slot=slot;
}
/* fx-hostred (lead decision D1, 2026-12-09: the click's turn is the program's
 * own work plus at most one refresh): a prefill with a clock
 * (desk_hold_prefill) copies nothing in the click's turn. The part of the
 * window's frame its image shows stays in todo, and each slice copies what
 * it stages of that part from the image (where no change reached it since,
 * gpu_changed) and composes the rest. The image is the window drawn alone
 * at its frame, which is the scene there (hold_take_image), and nothing
 * writes it after desk_sprite_take; a dropped or retaken image leaves the
 * part composed. Before, the click's turn copied the whole part: the host
 * model's 800x680 browser opens took 7.6 ms for the snapshot and 7.6 ms for
 * that copy, 16.73 ms of preparation against the 16.67 ms bound
 * (docs/validation/fx-animhw2.md). The copied pixels and their time are
 * counted apart (hold_fill_px, hold_fill_ns): the staging rate learnt is
 * that of composed pixels (hold_learn), and a copied pixel takes a quarter
 * of a composed one's budget (a copy is 8 bytes at RAM speed, the model's
 * 13 ns, against 43-95 ns of composition before any upload); the slices'
 * deadline bounds the time. */
#define DESK_HOLD_FILL_SHARE 4u
static int hold_fill_active(const struct desktop *d)
{
    const struct desk_hold *h=&d->animation.hold;
    const struct desk_sprite *s=&d->animation.sprite;
    return h->fill_defer && h->prefill && s->img && s->img_w==h->fill_frame.w && s->img_h==h->fill_frame.h && h->gpu_shown.count;
}
/* The part a deferred prefill's slices copy from the image: what it showed
 * at the click (gpu_shown) less the changes noted since (gpu_changed). */
static void hold_fill_region(struct desktop *d, pixman_region32_t *img)
{
    struct desk_hold *h=&d->animation.hold;
    region_load(d,img,&h->gpu_shown);
    if (h->gpu_changed.count) {
        pixman_region32_t ch; region_load(d,&ch,&h->gpu_changed);
        pixman_region32_subtract(img,img,&ch); pixman_region32_fini(&ch);
    }
}
static uint64_t hold_stage_part(struct desktop *d, struct desk_box part)
{
    struct desk_hold *h=&d->animation.hold;
    const struct desk_sprite *s=&d->animation.sprite;
    struct desk_box f=h->fill_frame, in;
    uint64_t area=(uint64_t)part.w*(uint64_t)part.h;
    if (!hold_fill_active(d) || !desk_intersect(part,f,&in)) {
        scene_body(d,part); d->frame_stats.scene_px+=area;
        return 0;
    }
    pixman_region32_t img, rest;
    hold_fill_region(d,&img);
    pixman_region32_init_rect(&rest,part.x,part.y,(unsigned)part.w,(unsigned)part.h);
    pixman_region32_intersect(&img,&img,&rest);
    pixman_region32_subtract(&rest,&rest,&img);
    int m; const pixman_box32_t *r=pixman_region32_rectangles(&img,&m);
    uint64_t copied=0, t0=m>0 ? time_now(d) : 0;
    for (int k=0;k<m;k++) {
        struct desk_box b=box_region(r[k]);
        for (int y=b.y;y<b.y+b.h;y++)
            memcpy(h->next+(size_t)y*d->width+(size_t)b.x,s->img+(size_t)(y-f.y)*(size_t)s->img_w+(size_t)(b.x-f.x),(size_t)b.w*4u);
        copied+=(uint64_t)b.w*(uint64_t)b.h;
    }
    if (copied) {
        d->frame_stats.copy_bytes+=copied*DESK_COPY_BYTES_PX;
        uint64_t t1=time_now(d);
        hold_fill_ns+=t1>t0 ? t1-t0 : 0; hold_fill_px+=copied;
    }
    r=pixman_region32_rectangles(&rest,&m);
    for (int k=0;k<m;k++) {
        struct desk_box b=box_region(r[k]);
        scene_body(d,b); d->frame_stats.scene_px+=(uint64_t)b.w*(uint64_t)b.h;
    }
    pixman_region32_fini(&img); pixman_region32_fini(&rest);
    return copied;
}
/* A staged part's transfer to the hold's off-screen rows (hold_upload): the
 * share of its time that carried copied pixels counts with their copy
 * (hold_fill_ns), so the rate learnt is that of composed pixels and their
 * transfers alone (a 7.1 ms first slice of 3,900 composed and 116,000
 * copied pixels otherwise learnt 1.4 us a pixel, and every later slice
 * shrank to a few rows). */
static void hold_stage_upload(struct desktop *d, struct desk_box b, uint64_t copied)
{
    if (!copied) { hold_upload(d,b); return; }
    uint64_t area=(uint64_t)b.w*(uint64_t)b.h, t0=time_now(d);
    hold_upload(d,b);
    uint64_t t1=time_now(d);
    if (t1>t0 && area) hold_fill_ns+=(t1-t0)*(copied<area ? copied : area)/area;
}
/* The budget a staged part takes (hold_stage_part): its copied pixels a
 * quarter of a composed one's. */
static uint64_t hold_stage_charge(uint64_t area, uint64_t copied)
{
    if (copied>area) copied=area;
    uint64_t charge=area-copied+(copied+DESK_HOLD_FILL_SHARE-1u)/DESK_HOLD_FILL_SHARE;
    return charge ? charge : 1u;
}
/* The budget the hold's todo still takes: a deferred prefill's image part
 * at its copy's share (hold_stage_charge), so an at-end hold spreads the
 * copy over its remaining frames as the rest of its scene. */
static uint64_t hold_todo_charge(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    uint64_t left=0;
    for (unsigned i=0;i<h->todo.count;i++) left+=(uint64_t)h->todo.boxes[i].w*(uint64_t)h->todo.boxes[i].h;
    if (!left || !hold_fill_active(d)) return left;
    pixman_region32_t todo, img;
    region_load(d,&todo,&h->todo); hold_fill_region(d,&img);
    pixman_region32_intersect(&img,&img,&todo);
    uint64_t fill=0; int m; const pixman_box32_t *r=pixman_region32_rectangles(&img,&m);
    for (int k=0;k<m;k++) fill+=(uint64_t)(r[k].x2-r[k].x1)*(uint64_t)(r[k].y2-r[k].y1);
    pixman_region32_fini(&img); pixman_region32_fini(&todo);
    return hold_stage_charge(left,fill);
}
/* The staging rate learnt from a span of `spent` ns that staged `done`
 * pixels: the parts copied from a deferred prefill's image are left out
 * (hold_stage_part), as their copy in the click's turn was before. */
static void hold_learn(struct desk_hold *h, uint64_t spent, uint64_t done)
{
    uint64_t fill_ns=hold_fill_ns, fill_px=hold_fill_px;
    hold_fill_ns=hold_fill_px=0;
    if (done<=fill_px) return;
    h->stage_ns+=spent>fill_ns ? spent-fill_ns : 0; h->rate_px+=done-fill_px;
}
/* Compose up to `budget` pixels of the rows still to compose into `next`;
 * the pixels composed. The staged scene has no bands (it is the one after
 * them) and leaves the RAM frame alone. */
static uint64_t hold_stage(struct desktop *d, uint64_t budget)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->active || !h->next || !h->todo.count) return 0;
    uint32_t *ram=d->pixels; uint64_t done=0;
    render_cache_prepare(d);
    d->pixels=h->next; hold_staging=1;
    int bounded=budget!=UINT64_MAX && d->time_ns;
    while (budget && h->todo.count) {
        if (bounded && h->stage_deadline_ns && time_now(d)>=h->stage_deadline_ns) break;
        unsigned top=0;   /* top first */
        for (unsigned i=1;i<h->todo.count;i++) if (h->todo.boxes[i].y<h->todo.boxes[top].y) top=i;
        struct desk_box b=h->todo.boxes[top];
        uint64_t area=(uint64_t)b.w*(uint64_t)b.h;
        if (b.w<=0 || b.h<=0) { h->todo.boxes[top]=h->todo.boxes[--h->todo.count]; continue; }
        if (area<=budget && (!bounded || b.h<=DESK_HOLD_BAND_ROWS)) {
            uint64_t copied=hold_stage_part(d,b), charge=hold_stage_charge(area,copied);
            done+=area; budget=budget>charge ? budget-charge : 0;
            h->todo.boxes[top]=h->todo.boxes[--h->todo.count];
            hold_staging=0; d->pixels=ram; hold_stage_upload(d,b,copied); d->pixels=h->next; hold_staging=1;
            continue;
        }
        int rows=(int)(budget/(uint64_t)b.w); if (rows<1) rows=1;
        if (bounded && rows>DESK_HOLD_BAND_ROWS) rows=DESK_HOLD_BAND_ROWS;
        if (rows>b.h) rows=b.h;
        struct desk_box part={b.x,b.y,b.w,rows};
        uint64_t pixels=(uint64_t)b.w*(uint64_t)rows;
        uint64_t copied=hold_stage_part(d,part), charge=hold_stage_charge(pixels,copied);
        done+=pixels;
        h->todo.boxes[top].y+=rows; h->todo.boxes[top].h-=rows;
        if (!h->todo.boxes[top].h) h->todo.boxes[top]=h->todo.boxes[--h->todo.count];
        budget=budget>charge ? budget-charge : 0;
        hold_staging=0; d->pixels=ram; hold_stage_upload(d,part,copied); d->pixels=h->next; hold_staging=1;
    }
    hold_staging=0; d->pixels=ram;
    h->staged_px+=done;
    return done;
}
/* fx-deskopen: the frozen image is the scene the screen shows, without
 * the software pointer the RAM frame carries: its pixels come from the
 * pointer's save-under (which always holds what lies under it). */
static void hold_capture(const struct desktop *d, uint32_t *under, struct desk_box box)
{
    for (int y=0;y<box.h;y++)
        memcpy(under+(size_t)y*(size_t)box.w,d->pixels+(size_t)(box.y+y)*d->width+(size_t)box.x,(size_t)box.w*4u);
    struct desk_box p;
    if (d->hw_cursor || !d->cursor_valid || d->cursor_box.w>64 || d->cursor_box.h>64 || !desk_intersect(d->cursor_box,box,&p)) return;
    for (int y=p.y;y<p.y+p.h;y++)
        memcpy(under+(size_t)(y-box.y)*(size_t)box.w+(size_t)(p.x-box.x),
               d->cursor_under+(size_t)(y-d->cursor_box.y)*64u+(size_t)(p.x-d->cursor_box.x),(size_t)p.w*4u);
}
/* Outside a frame the RAM frame is what the screen shows (the batch
 * presenters capture it as the old pixels when a frame begins), so a hold
 * ended there is not committed: its box is composed with the next frame
 * (an animation interrupted by another, a screen captured for review). */
void desk_hold_commit(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->active) return;
    /* Cancellation can arrive before completion's first redraw too. Keep
     * its pending scene under the same central budget, not whole damage. */
    if (d->time_ns && (h->completing || (!d->animation.active && !h->preparing && (h->todo.count || h->upload.count)))) {
        h->completing=1;   /* the dispatch in hold_frame keeps it, whatever motion starts now */
        return;
    }
    struct desk_box b=h->box;
    if (h->at_end && d->animation.client>=0 && d->animation.client<DESK_CLIENTS) d->clients[d->animation.client].zoom_end_ns=d->now_ns;
    h->commits++;
    completion_abandon(d,b);
}
int desk_hold_begin(struct desktop *d, struct desk_box box, int at_end)
{
    desk_hold_commit(d);
    if (d->animation.hold.active) return 0;
    if (d->animation.hold.committed) desk_hold_drop(d);   /* its rows are in the RAM frame */
    struct desk_hold *h=&d->animation.hold;
    if (!desk_intersect(box,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&box)) return 0;
    /* RAM is the screen inside box only with a valid presented frame, no
     * engine move left RAM older there, and no magnifier (it paints from RAM). */
    if (!d->pixels || !d->frame_valid || !d->scanout_valid || d->acc.mag_shown || d->saver_active ||
        d->copy_pending || (d->v3_lease_state && !d->v3_lease_composed) || d->system_paint) return 0;
    if (d->completion_repair) return 0;   /* fx-animoff: owed rows of a lost screen are not the screen */
    if (desk_accel_stale_hit && desk_accel_stale_hit(d,box)) return 0;
    uint32_t *under=malloc((size_t)box.w*(size_t)box.h*4u);
    uint32_t *next=anim_buffer_get(d);   /* fx-animsmooth: a screen's rows, kept for the next motion */
    size_t next_bytes=anim_screen_bytes(d);
    if (!under || !next) { free(under); anim_buffer_put(next,next_bytes); return 0; }
    hold_capture(d,under,box);
    *h=(struct desk_hold){.active=1,.at_end=at_end,.box=box,.under=under,.next=next,.next_bytes=next_bytes,.began_ns=d->now_ns,.commits=h->commits};
    h->todo.count=1; h->todo.boxes[0]=box;
    hold_owner=d;
    hold_vram(d);
    return 1;
}
/* fx-animfluid round 2: the hold of an open, restore or maximise with the
 * window's image. Its staged rows are not uploaded to off-screen video memory
 * (40 ns a byte of host data on the T23, fx-animhw: 105 ms of the CPU for a
 * 656x477 window); the commit presents the box as the kernel's row present
 * (6.33 ns a byte: 8.4 ms for that box), present_sprite. */
int desk_hold_begin_rows(struct desktop *d, struct desk_box box, uint64_t commit_px)
{
    if (!desk_hold_begin(d,box,1)) return 0;
    struct desk_hold *h=&d->animation.hold;
    /* A commit larger than a refresh of row presents (a maximised window)
     * keeps the off-screen rows: its commit is engine copies (section 9).
     * fx-anim3d round 2: not when the 3D engine carries the motion (the rows
     * are its heap): its last frame shows the window, and the commit presents
     * only what the window's image does not cover (desk_hold_gpu_cover). */
    if (commit_px>desk_sprite_budget_px(d) && !desk_anim3d_budget_px(d)) return 1;
    if (h->vram_slot>0 && h->vram_slot<DESK_VRAM_ENTRIES && d->vram[h->vram_slot].kind==DESK_VRAM_HOLD) vram_free(&d->vram[h->vram_slot]);
    free(h->clean); h->clean=NULL; h->vram_slot=0;
    h->rows_commit=1;
    return 1;
}
/* fx-anim3d round 2 (lead decision 2026-11-22 item 7): an open, restore or
 * maximise of a maximised window whose image the 3D engine carries ends with
 * a 3D frame of the whole image at its frame, exact (anim3d.c final frame):
 * the screen then shows the window there. So `next` takes the window's image
 * (the window drawn alone at its frame, desk_sprite_take) over the part of
 * the frame no window or bar covers, instead of composing it in slices, and
 * the commit presents only the rest of the box (the shadow, what covers the
 * frame, the taskbar button, damage noted since: hold_note gpu_changed). At
 * most DESK_DAMAGE_MAX boxes of it, or none (the hold as before). */
/* The part of an opening window's frame `next` takes from its image (no
 * window or bar over it; on the CPU path not its rounded top corners), copied
 * into `next` and left out of the slices; its boxes in *shown. cpu: the CPU
 * path's open or sheet (a sheet's image is unscaled at its frame at the end).
 * defer (fx-hostred): only the boxes, left in todo; the playback slices copy
 * them from the image (hold_stage_part). 1: taken; 0: nothing changed. */
static int hold_take_image(struct desktop *d, int client, struct desk_box frame, int cpu, struct desk_damage *shown, int defer)
{
    struct desk_hold *h=&d->animation.hold;
    const struct desk_sprite *s=&d->animation.sprite;
    struct desk_box cover;
    if (!h->active || !h->at_end || !h->next || !s->img || (s->slide && !cpu) || client<0 || client>=DESK_CLIENTS ||
        !desk_intersect(frame,h->box,&cover) || cover.x!=frame.x || cover.y!=frame.y || cover.w!=s->img_w || cover.h!=s->img_h)
        return 0;
    struct desk_box *occ=malloc(sizeof(*occ)*DESK_COPY_OCCLUDERS);   /* beyond a 4 KiB frame */
    int n=occ ? copy_occluders(d,client,occ) : -1;
    if (n<0) { free(occ); return 0; }
    pixman_region32_t vis;
    pixman_region32_init_rect(&vis,cover.x,cover.y,(unsigned)cover.w,(unsigned)cover.h);
    int ok=1;
    for (int k=0;k<n && ok;k++) ok=region_cut(&vis,occ[k]);
    free(occ);
    /* fx-animsmooth: the rounded top corners (frame_border: strips of radius +
     * 1 by radius pixels) blend with what lies under them in the scene, which
     * includes the window's own shadow; the image blended them with the scene
     * without the window (desk_sprite_take), so they are staged and presented
     * as the scene, not taken from the image (the CPU path's first replay
     * showed a corner pixel of the frozen scene, ffffff for c1c7cd). The 3D
     * path's maximised windows keep them from the image (no shadow under
     * them: the oracle of fx-anim3d agrees, and the strips the open leaves
     * resident stay valid there). */
    if (ok && cpu && desk_theme->radius>0) {
        int pad=desk_theme->radius+1;
        struct desk_box fr=d->clients[client].frame;
        struct desk_box corners[2]={{fr.x,fr.y,pad,desk_theme->radius},{fr.x+fr.w-pad,fr.y,pad,desk_theme->radius}};
        for (unsigned k=0;k<2 && ok;k++) ok=region_cut(&vis,corners[k]);
    }
    int m=0; const pixman_box32_t *r=ok ? pixman_region32_rectangles(&vis,&m) : NULL;
    if (!ok || m<1 || m>DESK_DAMAGE_MAX) { pixman_region32_fini(&vis); return 0; }
    shown->count=0;
    for (int k=0;k<m;k++) {
        struct desk_box b=box_region(r[k]);
        shown->boxes[shown->count++]=b;
        if (defer) continue;
        for (int y=b.y;y<b.y+b.h;y++)
            memcpy(h->next+(size_t)y*d->width+(size_t)b.x,s->img+(size_t)(y-frame.y)*(size_t)s->img_w+(size_t)(b.x-frame.x),(size_t)b.w*4u);
        d->frame_stats.copy_bytes+=(uint64_t)b.w*(uint64_t)b.h*DESK_COPY_BYTES_PX;
        damage_cut(d,&h->todo,b);   /* not composed: the window's image is its scene there */
    }
    pixman_region32_fini(&vis);
    return 1;
}
int desk_hold_gpu_cover(struct desktop *d, int client, struct desk_box frame)
{
    struct desk_hold *h=&d->animation.hold;
    if (!hold_take_image(d,client,frame,0,&h->gpu_shown,0)) return 0;
    struct desk_box cover; (void)desk_intersect(frame,h->box,&cover);
    h->gpu_cover=cover; h->gpu_changed.count=0; h->gpu_armed=0;
    return 1;
}
/* fx-animsmooth: an open whose motion draws only part of its path (a large
 * window on the CPU path: the image's cap, client.c animation_cap) ends with
 * the window appearing at its full size in the commit, so the whole box is
 * presented then (its off-screen rows by engine copies, section 9); but its
 * `next` takes the window from the image here as well, instead of composing
 * it in slices (trial upd12p: Files opened at cap 629-631 and waited 164-194
 * ms at its end for them, extend_ms). With off-screen rows, queue the
 * image's transfers for spare frame time; a commit row becomes clean only
 * after its image transfer and the rest of its composition both finish. */
int desk_hold_prefill(struct desktop *d, int client)
{
    struct desk_hold *h=&d->animation.hold;
    /* fx-hostred (D1): with a clock the slices copy the image (hold_stage_part),
     * and their uploads follow each staged part as for the rest of the scene */
    int defer=d->time_ns!=NULL;
    if (h->gpu_cover.w>0 || h->partial || !hold_take_image(d,client,d->clients[client].frame,1,&h->gpu_shown,defer)) return 0;
    h->fill_defer=defer; h->fill_frame=d->clients[client].frame;
    for (unsigned k=0;k<h->gpu_shown.count && h->vram_slot && !defer;k++) {
        struct desk_box rows=h->box, part;
        rows.h=(int)d->vram[h->vram_slot].height;
        if (desk_intersect(rows,h->gpu_shown.boxes[k],&part)) desk_damage_add(&h->upload,part,d->width,d->height);
    }
    /* until the hold's first frame reconciled the scene, damage over that
     * part is the window's appearance itself (hold_note) */
    h->prefill=1; h->gpu_armed=0; h->cover_style=frame_style_key(d,client);
    return 1;
}
/* fx-animsmooth: an open or a sheet on the CPU path. Its image is the window
 * drawn alone at its frame (desk_sprite_take), which the motion's last frame
 * draws exact (client.c cpu_final: scale one, opaque), so, as for the 3D
 * path's opening motions, `next` takes the image over the part of the frame
 * no window or bar covers instead of composing the window again in slices
 * (trial upd12p: opens waited 45-233 ms at their end for those slices,
 * extend_ms, and committed in 4-37 ms). The hold keeps no off-screen rows:
 * its commit presents only the rest (the shadow, what covers the frame, the
 * window's paints during the motion) as rows. 1: covered. */
int desk_hold_cpu_cover(struct desktop *d, int client)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->active || !h->at_end || h->gpu_cover.w>0 || h->partial || client<0 || client>=DESK_CLIENTS) return 0;
    struct desk_box frame=d->clients[client].frame, cover;
    if (!hold_take_image(d,client,frame,1,&h->gpu_shown,0)) return 0;
    (void)desk_intersect(frame,h->box,&cover);
    h->gpu_cover=cover; h->gpu_changed.count=0; h->gpu_armed=0; h->cover_style=frame_style_key(d,client);
    if (h->vram_slot>0 && h->vram_slot<DESK_VRAM_ENTRIES && d->vram[h->vram_slot].kind==DESK_VRAM_HOLD) vram_free(&d->vram[h->vram_slot]);
    free(h->clean); h->clean=NULL; h->vram_slot=0; h->rows_commit=1;
    h->cpu_cover=1;
    return 1;
}
/* fx-anim3d round 2: the 3D path was lost before its last frame showed the
 * whole window: the commit presents the whole box again (`next` holds the
 * window's image over its frame, which is that scene). */
void desk_hold_gpu_uncover(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    h->gpu_cover=(struct desk_box){0,0,0,0}; h->gpu_shown.count=h->gpu_changed.count=0; h->gpu_armed=0;
}
/* fx-animfluid round 2: a hold whose motion draws no image (the window is
 * larger than the frame budget): a close or minimise commits as soon as the
 * scene behind is staged (fx-deskopen's ASAP commit), its commit presented as
 * row presents; an open, restore or maximise keeps its hold as before. */
void desk_hold_plain(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->active || !h->sprite) return;
    if (h->revealed) { pixman_region32_fini((pixman_region32_t *)h->revealed); free(h->revealed); h->revealed=NULL; }
    h->sprite=0; h->rows_commit=1;
    /* fx-animfluid round 4: a ring hold without an image keeps its off-screen
     * rows: its slices are uploaded as staged and its commit is engine copies
     * of the clean rows (present_hold), as for an at-end hold (section 9). */
    if (h->ring) { h->ring=0; h->rows_commit=0; }
}
int desk_hold_ring(const struct desktop *d)
{
    const struct desk_hold *h=&d->animation.hold;
    if (!h->active || !h->sprite || !h->ring || h->vram_slot<=0 || h->vram_slot>=DESK_VRAM_ENTRIES ||
        d->vram[h->vram_slot].kind!=DESK_VRAM_HOLD) return 0;
    return (int)d->vram[h->vram_slot].height;
}
/* fx-animfluid round 4: the first moving frame of a close or minimise shows
 * every pixel of the box anew: the image (drawn and presented by the CPU at
 * the image's rate) and the rest, which in the off-screen rows is a RAM copy
 * plus an engine copy (DESK_RING_PS) and below them the CPU path (the image's
 * rate: RAM copy and row present). The largest image for which that fits
 * DESK_SPRITE_FRAME_NS: img*rate + (rows_px - img)*ring + below*rate <= frame. */
uint64_t desk_ring_first_px(const struct desktop *d)
{
    int rows=desk_hold_ring(d);
    if (rows<=0 || !d->time_ns) return 0;
    const struct desk_hold *h=&d->animation.hold;
    uint64_t rate=sprite_rate_ps(), ring=DESK_RING_PS;
    if (rate<=ring) return UINT64_MAX;
    int in=rows<h->box.h ? rows : h->box.h;
    uint64_t vram_px=(uint64_t)h->box.w*(uint64_t)in, below=(uint64_t)h->box.w*(uint64_t)(h->box.h-in);
    /* Ring copies overlap CPU image work. Keep their existing 13/16
     * combined budget; applying the CPU-only reserve twice leaves too
     * little image area even for the usual small endpoint. */
    uint64_t frame=(DESK_FRAME_NS*13u/16u)*1000ull, fixed=vram_px*ring+below*rate;
    if (fixed>=frame) return 0;
    return (frame-fixed)/(rate-ring);
}
/* fx-animfluid round 2: the hold of a close or minimise with its sprite. Its
 * staged scene reaches the screen as the sprite uncovers it (CPU rows of the
 * RAM frame), never as one commit from video memory, so no off-screen rows
 * are taken (their host-data upload is the T23's dearest step, fx-animhw). */
int desk_hold_begin_sprite(struct desktop *d, struct desk_box box)
{
    if (!desk_hold_begin(d,box,0)) return 0;
    struct desk_hold *h=&d->animation.hold;
    /* A box above the CPU image budget keeps its existing off-screen rows:
     * what the image uncovers is shown by engine copies. An uncached upload
     * is slower preparation, but must not force a whole-box CPU redraw into
     * playback. Both upload paths retain bounded preparation slices. */
    uint64_t box_px=(uint64_t)h->box.w*(uint64_t)h->box.h;
    int ring=d->time_ns && d->accel && (d->accel_caps&1u) &&
        box_px>desk_sprite_cap_px(d,0) && h->clean && h->vram_slot>0 && h->vram_slot<DESK_VRAM_ENTRIES &&
        d->vram[h->vram_slot].kind==DESK_VRAM_HOLD;
    /* fx-anim3d: a motion the 3D engine carries keeps no off-screen rows:
     * they become the 3D heap while its device is open (anim3d.h). */
    if (desk_anim3d_budget_px(d)) ring=0;
    if (ring) {
        h->ring=1; h->sprite=1; h->rows_commit=1;
        /* A partial ring can leave more CPU-only rows than a refresh can
         * present even with no image. Borrow the wallpaper's cache, as the
         * flip path already does. It is recreated after the motion; never
         * increase the adapter's allocation or silently drop the image. */
        if (!desk_ring_first_px(d) && d->vram[0].kind==DESK_VRAM_BACKGROUND) {
            vram_free(&d->vram[0]);
            free(h->clean); h->clean=NULL;
            hold_vram(d);
        }
        pixman_region32_t *r=malloc(sizeof(*r));
        if (!r) { desk_hold_drop(d); return 0; }
        pixman_region32_init(r); h->revealed=r;
        h->sprite=1;
        return 1;
    }
    if (h->vram_slot>0 && h->vram_slot<DESK_VRAM_ENTRIES && d->vram[h->vram_slot].kind==DESK_VRAM_HOLD) vram_free(&d->vram[h->vram_slot]);
    free(h->clean); h->clean=NULL; h->vram_slot=0; h->rows_commit=1;
    pixman_region32_t *r=malloc(sizeof(*r));
    if (!r) { desk_hold_drop(d); return 0; }
    pixman_region32_init(r); h->revealed=r;
    h->sprite=1;
    return 1;
}
/* fx-anim3d round 3: the hold of a close or minimise of `client` (a sprite
 * hold without off-screen rows: the 3D path's) takes the scene staged ahead
 * behind that window, when it was staged for this box: its `next` and the
 * parts still to compose. The pixels staged ahead (0: none taken). */
static void hold_upload(struct desktop *d, struct desk_box part);
/* A newly opened window was absent from its frozen underlay. Keep that
 * already composed background in the existing second animation buffer:
 * an immediate close need not compose the same scene again. Subsequent
 * real damage still invalidates it through prestage_note. */
void desk_hold_seed_prestage(struct desktop *d, int client)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->active || !h->at_end || !h->under || client<0 || client>=DESK_CLIENTS ||
        d->clients[client].placeholder || !d->time_ns) return;
    prestage_drop();
    /* fx-uiperf round 2 (lead decision D1): the click's turn takes a buffer
     * the pool keeps (anim_pool_warm refills it in idle turns), never a new
     * output surface, and copies nothing: the underlay's rows are copied in
     * the playback frames (hold_playback_seed); the rest, when the motion
     * ends or a close comes first, is composed as any part staged ahead
     * (prestage_seed_end). Trial upd13t boot 159: the Files open's click
     * turn took 227 ms; host model (deskaccel animhw2, 32 bpp): this copy
     * was 5.8 ms of a 28.6 ms turn. */
    pre.next=d->output_create ? anim_buffer_pooled(d) : anim_buffer_get(d);
    if (!pre.next) return;
    pre.bytes=anim_screen_bytes(d); pre.d=d; pre.client=client;
    pre.window_id=d->clients[client].window_id; pre.box=h->box; pre.complete=0;
    pre.todo.count=0; pre.seeding=1; pre.seed_rows=0;
}
/* fx-uiperf round 2: copy the opening hold's underlay into the scene staged
 * ahead, band by band, until `until`. */
static void hold_playback_seed(struct desktop *d, uint64_t until)
{
    struct desk_hold *h=&d->animation.hold;
    if (!pre.seeding || pre.d!=d || !pre.next) return;
    if (!h->active || !h->at_end || !h->under || h->box.x!=pre.box.x || h->box.y!=pre.box.y ||
        h->box.w!=pre.box.w || h->box.h!=pre.box.h) { prestage_seed_end(); return; }
    while (pre.seed_rows<pre.box.h) {
        if (d->time_ns && time_now(d)>=until) break;
        int rows=pre.box.h-pre.seed_rows;
        if (rows>2*DESK_HOLD_BAND_ROWS) rows=2*DESK_HOLD_BAND_ROWS;
        for (int y=pre.seed_rows;y<pre.seed_rows+rows;y++)
            memcpy(pre.next+(size_t)(pre.box.y+y)*d->width+(size_t)pre.box.x,
                   h->under+(size_t)y*(size_t)pre.box.w,(size_t)pre.box.w*4u);
        d->frame_stats.copy_bytes+=(uint64_t)pre.box.w*(uint64_t)rows*DESK_COPY_BYTES_PX;
        pre.seed_rows+=rows;
    }
    if (pre.seed_rows>=pre.box.h) prestage_seed_end();
}
uint64_t desk_hold_adopt_prestage(struct desktop *d, int client)
{
    struct desk_hold *h=&d->animation.hold;
    prestage_seed_end();   /* fx-uiperf round 2: rows not copied yet are still to compose */
    /* fx-animsmooth: every close or minimise of the window takes it (the
     * CPU's sprite hold and round 4's ring hold too, not only the 3D path's:
     * trial upd12p's closes held their image 5-12 refreshes, then waited the
     * 250 ms bound, for a scene staged in their frames). */
    if (pre.d!=d || pre.client!=client || pre.window_id!=d->clients[client].window_id || !pre.next || !h->active || !h->sprite ||
        h->at_end || !h->next ||
        h->box.x!=pre.box.x || h->box.y!=pre.box.y || h->box.w!=pre.box.w || h->box.h!=pre.box.h) return 0;
    uint64_t todo=0;
    for (unsigned i=0;i<pre.todo.count;i++) todo+=(uint64_t)pre.todo.boxes[i].w*(uint64_t)pre.todo.boxes[i].h;
    uint64_t box=(uint64_t)h->box.w*(uint64_t)h->box.h, staged=box>todo ? box-todo : 0;
    anim_buffer_put(h->next,h->next_bytes); h->next=pre.next; h->next_bytes=pre.bytes; pre.next=NULL; pre.bytes=0;
    h->todo=pre.todo;
    if (h->ring && staged) {
        /* A ring hold shows what its image uncovers from its off-screen rows:
         * the staged parts go there (one write-combined copy a part: about 25
         * ns a pixel on the T23, 13.2). fx-uiperf round 2 (lead decision D1):
         * in the playback frames' slices (sprite_hold_frame), not the click's
         * turn: host model (deskaccel animhw2, 32 bpp) 13-35 ms of the click's
         * turn of a 760x520 to maximised close. Until a row is uploaded the
         * image uncovers it from RAM as the kernel's row present
         * (ring_region leaves pending uploads out). */
        pixman_region32_t done, left;
        pixman_region32_init_rect(&done,h->box.x,h->box.y,(unsigned)h->box.w,(unsigned)h->box.h);
        region_load(d,&left,&h->todo); pixman_region32_subtract(&done,&done,&left); pixman_region32_fini(&left);
        int n; const pixman_box32_t *r=pixman_region32_rectangles(&done,&n);
        for (int k=0;k<n && h->vram_slot;k++) {
            if ((d->accel_caps&CIUKI_ACCEL_CAP_OFFSCREEN_WC) && !d->time_ns) hold_upload(d,box_region(r[k]));
            else desk_damage_add(&h->upload,box_region(r[k]),d->width,d->height);
        }
        pixman_region32_fini(&done);
        if (!h->vram_slot || !desk_hold_ring(d)) {
            /* the rows were lost (a refused write): no ring, the CPU path */
            h->ring=0;
        }
    }
    /* the staging rate measured ahead on this scene, once it is a
     * measurement (DESK_HOLD_MEASURED_NS of composition): the hold's slices
     * are sized at once (hold_measured), not one minimal slice a frame */
    if (pre.stage_ns>=DESK_HOLD_MEASURED_NS) { h->stage_ns=pre.stage_ns; h->rate_px=pre.rate_px; }
    adopted_id=pre.window_id;
    prestage_drop();
    adopted_client=client; adopt_check=1;
    return staged;
}
/* A close can replace the final queued open. Its drained device is no
 * longer an owner, but the saved underlay is already the close's exact
 * scene. Keep that prepared scene for the next commit instead of dropping
 * it and reconstructing the whole window in the next service turn. */
int desk_hold_close_prepared(struct desktop *d, int client)
{
    struct desk_hold *h=&d->animation.hold;
    if (client<0 || client>=DESK_CLIENTS || d->animation.client!=client || d->animation.kind!=DESK_ANIM_OPEN ||
        !h->active || !h->at_end || !d->animation.stats.gpu_frames ||
        h->todo.count || h->upload.count || pre.d!=d || pre.client!=client || !pre.next || pre.todo.count ||
        pre.window_id!=d->clients[client].window_id || memcmp(&h->box,&pre.box,sizeof(h->box))) return 0;
    h->at_end=0; h->sprite=1; h->ring=0;
    uint64_t staged=desk_hold_adopt_prestage(d,client);
    if (!staged) return 0;
    desk_hold_gpu_uncover(d); h->cpu_cover=h->prefill=h->preparing=h->fill_defer=0;
    h->rows_commit=1;
    return 1;
}
/* fx-anim3d round 3 (anim3d.c predicted_start): the pixels of `box` staged
 * ahead behind `client` that its close's or minimise's hold would take. */
uint64_t desk_prestage_px(const struct desktop *d, int client, struct desk_box box)
{
    if (pre.d!=d || pre.client!=client || pre.window_id!=d->clients[client].window_id || !pre.next || box.x!=pre.box.x || box.y!=pre.box.y || box.w!=pre.box.w || box.h!=pre.box.h) return 0;
    uint64_t todo=0;
    for (unsigned i=0;i<pre.todo.count;i++) todo+=(uint64_t)pre.todo.boxes[i].w*(uint64_t)pre.todo.boxes[i].h;
    uint64_t all=(uint64_t)box.w*(uint64_t)box.h;
    return all>todo ? all-todo : 0;
}
/* One idle turn's slice of the scene behind the focused large window
 * (DESK_PRESTAGE_SLICE_NS of composition at the staging rate, top first):
 * 1 when it composed. A new window, frame or desktop begins again; none
 * (no candidate) frees the buffer. */
#define DESK_PRESTAGE_SLICE_NS 4000000ull
/* fx-animsmooth: once staged whole, parts damaged since are composed again
 * only after the scene behind has been quiet this long (a window behind that
 * repaints continuously costs one slice then, not every idle turn). */
#define DESK_PRESTAGE_QUIET_NS 50000000ull
/* fx-animsmooth: the window whose close or minimise the scene staged ahead
 * serves: the 3D path's candidate (a focused maximised window), else the
 * focused window that animated open (its close and minimise animate, on the
 * CPU path or round 4's ring hold), visible. The Start menu keeps its
 * window (menu_focus), as for the 3D candidate. */
static uint64_t completion_learnt_ps(struct desktop *d);   /* fx-animhw2 round 10 */
static int prestage_candidate(const struct desktop *d)
{
    int c=desk_anim3d_candidate(d);
    if (c>=0) return c;
    if (!d->time_ns || !d->pixels || d->saver_active || (d->v3_lease_state && !d->v3_lease_composed) || !desk_animations_enabled(d)) return -1;
    int i=d->focus;
    if (i<0 && d->menu_open) i=d->menu_focus;
    if (i<0 || i>=DESK_CLIENTS) return -1;
    const struct desk_client *w=&d->clients[i];
    if (!w->window || !w->animated || w->collapsed || w->minimized || !desk_scene_visible(d,w)) return -1;
    return i;
}
static int prestage_step(struct desktop *d)
{
    if (pre.seeding && pre.d==d && (!d->animation.hold.active || !d->animation.hold.under)) prestage_seed_end();   /* fx-uiperf round 2 */
    int opening=d->animation.hold.preparing && d->animation.hold.at_end && d->animation.kind==DESK_ANIM_OPEN;
    int c=opening && pre.d==d ? pre.client : prestage_candidate(d);
    struct desk_box box;
    if (c<0 || !d->pixels || !desk_intersect(desk_outer(&d->clients[c]),(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&box)) {
        if (pre.next || pre.d) prestage_drop();
        return 0;
    }
    if (pre.d!=d || pre.client!=c || pre.window_id!=d->clients[c].window_id || !pre.next || pre.box.x!=box.x ||
        pre.box.y!=box.y || pre.box.w!=box.w || pre.box.h!=box.h) {
        if (!opening && (d->animation.active || d->animation.hold.active)) return 0;
        prestage_drop();
        pre.next=anim_buffer_get(d); pre.bytes=anim_screen_bytes(d);
        if (!pre.next) { pre.bytes=0; return 0; }
        pre.d=d; pre.client=c; pre.window_id=d->clients[c].window_id; pre.box=box; pre.todo.count=1; pre.todo.boxes[0]=box;
    }
    if (!pre.todo.count || (!opening && (d->animation.active || d->animation.hold.active)) || d->saver_active) {
        if (!pre.todo.count && !pre.seeding) pre.complete=1;   /* fx-uiperf round 3: a seed in progress is not complete */
        return 0;
    }
    if (!opening && pre.complete && d->time_ns) {
        uint64_t now=d->time_ns();
        if (pre.noted_ns && now>=pre.noted_ns && now-pre.noted_ns<DESK_PRESTAGE_QUIET_NS) return 0;
    }
    uint64_t slice=DESK_PRESTAGE_SLICE_NS, ps=desk_sprite_stage_ps();
    if (opening) {
        uint64_t now=time_now(d), end=d->animation.hold.stage_deadline_ns;
        slice=end>now ? end-now : 0;
        /* fx-animhw2 round 10: what is left of the opening hold's slice is
         * counted at what this scene's own slices measured (the same
         * composition, no upload), or before its first sample at what this
         * machine's frames cost a pixel, when either is dearer than the
         * last image hold's rate. The time check below ends the slice only
         * after a whole band: at the default rate the last band ran 0.6 ms
         * past the slice where a pixel costs 300 ns. */
        uint64_t own=pre.stage_ns>=DESK_HOLD_MEASURED_NS && pre.rate_px ? pre.stage_ns*1000ull/pre.rate_px : completion_learnt_ps(d);
        if (own>ps) ps=own;
    }
    /* fx-uiperf round 3 (review finding 2): an opening hold's underlay is
     * copied into `next` band by band (hold_playback_seed), and pre.todo then
     * holds only what changed behind the window since the click
     * (prestage_note). A row composed here before the seed reached it was
     * overwritten by the click-time copy afterwards, and its box was no
     * longer in pre.todo: the staged scene kept the old pixels, and the
     * window's next close or minimise (desk_hold_adopt_prestage) put them on
     * the screen. The seed advances first, in this slice, and only rows it
     * has copied are composed; the rest of a box waits in pre.todo for it. */
    uint64_t t0=time_now(d);
    if (pre.seeding && pre.d==d) hold_playback_seed(d,d->time_ns ? t0+slice : UINT64_MAX);
    int32_t seeded=pre.seeding ? pre.box.y+pre.seed_rows : INT32_MAX;
    uint64_t budget=d->time_ns ? slice*1000ull/ps : UINT64_MAX;
    uint32_t *ram=d->pixels; uint64_t done=0;
    render_cache_prepare(d);
    d->pixels=pre.next; hold_staging=1; prestage_skip=c;
    while (budget && pre.todo.count) {
        if (d->time_ns && time_now(d)>=t0+slice) break;
        unsigned top=0;   /* top first */
        for (unsigned i=1;i<pre.todo.count;i++) if (pre.todo.boxes[i].y<pre.todo.boxes[top].y) top=i;
        struct desk_box b=pre.todo.boxes[top];
        uint64_t area=(uint64_t)b.w*(uint64_t)b.h;
        if (b.w<=0 || b.h<=0) { pre.todo.boxes[top]=pre.todo.boxes[--pre.todo.count]; continue; }
        if (b.y>=seeded) break;   /* fx-uiperf round 3: the top box's rows are not seeded yet (nor any lower box's) */
        if (area<=budget && (!d->time_ns || b.h<=DESK_HOLD_BAND_ROWS) && b.y+b.h<=seeded) {
            scene_body(d,b); done+=area; budget-=area;
            d->frame_stats.scene_px+=area;
            pre.todo.boxes[top]=pre.todo.boxes[--pre.todo.count];
            continue;
        }
        int rows=(int)(budget/(uint64_t)b.w); if (rows<1) rows=1;
        if (d->time_ns && rows>DESK_HOLD_BAND_ROWS) rows=DESK_HOLD_BAND_ROWS;
        if (rows>b.h) rows=b.h;
        if ((int64_t)b.y+rows>seeded) rows=(int)(seeded-b.y);   /* fx-uiperf round 3 */
        scene_body(d,(struct desk_box){b.x,b.y,b.w,rows});
        uint64_t pixels=(uint64_t)b.w*(uint64_t)rows;
        done+=pixels; d->frame_stats.scene_px+=pixels;
        pre.todo.boxes[top].y+=rows; pre.todo.boxes[top].h-=rows;
        if (!pre.todo.boxes[top].h) pre.todo.boxes[top]=pre.todo.boxes[--pre.todo.count];
        budget=budget>pixels ? budget-pixels : 0;
    }
    prestage_skip=-1; hold_staging=0; d->pixels=ram;
    if (done) {
        uint64_t spent=time_now(d)-t0;
        pre.stage_ns+=spent; pre.rate_px+=done;
        if (opening) {
            d->animation.hold.frame_stage_ns+=spent;
            d->animation.stats.hold_ns+=spent;
        }
    }
    return done>0;
}
static uint64_t stage_region(struct desktop *d, pixman_region32_t *want, uint64_t budget);
static uint64_t sprite_stage_rate(const struct desk_hold *h);
/* fx-anim3d round 3: an asynchronous 3D frame is queued (desk_anim3d_frame):
 * the engine draws it while the CPU stages, up to the frame's work budget,
 * what the next refresh uncovers and then the rest, top first. */
static void sprite_stage_after(struct desktop *d, uint64_t frame_begin)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->active || (!h->sprite && h->gpu_cover.w<=0) || !h->next || !h->todo.count || !d->time_ns) return;
    uint64_t t0=time_now(d), end=frame_begin+DESK_HOLD_FRAME_NS;
    if (t0>=end) return;
    h->stage_deadline_ns=end;
    uint64_t fit=(end-t0)*1000ull/sprite_stage_rate(h), done=0;
    struct desk_box nb; int na;
    struct desktop *owner=hold_owner; hold_owner=NULL;
    if (desk_animation_place_next(d,&nb,&na)) {
        pixman_region32_t need;
        pixman_region32_init_rect(&need,h->box.x,h->box.y,(unsigned)h->box.w,(unsigned)h->box.h);
        if (na>=256) {
            pixman_region32_t l; pixman_region32_init_rect(&l,nb.x,nb.y,(unsigned)(nb.w>0 ? nb.w : 0),(unsigned)(nb.h>0 ? nb.h : 0));
            pixman_region32_subtract(&need,&need,&l); pixman_region32_fini(&l);
        }
        done+=stage_region(d,&need,fit);
        pixman_region32_fini(&need);
    }
    if (fit>done) done+=hold_stage(d,fit-done);
    hold_owner=owner;
    uint64_t spent=time_now(d)-t0;
    d->animation.stats.hold_ns+=spent; h->frame_stage_ns+=spent;   /* fx-animsmooth: the frame's staging */
    hold_learn(h,spent,done);
}
/* fx-deskopen round 2 (maximise commit 18.6-19.3 ms on the T23 model): with
 * EXA markers the commit's rows already in video memory are queued at once,
 * as marked copies (exaMarkSync), before the commit copies `next` into the
 * RAM frame and the frame composes and presents the rest: the engine copies
 * while the CPU works, and the frame waits for the marker before its first
 * CPU access to the screen (redraw_frame marker_wait). Those rows are then
 * clean==2: present_hold skips them. */
static void hold_commit_early(struct desktop *d, const struct desk_box *frozen, unsigned nf)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->vram_slot || !h->clean || d->vram[h->vram_slot].kind!=DESK_VRAM_HOLD || !(d->accel_caps&1u) || !d->accel ||
        d->restore_cpu_frame || d->accel_markers<0 || !(d->accel_caps&CIUKI_ACCEL_CAP_MARKERS) || !d->frame_valid ||
        !d->scanout_valid || d->flip_front || d->flip_page) return;
    const struct desk_vram_entry *e=&d->vram[h->vram_slot];
    for (unsigned k=0;k<nf;k++) {
        struct desk_box p;
        if (!desk_intersect(frozen[k],(struct desk_box){h->box.x,h->box.y,h->box.w,(int)e->height},&p)) continue;
        for (int y=p.y;y<p.y+p.h;) {
            int clean=h->clean[y-h->box.y]==1, end=y+1;
            while (end<p.y+p.h && (h->clean[end-h->box.y]==1)==clean) end++;
            if (clean) {
                struct ciuki_accel_request q={.operation=CIUKI_ACCEL_COPY,
                    .rect={p.x-h->box.x,(int32_t)e->row+(y-h->box.y),p.x,y,(uint32_t)p.w,(uint32_t)(end-y)}};
                if (marked_copy(d,&q)) { engine_failed(d); return; }
                d->frame_stats.accel_copies++; d->frame_stats.cache_rows+=(uint64_t)(end-y);
                /* every frozen piece of these rows is copied with this loop */
            }
            y=end;
        }
    }
    /* Rows whose every frozen piece was copied: on the screen already. */
    for (int y=0;y<h->box.h && y<(int)e->height;y++) if (h->clean[y]==1) h->clean[y]=2;
}
/* A full-screen prepared surface becomes the output without copying its
 * prepared pixels. Only the complement of the frozen region is brought
 * forward from the old output; it includes live releases and outside damage.
 * Both descriptors remain guarded and both mappings keep their ownership. */
static int hold_exchange_output(struct desktop *d, const struct desk_box *frozen, unsigned nf)
{
    struct desk_hold *h=&d->animation.hold;
    struct anim_surface *s=anim_surface_find(h->next);
    uint64_t frozen_px=0;
    for (unsigned k=0;k<nf;k++) frozen_px+=(uint64_t)frozen[k].w*(uint64_t)frozen[k].h;
    if (!s || s->owner!=d || !d->ops.info || h->todo.count || h->upload.count ||
        d->copy_pending || d->acc.mag_shown || d->gpu_windows ||
        (desk_accel_stale_hit && desk_accel_stale_hit(d,(struct desk_box){0,0,(int)d->width,(int)d->height})) ||
        frozen_px*2u<(uint64_t)d->width*d->height) return 0;
    struct ciuki_surface_info info={.size=sizeof(info)};
    if (d->ops.info(d->output,&info) || info.width!=d->width || info.height!=d->height ||
        info.stride!=d->width*4u || info.format!=CIUKI_SURFACE_XRGB8888) return 0;
    pixman_region32_t outside;
    pixman_region32_init_rect(&outside,0,0,d->width,d->height);
    for (unsigned k=0;k<nf;k++) if (!region_cut(&outside,frozen[k])) { pixman_region32_fini(&outside); return 0; }
    int n; const pixman_box32_t *r=pixman_region32_rectangles(&outside,&n);
    for (int k=0;k<n;k++) {
        struct desk_box b=box_region(r[k]);
        for (int y=b.y;y<b.y+b.h;y++)
            memcpy(h->next+(size_t)y*d->width+b.x,d->pixels+(size_t)y*d->width+b.x,(size_t)b.w*4u);
        d->frame_stats.copy_bytes+=(uint64_t)b.w*(uint64_t)b.h*DESK_COPY_BYTES_PX;
    }
    pixman_region32_fini(&outside);
    uint32_t *old=d->pixels; int fd=d->output;
    d->pixels=h->next; d->output=s->fd;
    h->next=old; s->pixels=old; s->fd=fd; s->bytes=info.allocation_bytes;
    return 1;
}
/* Interruption paths can still drain a hold synchronously. Account that
 * work too: previously an expensive commit could report zero staging. */
static void hold_drain(struct desktop *d, uint64_t budget, int bounded)
{
    struct desk_hold *h=&d->animation.hold;
    uint64_t begin=time_now(d);
    uint64_t done=hold_stage(d,budget);
    hold_upload_pending(d,bounded);
    uint64_t end=time_now(d), spent=end>=begin ? end-begin : 0;
    h->frame_stage_ns+=spent; d->animation.stats.hold_ns+=spent;
    hold_learn(h,spent,done);
}
static void hold_commit(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->active) return;
    if (h->cpu_cover && d->animation.final_cpu!=2) {
        /* fx-animsmooth: an open or sheet ended before its exact last frame
         * was on the screen (a drag across it, the magnifier, another motion:
         * motion_end_now): the screen does not show the window there, so the
         * commit presents the whole box, from `next`, which holds it. */
        h->gpu_cover=(struct desk_box){0,0,0,0}; h->gpu_shown.count=h->gpu_changed.count=0; h->gpu_armed=0; h->cpu_cover=0;
    }
    if (h->gpu_cover.w>0) {
        /* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 5): the RAM
         * frame after this commit differs from the window image the 3D engine
         * drew (the strips an opening motion leaves resident: anim3d.c
         * keep_opened) only outside what its last frame showed (gpu_shown),
         * in the window's paints since (gpu_changed) and in a released part
         * (live): only those strips are stale. */
        pixman_region32_t r, shown;
        pixman_region32_init_rect(&r,h->box.x,h->box.y,(unsigned)h->box.w,(unsigned)h->box.h);
        region_load(d,&shown,&h->gpu_shown);
        if (h->gpu_changed.count) { pixman_region32_t ch; region_load(d,&ch,&h->gpu_changed); pixman_region32_subtract(&shown,&shown,&ch); pixman_region32_fini(&ch); }
        if (h->live.w>0 && h->live.h>0) {
            pixman_region32_t l; pixman_region32_init_rect(&l,h->live.x,h->live.y,(unsigned)h->live.w,(unsigned)h->live.h);
            pixman_region32_subtract(&shown,&shown,&l); pixman_region32_fini(&l);
        }
        pixman_region32_subtract(&r,&r,&shown);
        int m; const pixman_box32_t *rb=pixman_region32_rectangles(&r,&m);
        for (int j=0;j<m;j++) desk_anim3d_ram_changed(d,box_region(rb[j]));
        pixman_region32_fini(&shown); pixman_region32_fini(&r);
    } else desk_anim3d_ram_changed(d,h->box);   /* fx-anim3d round 3 */
    hold_drain(d,UINT64_MAX,0);
    /* fx-deskopen round 2: only the frozen pieces; a released part is the
     * live scene already (composed and presented with the frames). */
    struct desk_box frozen[8];
    unsigned nf=hold_frozen(h,h->box,frozen);
    hold_commit_early(d,frozen,nf);
    int exchanged=hold_exchange_output(d,frozen,nf);
    if (d->pixels && h->next) for (unsigned k=0;k<nf;k++) {
        struct desk_box b=frozen[k];
        if (exchanged) {
            /* The prepared pixels already belong to the output mapping. */
        } else if (h->gpu_cover.w>0 && h->cpu_cover) {
            /* fx-animsmooth: the CPU's last frame drew the window's image exact
             * into RAM over what it shows (gpu_shown): RAM is `next` there; only
             * the rest of the piece and the window's paints since are copied. */
            pixman_region32_t copy, shown;
            pixman_region32_init_rect(&copy,b.x,b.y,(unsigned)b.w,(unsigned)b.h);
            region_load(d,&shown,&h->gpu_shown);
            if (h->gpu_changed.count) { pixman_region32_t ch; region_load(d,&ch,&h->gpu_changed); pixman_region32_subtract(&shown,&shown,&ch); pixman_region32_fini(&ch); }
            pixman_region32_subtract(&copy,&copy,&shown); pixman_region32_fini(&shown);
            int m; const pixman_box32_t *r=pixman_region32_rectangles(&copy,&m);
            for (int j=0;j<m;j++) {
                struct desk_box c=box_region(r[j]);
                for (int y=c.y;y<c.y+c.h;y++)
                    memcpy(d->pixels+(size_t)y*d->width+(size_t)c.x,h->next+(size_t)y*d->width+(size_t)c.x,(size_t)c.w*4u);
                d->frame_stats.copy_bytes+=(uint64_t)c.w*(uint64_t)c.h*DESK_COPY_BYTES_PX;
            }
            pixman_region32_fini(&copy);
        } else if (h->gpu_cover.w>0) {
            /* fx-anim3d round 2: the whole piece into RAM (inside the window's
             * frame RAM holds the frozen image, the screen the 3D engine's last
             * frame of the window, which `next` holds there too). */
            for (int y=b.y;y<b.y+b.h;y++)
                memcpy(d->pixels+(size_t)y*d->width+(size_t)b.x,h->next+(size_t)y*d->width+(size_t)b.x,(size_t)b.w*4u);
            d->frame_stats.copy_bytes+=(uint64_t)b.w*(uint64_t)b.h*DESK_COPY_BYTES_PX;
        } else if (h->partial) {
            /* fx-animfluid round 5: a partial hold (a restore over the path from
             * its taskbar button) copies only what the commit presents: the
             * boxes that changed, the damage there and the image's last place.
             * Elsewhere the RAM frame holds the frozen image, which is the scene
             * after it there; copying the whole box cost the T23 6.5 ms of the
             * 656x477 restore's commit (486,000 pixels at 13.4 ns). */
            pixman_region32_t copy; pixman_region32_init(&copy);
            struct desk_box u;
            for (unsigned j=0;j<h->changed.count;j++) { u=h->changed.boxes[j]; pixman_region32_union_rect(&copy,&copy,u.x,u.y,(unsigned)u.w,(unsigned)u.h); }
            for (unsigned j=0;j<d->damage.count;j++) { u=d->damage.boxes[j]; pixman_region32_union_rect(&copy,&copy,u.x,u.y,(unsigned)u.w,(unsigned)u.h); }
            u=d->animation.sprite.shown;
            if (u.w>0 && u.h>0) pixman_region32_union_rect(&copy,&copy,u.x,u.y,(unsigned)u.w,(unsigned)u.h);
            pixman_region32_intersect_rect(&copy,&copy,b.x,b.y,(unsigned)b.w,(unsigned)b.h);
            int m; const pixman_box32_t *r=pixman_region32_rectangles(&copy,&m);
            for (int j=0;j<m;j++) {
                struct desk_box c=box_region(r[j]);
                for (int y=c.y;y<c.y+c.h;y++)
                    memcpy(d->pixels+(size_t)y*d->width+(size_t)c.x,h->next+(size_t)y*d->width+(size_t)c.x,(size_t)c.w*4u);
                d->frame_stats.copy_bytes+=(uint64_t)c.w*(uint64_t)c.h*DESK_COPY_BYTES_PX;
            }
            pixman_region32_fini(&copy);
        } else {
            for (int y=b.y;y<b.y+b.h;y++)
                memcpy(d->pixels+(size_t)y*d->width+(size_t)b.x,h->next+(size_t)y*d->width+(size_t)b.x,(size_t)b.w*4u);
            d->frame_stats.copy_bytes+=(uint64_t)b.w*(uint64_t)b.h*DESK_COPY_BYTES_PX;
        }
        if (desk_accel_fresh) desk_accel_fresh(d,b);
        /* A software pointer over the box: its save-under is the new scene
         * now, and it is drawn again over it with the next frame. */
        struct desk_box p;
        if (!d->hw_cursor && d->cursor_valid && d->cursor_box.w<=64 && d->cursor_box.h<=64 && desk_intersect(d->cursor_box,b,&p)) {
            const uint32_t *clean=exchanged ? d->pixels : h->next;
            for (int y=p.y;y<p.y+p.h;y++)
                memcpy(d->cursor_under+(size_t)(y-d->cursor_box.y)*64u+(size_t)(p.x-d->cursor_box.x),clean+(size_t)y*d->width+(size_t)p.x,(size_t)p.w*4u);
            d->cursor_dirty=1;
        }
    }
    h->commits++;
    /* The window an open, restore or maximise showed: when its zoom ended. */
    if (h->at_end && d->animation.client>=0 && d->animation.client<DESK_CLIENTS) d->clients[d->animation.client].zoom_end_ns=d->now_ns;
    /* Its rows stay in video memory for this frame's present (present_hold:
     * one engine copy a run of clean rows); desk_hold_drop releases them at
     * the end of that frame. */
    free(h->under); h->under=NULL;
    h->active=0; h->committed=1; h->todo.count=h->bands.count=0;
    /* fx-deskopen round 2: RAM inside the box is the scene after the hold
     * now, the screen still the frozen image: no plan of this frame may take
     * RAM there for the screen (scroll_plan's old rows, the direct path, the
     * batch presenters' old-pixel commands). Window-model sequence 2 (engine
     * + cache): a scroll candidate whose old rows lay in the committed box
     * copied 7 rows of the frozen image above it. */
    d->direct_settling=1;
    if (hold_owner==d) hold_owner=NULL;
    /* The box is composed: it is presented as it is, never composed again;
     * the bands still running (a close or minimise) are drawn over it. */
    for (unsigned k=0;k<nf;k++) {
        if (h->gpu_cover.w>0) {
            /* fx-anim3d round 2: everything but what the 3D engine's last frame
             * showed of the window and nothing changed since (gpu_shown less
             * gpu_changed): the shadow, windows and bars over the frame, the
             * button, later paints. */
            damage_cut(d,&d->damage,frozen[k]);
            pixman_region32_t r, shown;
            pixman_region32_init_rect(&r,frozen[k].x,frozen[k].y,(unsigned)frozen[k].w,(unsigned)frozen[k].h);
            region_load(d,&shown,&h->gpu_shown);
            if (h->gpu_changed.count) { pixman_region32_t ch; region_load(d,&ch,&h->gpu_changed); pixman_region32_subtract(&shown,&shown,&ch); pixman_region32_fini(&ch); }
            pixman_region32_subtract(&r,&r,&shown);
            int m; const pixman_box32_t *rb=pixman_region32_rectangles(&r,&m);
            for (int j=0;j<m;j++) desk_damage_add(&d->present_damage,box_region(rb[j]),d->width,d->height);
            pixman_region32_fini(&shown); pixman_region32_fini(&r);
            continue;
        }
        if (h->partial) {
            /* The damage there (the image's last place, cleared at the motion's end) is presented as committed. */
            struct desk_box in;
            for (unsigned j=0;j<d->damage.count;j++)
                if (desk_intersect(d->damage.boxes[j],frozen[k],&in)) desk_damage_add(&d->present_damage,in,d->width,d->height);
        }
        damage_cut(d,&d->damage,frozen[k]);
        if (!h->partial) { desk_damage_add(&d->present_damage,frozen[k],d->width,d->height); continue; }
        struct desk_box in;
        for (unsigned j=0;j<h->changed.count;j++)
            if (desk_intersect(h->changed.boxes[j],frozen[k],&in)) desk_damage_add(&d->present_damage,in,d->width,d->height);
        if (d->animation.sprite.shown.w>0 && desk_intersect(d->animation.sprite.shown,frozen[k],&in)) desk_damage_add(&d->present_damage,in,d->width,d->height);
    }
    /* fx-animfluid round 2: a sprite still running (a hold dropped early) is
     * drawn over the committed box with the frame. */
    if (d->animation.sprite.shown.w>0) desk_damage_add(&d->damage,d->animation.sprite.shown,d->width,d->height);
}
/* fx-animfluid round 2: the end of a close or minimise whose sprite shrank
 * over the staged scene. Every pixel of the box outside the last sprite is
 * already the staged scene in the RAM frame and on the screen (scene() copied
 * it there as the sprite uncovered it), so only the rows the last sprite drew
 * are copied and presented: no whole-box commit frame. */
static void hold_commit_sprite(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    desk_anim3d_ram_changed(d,h->box);   /* fx-anim3d round 3 */
    hold_drain(d,UINT64_MAX,0);
    struct desk_box frozen[8], last=d->animation.sprite.shown;
    unsigned nf=hold_frozen(h,h->box,frozen);
    int exchanged=hold_exchange_output(d,frozen,nf);
    for (unsigned k=0;k<nf;k++) {
        struct desk_box b=frozen[k];
        if (!exchanged) {
            for (int y=b.y;y<b.y+b.h;y++)
                memcpy(d->pixels+(size_t)y*d->width+(size_t)b.x,h->next+(size_t)y*d->width+(size_t)b.x,(size_t)b.w*4u);
            d->frame_stats.copy_bytes+=(uint64_t)b.w*(uint64_t)b.h*DESK_COPY_BYTES_PX;
        }
        if (desk_accel_fresh) desk_accel_fresh(d,b);
        struct desk_box p;
        if (!d->hw_cursor && d->cursor_valid && d->cursor_box.w<=64 && d->cursor_box.h<=64 && desk_intersect(d->cursor_box,b,&p)) {
            const uint32_t *clean=exchanged ? d->pixels : h->next;
            for (int y=p.y;y<p.y+p.h;y++)
                memcpy(d->cursor_under+(size_t)(y-d->cursor_box.y)*64u+(size_t)(p.x-d->cursor_box.x),clean+(size_t)y*d->width+(size_t)p.x,(size_t)p.w*4u);
            d->cursor_dirty=1;
        }
        /* The damage there (the last image's rows: desk_sprite_damage_clear)
         * is presented as the committed scene, not composed again. */
        for (unsigned i=0;i<d->damage.count;i++) {
            struct desk_box in;
            if (desk_intersect(d->damage.boxes[i],b,&in)) desk_damage_add(&d->present_damage,in,d->width,d->height);
        }
        damage_cut(d,&d->damage,b);
        struct desk_box in;
        if (last.w>0 && desk_intersect(last,b,&in)) desk_damage_add(&d->present_damage,in,d->width,d->height);
        /* Parts the image never uncovered (normally none: its fade uncovers all). */
        pixman_region32_t rest; pixman_region32_init_rect(&rest,b.x,b.y,(unsigned)b.w,(unsigned)b.h);
        if (h->revealed) pixman_region32_subtract(&rest,&rest,(pixman_region32_t *)h->revealed);
        int m; const pixman_box32_t *r=pixman_region32_rectangles(&rest,&m);
        for (int j=0;j<m;j++) desk_damage_add(&d->present_damage,box_region(r[j]),d->width,d->height);
        pixman_region32_fini(&rest);
    }
    h->commits++;
    if (hold_measured(h)) { if (h->ring) ring_stage_learned_ps=h->stage_ns*1000ull/h->rate_px; else sprite_stage_learned_ps=h->stage_ns*1000ull/h->rate_px; }
    h->stage_ns=h->rate_px=0;
    free(h->under); h->under=NULL;
    h->active=0; h->committed=1; h->todo.count=h->bands.count=0; h->sprite=0;
    d->direct_settling=1;
    if (hold_owner==d) hold_owner=NULL;
}
/* The window an open, restore or maximise holds moved or grew meanwhile
 * (a built-in window laid out again once its facts are read, a program's
 * placement): the hold covers its new place too, taken from the RAM frame,
 * which is still the screen there (nothing composed it since), and the
 * whole box is composed again. The bands follow the new frame. */
static int hold_extend(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    int i=d->animation.client;
    if (!h->at_end || i<0 || i>=DESK_CLIENTS || !d->clients[i].window) return 0;
    struct desk_box want=desk_outer(&d->clients[i]), in, box;
    if (!desk_intersect(want,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&want)) return 0;
    int contained=desk_intersect(want,h->box,&in) && in.x==want.x && in.y==want.y && in.w==want.w && in.h==want.h;
    /* fx-uiperf round 2 (D1): a hold staging in its playback frames goes on
     * playing: its image is retaken at the new place below and the moved
     * window's damage reaches its slices (hold_note), as in any later frame. */
    int preparing=h->preparing || (!d->animation.stats.frames && !h->playback_staged);
    int changed=memcmp(&h->window_frame,&d->clients[i].frame,sizeof(h->window_frame))!=0;
    if (contained) {
        /* fx-uiperf round 2 (D1): a hold staging in its playback frames takes
         * a contained move or shrink too (its image retaken at the new frame,
         * below), as its preparation took it before D1. */
        if ((!preparing && !h->playback_staged) || !changed) return 0;
        goto invalidate;
    }
    box.x=want.x<h->box.x ? want.x : h->box.x; box.y=want.y<h->box.y ? want.y : h->box.y;
    box.w=(want.x+want.w>h->box.x+h->box.w ? want.x+want.w : h->box.x+h->box.w)-box.x;
    box.h=(want.y+want.h>h->box.y+h->box.h ? want.y+want.h : h->box.y+h->box.h)-box.y;
    uint32_t *under=malloc((size_t)box.w*(size_t)box.h*4u), *next=anim_buffer_get(d);
    size_t next_bytes=anim_screen_bytes(d);
    if (!under || !next) {
        free(under); anim_buffer_put(next,next_bytes);
        /* No memory: the change goes on the screen now, in one frame. */
        struct desk_box old=h->box; completion_abandon(d,old);
        return 1;
    }
    hold_capture(d,under,box);
    for (int y=0;y<box.h;y++) {
        uint32_t *row=under+(size_t)y*(size_t)box.w; int sy=box.y+y;
        if (sy>=h->box.y && sy<h->box.y+h->box.h)
            memcpy(row+(h->box.x-box.x),h->under+(size_t)(sy-h->box.y)*(size_t)h->box.w,(size_t)h->box.w*4u);
    }
    if (h->vram_slot>0 && h->vram_slot<DESK_VRAM_ENTRIES && d->vram[h->vram_slot].kind==DESK_VRAM_HOLD) vram_free(&d->vram[h->vram_slot]);
    free(h->under); anim_buffer_put(h->next,h->next_bytes); free(h->clean);
    h->under=under; h->next=next; h->next_bytes=next_bytes; h->clean=NULL; h->vram_slot=0; h->box=box;
    h->upload.count=0;   /* the old snapshot buffer and cache were replaced */
    h->todo.count=1; h->todo.boxes[0]=box;   /* the band rows already noted stay due */
    /* fx-animhw2 round 9 (F1, the same loss when the box grows): the part
     * frozen from now on may hold repaint that was pending when the window
     * moved (a task button, another window's rows). A partial commit
     * presents it with what changed (desk_hold_changed_pending), or it
     * stays old on the screen for good: tests/host/desktop
     * window_model_test.c, batch16 sequence 2, a restore out of the
     * taskbar button whose window its program placed elsewhere. */
    desk_hold_changed_pending(d);
    hold_vram(d);
invalidate:
    h->window_frame=d->clients[i].frame;
    if (preparing) {
        h->preparing=1;
        h->todo.count=1; h->todo.boxes[0]=h->box;
        h->upload.count=0;
        if (h->clean) memset(h->clean,0,(size_t)h->box.h);
        desk_animation_reframe(d);
        return 1;
    }
    d->animation.to=d->clients[i].frame;
    /* fx-animfluid round 2: the image of the window at its new place. */
    if (d->animation.sprite.img && !d->animation.sprite.slide) {
        struct desk_box shown=d->animation.sprite.shown; int alpha=d->animation.sprite.alpha;
        if (desk_sprite_take(d,i,0)) {
            desk_sprite_prepare(d);
            d->animation.sprite.shown=shown; d->animation.sprite.alpha=alpha;
        }
        else d->animation.active=0;
    }
    return 1;
}
/* At the start of each frame: the held box shows its frozen image (only the
 * bands change there), and the next slice of the scene after it is
 * composed off screen. Anything that reads the screen inside the box (a
 * window moved by engine copy, the magnifier) commits it first. */
/* fx-deskopen round 2: a window moved across a closing or minimising
 * window's box without an engine copy (client.c desk_move: its old and new
 * outer boxes are damage): those parts of the box are released, as for a
 * copy (hold_frame), before the move damages them, so the moved window is
 * composed live there and never left behind in the frozen image. */
void desk_hold_release(struct desktop *d, struct desk_box b)
{
    struct desk_hold *h=&d->animation.hold;
    struct desk_box cut, fresh[8];
    if (!h->active || h->finishing || h->at_end || !desk_intersect(b,h->box,&cut)) return;
    struct desk_box want=desk_box_union(h->live,cut);
    if (want.x==h->live.x && want.y==h->live.y && want.w==h->live.w && want.h==h->live.h) return;
    unsigned n=hold_frozen(h,want,fresh);
    h->live=want;
    for (unsigned k=0;k<n;k++) desk_damage_add(&d->damage,fresh[k],d->width,d->height);
}
/* fx-deskopen round 2: the dragged window's content box at its old place
 * (cont[0]) and new place (cont[1]); 1 when every frozen row of the old one
 * equals the window's surface (the copy may carry it from the screen). The
 * proof is the scroll plan's: a memcmp, then the XRGB compare. */
static int hold_proves(struct desktop *d, struct desk_box cont[2])
{
    const struct desk_hold *h=&d->animation.hold;
    int i=d->copy_client;
    if (i<0 || i>=DESK_CLIENTS || !h->under) return 0;
    struct desk_client *c=&d->clients[i];
    if (!c->window || !c->pixels || c->collapsed || c->internal) return 0;
    const struct ciuki_rect *r=&d->copy_rect;
    cont[1]=desk_content(c);
    cont[0]=(struct desk_box){cont[1].x-(r->dst_x-r->src_x),cont[1].y-(r->dst_y-r->src_y),cont[1].w,cont[1].h};
    if (cont[1].w!=(int32_t)c->info.width || cont[1].h!=(int32_t)c->info.height) return 0;
    struct desk_box piece[8];
    unsigned n=hold_frozen(h,cont[0],piece);
    for (unsigned k=0;k<n;k++) {
        struct desk_box p=piece[k];
        for (int y=p.y;y<p.y+p.h;y++) {
            const uint32_t *now=c->pixels+(size_t)(y-cont[0].y)*c->info.width+(size_t)(p.x-cont[0].x);
            const uint32_t *old=h->under+(size_t)(y-h->box.y)*(size_t)h->box.w+(size_t)(p.x-h->box.x);
            if (!memcmp(now,old,(size_t)p.w*4u)) continue;
            for (int x=0;x<p.w;x++) {
                d->frame_stats.compare_px++;
                if ((now[x]&0xffffffu)!=(old[x]&0xffffffu)) return 0;
            }
        }
    }
    return 1;
}
/* ---- fx-animfluid round 2: the staging of a close or minimise with its
 * sprite. The scene the sprite uncovers must be staged before it is shown
 * (scene() would show the frozen window there), so each frame first stages
 * what the sprite uncovers now (`need`: the box less a part a drag released
 * and less the opaque sprite); if that does not fit in the frame's budget
 * (hold_fit, measured on this machine), the sprite stays where it was for this
 * refresh (desk_animation_hold_back: the clock shifts, the record's extend_ms
 * grows) and only what that place uncovers is staged; then, with what is left
 * of the budget, what the sprite will uncover at the next refresh, then the rest
 * top first. No frame is longer than a refresh by the staging; a slow machine
 * stretches the motion instead. */
/* fx-animhw2 round 6: completion's guaranteed unit. Its first band is
 * staged whatever the clock says (the caller's region is the unit, so the
 * band is no larger); the deadline bounds only what follows. */
static int stage_unit_due;
static uint64_t stage_region(struct desktop *d, pixman_region32_t *want, uint64_t budget)
{
    struct desk_hold *h=&d->animation.hold;
    int unit_due=stage_unit_due; stage_unit_due=0;
    if (!h->active || !h->next || !h->todo.count || !budget) return 0;
    pixman_region32_t due; region_load(d,&due,&h->todo);
    pixman_region32_intersect(&due,&due,want);
    /* fx-anim3d round 3: every rectangle of the region (the caller marks the
     * whole of `want` revealed once it is staged; a todo taken over from the
     * scene staged ahead is fragmented: the former cap of 64 rectangles left
     * parts of `next` unstaged where the screen then showed it). `due` is
     * not touched by the loop (damage_cut edits h->todo). */
    int n; const pixman_box32_t *r=pixman_region32_rectangles(&due,&n);
    uint32_t *ram=d->pixels; uint64_t done=0;
    render_cache_prepare(d);
    int bounded=budget!=UINT64_MAX && d->time_ns;
    for (int k=0;k<n && budget;k++) {
        struct desk_box b=box_region(r[k]);
        while (b.h>0 && budget) {
            if (bounded && !unit_due && h->stage_deadline_ns && time_now(d)>=h->stage_deadline_ns) { budget=0; break; }
            unit_due=0;
            struct desk_box part=b;
            if (bounded && part.h>DESK_HOLD_BAND_ROWS) part.h=DESK_HOLD_BAND_ROWS;
            uint64_t area=(uint64_t)part.w*(uint64_t)part.h;
            if (area>budget) { int rows=(int)(budget/(uint64_t)part.w); if (rows<1) rows=1; part.h=rows; area=(uint64_t)part.w*(uint64_t)part.h; }
            d->pixels=h->next; hold_staging=1;
            uint64_t copied=hold_stage_part(d,part), charge=hold_stage_charge(area,copied);   /* fx-hostred */
            hold_staging=0; d->pixels=ram;
            damage_cut(d,&h->todo,part);
            if (h->ring) hold_stage_upload(d,part,copied);   /* fx-animfluid round 4: shown from video memory (present_ring) */
            done+=area; budget=budget>charge ? budget-charge : 0;
            b.y+=part.h; b.h-=part.h;
        }
    }
    pixman_region32_fini(&due);
    h->staged_px+=done;
    return done;
}
static void sprite_need(struct desktop *d, pixman_region32_t *need)
{
    struct desk_hold *h=&d->animation.hold; struct desk_box c;
    pixman_region32_init_rect(need,h->box.x,h->box.y,(unsigned)h->box.w,(unsigned)h->box.h);
    if (h->live.w>0 && h->live.h>0) {
        pixman_region32_t l; pixman_region32_init_rect(&l,h->live.x,h->live.y,(unsigned)h->live.w,(unsigned)h->live.h);
        pixman_region32_subtract(need,need,&l); pixman_region32_fini(&l);
    }
    if (desk_sprite_cover(d,&c)) {
        pixman_region32_t l; pixman_region32_init_rect(&l,c.x,c.y,(unsigned)c.w,(unsigned)c.h);
        pixman_region32_subtract(need,need,&l); pixman_region32_fini(&l);
    }
}
static int sprite_due(struct desktop *d, pixman_region32_t *need)
{
    pixman_region32_t due; region_load(d,&due,&d->animation.hold.todo);
    pixman_region32_intersect(&due,&due,need);
    int any=pixman_region32_not_empty(&due);
    pixman_region32_fini(&due);
    return any;
}
/* The staging rate of a sprite hold: composition only (no off-screen upload),
 * measured on this machine; before any measurement the last sprite hold's, or
 * DESK_SPRITE_STAGE_PS (the T23's 95 ns a composed pixel, fx-animhw, rounded).
 * The frame's other work: the frames measured so far (smoothed), or before
 * any, this frame's sprite at DESK_SPRITE_RATE_PS plus DESK_HOLD_OTHER_NS/2. */
#define DESK_SPRITE_STAGE_PS 100000ull
/* fx-animfluid round 4: a ring hold's staging also uploads (composition 95 ns
 * a pixel plus the write-combined copy, about 25 ns, plus a 4 KiB band's
 * call), learned apart from the composition-only holds. */
#define DESK_RING_STAGE_PS 130000ull
/* fx-anim3d round 2: the staging rate a sprite hold without off-screen rows
 * would start with (anim3d.c predicts a 3D motion's start with it). */
uint64_t desk_sprite_stage_ps(void)
{ return sprite_stage_learned_ps ? sprite_stage_learned_ps : DESK_SPRITE_STAGE_PS; }
static uint64_t sprite_stage_rate(const struct desk_hold *h)
{
    uint64_t learned=h->ring ? ring_stage_learned_ps : sprite_stage_learned_ps;
    uint64_t r=hold_measured(h) ? h->stage_ns*1000ull/h->rate_px : learned ? learned : h->ring ? DESK_RING_STAGE_PS : DESK_SPRITE_STAGE_PS;
    return r<DESK_HOLD_RATE_MIN_PS ? DESK_HOLD_RATE_MIN_PS : r>DESK_HOLD_RATE_MAX_PS ? DESK_HOLD_RATE_MAX_PS : r;
}
/* fx-uiperf round 2 (lead decision D1): since a close or minimise stages its
 * scene in its playback frames, a window dragged during the motion shares
 * those frames. Its copy runs after the hold's slice (redraw_frame): the
 * ring it leaves is composed and the carried pixels copied at the copies'
 * measured rate, as completion_pay prices them (completion_copy_px). A host
 * replay (deskopen_test.c round8-move) composed a minimise's first image and
 * slice beside the 6-pixel drag of an 800x600 window: 17.2 ms of work. */
static void completion_copy_px(struct desktop *d, uint64_t *ring, uint64_t *carried);
static uint64_t completion_copy_ps(const struct desktop *d);
static uint64_t sprite_copy_ns(const struct desktop *d, const struct desk_hold *h)
{
    if (!d->copy_pending) return 0;
    uint64_t ring=0, carried=0;
    completion_copy_px((struct desktop *)d,&ring,&carried);
    return ring*2u*sprite_stage_rate(h)/1000ull+carried*completion_copy_ps(d)/1000ull;
}
static uint64_t sprite_fit_other(const struct desktop *d, uint64_t *other_out)
{
    const struct desk_hold *h=&d->animation.hold;
    if (other_out) *other_out=0;
    if (!d->time_ns) return UINT64_MAX;
    /* The frame's own work: the image's places (h->bands, noted while muted)
     * at the image's rate, other damage outside the box at the composition
     * rate (inside the box it is the staged scene or the frozen image: no
     * composition). */
    uint64_t img=0, rest=0;
    for (unsigned i=0;i<h->bands.count;i++) img+=(uint64_t)h->bands.boxes[i].w*(uint64_t)h->bands.boxes[i].h;
    if (h->ring && img) {
        /* fx-animfluid round 4: of the image's old and new places only the new
         * one is drawn and presented by the CPU; the rest of the old one is the
         * scene copied in RAM and shown by an engine copy (DESK_RING_PS). */
        struct desk_box c; uint64_t now=0;
        if (sprite_area(d,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&c)) now=(uint64_t)c.w*(uint64_t)c.h;
        if (now>img) now=img;
        img=now+(img-now)*DESK_RING_PS/sprite_frame_rate_ps(d);
    } else if (img && desk_anim3d_owned(d,NULL)) {
        /* fx-anim3d: the image's new place is the 3D engine's (draw and box
         * copy, waited for: its measured rate a pixel), the rest of the old
         * one the staged scene presented from RAM at the CPU image rate. */
        struct desk_box c; uint64_t now=0;
        if (desk_anim3d_owned(d,&c)) now=(uint64_t)c.w*(uint64_t)c.h;
        if (now>img) now=img;
        img=now*desk_anim3d_rate_ps(d)/sprite_frame_rate_ps(d)+(img-now);
    }
    for (unsigned i=0;i<d->damage.count;i++) {
        struct desk_box b=d->damage.boxes[i], in;
        uint64_t a=(uint64_t)b.w*(uint64_t)b.h;
        if (desk_intersect(b,h->box,&in)) a-=(uint64_t)in.w*(uint64_t)in.h;
        rest+=a;
    }
    /* other damage is composed and then presented (batch records the Savage's
     * kernel replays: about as dear again on the T23, fx-animhw): twice the
     * composition rate */
    uint64_t other=img*sprite_frame_rate_ps(d)/1000ull+rest*2u*sprite_stage_rate(h)/1000ull+DESK_HOLD_OTHER_NS/4u;
    /* fx-anim3d: the 3D path's step of this frame (opening its device, a load step). */
    other+=desk_anim3d_reserve_ns(d);
    uint64_t copy=sprite_copy_ns(d,h);   /* fx-uiperf round 2 */
    other+=copy;
    if (other_out) *other_out=copy ? other : 0;   /* only beside a drag (sprite_hold_frame) */
    uint64_t avail=DESK_HOLD_FRAME_NS>other+DESK_HOLD_MIN_NS ? DESK_HOLD_FRAME_NS-other : DESK_HOLD_MIN_NS;
    uint64_t fit=avail*1000ull/sprite_stage_rate(h);
    /* Until this hold has measured its own staging, one minimal slice a frame:
     * an earlier hold's rate may be another scene's (a menu's text is dearer
     * than a wallpaper). */
    /* fx-uiperf round 2 (D1): a motion that stages in its playback frames
     * takes the frame's whole time instead: stage_region stops at the slice's
     * deadline by this machine's clock (4-row bands), so a dearer scene costs
     * fewer pixels, never a longer frame, and the first refreshes (the image
     * still near its first place) stage what the next ones uncover. */
    if (!hold_measured(h) && fit>DESK_HOLD_SLICE_PX && !h->playback_staged) fit=DESK_HOLD_SLICE_PX;
    return fit;
}
static uint64_t sprite_fit(const struct desktop *d) { return sprite_fit_other(d,NULL); }
/* fx-uiperf round 2 (D1): the image's halved copy (sprite_half: a smaller
 * image drawn from it with a 2x2 box filter) was made in the preparation's
 * slices. A motion that plays from its click makes it in what its playback
 * frames' slices leave, row by row up to the slice's deadline; until it is
 * complete the image is drawn from the full snapshot (the same work a
 * destination pixel, sprite_paint). */
#define DESK_HOLD_AHEAD_FRAMES 6u   /* fx-uiperf round 2: refreshes a playback slice stages ahead */
/* fx-uiperf round 2 (D1): a close or minimise staging in its playback makes
 * its first move only once what its first DESK_HOLD_FIRST_FRAMES moving
 * refreshes uncover is staged. Until then its frames show the window where it
 * is (desk_animation_hold_back; the time counts against DESK_ANIM_EXTEND_NS):
 * on the screen that is the old preparation, shorter. Most of what a close
 * uncovers comes in its first moving refreshes (a capped path, client.c
 * animation_cap, starts its image at the largest size that fits a frame: the
 * 566x463 Control Panel's first move uncovers more than half of its box), so
 * a motion started earlier waited again in mid-motion, which shows (host
 * replay: deskaccel_test.c u13anim cold closes, the fx-uiperf report).
 * 1: the image has not moved and that part is not staged yet. */
#define DESK_HOLD_FIRST_FRAMES 4u
static int hold_first_due(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->playback_staged || h->at_end || !d->time_ns || d->animation.sprite.prev_age || (!h->todo.count && !(h->ring && h->upload.count))) return 0;
    struct desk_box nb; int na=0; pixman_region32_t want;
    pixman_region32_init_rect(&want,h->box.x,h->box.y,(unsigned)h->box.w,(unsigned)h->box.h);
    if (desk_animation_place_ahead(d,DESK_HOLD_FIRST_FRAMES,&nb,&na) && na>=256 && nb.w>0 && nb.h>0) {
        pixman_region32_t l; pixman_region32_init_rect(&l,nb.x,nb.y,(unsigned)nb.w,(unsigned)nb.h);
        pixman_region32_subtract(&want,&want,&l); pixman_region32_fini(&l);
    }
    int due=sprite_due(d,&want);
    if (!due && h->ring && h->upload.count) {
        /* and uploaded to the ring's rows (desk_hold_adopt_prestage): a row
         * not uploaded yet goes to the screen as the CPU's row present,
         * which no frame estimate prices (host model: 20-24 ms frames). */
        pixman_region32_t up; region_load(d,&up,&h->upload);
        pixman_region32_intersect(&up,&up,&want);
        due=pixman_region32_not_empty(&up);
        pixman_region32_fini(&up);
    }
    pixman_region32_fini(&want);
    return due;
}
/* fx-uiperf round 2 (D1): asked by the animation clock (client.c
 * desk_animation_tick) before it places the image: 1 while a close or
 * minimise that has not moved yet would uncover, in its first
 * DESK_HOLD_FIRST_FRAMES refreshes, scene not staged yet. */
int desk_hold_first_wait(struct desktop *d)
{
    /* Not over an untrusted screen (a lost scanout repainted, a repair):
     * that frame repaints around the box anyway (deskopen animoff stress:
     * a minimise waiting at its first place beside a lost screen presented
     * the screen around its box in more than 64 rectangles). */
    if (!d->scanout_valid || d->restore_cpu_frame || d->completion_repair) return 0;
    return d->animation.stats.extend_ns<DESK_ANIM_EXTEND_NS && hold_first_due(d);
}
static void hold_playback_reduce(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->active || !h->playback_staged || !d->animation.active || !d->time_ns) return;
    /* At most DESK_HOLD_MIN_NS a frame and never past the slice's deadline:
     * a frame with nothing left to stage keeps its minimal slice's deadline
     * (DESK_HOLD_SLICE_PX at the hold's rate, 8.5 ms at 260 ns), and the
     * image it then draws made a 17.2 ms frame (animhw2
     * repainting-files-open, 32 bpp). A 760x520 image's reduction is about
     * 8 ms on the T23 model: done within the motion's first frames. */
    uint64_t until=time_now(d)+DESK_HOLD_MIN_NS;
    if (h->stage_deadline_ns && h->stage_deadline_ns<until) until=h->stage_deadline_ns;
    (void)sprite_half(d,until);
    hold_playback_seed(d,until);   /* then the scene seeded ahead, in what is left */
}
/* fx-uiperf round 2 (D1): the image waits where it is (client.c
 * desk_animation_hold_back cuts the damage under its last place), but the
 * part of the box a drag released (h->live) is the scene's: the dragged
 * window's damage there stays (deskaccel animations minimise-while-dragging:
 * a first frame held back at the click froze the dragged window's edge). */
static void sprite_hold_back(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    struct desk_box keep[DESK_DAMAGE_MAX]; unsigned n=0;
    if (h->live.w>0 && h->live.h>0)
        for (unsigned i=0;i<d->damage.count && n<DESK_DAMAGE_MAX;i++) {
            struct desk_box in;
            if (desk_intersect(d->damage.boxes[i],h->live,&in)) keep[n++]=in;
        }
    desk_animation_hold_back(d);
    for (unsigned i=0;i<n;i++) desk_damage_add(&d->damage,keep[i],d->width,d->height);
}
static void sprite_hold_frame(struct desktop *d, uint64_t released)
{
    struct desk_hold *h=&d->animation.hold;

    uint64_t other=0, t0=time_now(d), fit=sprite_fit_other(d,&other), done=0;
    /* fx-uiperf round 2 (D1): a refresh carrying a window dragged meanwhile,
     * whose copy, other damage and the image's next place exceed the budget,
     * draws no image: the image waits where the screen shows it, as when its
     * staging is late (below), for at most DESK_ANIM_EXTEND_NS in all.
     * Only while the scene behind is still staging (desk_hold_pending): with
     * nothing left to stage, the image's frame beside the drag is the work
     * left, and a held image waited the whole bound for it and then drew a
     * 31.6 ms frame (deskaccel animations minimise-while-dragging). */
    int crowded=d->time_ns && other>DESK_HOLD_FRAME_NS && d->animation.stats.extend_ns<DESK_ANIM_EXTEND_NS && desk_hold_pending(d);
    h->stage_deadline_ns=t0+fit*sprite_stage_rate(h)/1000ull;
    /* As for every hold: the box's own damage (the window's removal, paints
     * behind it) is no present of its own (the staged scene reaches the
     * screen where the image uncovers it); the image's old and new places
     * (h->bands, noted while muted) are. */
    struct desk_damage bands=h->bands; h->bands.count=0;
    struct desktop *owner=hold_owner; hold_owner=NULL;
    pixman_region32_t *revealed=(pixman_region32_t *)h->revealed;
    if (released && fit>released) fit-=released;
    pixman_region32_t need;
    int back=0;
    if (crowded && !pixman_region32_not_empty(revealed)) {
        /* Nothing of the scene behind is on the screen yet: the whole box
         * keeps its frozen image this refresh (the window and its shadow). */
        sprite_hold_back(d); back=1;
        pixman_region32_init(&need);
    } else {
        sprite_need(d,&need);
        done+=stage_region(d,&need,fit);
    }
    if (!back && sprite_due(d,&need) && d->animation.stats.extend_ns>=DESK_ANIM_EXTEND_NS) {
        /* Waited DESK_ANIM_EXTEND_NS already (a machine far slower than its
         * budget, or a loaded one): what the image uncovers is staged now, in
         * this frame, so the motion always ends. */
        done+=stage_region(d,&need,UINT64_MAX);
    }
    if (!back && (crowded || (sprite_due(d,&need) && d->animation.stats.extend_ns<DESK_ANIM_EXTEND_NS) ||
                  (d->animation.stats.extend_ns<DESK_ANIM_EXTEND_NS && hold_first_due(d)))) {
        /* Not staged in time: this refresh shows the image where it was
         * (the screen keeps the last frame there: no damage of the image).
         * Never for longer than DESK_ANIM_EXTEND_NS in all: damage arriving
         * inside the box every frame could otherwise hold the motion forever. */
        sprite_hold_back(d); back=1;
        pixman_region32_fini(&need); sprite_need(d,&need);
        done+=stage_region(d,&need,UINT64_MAX);
        /* This refresh draws no image: its budget is what its other damage
         * (a taskbar button, a clock) leaves, for staging ahead. */
        uint64_t whole=sprite_fit(d);
        if (whole>fit) {
            fit=whole;
            /* The image was kept in place: its reserved draw time is now
             * available for staging too. Keep the deadline in step with the
             * enlarged pixel allowance, or a cold large close progresses
             * only its old minimal slice until the forced commit. */
            h->stage_deadline_ns=t0+fit*sprite_stage_rate(h)/1000ull;
        }
    }
    /* What the image uncovers this frame is on the screen from now on. */
    pixman_region32_t fresh; pixman_region32_init(&fresh);
    pixman_region32_subtract(&fresh,&need,revealed);
    pixman_region32_union(revealed,revealed,&need);
    pixman_region32_fini(&need);
    if (d->scanout_valid) {
        /* Damage inside the box but outside what the screen shows of the
         * staged scene is no change there (the frozen image stays). */
        pixman_region32_t keep;
        pixman_region32_init_rect(&keep,h->box.x,h->box.y,(unsigned)h->box.w,(unsigned)h->box.h);
        pixman_region32_subtract(&keep,&keep,revealed);
        if (h->live.w>0 && h->live.h>0) {
            pixman_region32_t l; pixman_region32_init_rect(&l,h->live.x,h->live.y,(unsigned)h->live.w,(unsigned)h->live.h);
            pixman_region32_subtract(&keep,&keep,&l); pixman_region32_fini(&l);
        }
        int n; const pixman_box32_t *r=pixman_region32_rectangles(&keep,&n);
        for (int k=0;k<n;k++) damage_cut(d,&d->damage,box_region(r[k]));
        pixman_region32_fini(&keep);
    }
    if (!back || !d->scanout_valid) for (unsigned i=0;i<bands.count;i++) desk_damage_add(&d->damage,bands.boxes[i],d->width,d->height);
    {
        int n; const pixman_box32_t *r=pixman_region32_rectangles(&fresh,&n);
        for (int k=0;k<n;k++) desk_damage_add(&d->damage,box_region(r[k]),d->width,d->height);
    }
    hold_owner=owner;
    uint64_t left=fit>done ? fit-done : 0;
    /* fx-anim3d round 3: beside an asynchronous 3D frame the rest of the
     * staging runs after the frame's 3D step (sprite_stage_after), while the
     * engine draws: staged here it would delay the queued frame and the next
     * frame's finish would wait for the engine. */
    if (desk_anim3d_async(d)) left=0;
    struct desk_box nb; int na;
    /* What the next refresh uncovers; fx-uiperf round 2 (D1): a motion
     * staging in its playback goes on with what the following refreshes
     * uncover, outside in as its image shrinks (a close uncovers a ring, its
     * bottom rows and sides as early as its top rows: the rows top first left
     * the next ring unstaged and the image waited in mid-motion). */
    unsigned ahead_max=h->playback_staged ? DESK_HOLD_AHEAD_FRAMES : 1u;
    for (unsigned k=1;k<=ahead_max && left && desk_animation_place_ahead(d,k,&nb,&na);k++) {
        pixman_region32_init_rect(&need,h->box.x,h->box.y,(unsigned)h->box.w,(unsigned)h->box.h);
        if (na>=256) {
            pixman_region32_t l; pixman_region32_init_rect(&l,nb.x,nb.y,(unsigned)(nb.w>0 ? nb.w : 0),(unsigned)(nb.h>0 ? nb.h : 0));
            pixman_region32_subtract(&need,&need,&l); pixman_region32_fini(&l);
        }
        uint64_t got=stage_region(d,&need,left);
        done+=got; left=left>got ? left-got : 0;
        pixman_region32_fini(&need);
        if (h->stage_deadline_ns && d->time_ns && time_now(d)>=h->stage_deadline_ns) left=0;
    }
    if (left) done+=hold_stage(d,left);
    uint64_t spent=time_now(d)-t0;
    h->frame_stage_ns=spent; d->animation.stats.hold_ns+=spent;
    hold_learn(h,spent,done);
    if (h->ring && h->upload.count) hold_upload_pending(d,1);   /* fx-uiperf round 2: the adopted rows, within the slice */
    hold_playback_reduce(d);   /* fx-uiperf round 2 */
    /* fx-animfluid round 4: after the uploads (a WRITE waits for queued
     * copies), what this frame uncovers goes to the screen as marked copies. */
    if (h->ring) ring_queue_early(d,&fresh);
    pixman_region32_fini(&fresh);
    d->direct_settling=1;   /* RAM is not the scene everywhere inside the box */
}
/* fx-animfluid round 2: an opening motion whose hold ends early (a window
 * dragged across it, the magnifier, a whole repaint) puts the window on the
 * screen at once; its image would grow over it, so the motion ends too. */
static void motion_end_now(struct desktop *d)
{
    if (!d->animation.active) return;
    desk_sprite_damage_clear(d);
    d->animation.active=0; d->animation.count=0; d->animation.stats.closing=1;
}
/* fx-animhw2 round 6: THE COMPLETION INVARIANT (scope and reset rules
 * added in round 7, made exact in round 8, the cases of rounds 9 to 11 added). Everything a finished or
 * interrupted motion still owes the screen (its held scene, and the debt:
 * completion_owed) is paid here and nowhere else:
 *
 *  1. Progress. Every redraw with completion pending stages at least one
 *     unit of the held scene and admits at least one unit of the debt. A
 *     unit is DESK_COMPLETION_UNIT_PX pixels and may end inside a row: no
 *     rounding to rows, no clock reading and no learned rate can make it
 *     zero (completion_fit, completion_ration).
 *  2. Bound. Completion composes no more than the refresh allows: its
 *     shares of DESK_HOLD_FRAME_NS (13/16 of the period) at the learned
 *     rate. The guaranteed units cost at most DESK_HOLD_MIN_NS each at the
 *     slowest admitted rate (DESK_HOLD_RATE_MAX_PS), inside the 3/16 the
 *     budget leaves free. Nothing is drained whole.
 *  3. Interruption. A drag, a focus change, an explicit finish, a new
 *     motion (with or without a hold of its own) or a lost hold never
 *     commits the pending scene at once. They keep the hold completing
 *     (desk_hold_commit) or make its box debt (completion_abandon), paid
 *     by completion_pay beside whatever runs then, the new motion's hold
 *     included. Round 9: a window carried by copy across a completing
 *     hold's box ends that hold when the copy frame fits the refresh
 *     without it (completion_release_fits), and what the hold has not
 *     published is debt (completion_release); a change that was to move and has no hold to
 *     move with (client.c animation_at_once) is shown at once with its
 *     box as debt (desk_completion_owe), never composed in one frame; and
 *     a hold whose commit presents only what changed (a restore out of
 *     its taskbar button) presents the repaint that was pending inside its
 *     box when it began, debt included (desk_hold_changed_pending).
 *  4. Termination. What completion has published is never put back by
 *     later damage (the raster prefix of hold_frozen), a prepared scene
 *     is committed in its frame with the unstaged rest as debt, and the
 *     debt only shrinks: sustained repaint cannot restart or postpone it.
 *  5. Scope. Budgeting applies to what completion owes and ends with it.
 *     While a hold completes, the repaint outside it shares the frame
 *     with the hold's slice (completion_limit_damage) and what is kept
 *     back joins the debt. Once the hold is done only the debt is
 *     rationed, and the debt is rows, not requests: a repaint requested
 *     on rows still owed is rationed with them (it adds no rows to the
 *     debt), every repaint outside them is composed whole in its frame
 *     (completion_pay). A dragged window keeps its screen copy: a
 *     window elsewhere on the screen moves as without completion, and a
 *     copy whose source, destination or own damage meets a completing
 *     hold's box (completion_copy_meets) ends the hold instead (rule 3)
 *     when what the move uncovers leaves the debt its guaranteed quarter
 *     (completion_release_fits: a drag's step). Otherwise the copy is
 *     given up as in round 8 and the move is composed inside the hold, in
 *     slices: a window put far away in one move, a prepared close, a
 *     hold still preparing.
 *     Rows kept back never cost a window the copy (completion_copy_share):
 *     those the copy would carry are composed where the copy puts them,
 *     once (the title bar a focus change left to repaint, the rows of the
 *     window's own interrupted open); what the share does not cover
 *     travels with the copy, still owed there; rows the frame neither
 *     composes nor carries (outside the move, under a window above the
 *     moved one) stay owed where they are and keep up to half of the
 *     share (round 9). The lists come from the frame's own copy and move
 *     regions (completion_copy_plan), so the debt's area never grows,
 *     nothing owed is forgotten and no frame composes a moved window
 *     whole for it. A copy frame is priced by what it does: the ring it
 *     composes at the debt's rate and the pixels it carries at what
 *     copies were measured to cost (completion_copy_px, copy_ps). The
 *     debt's rate is its own frames' whole cost a composed pixel
 *     (completion_outside_rate_ps), copy frames included. The mode is off
 *     when the debt is paid, whatever keeps repainting. Round 10: the
 *     measured rate outlives the mode, at the weight of one measurement
 *     (redraw_frame), so the next episode starts from it; and with such
 *     a rate a hold still preparing its motion shares its frames as a
 *     completing one does: the repaint outside its box that does not fit
 *     the refresh at that rate is composed in part and the rest is debt
 *     (hold_frame_work). Without a measurement that repaint stays whole.
 *     An ordinary frame that composes enough measures the rate too
 *     (DESK_COMPLETION_PLAIN_PX), so a desktop that never had a debt
 *     knows it before its first open. Round 11: such a frame teaches
 *     only by the pixels it composed, never when it carried its damage
 *     (a scroll or a move by copy, a DOS window presented from its
 *     surface), and moves the kept rate by a quarter of a sample held
 *     within twice that rate (DESK_COMPLETION_ORDINARY_WEIGHT): one
 *     frame never dominates it. A debt's first share is sized by the
 *     dearer of the kept rate and the default (completion_pay), and a
 *     preparing hold gives a rest already owed the frame's room.
 *  6. Reset. A screen that cannot be trusted shows nothing completion
 *     could keep: the hold's box and every debt are repainted whole with
 *     that frame (completion_screen_lost; hold_frame_work, redraw_frame).
 *     That is a frame that is not valid (mode change, display watchdog,
 *     output re-created) and equally a valid frame whose scanout is not
 *     trusted and is repainted whole (a failed engine, a page flip taken
 *     back, the end of a display lease). Round 9: a hold still preparing
 *     its motion ends on such a screen too (hold_frame_work); one in
 *     playback repaints its frozen image with that frame and goes on.
 *     Round 10: that repaint is one present call of the whole output
 *     also while a motion runs (present_call), and the first frame of a
 *     display generation is one whatever owns part of the screen
 *     (present_box, generation_frame): the kernel counts a desktop frame
 *     and confirms a mode set only on such a call. Round 11: a
 *     generation that begins while the session rises out of LOGON's
 *     screen keeps the mark over the strips; the last strip's frame is
 *     that call.
 *
 * hold_finish_slice (the held scene), completion_limit_damage (the frame
 * shared with a completing hold) and completion_pay (the debt) are the
 * only consumers, and all take their budgets from the helpers below. */
#define DESK_COMPLETION_UNIT_PX (DESK_HOLD_MIN_NS*1000ull/DESK_HOLD_RATE_MAX_PS)
static uint64_t completion_fit(uint64_t ns, uint64_t rate_ps)
{
    uint64_t fit=ns*1000ull/rate_ps;
    return fit<DESK_COMPLETION_UNIT_PX ? DESK_COMPLETION_UNIT_PX : fit;
}
/* The frame time completion may still use; never less than one unit's. */
static uint64_t completion_available_ns(struct desktop *d, uint64_t frame_begin, uint64_t *now_out)
{
    uint64_t now=time_now(d), elapsed=now>=frame_begin ? now-frame_begin : 0;
    if (now_out) *now_out=now;
    return DESK_HOLD_FRAME_NS>elapsed+DESK_HOLD_OTHER_NS ? DESK_HOLD_FRAME_NS-elapsed-DESK_HOLD_OTHER_NS : 0;
}
static uint64_t completion_rate_ps(struct desktop *d)
{ return hold_rate(&d->animation.hold)+sprite_frame_rate_ps(d); }
/* The repaint kept back after the hold has ended (or was abandoned) has
 * no staging samples of its own. Its first refresh is sized by the rate
 * above; from then on by what its own frames measured (composition of
 * the admitted pixels), so a cautious default does not turn a few
 * refreshes into a slow wipe and a wrong one corrects itself. */
#define DESK_COMPLETION_MEASURED_PX 4096ull
/* fx-animhw2 round 10: an ordinary frame (no hold, no motion, no debt)
 * measures the same rate when it composed at least this much, so the
 * frame's fixed work is a small part of what it teaches. Outside the
 * budgeted mode what was measured before weighs one measurement
 * (DESK_COMPLETION_MEASURED_PX, redraw_frame's end), so the rate follows
 * the machine (another depth, the engine lost) with the next such frame
 * and a debt's own frames still correct it inside their episode. */
#define DESK_COMPLETION_PLAIN_PX 16384ull
/* fx-animhw2 round 11 (F2): an ordinary frame moves the kept rate by
 * 1/DESK_COMPLETION_ORDINARY_WEIGHT of the difference, its sample held
 * within a factor of two of that rate (redraw_frame's end). */
#define DESK_COMPLETION_ORDINARY_WEIGHT 4u
static uint64_t completion_outside_rate_ps(struct desktop *d)
{
    if (d->completion_px<DESK_COMPLETION_MEASURED_PX) return completion_rate_ps(d);
    /* fx-animhw2 round 9 (F3): the whole frame is measured (redraw_frame:
     * composition, present and the frame's fixed work, less the waits for
     * the display and a window copy's own time), not the composition alone
     * with the present priced at the image rate. On the trial machine the
     * present of a composed pixel costs more than its composition and
     * varies more (upd13c netlog, 259 turn-cost windows before line 34400:
     * composition 43/83/123 ns a pixel at the 10th, 50th and 90th
     * percentile, present 76/118/194, both 124/200/307): composition plus
     * the 90 ns floor under-priced the slower half of those frames. */
    uint64_t r=d->completion_ns*1000ull/d->completion_px;
    return r<DESK_HOLD_RATE_MIN_PS ? DESK_HOLD_RATE_MIN_PS : r>DESK_HOLD_RATE_MAX_PS ? DESK_HOLD_RATE_MAX_PS : r;
}
/* fx-animhw2 round 10: that rate when this machine's frames measured it
 * (in this episode or an earlier one), 0 before any measurement. */
static uint64_t completion_learnt_ps(struct desktop *d)
{ return d->completion_px>=DESK_COMPLETION_MEASURED_PX ? completion_outside_rate_ps(d) : 0; }
/* Rule 6: the screen holds nothing a later refresh could keep. Either the
 * frame is not valid, or scanout is not trusted and the whole screen is
 * damaged for it (engine_failed, flip_reset, vram_query's lost page, the
 * fence recovery, client.c display_v3_revoked: all of them clear
 * scanout_valid and damage the whole screen). scanout_valid alone is not
 * the test: a refused present or the pointer's hand-over clear it too and
 * keep their damage, and the screen is then still what completion left. */
static int completion_screen_lost(const struct desktop *d)
{
    if (d->completion_repair==2) return 0;   /* fx-animoff: this frame repaints it as debt */
    if (!d->frame_valid) return 1;
    if (d->scanout_valid) return 0;
    for (unsigned k=0;k<d->damage.count;k++) {
        struct desk_box b=d->damage.boxes[k];
        if (b.x<=0 && b.y<=0 && b.x+b.w>=(int)d->width && b.y+b.h>=(int)d->height) return 1;
    }
    return 0;
}
/* The planned copy (its source, its destination, the move's own damage)
 * meets `box`: it would read stale pixels there, or overwrite rows whose
 * repaint is kept for a later refresh. */
static int completion_copy_meets(const struct desktop *d, struct desk_box box)
{
    if (!d->copy_pending) return 0;
    const struct ciuki_rect *c=&d->copy_rect; struct desk_box in;
    struct desk_box ends[2]={{c->src_x,c->src_y,(int)c->width,(int)c->height},{c->dst_x,c->dst_y,(int)c->width,(int)c->height}};
    for (unsigned e=0;e<2;e++) if (desk_intersect(box,ends[e],&in)) return 1;
    for (unsigned m=0;m<d->move_damage.count;m++) if (desk_intersect(box,d->move_damage.boxes[m],&in)) return 1;
    return 0;
}
/* A copy plan reads the screen. Across a completing hold's box (frozen
 * rows, not the scene) it would carry what the hold has not published;
 * the move is composed as damage instead. So is a move whose rows cannot
 * be planned around the copy for want of memory (completion_copy_share). */
static void completion_absorb_copy(struct desktop *d)
{
    if (!d->copy_pending) return;
    d->copy_pending=0;
    for (unsigned k=0;k<d->move_damage.count;k++)
        desk_damage_add(&d->damage,d->move_damage.boxes[k],d->width,d->height);
    d->move_damage.count=0;
}
/* fx-animhw2 round 7: THE DEBT. What an ended hold still owes the screen
 * is a list of its own (completion_owed), not "all damage while a flag is
 * set". Only the debt is rationed; a repaint a program or the user asks
 * for outside it is composed in its frame, as without completion. Round 8:
 * the debt is the rows, whoever asks for them again. A repaint requested
 * on rows still owed (the interrupted window closed, repainted or dragged)
 * is paid with them under the budget; taking it out of the debt composed
 * the whole abandoned box in one frame. The debt is finite and every frame
 * pays part of it, so the budgeted mode ends with it whatever keeps
 * repainting. */
static void completion_settle(struct desktop *d)
{
    d->completion_owed.count=0;
}
static void completion_owe(struct desktop *d, struct desk_box box)
{
    desk_damage_add(&d->completion_owed,box,d->width,d->height);
    if (!d->completion_owed.count) return;
    d->completion_slicing=1;
}
void desk_completion_owe(struct desktop *d, struct desk_box box)
{
    if (d->time_ns && !completion_screen_lost(d)) completion_owe(d,box);
}
/* fx-animoff: a change shown without a motion (animations off, a raise, a
 * move the screen copy cannot carry) is painted in the order Windows 98
 * paints it. USER sends WM_NCPAINT with the change itself (DefWindowProc
 * draws the frame) and the client area is erased and painted later:
 * WM_ERASEBKGND before BeginPaint returns, WM_PAINT only once the
 * program's queue is empty (Microsoft Learn, "The WM_PAINT Message",
 * WM_NCPAINT, WM_PAINT). So the frames (title bar, borders, shadow) of the
 * windows inside `box` are left out of the debt and composed in the
 * change's own frame; the rest is debt, paid top first within the refresh
 * (completion_pay): a window's client area appears from its top, never
 * below rows it has not shown yet. The service cursor moves up to the box
 * so a change made while older debt is half paid starts at its own top.
 * `only` names the one window whose frame changes (a raise, an open:
 * USER sends WM_NCPAINT to that window alone), DESK_OWE_EVERY_FRAME every
 * window's (what a close or minimise uncovers), DESK_OWE_NO_FRAMES none;
 * `except` is a window leaving the screen with the change. */
/* Round 2: the most rectangles a change's debt may have once the frames are
 * left out of it: half the debt list, so a change does not fill the list a
 * drag's copy needs (completion_copy_share) with the fragments around many
 * frames. */
#define DESK_OWE_FRAME_RECTS ((int)DESK_DAMAGE_MAX/2)
void desk_completion_owe_framed(struct desktop *d, struct desk_box box, int only, int except)
{
    if (!d->time_ns || completion_screen_lost(d)) return;
    struct desk_box in;
    if (!desk_intersect(box,(struct desk_box){0,0,(int)d->width,(int)d->height},&box)) return;
    int fresh=!d->completion_owed.count;
    pixman_region32_t owed; pixman_region32_init_rect(&owed,box.x,box.y,(unsigned)box.w,(unsigned)box.h);
    /* Round 2 (review finding 1): the frames composed with the change are
     * priced before any region is built (box arithmetic: each frame's part
     * of `box` less its client area), front-most first, and they stop at
     * half the frame's budget (DESK_HOLD_FRAME_NS) at the rate the debt
     * is paid at (completion_pay's first share: the dearer of the kept
     * rate and the default). The frame of the one window `only` names
     * (an open, a restore, a raise: USER sends WM_NCPAINT to it) always
     * comes with the change, as in round 1. The frames left over are owed
     * with the rest, from the top. The owed region also stops growing at
     * DESK_OWE_FRAME_RECTS rectangles, and a subtract that fails (the fixed
     * region pool, 512 rectangles) keeps what was owed before it. Round 1 subtracted every frame and ignored
     * the result: ten staggered windows uncovered by a close broke the
     * region, nothing was owed and the close was composed in one frame
     * (122 ms at 1280x1024); with the region intact the frames alone took
     * 33-37 ms at 1024x768, and the fragmented debt filled the 32-box list
     * and gave a drag's copy up (54-81 ms). */
    unsigned char pick[DESK_CLIENTS]; unsigned picks=0;
    for (int i=0;only!=DESK_OWE_NO_FRAMES && i<DESK_CLIENTS;i++) {
        const struct desk_client *c=&d->clients[i];
        if (i==except || (only>=0 && i!=only) || !desk_scene_visible(d,c)) continue;
        if (!desk_intersect(desk_outer(c),box,&in)) continue;
        unsigned j=picks++;
        while (j>0 && desk_layer_above(c,&d->clients[pick[j-1]])) { pick[j]=pick[j-1]; j--; }
        pick[j]=(unsigned char)i;
    }
    uint64_t rate=completion_outside_rate_ps(d), framed=0;
    if (d->completion_px<=DESK_COMPLETION_MEASURED_PX && completion_rate_ps(d)>rate) rate=completion_rate_ps(d);
    uint64_t room=(DESK_HOLD_FRAME_NS/2u)*1000ull/(rate ? rate : 1u);
    for (unsigned k=0;k<picks;k++) {
        const struct desk_client *c=&d->clients[pick[k]];
        struct desk_box o=desk_outer(c), n=desk_content(c), inner;
        (void)desk_intersect(o,box,&in);
        uint64_t cost=(uint64_t)in.w*(uint64_t)in.h;
        int hole=n.w>0 && n.h>0 && desk_intersect(n,in,&inner);
        if (hole) cost-=(uint64_t)inner.w*(uint64_t)inner.h;
        if (only<0 && framed+cost>room) break;
        pixman_region32_t ring, next; pixman_region32_init_rect(&ring,in.x,in.y,(unsigned)in.w,(unsigned)in.h);
        pixman_region32_init(&next);
        int ok=1;
        if (hole) {
            pixman_region32_t client; pixman_region32_init_rect(&client,inner.x,inner.y,(unsigned)inner.w,(unsigned)inner.h);
            ok=pixman_region32_subtract(&ring,&ring,&client); pixman_region32_fini(&client);
        }
        if (ok) ok=pixman_region32_subtract(&next,&owed,&ring);
        pixman_region32_fini(&ring);
        if (!ok || pixman_region32_n_rects(&next)>DESK_OWE_FRAME_RECTS) { pixman_region32_fini(&next); break; }
        pixman_region32_fini(&owed); owed=next;   /* the region moves: its data is not self-referencing */
        framed+=cost;
    }
    int n; const pixman_box32_t *r=pixman_region32_rectangles(&owed,&n);
    for (int k=0;k<n;k++) completion_owe(d,box_region(r[k]));
    pixman_region32_fini(&owed);
    if (fresh || box.y<(int)d->completion_row) d->completion_row=(uint32_t)box.y;
}
/* fx-animhw2 round 9 (F1): a hold whose commit presents only what changed
 * (partial: a restore out of the taskbar button, client.c desk_minimize)
 * takes the repaint pending inside its box for a change: the damage list
 * and the debt, each on its own, so the commit does not depend on the debt
 * being in the damage list at that moment. */
void desk_hold_changed_pending(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    if (!h->active || !h->partial) return;
    const struct desk_damage *lists[2]={&d->damage,&d->completion_owed};
    for (unsigned l=0;l<2;l++) for (unsigned k=0;k<lists[l]->count;k++) {
        struct desk_box in;
        if (desk_intersect(lists[l]->boxes[k],h->box,&in)) desk_damage_add(&h->changed,in,d->width,d->height);
    }
}
uint64_t desk_completion_owed_px(const struct desktop *d, struct desk_box box)
{
    uint64_t px=0, all=box.w>0 && box.h>0 ? (uint64_t)box.w*(uint64_t)box.h : 0;
    for (unsigned k=0;k<d->completion_owed.count;k++) {   /* disjoint boxes, as every damage list */
        struct desk_box in;
        if (desk_intersect(d->completion_owed.boxes[k],box,&in)) px+=(uint64_t)in.w*(uint64_t)in.h;
    }
    return px<all ? px : all;
}
/* fx-animhw2 round 8: a planned copy and the rows completion has pending
 * (`pending`: not in this frame's damage unless admitted below). The
 * frame will carry the visible part of the window on the screen
 * (copy_region: C, in destination coordinates) and compose the rest of
 * the move's damage that no window above covers (region_uncovered: M).
 * A pending row therefore ends the frame in one of three ways:
 *   - inside M and outside C it is composed with the move: paid, at the
 *     move's own cost;
 *   - its pixels are carried: the row is owed where the copy puts it
 *     ((pending moved by the copy's offset) within C: `landed`);
 *   - anywhere else (outside the move, or under a window above the moved
 *     one, which the frame neither composes nor copies) it stays owed
 *     where it is (what is left in `pending`).
 * So the debt's area never grows (rule 4) and nothing owed is forgotten.
 * Both lists are taken from the same regions the frame computes, not from
 * the move's boxes: a row under a window above the moved one is in those
 * boxes and is neither composed nor carried. Returns 0 without memory for
 * the regions: the caller gives the copy up. */
static void completion_region_list(struct desktop *d, pixman_region32_t *region, struct desk_damage *out)
{
    int n; const pixman_box32_t *r=pixman_region32_rectangles(region,&n);
    out->count=0;
    for (int k=0;k<n;k++) desk_damage_add(out,box_region(r[k]),d->width,d->height);
}
static int completion_copy_plan(struct desktop *d, struct desk_damage *pending, struct desk_damage *landed)
{
    const struct ciuki_rect *c=&d->copy_rect;
    pixman_region32_t debt, copied, move, moved;
    region_load(d,&debt,pending); region_load(d,&move,&d->move_damage);
    (void)copy_region(d,&copied,c,d->copy_client);
    if (!region_uncovered(d,&move,d->copy_client,0,0)) {   /* as the frame: then the whole move damage is composed */
        pixman_region32_fini(&move); region_load(d,&move,&d->move_damage);
    }
    pixman_region32_init(&moved);
    int ok=pixman_region32_copy(&moved,&debt);
    if (ok) {
        pixman_region32_translate(&moved,c->dst_x-c->src_x,c->dst_y-c->src_y);
        ok=pixman_region32_intersect(&moved,&moved,&copied);
    }
    if (ok) ok=pixman_region32_subtract(&debt,&debt,&move) && pixman_region32_subtract(&debt,&debt,&copied);
    if (ok) { completion_region_list(d,&moved,landed); completion_region_list(d,&debt,pending); }
    pixman_region32_fini(&debt); pixman_region32_fini(&copied); pixman_region32_fini(&move); pixman_region32_fini(&moved);
    return ok;
}
static uint64_t region_px(const pixman_region32_t *region)
{
    int n; const pixman_box32_t *r=pixman_region32_rectangles(region,&n); uint64_t px=0;
    for (int k=0;k<n;k++) px+=(uint64_t)(r[k].x2-r[k].x1)*(uint64_t)(r[k].y2-r[k].y1);
    return px;
}
/* fx-animhw2 round 9 (F3): what the planned copy frame will do, from the
 * regions redraw_frame computes: `carried` pixels moved by the copy, `ring`
 * pixels of the move's damage composed beside it (what no window above
 * covers, less the copy). Without memory for the regions: the whole move
 * damage composed and nothing carried, as that frame then does. */
static void completion_copy_px(struct desktop *d, uint64_t *ring, uint64_t *carried)
{
    pixman_region32_t move, copied;
    region_load(d,&move,&d->move_damage);
    (void)copy_region(d,&copied,&d->copy_rect,d->copy_client);
    if (!region_uncovered(d,&move,d->copy_client,0,0)) { pixman_region32_fini(&move); region_load(d,&move,&d->move_damage); }
    *carried=region_px(&copied);
    if (!pixman_region32_subtract(&move,&move,&copied)) *carried=0;
    *ring=region_px(&move);
    pixman_region32_fini(&move); pixman_region32_fini(&copied);
}
/* The price of a carried pixel: measured on the frames that made a copy
 * (redraw_frame: the copy and the present of what it moved, whichever of
 * the engine or the CPU did them); the image rate until one is measured,
 * as round 8 priced it. */
#define DESK_COPY_MEASURED_PX 4096ull
#define DESK_COPY_MIN_PS 1000ull
static uint64_t completion_copy_ps(const struct desktop *d)
{ return d->copy_ps ? d->copy_ps : sprite_frame_rate_ps(d); }
static uint64_t completion_ration_to(struct desktop *d, const struct desk_damage *pending, uint64_t fit,
    struct desk_damage *deferred, struct desk_damage *into, int ordered);
/* fx-animhw2 round 8: the share of a frame that carries a window by copy.
 * The rows that will be owed under the carried window come first: what
 * `fit` covers of them is admitted at the copy's destination
 * (completion_landed: the frame leaves those rows out of the copy and
 * composes them there, once), the rest travels with the copy, still owed.
 * Round 7 gave the copy up whenever it met owed rows, and the window was
 * composed whole at both places in every frame; admitting the rows at
 * their source instead composed each of them twice (the frame composes a
 * damaged source row there and where the copy would have put it), outside
 * the budget. Returns what is left of `fit` for the rows that stay in
 * place (0: none; they are all kept back). The caller has suspended
 * hold_owner. */
static uint64_t completion_copy_share(struct desktop *d, struct desk_damage *pending, uint64_t fit, struct desk_damage *deferred)
{
    struct desk_damage landed={0};
    /* A copy the frame does not make after all (the engine was reset, the
     * frame is presented another way) leaves every row where it was. */
    d->completion_carry=*pending;
    if (!completion_copy_plan(d,pending,&landed)) {
        d->completion_carry.count=0; completion_absorb_copy(d);
        return fit;
    }
    if (!landed.count) return fit;
    /* fx-animhw2 round 9 (F3): the rows that stay in place are what the
     * user sees beside the moving window (a taskbar button not drawn yet,
     * a piece of the old picture the window left behind); the carried rows
     * look like the window. So the rows that stay keep up to half of the
     * share, and the carried rows have the rest and whatever those leave.
     * With the carried rows served first a 4,104-pixel button waited for
     * the whole window, 29 refreshes. */
    uint64_t stay=0;
    for (unsigned k=0;k<pending->count;k++) stay+=(uint64_t)pending->boxes[k].w*(uint64_t)pending->boxes[k].h;
    if (stay>fit/2u) stay=fit/2u;
    uint64_t admitted=completion_ration_to(d,&landed,fit-stay,deferred,&d->completion_landed,0);
    return fit>admitted ? fit-admitted : 0;
}
/* A hold given up outside its completion (another motion replaces it, its
 * geometry is lost, the magnifier reads RAM): its box is owed, repainted
 * under the per-refresh budget instead of in one frame. A screen that is
 * lost (rule 6) is repainted whole in that frame, the box with it: it
 * holds nothing a later refresh could keep. */
static void completion_abandon(struct desktop *d, struct desk_box box)
{
    desk_hold_drop(d);
    desk_damage_add(&d->damage,box,d->width,d->height);
    if (d->time_ns && !completion_screen_lost(d)) completion_owe(d,box);
}
/* fx-animhw2 round 9 (F3): a window is carried by copy across the box of a
 * hold that still owes rows (the window just opened is dragged at once, or
 * another window is dragged over it). Round 8 gave the copy up and composed
 * the move as damage, rationed with the rest: the window did not follow the
 * pointer while its hold completed (14 refreshes for 640x480), the rows the
 * hold published showed it where it had been, and when the hold ended the
 * whole window was debt. Now the hold ends here and what it has not
 * published is debt (rule 3): the copy stays and carries those rows with
 * the window (completion_copy_share), which follows the pointer from this
 * refresh on. The frozen rows are in no worse a state than an abandoned
 * box's (completion_abandon): every one of them is owed. */
static void completion_release(struct desktop *d);
/* The copy takes the place of the hold only when its frame stays inside
 * the budget without the hold: what the move uncovers and leaves around
 * the carried pixels (the ring) is composed whole by a copy frame, outside
 * any ration, so it must leave the debt its guaranteed quarter of
 * completion's time at the debt's rate. A drag's step does; a window put
 * somewhere else in one move (its program placing it, a jump of the
 * pointer) uncovers its whole old place and does not. Nor a prepared
 * close (its box does not show what the RAM frame holds and is committed
 * in this frame, hold_finish_slice), nor a hold whose motion never played
 * (cancelled while preparing: a restored window its program places
 * elsewhere before its image moved). Those keep the round 8 rule: the copy
 * is given up and the move is composed inside the hold, in slices. */
static int completion_release_fits(struct desktop *d, uint64_t frame_begin)
{
    const struct desk_hold *h=&d->animation.hold;
    if ((h->sprite && !h->revealed) || h->preparing) return 0;
    uint64_t ring=0, carried=0, available=completion_available_ns(d,frame_begin,NULL);
    completion_copy_px(d,&ring,&carried);
    return carried && ring*completion_outside_rate_ps(d)/1000ull<=available-available/4u;
}
static void completion_release(struct desktop *d)
{
    struct desk_hold *h=&d->animation.hold;
    struct desk_box frozen[8]; unsigned n=hold_frozen(h,h->box,frozen);
    if (h->at_end && d->animation.client>=0 && d->animation.client<DESK_CLIENTS) d->clients[d->animation.client].zoom_end_ns=d->now_ns;
    h->commits++;
    /* (the last image's footprint, still to clear, is this frame's too) */
    struct desk_damage bands=h->bands;
    desk_hold_drop(d);
    for (unsigned k=0;k<bands.count;k++) desk_damage_add(&d->damage,bands.boxes[k],d->width,d->height);
    for (unsigned k=0;k<n;k++) {
        desk_damage_add(&d->damage,frozen[k],d->width,d->height);
        completion_owe(d,frozen[k]);
    }
}
/* The part of `b` served in `pass` of completion_ration_to: the rows from
 * the service cursor down (pass 0), then the rows above it (pass 1). */
static int completion_ration_clip(struct desk_box *b, unsigned pass, int cursor)
{
    if (!pass) {
        if (b->y+b->h<=cursor) return 0;
        if (b->y<cursor) { b->h-=cursor-b->y; b->y=cursor; }
    } else {
        if (b->y>=cursor) return 0;
        if (b->y+b->h>cursor) b->h=cursor-b->y;
    }
    return 1;
}
/* Admit `fit` pixels of `pending` into `into` (this frame's damage, or the
 * rows composed at a copy's destination), in raster order from the
 * service cursor (`ordered`) or from the top; the rest goes to `deferred`.
 * Every call admits at least one unit (a part of one row when no row
 * fits). Returns the pixels admitted. The caller has suspended hold_owner. */
static uint64_t completion_ration_to(struct desktop *d, const struct desk_damage *pending, uint64_t fit,
    struct desk_damage *deferred, struct desk_damage *into, int ordered)
{
    unsigned admitted=0; uint64_t px=0;
    int cursor=ordered ? (int)d->completion_row : 0, next=cursor;
    /* fx-animoff: in raster order the boxes are served by their top row,
     * and nothing below the first row a box leaves unpaid is admitted (the
     * frontier). Round 8 served them in list order with what a wide box
     * left of the share: a narrower box further down was painted before
     * the rows above it (a raised window's client area showed its bottom
     * band first), which Windows' WM_PAINT order never shows. */
    unsigned char order[DESK_DAMAGE_MAX];
    unsigned count=pending->count<DESK_DAMAGE_MAX ? pending->count : DESK_DAMAGE_MAX;
    for (unsigned k=0;k<count;k++) {
        unsigned j=k;
        if (ordered) while (j>0) {
            const struct desk_box *a=&pending->boxes[order[j-1]], *c=&pending->boxes[k];
            if (a->y<c->y || (a->y==c->y && a->x<=c->x)) break;
            order[j]=order[j-1]; j--;
        }
        order[j]=(unsigned char)k;
    }
    int frontier=0x7fffffff, wrapped=0x7fffffff, band_y=-1, band_rows=0x7fffffff;
    for (unsigned pass=0;pass<2;pass++) for (unsigned n=0;n<count;n++) {
        struct desk_box b=pending->boxes[order[n]];
        if (pass && !n) { wrapped=frontier; band_y=-1; }   /* rows above the cursor come after every row below it */
        if (!completion_ration_clip(&b,pass,cursor)) continue;
        if (ordered && pass && wrapped!=0x7fffffff) { desk_damage_add(deferred,b,d->width,d->height); continue; }
        /* Round 2 (review finding 2, the rest): the boxes that begin on the
         * same row (a band: two client areas side by side and the gap
         * between them) are admitted row by row together, as many rows as
         * the share pays across the band's whole width, at least one row
         * of each while it lasts. Round 1 gave each box what the share had
         * left in turn: a 20-pixel gap left of a window was painted to its
         * full height while the window beside it got 40 rows. */
        if (ordered && b.y!=band_y) {
            uint64_t width=0;
            for (unsigned m=n;m<count;m++) {
                struct desk_box e=pending->boxes[order[m]];
                if (!completion_ration_clip(&e,pass,cursor)) continue;
                if (e.y!=b.y) break;
                width+=(uint64_t)e.w;
            }
            band_y=b.y;
            band_rows=width && fit/width ? (int)(fit/width<0x7fffffffu ? fit/width : 0x7fffffffu) : 1;
        }
        if (ordered && b.y+b.h>frontier) {
            struct desk_box low=b;
            if (b.y<frontier) { low.y=frontier; low.h=b.y+b.h-frontier; b.h=frontier-b.y; }
            else b.h=0;
            desk_damage_add(deferred,low,d->width,d->height);
            if (b.h<=0) continue;
        }
        int rows=fit/(uint64_t)b.w;
        if (rows>b.h) rows=b.h;
        if (ordered && rows>band_rows) rows=band_rows;
        /* A full list cannot keep the rest of a divided row apart (the
         * list would merge it back and the unit would be lost every
         * frame): the unit is then the whole first row. */
        if (!rows && !admitted && fit && b.h>0 && pending->count>=DESK_DAMAGE_MAX) { rows=1; fit=(uint64_t)b.w; }
        if (rows>0) {
            struct desk_box part=b; part.h=rows;
            desk_damage_add(into,part,d->width,d->height);
            px+=(uint64_t)part.w*part.h;
            fit-=(uint64_t)part.w*part.h; b.y+=rows; b.h-=rows;
            next=b.y; admitted++;
        } else if (!admitted && fit && b.w>0 && b.h>0) {
            /* No whole row fits (a wide box at a slow learned rate): the
             * unit is the left part of its first row. The service cursor
             * stays on that row, so the next refresh continues it. */
            struct desk_box part={b.x,b.y,(int)fit,1}, right={b.x+(int)fit,b.y,b.w-(int)fit,1};
            desk_damage_add(into,part,d->width,d->height);
            desk_damage_add(deferred,right,d->width,d->height);
            px+=fit;
            next=b.y; fit=0; admitted++; b.y++; b.h--;
        }
        if (b.h>0) {
            desk_damage_add(deferred,b,d->width,d->height);
            if (ordered && b.y<frontier) frontier=b.y;
        }
    }
    /* Round 2 (review finding 2): the cursor stays at the frontier, the
     * first row a box left unpaid. Round 1 put it at the end of the last
     * admitted box: a box beside it in the same band, left unpaid above
     * that row, then waited for the wrap, and the top of a window's client
     * area stayed unpainted for 6 refreshes while the rows below it were
     * painted. */
    if (ordered && frontier<next) next=frontier;
    if (ordered) d->completion_row=(uint32_t)(next<(int)d->height ? next : 0);
    return px;
}
/* `fit` pixels of `pending` into this frame's damage; with none left (a
 * copy's rows took the share) everything is kept back. */
static void completion_ration(struct desktop *d, const struct desk_damage *pending, uint64_t fit, struct desk_damage *deferred)
{
    if (fit) { (void)completion_ration_to(d,pending,fit,deferred,&d->damage,1); return; }
    for (unsigned k=0;k<pending->count;k++) desk_damage_add(deferred,pending->boxes[k],d->width,d->height);
}
/* While a hold completes (hold_finish_slice), its scene has the first
 * call on the frame: all repaint outside it shares the rest, and what
 * does not fit is kept for the next refresh as debt. No damage is
 * discarded, and every call admits at least one unit. */
static void completion_limit_damage(struct desktop *d, uint64_t fit, struct desk_damage *deferred)
{
    d->completion_paid=1;
    /* A lost screen is repainted whole (mode change, lease end, failed
     * engine): that is no completion work and cannot be shown in parts. */
    if (completion_screen_lost(d)) return;
    if (fit<DESK_COMPLETION_UNIT_PX) fit=DESK_COMPLETION_UNIT_PX;
    /* Everything fits: nothing is kept back, and a planned copy is safe. */
    if (!deferred->count && frame_damage_px(d)<=fit) return;
    /* fx-animhw2 round 8: something will be kept back, and a planned copy
     * stays (round 7 gave it up in every such frame: a window dragged
     * anywhere was shown in parts for the whole completion; the copy that
     * meets the hold's box was given up by the dispatch). The rows that
     * would be owed under the carried window have the first call on the
     * share (completion_copy_share). */
    struct desk_damage pending=d->damage;
    struct desktop *owner=hold_owner; hold_owner=NULL;
    d->damage.count=0;
    if (d->copy_pending) fit=completion_copy_share(d,&pending,fit,deferred);
    completion_ration(d,&pending,fit,deferred);
    hold_owner=owner;
}
/* The debt's share of a frame without a completing hold: after the hold
 * ended, or beside another motion and its hold (fx-animhw2 round 7: a new
 * motion's hold no longer composes the abandoned box in one frame). Runs
 * once a frame, after the hold's own work (hold_frame), so a box given up
 * in this very frame is budgeted as well.
 *   - Requested repaint outside the debt (everything in the damage list
 *     that is not on rows still owed) is composed whole: a window that
 *     repaints every frame beside the debt is never shown in parts, and
 *     a dragged window keeps its screen copy (rows still owed under it
 *     are paid first or travel with it).
 *   - Requested repaint on rows still owed is the debt (round 8): those
 *     rows are stale already and are paid under the budget, whoever
 *     asked for them again.
 *   - The debt gets what the refresh has left beside that, and never
 *     less than a quarter of the frame's completion time: sustained
 *     repaint cannot starve it, and the quarter fits the reserve the
 *     budget keeps free (DESK_HOLD_OTHER_NS and 3/16 of the period)
 *     whenever the requested repaint itself fits the refresh. Beside a
 *     running motion it is the quarter. */
/* fx-uiperf round 2: the debt holds rows a playback frame kept back
 * (hold_ration_outside); cleared when the debt is paid (redraw_frame). */
static int playback_debt;
int desk_completion_playback_debt(const struct desktop *d) { return d && d->completion_owed.count && playback_debt; }
/* fx-restoreframe: a lost screen's repair is never paced past its bound (repair_schedule_fit, below the repair record). */
static uint64_t repair_schedule_fit(struct desktop *d, const struct desk_damage *pending, uint64_t fit, uint64_t available);
static void completion_pay(struct desktop *d, uint64_t frame_begin, struct desk_damage *deferred)
{
    if (d->completion_paid) return;
    d->completion_paid=1;
    if (!d->completion_owed.count || completion_screen_lost(d)) return;
    pixman_region32_t damage, debt;
    region_load(d,&damage,&d->damage); region_load(d,&debt,&d->completion_owed);
    pixman_region32_intersect(&debt,&debt,&damage);   /* what is still pending of it, whoever asked again */
    pixman_region32_subtract(&damage,&damage,&debt);
    struct desktop *owner=hold_owner; hold_owner=NULL;
    struct desk_damage pending={0};
    int n; const pixman_box32_t *r=pixman_region32_rectangles(&damage,&n);
    d->damage.count=0;
    for (int k=0;k<n;k++) desk_damage_add(&d->damage,box_region(r[k]),d->width,d->height);
    r=pixman_region32_rectangles(&debt,&n);
    for (int k=0;k<n;k++) desk_damage_add(&pending,box_region(r[k]),d->width,d->height);
    pixman_region32_fini(&damage); pixman_region32_fini(&debt);
    if (pending.count) {
        uint64_t rate=completion_outside_rate_ps(d), available=completion_available_ns(d,frame_begin,NULL);
        /* fx-animhw2 round 11 (F1): a debt's first share, before its own
         * frames measured anything, is sized by the dearer of the kept rate
         * and the default. The kept rate is what ordinary frames taught;
         * their pixels may be cheaper than the debt's (a window's repaint
         * against the wallpaper and shadows a closed window uncovers). Too
         * small a first share costs the slack of one refresh; too large,
         * a dropped frame (17,053 us at the T23 price list). */
        if (d->completion_px<=DESK_COMPLETION_MEASURED_PX && completion_rate_ps(d)>rate) rate=completion_rate_ps(d);
        uint64_t requested=frame_damage_px(d)*rate/1000ull, share=available/4u;
        if (d->copy_pending) {
            /* fx-animhw2 round 9 (F3): a frame that carries a window by
             * copy composes the ring the copy leaves and moves the rest.
             * Both are taken from the frame's own regions and the carried
             * pixels are priced at what copies cost (completion_copy_ps).
             * Round 8 counted both outer boxes less one window as composed
             * (twelve times the ring of a 640x480 window moved 3 pixels)
             * and the carried rectangle at the image rate: the request
             * always exceeded the frame, so the debt of a window dragged
             * over it had the guaranteed quarter and nothing more, with
             * half of every refresh idle. */
            uint64_t outside=0, ring=0, carried=0;
            for (unsigned k=0;k<d->damage.count;k++) outside+=(uint64_t)d->damage.boxes[k].w*(uint64_t)d->damage.boxes[k].h;
            completion_copy_px(d,&ring,&carried);
            requested=(outside+ring)*rate/1000ull+carried*completion_copy_ps(d)/1000ull;
        }
        /* fx-uiperf round 2 (D1): rows a playback frame kept back (a window
         * repainting beside an open) keep the guaranteed quarter after the
         * motion too: the rate its debt frames measured (100 ns a pixel
         * against the 324 ns the rows cost) gave the frame's whole room to
         * its last share, 50,160 pixels in a 17.1 ms frame (deskaccel
         * animhw2 repainting-files-open, 32 bpp). */
        if (!d->animation.active && !d->animation.hold.active && available>requested+share && !playback_debt) share=available-requested;
        /* fx-uiperf round 2 (D1): beside a motion staging in its playback
         * frames the debt is the frame's visible staleness and the slices
         * are what may wait (its end waits up to DESK_ANIM_EXTEND_NS): the
         * debt has what the frame's other damage leaves, not a quarter. */
        else if (d->animation.hold.active && d->animation.hold.playback_staged && available>requested+share) share=available-requested;
        uint64_t fit=completion_fit(share,rate);
        fit=repair_schedule_fit(d,&pending,fit,available);   /* fx-restoreframe: the repair's bound */
        /* The copy stays: the rows of the debt it would carry are paid
         * first, at its destination; the others where they are. */
        if (d->copy_pending) fit=completion_copy_share(d,&pending,fit,deferred);
        completion_ration(d,&pending,fit,deferred);
        d->completion_paid=2;
    }
    hold_owner=owner;
}
static int hold_finish_slice(struct desktop *d, uint64_t frame_begin, struct desk_damage *deferred)
{
    struct desk_hold *h=&d->animation.hold;
    if (!d->time_ns || (!h->finishing && !h->todo.count && !h->upload.count)) return 0;
    /* Preserve the prepared-close replacement proof from Round 4. Its
     * adopted underlay has no closing revealed-region proof and the GPU
     * already published the new window over the old opening underlay.
     * This explicit interruption uses its existing prepared commit. */
    if (h->sprite && !h->revealed) {
        if (!h->todo.count && !h->upload.count) return 0;   /* prepared: its commit only presents */
        /* The prepared scene is committed in this frame as before: its
         * hold does not describe the screen (the image the 3D engine left
         * there is in neither `under` nor the RAM frame), so it cannot
         * stay frozen for more refreshes. Damage that reached it since
         * (one service turn's, or the window of a refused close) is staged
         * here only up to this frame's unit budget; the rest is committed
         * as prepared and repainted after the commit as budgeted damage
         * (hold.late, completion_commit). The commit never drains. */
        uint64_t begin, room=completion_available_ns(d,frame_begin,&begin), rate=completion_rate_ps(d);
        uint64_t left=completion_fit(room/2u,rate), done=0;
        h->stage_deadline_ns=begin+(room/2u>DESK_HOLD_MIN_NS ? room/2u : DESK_HOLD_MIN_NS);
        stage_unit_due=1;
        while (left && h->todo.count) {
            unsigned top=0;
            for (unsigned i=1;i<h->todo.count;i++)
                if (h->todo.boxes[i].y<h->todo.boxes[top].y) top=i;
            struct desk_box part=h->todo.boxes[top];
            if (left>=(uint64_t)part.w) { uint64_t rows=left/(uint64_t)part.w; if (rows<(uint64_t)part.h) part.h=(int)rows; }
            else { part.w=(int)left; part.h=1; }
            pixman_region32_t want; pixman_region32_init_rect(&want,part.x,part.y,(unsigned)part.w,(unsigned)part.h);
            uint64_t staged=stage_region(d,&want,(uint64_t)part.w*part.h);
            pixman_region32_fini(&want);
            if (!staged) break;
            done+=staged; left=left>staged ? left-staged : 0;
        }
        stage_unit_due=0;
        uint64_t end=time_now(d), spent=end>=begin ? end-begin : 0;
        h->frame_stage_ns+=spent; d->animation.stats.hold_ns+=spent;
        hold_learn(h,spent,done);
        if (h->todo.count) {
            d->completion_slicing=1;
            for (unsigned k=0;k<h->todo.count;k++) desk_damage_add(&h->late,h->todo.boxes[k],d->width,d->height);
            h->todo.count=0;
        }
        /* Rows not transferred yet are presented from RAM by the commit. */
        if (h->upload.count) {
            if (h->vram_slot) vram_free(&d->vram[h->vram_slot]);
            h->vram_slot=0; h->upload.count=0; h->ring=0;
        }
        return 0;
    }
    d->completion_slicing=1; h->completing=1;
    if (!h->finishing) {
        h->finishing=1; h->finish_y=h->box.y; h->finish_x=h->box.x;
        /* Completion publishes small CPU row presents; a whole-cache drain
         * or a whole-window copy can no longer hide in its final frame. */
        if (h->vram_slot) vram_free(&d->vram[h->vram_slot]);
        h->vram_slot=0; h->upload.count=0; h->ring=0;
    }
    struct desk_box frozen[8]; unsigned n=hold_frozen(h,h->box,frozen);
    for (unsigned k=0;k<n;k++) damage_cut(d,&d->damage,frozen[k]);
    struct desk_damage bands=h->bands; h->bands.count=0;
    uint64_t now, available=completion_available_ns(d,frame_begin,&now);
    /* OTHER includes clearing the bounded final image footprint. There
     * is no scaling now: charging the playback image rate again would
     * reserve that work twice and unnecessarily postpone outside repaint. */
    uint64_t slice=available/2u;
    uint64_t rate=completion_rate_ps(d);
    /* Never zero: a late frame or a slow learned rate still stages a unit. */
    uint64_t fit=completion_fit(slice,rate);
    /* A unit can be less than one row. The same cursor bounds staging,
     * publication and invalidation, so late DAMAGE cannot restart it. */
    int columns=h->box.x+h->box.w-h->finish_x;
    struct desk_box part={h->finish_x,h->finish_y,columns,1};
    if (fit>=(unsigned)h->box.w && h->finish_x==h->box.x) {
        part.h=(int)(fit/(unsigned)h->box.w);
        if (part.h>h->box.y+h->box.h-part.y) part.h=h->box.y+h->box.h-part.y;
    } else if (fit<(unsigned)columns) part.w=(int)fit;
    completion_limit_damage(d,(available-slice)*1000ull/rate,deferred);
    /* Clearing the last displayed sprite is part of that frame's visual
     * transition, not unrelated repaint. Keep its bounded image footprint
     * in this frame so scanout and the hold's frozen-scene proof agree. */
    struct desktop *owner=hold_owner; hold_owner=NULL;
    for (unsigned k=0;k<bands.count;k++) desk_damage_add(&d->damage,bands.boxes[k],d->width,d->height);
    /* A GPU's exact last window is still on scanout in the unreleased
     * rows. Clearing its whole footprint would publish the old RAM
     * underlay there. Only the newly prepared strip may replace it. */
    if (h->gpu_cover.w>0) for (unsigned k=0;k<n;k++) damage_cut(d,&d->damage,frozen[k]);
    hold_owner=owner;
    if (part.w>0 && part.h>0) {
        pixman_region32_t want; pixman_region32_init_rect(&want,part.x,part.y,(unsigned)part.w,(unsigned)part.h);
        h->stage_deadline_ns=now+(slice>DESK_HOLD_MIN_NS ? slice : DESK_HOLD_MIN_NS);
        stage_unit_due=1;
        uint64_t done=stage_region(d,&want,(uint64_t)part.w*part.h);
        uint64_t end=time_now(d), spent=end>=now ? end-now : 0;
        h->frame_stage_ns+=spent; d->animation.stats.hold_ns+=spent;
        hold_learn(h,spent,done);
        /* Publish only the contiguous prepared prefix. For a sub-row
         * candidate stage_region cannot exceed its width. */
        int bottom=part.y+part.h, right=part.x+part.w;
        for (unsigned k=0;k<h->todo.count;k++) {
            struct desk_box in;
            if (!desk_intersect(part,h->todo.boxes[k],&in)) continue;
            if (part.h==1) { if (in.x<right) right=in.x; }
            else if (in.y<bottom) bottom=in.y;
        }
        if (part.h==1) part.w=right-part.x;
        else part.h=bottom-part.y;
        if (part.h>0 && part.w>0) {
            struct desk_box publish[8]; unsigned count=hold_frozen(h,part,publish);
            for (unsigned k=0;k<count;k++) {
                struct desk_box b=publish[k];
                for (int y=b.y;y<b.y+b.h;y++)
                    memcpy(d->pixels+(size_t)y*d->width+b.x,h->next+(size_t)y*d->width+b.x,(size_t)b.w*4u);
                d->frame_stats.copy_bytes+=(uint64_t)b.w*b.h*DESK_COPY_BYTES_PX;
                desk_anim3d_ram_changed(d,b);
                if (desk_accel_fresh) desk_accel_fresh(d,b);
                struct desk_box pointer;
                if (!d->hw_cursor && d->cursor_valid && d->cursor_box.w<=64 && d->cursor_box.h<=64 &&
                    desk_intersect(d->cursor_box,b,&pointer)) {
                    for (int y=pointer.y;y<pointer.y+pointer.h;y++)
                        memcpy(d->cursor_under+(size_t)(y-d->cursor_box.y)*64u+(size_t)(pointer.x-d->cursor_box.x),
                            h->next+(size_t)y*d->width+pointer.x,(size_t)pointer.w*4u);
                    d->cursor_dirty=1;
                }
                damage_cut(d,&d->damage,b);
                desk_damage_add(&d->present_damage,b,d->width,d->height);
            }
            if (part.h==1 && part.x+part.w<h->box.x+h->box.w) h->finish_x=part.x+part.w;
            else { h->finish_x=h->box.x; h->finish_y=part.y+part.h; }
            /* Released rows are live from now on. Late producer damage
             * cannot put them back into the frozen completion backlog. */
        }
        pixman_region32_fini(&want);
    }
    if (h->finish_y==h->box.y+h->box.h) {
        h->commits++;
        if (h->at_end && d->animation.client>=0 && d->animation.client<DESK_CLIENTS)
            d->clients[d->animation.client].zoom_end_ns=d->now_ns;
        free(h->under); h->under=NULL;
        h->active=0; h->committed=1; h->todo.count=h->bands.count=0;
        if (hold_owner==d) hold_owner=NULL;
    }
    d->direct_settling=1; d->animation.stats.held_frames++;
    return 1;
}

/* Nothing is left to stage: the commit only presents. What a prepared
 * scene could not stage within its frame is repainted after it, under
 * the budget. */
static void completion_commit(struct desktop *d, struct desk_damage *deferred)
{
    struct desk_hold *h=&d->animation.hold;
    struct desk_damage late=h->late; h->late.count=0;
    if (h->sprite) hold_commit_sprite(d); else hold_commit(d);
    for (unsigned k=0;k<late.count;k++) desk_damage_add(deferred,late.boxes[k],d->width,d->height);
}
static void hold_frame_work(struct desktop *d, uint64_t frame_begin, struct desk_damage *deferred);
/* The hold's work for this frame, then the debt's share: whatever path the
 * hold took (playback, preparation, an interruption that gave its box up
 * just now), what completion owes is admitted under the budget here. */
static void hold_frame(struct desktop *d, uint64_t frame_begin, struct desk_damage *deferred)
{
    hold_frame_work(d,frame_begin,deferred);
    completion_pay(d,frame_begin,deferred);
}
/* The repaint outside a hold's box when it does not fit the frame beside
 * the hold's work, at this machine's measured rate: what fits is composed,
 * the rest is debt for the next refreshes (fx-animhw2 round 10, finding 5).
 * Returns the measured rate (0: none, nothing kept back). */
static uint64_t hold_ration_outside(struct desktop *d, uint64_t frame_begin, struct desk_damage *deferred, int over_only, uint64_t reserve_ns)
{
    uint64_t learnt=d->time_ns ? completion_learnt_ps(d) : 0;
    /* fx-uiperf round 2 (D1): a playback frame draws the image too; its
     * outside repaint is priced at the dearer of the kept rate and this
     * machine's composition-only staging rate (desk_sprite_stage_ps: the
     * sprite holds' measured rate, or DESK_SPRITE_STAGE_PS's 100 ns). A
     * kept rate taught by small ordinary frames (2 ns a pixel in the host
     * model) left a 120x600 strip whole beside a 760x520 open, 16-19 ms
     * frames (animhw2 repainting-files-open, 32 bpp); the opening hold's
     * own rate counts its uploads and image reduction (10 ms for 6,840
     * pixels) and kept one unit a frame. */
    uint64_t rate=learnt;
    if (over_only && d->time_ns && desk_sprite_stage_ps()>rate) rate=desk_sprite_stage_ps();
    if (rate) {
        uint64_t room=completion_available_ns(d,frame_begin,NULL);
        room=room>reserve_ns ? room-reserve_ns : 0;   /* completion_fit keeps one unit */
        /* Round 11 (F3): a rest already owed has the frame's room too,
         * not the quarter completion_pay leaves it beside the hold: at
         * 200-300 ns a pixel the taskbar was shown in strips for 12-16
         * refreshes. (over_only: a playback frame, fx-uiperf round 2: a rest
         * already owed is paid by completion_pay with the frame's room.) */
        if ((!over_only && (deferred->count || d->completion_owed.count)) || frame_damage_px(d)*rate/1000ull>room) {
            completion_limit_damage(d,completion_fit(room,rate),deferred);
            if (deferred->count) d->completion_slicing=1;
            if (deferred->count && over_only) playback_debt=1;
        }
    }
    return learnt;
}
static void hold_frame_work(struct desktop *d, uint64_t frame_begin, struct desk_damage *deferred)
{
    struct desk_hold *h=&d->animation.hold;
    /* fx-anim3d round 2: this frame's reconcile is done (redraw_frame runs it
     * before): later damage over the window's frame is a change. */
    if (h->active && h->gpu_cover.w>0) h->gpu_armed=1;
    /* fx-animfluid round 2: the moving window image is no scroll of the rows
     * under it: no plan that takes RAM for the screen while it is drawn. */
    if (d->animation.active && d->animation.sprite.img) d->direct_settling=1;
    /* fx-animfluid round 2 dropped the copy of a window moved across the
     * window image of a motion (the copy reads the screen, the image is
     * drawn over every window). fx-animoff: the image's places are copy
     * occluders instead (copy_region), so the copy stays and carries only
     * pixels the screen shows of the window. */
    uint64_t released=0;   /* pixels composed with this frame anyway (a drag's release, its damage) */
    if (!h->active) return;
    if (d->copy_pending && h->at_end && d->animation.active) motion_end_now(d);
    /* fx-animsmooth: the scene staged ahead (desk_hold_adopt_prestage) leaves
     * the window out, as its close or minimise removes it in the click's turn
     * (client.c). A window still in the scene at the hold's first frame (a
     * close refused, a host test's close that keeps the window) has its box
     * staged again with the slices, as the scene now holds it. Before the
     * completion dispatch (fx-animhw2 round 6): what it adds is staged in
     * units too, never drained by the commit. */
    if (adopt_check && adopted_client>=0 && adopted_client<DESK_CLIENTS) {
        const struct desk_client *c=&d->clients[adopted_client];
        struct desk_box in;
        if (c->window && c->window_id==adopted_id && !c->minimized && desk_scene_visible(d,c) &&
            desk_intersect(desk_outer(c),h->box,&in)) {
            if (h->clean) {   /* whole rows, as hold_note does for a hold with off-screen rows */
                desk_damage_add(&h->todo,(struct desk_box){h->box.x,in.y,h->box.w,in.h},d->width,d->height);
                memset(h->clean+(in.y-h->box.y),0,(size_t)in.h);
            } else desk_damage_add(&h->todo,in,d->width,d->height);
        }
    }
    adopt_check=0;
    /* The completion invariant's single dispatch: before any interruption
     * handling below can commit, drop or release the hold. Not on a lost
     * screen (fx-animhw2 round 7: a frame that is not valid; round 8: a
     * valid frame whose scanout is not trusted, rule 6): it shows nothing
     * of the frozen scene, so the whole box is repainted with the rest of
     * that frame (the branch below), not kept back. */
    if ((h->completing || !d->animation.active) && d->frame_valid && completion_screen_lost(d)) {
        struct desk_box b=h->box;
        if (h->at_end && d->animation.client>=0 && d->animation.client<DESK_CLIENTS) d->clients[d->animation.client].zoom_end_ns=d->now_ns;
        if (h->at_end && d->animation.active) motion_end_now(d);
        completion_abandon(d,b); h->commits++;
        return;
    }
    if ((h->completing || !d->animation.active) && d->frame_valid) {
        /* With nothing owed the hold ends in this frame by its commit (a
         * present), and a drag keeps its copy as before. With rows owed
         * the copy is given up only when it meets the hold's box (round
         * 8): a window dragged elsewhere is not shown in parts for it. */
        int owed=h->finishing || h->todo.count || h->upload.count;
        if (owed && d->time_ns && completion_copy_meets(d,h->box)) {
            /* fx-animhw2 round 9 (F3): the hold gives way, not the copy,
             * when the copy can carry what the screen shows there
             * (completion_release_fits); else the round 8 rule. */
            if (!completion_release_fits(d,frame_begin)) completion_absorb_copy(d);
            else { completion_release(d); return; }
        }
        if (hold_finish_slice(d,frame_begin,deferred)) return;
        /* A hold completion owns stays its own even when a newer motion
         * (one without a hold) runs meanwhile: it is never taken for that
         * motion's hold by the playback code below. */
        if (h->completing) { completion_commit(d,deferred); return; }
    }

    if (d->copy_pending && h->at_end && d->copy_client==d->animation.client && d->frame_valid && !d->acc.mag_shown) {
        /* The held window itself moved (laid out again, placed by its
         * program): it is not on the screen, so there is nothing to copy;
         * its old and new places are composed as damage, inside the hold
         * (extended below to its new place) as the frozen image. */
        d->copy_pending=0;
        for (unsigned k=0;k<d->move_damage.count;k++) desk_damage_add(&d->damage,d->move_damage.boxes[k],d->width,d->height);
        d->move_damage.count=0;
    }
    if (d->copy_pending && !h->at_end && d->frame_valid && !d->acc.mag_shown) {
        /* fx-deskopen round 2 (lead: no 75 ms frame, no delayed drag): a
         * window dragged across a closing or minimising window's box. The
         * part of the box its old and new places cover (their bounding box,
         * growing with the drag) is released: composed live from now on, as
         * outside the box, while the rest stays frozen until the commit.
         * Only the newly released pieces are composed this frame (damage,
         * which the move's copy plan never copies from or over); the drag
         * then copies inside the released part as anywhere else. The
         * closing window leaves the screen there with the drag, as it would
         * under any window moved over it. */
        const struct ciuki_rect *c=&d->copy_rect;
        struct desk_box want=h->live, cut;
        /* The carried rectangle at both ends, and the window's outer box
         * (shadow, rounded corners: the move's own damage) at both. */
        struct desk_box ends[4]={{c->src_x,c->src_y,(int)c->width,(int)c->height},{c->dst_x,c->dst_y,(int)c->width,(int)c->height}};
        unsigned ne=2;
        if (d->copy_client>=0 && d->copy_client<DESK_CLIENTS && d->clients[d->copy_client].window) {
            struct desk_box o=desk_outer(&d->clients[d->copy_client]);
            ends[ne++]=o;
            ends[ne++]=(struct desk_box){o.x-(c->dst_x-c->src_x),o.y-(c->dst_y-c->src_y),o.w,o.h};
        }
        for (unsigned k=0;k<ne;k++) if (desk_intersect(ends[k],h->box,&cut)) want=desk_box_union(want,cut);
        if (want.w>0 && want.h>0 && (want.x!=h->live.x || want.y!=h->live.y || want.w!=h->live.w || want.h!=h->live.h)) {
            struct desk_box fresh[8];
            unsigned n=hold_frozen(h,want,fresh);   /* the pieces not released before */
            /* The dragged window's content is moved by the copy, as anywhere
             * else, when the frozen image holds it exactly (every frozen row
             * of it at its old place equals its surface: hold_proves);
             * otherwise it is composed with the rest of the released part. */
            struct desk_box cont[2];
            int carried=hold_proves(d,cont);
            h->live=want;
            if (!carried) {
                /* The window is composed at its old and new places once, as
                 * damage: its copy (whose source the screen does not hold)
                 * is dropped, as for a window whose source changed. */
                d->copy_pending=0;
                for (unsigned k=0;k<d->move_damage.count;k++) desk_damage_add(&d->damage,d->move_damage.boxes[k],d->width,d->height);
                d->move_damage.count=0;
            }
            /* fx-animhw2 round 10 (P2): what the copy really carries of the
             * content, at both ends, is all the released pieces may leave
             * out: the visible part of the window where the copy puts it
             * (copy_region, as the frame computes it) and the same pixels
             * where it takes them from (the move's own damage composes what
             * they uncover). Leaving out the whole content rectangles
             * (cont[]) also left out what a third window covers of them:
             * the copy does not carry that, the move does not compose under
             * a window above the moved one (region_uncovered), and a piece
             * released there kept the frozen picture of the minimised or
             * closed window for good (206 pixels after three 9-pixel steps
             * of a window under two others, 412 after eight). Without
             * memory for the regions nothing is left out: the pieces are
             * composed whole and the frame cuts them from its copy. */
            pixman_region32_t keep; int kept=0;
            pixman_region32_init(&keep);
            if (carried) {
                pixman_region32_t to, from, content;
                (void)copy_region(d,&to,c,d->copy_client);
                pixman_region32_init(&from);
                kept=pixman_region32_copy(&from,&to);
                if (kept) pixman_region32_translate(&from,c->src_x-c->dst_x,c->src_y-c->dst_y);
                pixman_region32_init_rect(&content,cont[1].x,cont[1].y,(unsigned)cont[1].w,(unsigned)cont[1].h);
                kept=kept && pixman_region32_intersect(&to,&to,&content);
                pixman_region32_fini(&content);
                pixman_region32_init_rect(&content,cont[0].x,cont[0].y,(unsigned)cont[0].w,(unsigned)cont[0].h);
                kept=kept && pixman_region32_intersect(&from,&from,&content);
                pixman_region32_fini(&content);
                kept=kept && pixman_region32_union(&keep,&to,&from);
                pixman_region32_fini(&to); pixman_region32_fini(&from);
            }
            for (unsigned k=0;k<n;k++) {
                released+=(uint64_t)fresh[k].w*(uint64_t)fresh[k].h;
                if (!carried || !kept) { desk_damage_add(&d->damage,fresh[k],d->width,d->height); continue; }
                pixman_region32_t r; pixman_region32_init_rect(&r,fresh[k].x,fresh[k].y,(unsigned)fresh[k].w,(unsigned)fresh[k].h);
                if (!pixman_region32_subtract(&r,&r,&keep)) {
                    pixman_region32_fini(&r); desk_damage_add(&d->damage,fresh[k],d->width,d->height); continue;
                }
                int m; const pixman_box32_t *rb=pixman_region32_rectangles(&r,&m);
                for (int j=0;j<m;j++) desk_damage_add(&d->damage,box_region(rb[j]),d->width,d->height);
                pixman_region32_fini(&r);
            }
            pixman_region32_fini(&keep);
        }
    }
    else if (d->copy_pending && d->frame_valid && !d->acc.mag_shown) {
        /* A window dragged meanwhile: the scene composed so far goes on the
         * screen now, and the dragged window's old and new places inside the
         * box are composed from the scene with this frame (damage, which the
         * move's copy plan never copies from or over). */
        struct desk_box b=h->box, cut;
        const struct ciuki_rect *c=&d->copy_rect;
        if (h->at_end && d->animation.client>=0 && d->animation.client<DESK_CLIENTS) d->clients[d->animation.client].zoom_end_ns=d->now_ns;
        if (h->at_end) motion_end_now(d);   /* fx-animfluid: the window is on the screen now, not its image */
        hold_commit(d);
        if (desk_intersect((struct desk_box){c->src_x,c->src_y,(int)c->width,(int)c->height},b,&cut)) desk_damage_add(&d->damage,cut,d->width,d->height);
        if (desk_intersect((struct desk_box){c->dst_x,c->dst_y,(int)c->width,(int)c->height},b,&cut)) desk_damage_add(&d->damage,cut,d->width,d->height);
        return;
    }
    if (d->acc.mag_shown || (d->copy_pending && h->at_end) || !d->frame_valid ||
        (h->preparing && completion_screen_lost(d))) {
        /* The magnifier reads the RAM frame, or the frame is repainted
         * whole: the box is composed from the scene with the rest of this
         * frame. fx-animhw2 round 9 (F4): so is the box of a hold still
         * preparing when the screen is lost with the frame valid (rule 6: a
         * failed engine, the end of a display lease). Its preparation cuts
         * the frozen rows out of every frame's damage, the recovery frame's
         * too, and the screen kept whatever the display showed there until
         * the motion's commit. A hold in playback repaints its frozen image
         * with that frame (below) and goes on. */
        struct desk_box b=h->box;
        if (h->at_end && d->animation.client>=0 && d->animation.client<DESK_CLIENTS) d->clients[d->animation.client].zoom_end_ns=d->now_ns;
        if (h->at_end) motion_end_now(d);   /* fx-animfluid */
        completion_abandon(d,b); h->commits++;
        return;
    }
    if (!d->animation.active) {
        if (hold_finish_slice(d,frame_begin,deferred)) return;
        completion_commit(d,deferred);
        return;
    }
    /* Geometry must be protected before any preparation return: otherwise
     * a PLACE/resize publishes the part outside the old frozen rectangle. */
    int grew=hold_extend(d);
    if (!h->active) return;
    if (grew && h->preparing) h->preparing=1;
    if (h->preparing) {
        /* The frozen window stays on screen while the scene behind it is
         * prepared, in bounded service slices. No playback frames or held
         * frames are counted here. Once playback begins, this cold work can
         * no longer consume its refreshes. */
        struct desk_box frozen[8]; unsigned n=hold_frozen(h,h->box,frozen);
        for (unsigned k=0;k<n;k++) damage_cut(d,&d->damage,frozen[k]);
        h->bands.count=0;
        /* fx-animhw2 round 10 (finding 5): the repaint that comes with the
         * motion's start outside its box (the taskbar with the new button,
         * the place the launch placeholder leaves, the title bar that loses
         * the focus: 91,484 pixels for a 640x480 window at 1280x1024) was
         * composed whole in the preparation's first frame whatever a pixel
         * costs: 27 ms at 300 ns. With a rate measured on this machine
         * (completion's own frames, kept across episodes) a frame it does
         * not fit is shared as a completing hold's is (rule 5): what fits is
         * composed, the rest is debt for the next refreshes. Without a
         * measurement nothing is kept back: the default rate is no reason
         * to show a repaint in parts. The staging slice below then
         * reserves that repaint at the same measured rate. */
        uint64_t learnt=hold_ration_outside(d,frame_begin,deferred,0,0);
        /* Device/texture preparation owns separate slices. Never add a
         * scene slice to a frame already reserved for its loader. */
        uint64_t t0=time_now(d), rate=sprite_stage_rate(h);
        /* Round 10: a hold with no staging sample of its own does not take
         * a pixel for cheaper than this machine's frames composed and
         * showed one; its own samples replace this within a slice or two. */
        if (learnt>rate && !hold_measured(h)) rate=learnt>DESK_HOLD_RATE_MAX_PS ? DESK_HOLD_RATE_MAX_PS : learnt;
        uint64_t elapsed=t0>=frame_begin ? t0-frame_begin : 0;
        /* Frozen damage was cut above. Reserve composition AND publication
         * of outside damage, measured overhead and work already spent. No
         * compulsory minimum slice may overdraw a busy frame's budget. */
        uint64_t outside_px=frame_damage_px(d);
        /* Pair measured outside cost with its area. Reusing the cold upload
         * rate forever can reserve the whole period for a cheaper CPU repaint
         * and starve preparation until the liveness escape. */
        uint64_t outside=h->outside_px && h->other_ns ? outside_px*h->other_ns/h->outside_px : outside_px*2u*rate/1000ull;
        if (outside_px*learnt/1000ull>outside) outside=outside_px*learnt/1000ull;   /* round 10: never cheaper than this machine's frames were */
        h->outside_px=outside_px;
        uint64_t other=h->other_ns>DESK_HOLD_OTHER_NS ? h->other_ns : DESK_HOLD_OTHER_NS;
        if (outside>other) other=outside;
        uint64_t reserve=elapsed+other;
        uint64_t slice=DESK_HOLD_FRAME_NS>reserve ? DESK_HOLD_FRAME_NS-reserve : 0;
        uint64_t fit=slice*1000ull/rate;
        if (!hold_measured(h) && fit>DESK_HOLD_SLICE_PX) fit=DESK_HOLD_SLICE_PX;
        if (!d->time_ns) fit=UINT64_MAX;
        h->stage_deadline_ns=t0+slice;
        if (desk_anim3d_preparing(d)) return;
        /* Source-wide work shares this frame's residual slice with scene
         * staging. Do not enter a row without time remaining, and never
         * let the first IPC DAMAGE pay for the whole reduction. */
        uint64_t source_before=h->frame_stage_ns;
        if (!sprite_half(d,h->stage_deadline_ns)) { d->direct_settling=1; return; }
        uint64_t source_work=h->frame_stage_ns-source_before;
        uint64_t reduction=time_now(d)-t0;
        if (reduction>=slice) { d->direct_settling=1; return; }
        fit=(slice-reduction)*1000ull/rate;
        if (!hold_measured(h) && fit>DESK_HOLD_SLICE_PX) fit=DESK_HOLD_SLICE_PX;
        if (!d->time_ns) fit=UINT64_MAX;
        uint64_t done=hold_stage(d,fit);
        hold_upload_pending(d,1);
        uint64_t spent=time_now(d)-t0;
        h->frame_stage_ns=spent; d->animation.stats.hold_ns+=spent>=source_work ? spent-source_work : 0;
        hold_learn(h,spent>=source_work ? spent-source_work : 0,done);
        if (!h->todo.count && !h->upload.count) {
            /* Finish invalidated parts of the saved opening underlay before
             * playback too. An immediate close then keeps its two-refresh
             * response, without staging during visible motion. */
            int behind=h->at_end && d->animation.kind==DESK_ANIM_OPEN && pre.d==d && pre.next && pre.todo.count;
            if (behind && !done && slice>spent) (void)prestage_step(d);
            /* fx-uiperf round 3: a window behind that keeps repainting (an
             * installer's progress) notes new parts every turn, so pre.todo
             * may never empty: the deskaccel row close-after-open-repaint-
             * behind waited 456 ms and then opened in one frame (late). The
             * wait for the scene behind lasts one refresh from the hold's own
             * staging; what is left then stays in pre.todo, composed ahead in
             * idle turns or taken by the close's hold with its parts to
             * compose (desk_hold_adopt_prestage). */
            uint64_t now=time_now(d);
            if (behind && !pre.behind_until) pre.behind_until=now+DESK_FRAME_NS;
            if (!behind || !pre.todo.count || !d->time_ns || now>=pre.behind_until) h->preparing=2;
        }
        d->direct_settling=1;
        return;
    }
    if (h->sprite) { sprite_hold_frame(d,released); return; }
    /* The screen keeps the frozen image there, so its rows need no present;
     * unless the display lost its contents (a lease or mode returned), or
     * the box grew this frame (band rows damaged outside the old box): then
     * the damage there is repainted, as the frozen image, with the rest. */
    if (d->scanout_valid && !grew) {
        struct desk_box frozen[8];
        unsigned n=hold_frozen(h,h->box,frozen);   /* a released part is composed with the frame */
        for (unsigned k=0;k<n;k++) damage_cut(d,&d->damage,frozen[k]);
        /* fx-uiperf round 2 (D1): a motion stages its scene in its playback
         * frames now, which the preparation's frames did before. A repaint
         * outside its box that does not fit the frame by itself (the
         * taskbar's new button, the title bar losing the focus, at this
         * machine's rate) is shared with the next refreshes as the
         * preparation shared it; the image's places (the bands) follow. */
        if (h->playback_staged) {
            /* The image this frame draws comes after, beyond
             * DESK_HOLD_OTHER_NS: its new place at the image frames' measured
             * rate a pixel (composition and present: sprite_frame_rate_ps),
             * the rest of its old place (the frozen scene copied back) at a
             * quarter of it. A 120x600 strip repainted every refresh beside
             * a 760x520 open took 20-23 ms frames at 32 bpp with the image
             * left out of the room (deskaccel_test.c animhw2
             * repainting-files-open); priced whole at the image rate, the
             * strip kept one unit a frame and its debt took a 17 ms frame at
             * the end (u13anim, 16 bpp). */
            uint64_t img=0, now=0;
            for (unsigned i=0;i<h->bands.count;i++) img+=(uint64_t)h->bands.boxes[i].w*(uint64_t)h->bands.boxes[i].h;
            struct desk_box ab=d->animation.box, on;
            if (d->animation.active && desk_intersect(ab,(struct desk_box){0,0,(int32_t)d->width,(int32_t)d->height},&on)) now=(uint64_t)on.w*(uint64_t)on.h;
            if (now>img) now=img;
            uint64_t rate=sprite_frame_rate_ps(d);
            (void)hold_ration_outside(d,frame_begin,deferred,1,(now*rate+(img-now)*rate/4u)/1000ull);
        }
    }
    struct desk_damage bands=h->bands; h->bands.count=0;
    hold_owner=NULL;   /* the band rows are no change of the scene after the hold */
    h->mute=1;
    for (unsigned i=0;i<bands.count;i++) desk_damage_add(&d->damage,bands.boxes[i],d->width,d->height);
    h->mute=0;
    hold_owner=d;
    /* Queue an opening GPU image before spending CPU time on late scene
     * damage, just as for a closing GPU image. Otherwise a 12 ms slice can
     * delay a 16 ms device completion into the following refresh. The same
     * bounded slice runs after submission in sprite_stage_after. */
    if (h->gpu_cover.w>0 && desk_anim3d_owned(d,NULL)) { d->direct_settling=1; return; }
    /* A close or minimise whose scene behind is composed: this frame only
     * presents it (the commit never shares a frame with a slice). */
    if (!h->at_end && !h->todo.count) { hold_commit(d); return; }
    uint64_t left=hold_todo_charge(d);   /* fx-hostred: a deferred prefill's copy at its share */
    uint64_t frames=DESK_HOLD_ASAP_FRAMES;
    if (h->at_end) {
        uint64_t age=d->now_ns>d->animation.started ? d->now_ns-d->animation.started : 0;
        uint64_t rest=d->animation.duration>age ? d->animation.duration-age : 0;
        frames=rest/DESK_FRAME_NS;   /* the last refresh is the commit's */
        if (frames<1) frames=1;
    }
    uint64_t budget=(left+frames-1)/frames;
    if (!h->at_end) budget=((uint64_t)h->box.w*(uint64_t)h->box.h+frames-1)/frames;   /* a fixed share of the box */
    /* fx-deskopen round 2: while a window is dragged the slices are halved
     * (the drag's own frame comes first; the close still ends within its
     * zoom), and a frame that released part of the box composes that instead. */
    if (!h->at_end && (d->copy_pending || d->drag>=0 || h->live.w>0)) {
        budget/=2;
        /* The frame's own composition comes first: a drag frame that
         * recomposes the window (its copy cancelled by a band over it)
         * composes no slice. */
        uint64_t own=released;
        for (unsigned i=0;i<d->damage.count;i++) own+=(uint64_t)d->damage.boxes[i].w*(uint64_t)d->damage.boxes[i].h;
        for (unsigned i=0;i<d->move_damage.count;i++) own+=(uint64_t)d->move_damage.boxes[i].w*(uint64_t)d->move_damage.boxes[i].h;
        budget=budget>own ? budget-own : 0;
    }
    /* At least a minimal slice; none in the frame that released part of the
     * box (composed instead). */
    if (budget<DESK_HOLD_SLICE_PX) budget=released ? 0 : DESK_HOLD_SLICE_PX;
    if (!h->at_end) {
        /* A close or minimise is composed one refresh before its zoom ends
         * (the commit then has a frame of its own, never a remainder). */
        uint64_t age=d->now_ns>d->animation.started ? d->now_ns-d->animation.started : 0;
        uint64_t rest=d->animation.duration>age ? d->animation.duration-age : 0;
        uint64_t frames_left=rest/DESK_FRAME_NS;
        frames_left=frames_left>1 ? frames_left-1 : 1;
        uint64_t need=(left+frames_left-1)/frames_left;
        if (need>budget) budget=need;
    }
    /* fx-animhw: never more than fits in this refresh (hold_fit); a zoom
     * whose slices fall behind waits at its end for them. */
    uint64_t fit=hold_fit(d);
    if (budget>fit) budget=fit;
    if (!budget && !released) budget=1;
    uint64_t t0=time_now(d);
    h->stage_deadline_ns=t0+budget*hold_rate(h)/1000ull;
    uint64_t done=hold_stage(d,budget);
    hold_upload_pending(d,1);
    uint64_t spent=time_now(d)-t0;
    h->frame_stage_ns=spent; d->animation.stats.hold_ns+=spent;
    hold_learn(h,spent,done);
    hold_playback_reduce(d);   /* fx-uiperf round 2 */
    /* RAM is not the scene inside the box: no direct or scroll plan. */
    if (h->active) d->direct_settling=1;
}
/* ---- fx-animfluid round 2, item 1: the desktop rises out of LOGON's screen.
 * LOGON_UI's screen changes dissolve with an 8 px rise (docs/design/
 * window-animations.md section 11); its last frame stays on the screen when
 * the console goes to the session (src/kernel/proc/grants.c
 * grants_console_activate paints nothing: the neutral black frame belongs to
 * a concealment only). The desktop's first frame after that was composed while
 * concealed; instead of one cut it is presented in strips that rise from the
 * bottom of the screen over DESK_REVEAL_NS (smoothstep: the first and last
 * strips thin, the widest a refresh under 90,000 pixels at 1024x768), one strip
 * a refresh, the rows above the strip still LOGON's. No row is composed twice
 * and nothing is read from the screen meanwhile (no engine move or scroll
 * plan: scanout_valid stays 0 until the last strip). Animations off (Effects,
 * Safe Mode): one frame, as before. */
static void reveal_restore(struct desktop *d)
{
    struct desk_reveal *r=&d->reveal;
    struct desktop *owner=hold_owner; hold_owner=NULL;
    for (unsigned i=0;i<r->withheld.count;i++) desk_damage_add(&d->damage,r->withheld.boxes[i],d->width,d->height);
    for (unsigned i=0;i<r->withheld_present.count;i++) desk_damage_add(&d->present_damage,r->withheld_present.boxes[i],d->width,d->height);
    hold_owner=owner;
    r->withheld.count=r->withheld_present.count=0;
}
/* armed 2: the lock or secure screen this desktop asked for has not
 * concealed it yet (its frames still reach the screen); the first refused
 * frame makes it 1. Not concealed within DESK_REVEAL_ARM_NS: disarmed. */
#define DESK_REVEAL_ARM_NS 5000000000ull
void desk_reveal_arm(struct desktop *d)
{
    if (!desk_animations_enabled(d)) return;
    struct desk_reveal *r=&d->reveal;
    if (r->withheld.count || r->withheld_present.count) reveal_restore(d);
    int precomposed=r->precomposed;
    *r=(struct desk_reveal){.armed=2,.start_ns=d->now_ns,.precomposed=precomposed};
}
/* fx-animfluid round 5 (lead decision 2026-11-22, trial boot 57: "[desktop] reveal
 * frames=3 ms=249 frame_max_us=137000"). A LOGON session's desktop never composed
 * while concealed: its frames stop at desk_pointer_sync (the kernel suspends the input
 * grant of a hidden console: EBUSY), so the first frame after the activation composed
 * the whole scene for the first time (render cache, glyphs and icons cold, the frame's
 * pages first touched), and the activation's RESYNC (input.c) and the pointer resync
 * invalidated the RAM frame anyway. The reveal also never armed after a lock: armed 2
 * becomes 1 only in reveal_end, which a refused sync never reached. Now every frame
 * refused while concealed arms the reveal and composes its damage into the RAM frame
 * (the kernel allows the queries a concealed session needs to compose, grants.c
 * grant_query_check); the activation then presents that frame (present_damage), each
 * strip a row present of RAM the scene already holds. The pointer is drawn by the
 * first frame shown (its save-under is taken then). */
int desk_reveal_presentable(const struct desktop *d)
{ return d->reveal.precomposed && d->frame_valid && d->pixels; }
int desk_reveal_concealed(struct desktop *d)
{
    struct desk_reveal *r=&d->reveal;
    if (r->armed<0) r->armed=desk_animations_enabled(d) ? 1 : 0;   /* a LOGON session's first frames */
    if (r->armed==2) { r->armed=1; r->start_ns=0; }                 /* the lock or secure screen concealed it now */
    if (r->armed==1) r->refused++;
    if (r->withheld.count || r->withheld_present.count) reveal_restore(d);
    if (!d->pixels || d->system_paint || (d->v3_lease_state && !d->v3_lease_composed) || d->display_recovery_state || d->saver_active ||
        d->animation.active || d->animation.hold.active) return 0;
    uint64_t begin=d->time_ns ? time_now(d) : d->now_ns;
    if (d->copy_pending || d->move_damage.count) {   /* a planned screen copy: compose it from RAM instead */
        d->copy_pending=0; d->move_damage.count=0;
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    }
    if (d->cursor_valid) {   /* the software pointer leaves the RAM frame; the first frame shown draws it */
        desk_damage_add(&d->damage,d->cursor_box,d->width,d->height);
        d->cursor_valid=0; d->cursor_dirty=1;
    }
    render_cache_prepare(d);
    if (!d->frame_valid) desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    if (d->damage.count) {
        pixman_region32_t region; region_load(d,&region,&d->damage);
        uint64_t px=d->frame_stats.scene_px;
        (void)region_each(d,&region,NULL,0);
        pixman_region32_fini(&region);
        r->precompose_px+=d->frame_stats.scene_px-px;
        struct desktop *owner=hold_owner; hold_owner=NULL;
        for (unsigned i=0;i<d->damage.count;i++) desk_damage_add(&d->present_damage,d->damage.boxes[i],d->width,d->height);
        hold_owner=owner;
        d->damage.count=0;
        d->frame_valid=1; r->precomposed=1;
        uint64_t end=d->time_ns ? time_now(d) : d->now_ns;
        r->precompose_ns+=end>begin ? end-begin : 0;
    }
    d->scanout_valid=0;
    return desk_reveal_presentable(d);
}
static void reveal_begin(struct desktop *d)
{
    struct desk_reveal *r=&d->reveal;
    if (r->withheld.count || r->withheld_present.count) reveal_restore(d);
    if (r->armed<0) r->armed=desk_animations_enabled(d) ? 1 : 0;   /* a LOGON session's first frames */
    if (r->armed==2 && d->now_ns>r->start_ns+DESK_REVEAL_ARM_NS) r->armed=0;
    if (r->armed!=1) return;
    if (d->saver_active || (d->v3_lease_state && !d->v3_lease_composed) || d->display_recovery_state) { r->armed=0; return; }
    uint64_t now=d->time_ns ? time_now(d) : d->now_ns;
    uint64_t age=r->start_ns && now>r->start_ns ? now-r->start_ns : 0;
    /* This frame shows the strip of the next refresh (the first one a step in). */
    uint64_t t=(age+DESK_FRAME_NS)*4096u/DESK_REVEAL_NS;
    int64_t e=reveal_ease(t>4096 ? 4096 : (int64_t)t);
    int top=(int)((int64_t)d->height-(int64_t)d->height*e/4096);
    if (top<0) top=0;
    r->top=top;
    if (top<=0) return;
    struct desk_box above={0,0,(int32_t)d->width,top}, part;
    struct desktop *owner=hold_owner; hold_owner=NULL;
    for (unsigned i=0;i<d->damage.count;i++)
        if (desk_intersect(d->damage.boxes[i],above,&part)) desk_damage_add(&r->withheld,part,d->width,d->height);
    damage_cut(d,&d->damage,above);
    /* fx-animfluid round 5: the precomposed frame above the strip waits too (presented, not composed, later). */
    for (unsigned i=0;i<d->present_damage.count;i++)
        if (desk_intersect(d->present_damage.boxes[i],above,&part)) desk_damage_add(&r->withheld_present,part,d->width,d->height);
    damage_cut(d,&d->present_damage,above);
    hold_owner=owner;
    /* Nothing reads the screen while part of it is LOGON's. */
    if (d->copy_pending) {
        d->copy_pending=0;
        for (unsigned k=0;k<d->move_damage.count;k++) desk_damage_add(&d->damage,d->move_damage.boxes[k],d->width,d->height);
        d->move_damage.count=0;
    }
    d->direct_settling=1;
}
/* fx-animfluid round 5: present damage added after reveal_begin (the software
 * pointer's old and new boxes) above the strip is presented by its strip, not now:
 * there the screen still shows LOGON's frame, its own pointer included. */
static void reveal_clip(struct desktop *d)
{
    struct desk_reveal *r=&d->reveal;
    if (r->armed!=1 || r->top<=0 || !d->present_damage.count) return;
    struct desk_box above={0,0,(int32_t)d->width,r->top}, part;
    struct desktop *owner=hold_owner; hold_owner=NULL;
    for (unsigned i=0;i<d->present_damage.count;i++)
        if (desk_intersect(d->present_damage.boxes[i],above,&part)) desk_damage_add(&r->withheld_present,part,d->width,d->height);
    damage_cut(d,&d->present_damage,above);
    hold_owner=owner;
}
static void reveal_end(struct desktop *d, uint64_t begin, uint64_t end, int presented)
{
    struct desk_reveal *r=&d->reveal;
    if (!d->time_ns) begin=end=d->now_ns;   /* host models without a clock: the turn's time */
    if (r->armed==2 && !presented) { r->armed=1; r->start_ns=0; }   /* concealed now */
    if (r->armed!=1) {
        if (r->withheld.count || r->withheld_present.count) reveal_restore(d);
        if (presented) {
            r->precomposed=0;   /* animations off: the frame shown was the whole precomposed one */
            desk_accel_timing_due(d);
        }
        return;
    }
    if (!presented) { r->refused++; reveal_restore(d); return; }   /* still concealed: the reveal starts with the first frame shown */
    if (!r->start_ns) r->start_ns=begin;
    else if (begin>r->last_ns && begin-r->last_ns>r->interval_max_ns) r->interval_max_ns=begin-r->last_ns;
    r->frames++; r->last_ns=begin; r->end_ns=end;
    if (end-begin>r->frame_max_ns) r->frame_max_ns=end-begin;
    if (r->top>0 || r->withheld.count || r->withheld_present.count) { d->scanout_valid=0; reveal_restore(d); return; }
    r->armed=0; r->ready=1; r->precomposed=0;   /* the last strip: the whole frame is the desktop's */
    desk_accel_timing_due(d);   /* the refresh, deferred over the reveal */
}
int desk_reveal_line(struct desktop *d, char *line, size_t size)
{
    struct desk_reveal *r=&d->reveal;
    if (!r->ready) return 0;
    r->ready=0;
    uint64_t ms=r->end_ns>r->start_ns ? (r->end_ns-r->start_ns)/1000000ull : 0;
    /* fx-animfluid round 5: precomposed_px/precompose_ms: what the frames refused while
     * concealed composed (the RAM frame the reveal presents), 0 when nothing was. */
    int n=snprintf(line,size,"[desktop] reveal frames=%llu ms=%llu frame_max_us=%llu interval_max_us=%llu refused=%llu screen=%ux%u precomposed_px=%llu precompose_ms=%llu\n",
        (unsigned long long)r->frames,(unsigned long long)ms,(unsigned long long)(r->frame_max_ns/1000),
        (unsigned long long)(r->interval_max_ns/1000),(unsigned long long)r->refused,d->width,d->height,
        (unsigned long long)r->precompose_px,(unsigned long long)(r->precompose_ns/1000000ull));
    r->precompose_px=r->precompose_ns=0;
    return n>0 && (size_t)n<size ? n : 0;
}
static int redraw_frame(struct desktop *d);
static void frame_outcome(struct desktop *, int result, int error);
/* ---- fx-gldemo2: another claim holds the engine ----
 * T23 upd12q boot 70: Graphics Demo's windowed cube ran on the Savage's Mesa
 * path; between its requests its claim stayed parked (fbdev accel_inflight,
 * savage3d.c SAVAGE3D_MESA_HOLD_US re-armed by every frame's controls, and no
 * swap copy gave it back while the window's region had no published box).
 * Every engine request and batch of the desktop was refused (EBUSY), each
 * refusal became a whole-screen recovery frame, and the pointer's moves were
 * refused too: the desktop and the pointer froze while the cube spun. The
 * kernel's OFFSCREEN answer (vram_query, every frame) says so before the
 * frame draws: such a frame composes and presents its damage with the CPU
 * (restore_cpu_frame), which the kernel lets through the parked claim
 * (fbdev.c present_begin_cpu, grants.c grant_present), and moves the
 * hardware pointer, whose registers the claim does not own (fbdev.c
 * render3d_claim_parked). Windows 98's display minidrivers draw with the DIB
 * engine "on-screen operations that do not pass to the adapter for hardware
 * acceleration" (Resource Kit, chapter 24). A record every 2 s at most while
 * it happens: busy runs, CPU frames, refusals met inside a frame. */
#define DESK_BUSY_RECORD_NS 2000000000ull
static int frame_engine_allowed;   /* fx-picfreeze round 3 (with engine_recover, below) */
static void engine_busy_frame(struct desktop *d, int busy, uint64_t now)
{
    d->engine_busy=busy;
    if (busy) {
        /* The one CPU frame path (restore_cpu_frame, as fx-picfreeze's quiet
         * window). The engine does not serve this frame, so its success does
         * not end a run of refused engine frames (engine_streak). */
        d->restore_cpu_frame=1; d->busy_frames++; frame_engine_allowed=0;
        if (!d->busy_since_ns) { d->busy_since_ns=now ? now : 1; d->busy_runs++; }
    } else d->busy_since_ns=0;
    if (!d->busy_logged_ns || now<d->busy_logged_ns) { d->busy_logged_ns=now; return; }
    if (now-d->busy_logged_ns<DESK_BUSY_RECORD_NS) return;
    if (d->busy_frames || d->busy_refusals)
        fprintf(stderr,"[desktop] engine-busy window_ms=%llu runs=%u cpu_frames=%u refusals=%u busy=%d\n",
                (unsigned long long)((now-d->busy_logged_ns)/1000000ull),d->busy_runs,d->busy_frames,d->busy_refusals,busy);
    d->busy_frames=d->busy_refusals=d->busy_runs=0; d->busy_logged_ns=now;
}
int desk_redraw(struct desktop *d)
{
    d->present_error=0;   /* fx-picfreeze: this frame's own refusal, if any */
    /* fx-picfreeze round 3: POSIX, "No function ... shall set errno to 0"
     * (XSH errno): a frame refused by a call that answers -errno (the
     * engine's) read the errno an earlier, unrelated call had left: upd12q
     * logged `present failed (errno=9)` three times while no present was
     * refused (no present-recover record). The frame's record starts clean.
     * fx-gldemo2: so does the frame's engine answer (engine_note), which a
     * cache upload between frames may have set; the frame's error below is
     * its own present refusal, then its own engine refusal, then errno. */
    errno=0;
    d->engine_error=0; d->engine_op=d->engine_record=0;
    struct painter_walk walk={0};
    struct painter_walk *previous=painter; painter=&walk;
    int r=redraw_frame(d);
    painter=previous;
    int error=errno;
    if (r<0) error=d->present_error ? d->present_error : d->engine_error ? d->engine_error : error ? error : EIO;
    pointer_track_state(d);
    DESK_TEXT_AUDIT_CANVAS(d->pixels,(int)d->width,(int)d->height);
    frame_outcome(d,r,error);
    errno=r<0 ? d->frame_error : error;   /* the frame's own error (desktop.c records it) */
    return r;
}
/* ---- fx-picfreeze: a present refused for good, and the display watchdog ----
 * upd12o (T23 boot 63, about four hours after a day of games, installers and
 * lease revokes): opening the Pictures folder logged `desktop: present failed
 * (errno=9)` and then `stall stage=idle ... display=refused` every 500 ms for
 * as long as the log ran. Every later frame composed the whole screen (16
 * frames per 2 s sample, scene_px 12,582,912 = 16 x 1024 x 768), its display
 * grant still answered the frame's query (redraw_frame's display_info), and
 * its CPU present failed at once with EBADF: the kernel's answer when the
 * surface descriptor is no longer a surface description of this process
 * (syscalls_desktop.c CIUKI_SYS_PRESENT). The desktop's own output surface
 * descriptor had stopped naming its surface, and nothing re-created it: the
 * refused-frame wait (fx-fsload) retried the same descriptor for ever.
 *
 * DirectDraw's model for a lost surface is to restore it and draw its
 * contents again (IDirectDrawSurface7::Restore: "Surfaces can be lost because
 * the mode of the graphics adapter was changed or because an application
 * received exclusive access to the graphics adapter"; Restore "does not
 * reload any bitmaps that might have existed in the surface"), and after a
 * display change every window is repainted (WM_DISPLAYCHANGE is "sent to all
 * windows when the display resolution has changed"; InvalidateRect(NULL)
 * "invalidates and redraws all windows"). The desktop does the same: a hard
 * present error (not EBUSY/EINTR/EAGAIN) checks the grant and the output
 * surface; a lost output surface is re-created from the RAM frame's pixels
 * (the mapping outlives its descriptor) and the whole screen is composed and
 * presented again; the old number is never closed (it is no longer this
 * desktop's). A display that keeps refusing for DESK_DISPLAY_WATCHDOG_NS while
 * its grant still answers (no other owner, no concealment) is recovered by
 * desk_display_watchdog: the same check, then the page-flip, engine and
 * frame state reset to a full CPU frame. Each step leaves one record. */
static int present_soft(int error) { return error==EBUSY || error==EINTR || error==EAGAIN; }
/* The output surface again, with the pixels the RAM frame holds now.
 * 1 re-created, <0 the error (the old surface stays in use). */
static int output_recreate(struct desktop *d)
{
    if (!d->output_create || !d->pixels || hold_staging) return -ENOSYS;
    int fd=d->output_create(d->width,d->height,CIUKI_SURFACE_XRGB8888);
    if (fd<0) return -(errno ? errno : ENOMEM);
    struct ciuki_surface_info info={.size=sizeof(info)};
    size_t bytes=(size_t)d->width*d->height*4u;
    uint32_t *pixels=d->ops.info(fd,&info) || info.width!=d->width || info.height!=d->height ? MAP_FAILED :
        d->ops.map(fd,PROT_READ|PROT_WRITE);
    if (!pixels || pixels==MAP_FAILED) { int e=errno ? errno : ENOMEM; d->ops.close(fd); return -e; }
    memcpy(pixels,d->pixels,bytes);
    (void)d->ops.unmap(d->pixels,(bytes+CIUKI_PAGE_SIZE-1)&~(size_t)(CIUKI_PAGE_SIZE-1));
    /* fx-picfreeze round 2 (fd_guard.c): the old number is not this
     * desktop's any more (another object may hold it): its protection goes. */
    /* fx-picfreeze round 3: called directly; this file always defines the
     * hooks (the weak fallbacks above, 11635e6d1), so GCC's -Waddress refused
     * the old null checks (test_desktop.py harnesses built with cc). */
    desk_fd_unguard(d->output);
    d->pixels=pixels; d->output=fd;
    desk_fd_guard(fd,DESK_FD_OUTPUT);
    return 1;
}
/* The next frame is a whole CPU frame on page 0 from a recomposed RAM frame. */
static void display_repaint(struct desktop *d)
{
    if (d->flip_front || d->flip_frame) flip_reset(d);
    else flip_behind_all(d);
    d->frame_valid=0; d->scanout_valid=0; d->cursor_valid=0; d->cursor_dirty=1;
    d->restore_cpu_frame=1; d->copy_pending=0; d->move_damage.count=0; d->direct_stale.count=0;
    desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    d->refused_frames=0; d->next_frame_ns=0;
}
/* The grant (0, or why its query was refused) and the output surface (0,
 * or why it is not this desktop's full-screen surface any more).
 * Production supplies info; isolated host painters may omit it. Return 0
 * when the output cannot be checked: neither recovery path may act on it. */
static int present_check(struct desktop *d, int *display, int *output)
{
    *display=0;
    *output=ENOSYS;
    if (!d->ops.info) return 0;
    struct ciuki_framebuffer_info fb={.size=sizeof(fb)};
    if (d->display_info && d->display_info(d->display,&fb)) *display=errno ? errno : EIO;
    else if (d->display_info && (fb.width!=d->width || fb.height!=d->height)) *display=EAGAIN;   /* a mode change: display_poll */
    struct ciuki_surface_info info={.size=sizeof(info)};
    if (d->ops.info(d->output,&info)) *output=errno ? errno : EBADF;
    else *output=info.width!=d->width || info.height!=d->height || info.format!=CIUKI_SURFACE_XRGB8888 ? ESTALE : 0;
    return 1;
}
static int recover_line(char *line, size_t size, const char *what, int error, int display, int output, const char *action,
                        const struct desktop *d, uint64_t refused_ms)
{
    if (!line || !size) return 0;
    int n=snprintf(line,size,"[desktop] %s error=%d display=%d output=%d action=%s fd=%d refused_ms=%llu recreated=%u failures=%u watchdog=%u\n",
                   what,error,display,output,action,d->output,(unsigned long long)refused_ms,d->output_recreated,d->recover_failures,d->watchdog_runs);
    if (n<0 || (size_t)n>=size) { line[0]=0; return 0; }
    return n;
}
int desk_present_recover(struct desktop *d, int error, uint64_t now, char *line, size_t size)
{
    if (line && size) line[0]=0;
    if (!error || present_soft(error) || (d->v3_lease_state && !d->v3_lease_composed)) return 0;
    if (d->probe_ns && now<d->probe_ns) return 0;
    d->probe_ns=now+DESK_PRESENT_PROBE_NS;
    int display, output, result=0;
    int checked=present_check(d,&display,&output);
    const char *action="checked";
    if (!checked) action="unavailable";
    else if (display==EBUSY || display==EAGAIN) action="owned";   /* another owner or a mode change: their own paths */
    else if (output) {
        result=output_recreate(d);
        action=result>0 ? "recreated" : "recreate-failed";
    } else if (display) action="grant";   /* the grant itself is refused: kept, retried at the refused cadence */
    if (result>0) { d->output_recreated++; display_repaint(d); }
    else if (result<0) { d->recover_failures++; d->probe_ns=now+4u*DESK_PRESENT_PROBE_NS; }   /* no memory for it: once a second */
    uint64_t refused_ms=d->failing_since_ns && now>d->failing_since_ns ? (now-d->failing_since_ns)/1000000ull : 0;
    /* One record per run of refused frames, every re-creation, and failed
     * re-creations 1, 2, 4, 8... of the session. */
    if (result>0 || !d->recover_logged || (result<0 && !(d->recover_failures&(d->recover_failures-1))))
        recover_line(line,size,"present-recover",error,display,output,action,d,refused_ms);
    d->recover_logged=1;
    return result;
}
int desk_display_watchdog(struct desktop *d, uint64_t now, char *line, size_t size)
{
    if (line && size) line[0]=0;
    if (!d->failing_since_ns || !desk_display_refused(d) || (d->v3_lease_state && !d->v3_lease_composed) || present_soft(d->frame_error)) return 0;
    if (now<d->failing_since_ns+DESK_DISPLAY_WATCHDOG_NS || (d->watchdog_ns && now<d->watchdog_ns)) return 0;
    d->watchdog_ns=now+DESK_DISPLAY_WATCHDOG_NS;
    int display, output, result=0;
    if (!present_check(d,&display,&output)) {
        if (!d->recover_logged)
            recover_line(line,size,"display-watchdog",d->frame_error,display,output,"unavailable",d,(now-d->failing_since_ns)/1000000ull);
        d->recover_logged=1;
        return 0;
    }
    const char *action;
    if (display==EBUSY || display==EAGAIN) action="owned";
    else if (display) action="grant";
    else {
        d->watchdog_runs++;
        if (output) {
            result=output_recreate(d);
            if (result>0) d->output_recreated++; else d->recover_failures++;
        }
        /* The output is this desktop's (or new): what refuses is the frame's
         * own state (a page flip, the engine): back to a full CPU frame on
         * page 0 with the engine's capabilities learnt again. */
        display_repaint(d);
        desk_accel_reset(d,d->accel_generation);
        d->restore_cpu_frame=1;
        action=output ? (result>0 ? "recreated" : "recreate-failed") : "reset";
    }
    recover_line(line,size,"display-watchdog",d->frame_error,display,output,action,d,(now-d->failing_since_ns)/1000000ull);
    return !strcmp(action,"owned") || !strcmp(action,"grant") ? 0 : 1;
}
/* ---- fx-picfreeze round 3: a refused engine frame ----
 * upd12q (T23 boot 70): three stalls in a few minutes, each `desktop:
 * present failed (errno=9)` then `display-watchdog error=9 display=0
 * output=0 action=reset` 3 s later, and no `present-recover` record: no
 * CIUKI_SYS_PRESENT was refused (present_call would have recorded its
 * EBADF), the display grant and the output surface answered. The frames
 * failed in the engine path (the first two after a lazy engine move and a
 * page flip while dragging a Files window; the third right after a GL
 * demo's `[3d] runtime state=reserve`, whose claim makes the kernel refuse
 * batches with EBUSY, fbdev.c fbdev_batch_video_target/batch_begin), whose
 * requests answer -errno and leave errno alone (errno=9 was an earlier
 * call's). engine_failed damaged the whole screen and returned, and the next
 * frame took the same engine path again: refused again, every frame, until
 * the watchdog's reset (upd12o/upd12p had no watchdog: frozen for good).
 * Every refused engine frame now ends here: one record naming the refused
 * request and its real error, CPU frames from the RAM frame for a quiet
 * window (DESK_ENGINE_QUIET_NS, doubled for each consecutive refusal up to
 * DESK_ENGINE_QUIET_MAX_NS, back to the engine after it), and for a hard
 * error (not EBUSY/EAGAIN/EINTR: the engine may have drawn part of a batch,
 * its caches or pages may be stale) at once what the watchdog did after
 * 3 s: display_repaint and desk_accel_reset (caches, pages, cursor and
 * capabilities learnt again). Windows 9x's GDI repaints from the
 * application's own image after a refused DirectDraw blit in the same way:
 * the blit is the accelerator's, the window's contents are the program's. */
static const char *engine_op_name(uint32_t op)
{
    switch (op) {
    case DESK_ENGINE_OP_BATCH: return "batch";
    case CIUKI_ACCEL_COPY: return "copy";
    case CIUKI_ACCEL_COPY_MARK: return "copy-mark";
    case CIUKI_ACCEL_WAIT_MARKER: return "wait-marker";
    case CIUKI_ACCEL_FILL: return "fill";
    case CIUKI_ACCEL_WRITE: return "write";
    case CIUKI_ACCEL_FLIP: return "flip";
    case CIUKI_ACCEL_CURSOR_SET: case CIUKI_ACCEL_CURSOR_MOVE: case CIUKI_ACCEL_CURSOR_SHOW: return "cursor";
    case 0: return "none";
    default: return "other";
    }
}
/* frame_engine_allowed (declared above engine_busy_frame): this frame started
 * with the engine path open (no quiet window, no other claim holding it). */
static void engine_recover(struct desktop *d, int result, uint64_t now)
{
    int error=d->engine_error ? d->engine_error : EIO;
    if (d->engine_streak<16) d->engine_streak++;
    /* EAGAIN is never a moment's refusal: the kernel answers it for a stale
     * cache epoch or display generation (fbdev.c batch_begin, the COPY and
     * WRITE requests) and for a record the driver no longer takes natively
     * over the cached rows, whose replay meets the unmapped video target
     * (batch.c display_batch_execute; Savage owner.c command_target after
     * savage2d_cache_transfer gave the rows back from a 3D owner). The caches
     * are learnt again at the first one, as for a hard error: the re-upload
     * through CIUKI_ACCEL_WRITE proves the rows again (fbdev.c verify_writes),
     * as X.Org's EXA swaps its off-screen pixmaps back in after the frame
     * buffer is given back (xorg-server exa/exa_offscreen.c
     * ExaOffscreenSwapIn, exa.c exaEnableDisableFBAccess). upd13c: waiting
     * for three in a row never ended on the trial machine (boot 106, after
     * Half-Life): served frames came between the refusals, engine_streak went
     * back to 0 each time and every drag stayed a CPU frame. EBUSY (another
     * process's 3D claim) and EINTR are a moment's refusal. */
    int hard=!accel_retry(-error) || error==EAGAIN;
    uint64_t quiet=DESK_ENGINE_QUIET_NS<<(d->engine_streak-1);
    if (quiet>DESK_ENGINE_QUIET_MAX_NS) quiet=DESK_ENGINE_QUIET_MAX_NS;
    d->restore_cpu_frame=1;   /* the next frame, whatever the clock says */
    d->engine_recovered++;
    const char *action=result>=0 ? "cpu" : "cpu-frame";
    if (hard) {
        /* The watchdog's reset (desk_display_watchdog), now: page 0 and a
         * whole CPU frame from a recomposed RAM frame, the engine's state
         * learnt again. Nothing is closed: no descriptor is involved. */
        display_repaint(d);
        if (d->accel) desk_accel_reset(d,d->accel_generation);
        d->restore_cpu_frame=1; d->engine_resets++; action="reset";
    }
    d->engine_quiet_ns=(now ? now : 1)+quiet;   /* after desk_accel_reset, which ends any window */
    d->engine_frame_failed=result<0;
    /* First of a run, then 2, 4, 8... of the session's recoveries. */
    if (d->engine_streak==1 || !(d->engine_recovered&(d->engine_recovered-1)))
        fprintf(stderr,"[desktop] engine-recover op=%s record=%u error=%d frame=%s action=%s quiet_ms=%llu streak=%u count=%u resets=%u\n",
                engine_op_name(d->engine_op),d->engine_record,error,result>=0 ? "completed" : "refused",action,
                (unsigned long long)(quiet/1000000ull),d->engine_streak,d->engine_recovered,d->engine_resets);
}
/* After every frame: a completed (or not owed) frame ends the run; a refused
 * one starts it and a hard present error is checked at once. */
static void frame_outcome(struct desktop *d, int result, int error)
{
    uint64_t now=time_now(d);
    int engine_error=0;
    d->engine_frame_failed=0;
    if (d->engine_refused) {
        engine_error=d->engine_error ? d->engine_error : EIO;
        engine_recover(d,result,now);
    } else if (result>=0 && frame_engine_allowed) d->engine_streak=0;   /* the engine served a whole frame */
    d->engine_refused=0; d->engine_error=0; d->engine_op=d->engine_record=0;
    if (result>=0) {
        d->failing_since_ns=0; d->frame_error=0; d->recover_logged=0; d->watchdog_ns=0;
        return;
    }
    d->frame_error=d->present_error ? d->present_error : engine_error ? engine_error : error ? error : EIO;
    if (!d->failing_since_ns) d->failing_since_ns=now ? now : 1;
    if (d->present_error && !present_soft(d->present_error)) {
        char line[256];
        int r=desk_present_recover(d,d->present_error,now,line,sizeof(line));
        /* One console record: the stream's own fprintf, the line up to its
         * newline and one newline (fx-acc1 record format; fx-accdos). */
        if (line[0]) fprintf(stderr,"%.*s\n",(int)strcspn(line,"\n"),line);
        (void)r;
    }
}
/* fx-scperf round 3: the frame a lease turn no longer runs (desktop.c skips
 * the frame stage while the screen is leased). desk_redraw composed nothing
 * then (redraw_frame returns 0 under a lease) and its outcome was a success:
 * this keeps that outcome (no failing display carried through the lease)
 * without the pointer work the turn's desk_lease_pointer_turn already does. */
void desk_lease_frame_skipped(struct desktop *d)
{
    frame_engine_allowed=0;
    d->present_error=0;
    d->engine_error=0; d->engine_op=d->engine_record=0;
    frame_outcome(d,0,0);
}
/* fx-hlblack3: what the desktop's frames did while it composed a paused
 * lease (desk_v3_present_update), one record when the composition ends.
 * Trial upd13f and upd13g have "[desktop] turn-cost ... frames=0" for every
 * such composition (six of them, about 2 s each) and nothing that says at
 * which step the frame stopped: every step below returns without a record.
 * turns: frame attempts; then how many ended at each step (the display
 * query refused, the composition surface not yet the leased mode's size, the
 * pointer refused, a fence still pending, nothing damaged) and how many
 * reached the composition. */
static struct {
    uint64_t begin_ns;
    unsigned turns, info, size, pointer, fence, idle, frames;
    uint64_t presents;
    /* fx-leasecompose: the framebuffer the last attempt saw (0x0: the query
     * was refused, info_error says how), and the stall records. */
    uint32_t fb_w, fb_h;
    int info_error;
    unsigned stalls;        /* stall records written (DESK_COMPOSE_STALL_RECORDS: it presented, or enough) */
    uint64_t stall_ns;      /* the next one */
} composed_frames;
void desk_lease_compose_record(struct desktop *d, int begin)
{
    if (begin) {
        memset(&composed_frames,0,sizeof(composed_frames));
        composed_frames.begin_ns=time_now(d); composed_frames.presents=d->presents;
        return;
    }
    fprintf(stderr,"[desktop] lease-compose ms=%u turns=%u frames=%u presents=%u info_refused=%u size_wait=%u "
            "pointer_refused=%u fence_wait=%u no_damage=%u size=%ux%u\n",
            (unsigned)((time_now(d)-composed_frames.begin_ns)/1000000u),composed_frames.turns,composed_frames.frames,
            (unsigned)(d->presents-composed_frames.presents),composed_frames.info,composed_frames.size,
            composed_frames.pointer,composed_frames.fence,composed_frames.idle,d->width,d->height);
    composed_frames.begin_ns=0;
}
/* fx-leasecompose: the same counters while the composition is still open,
 * when it has presented nothing for DESK_COMPOSE_STALL_NS, and again every
 * DESK_COMPOSE_STALL_AGAIN_NS while it presents nothing (the trial log loses
 * records under load), DESK_COMPOSE_STALL_RECORDS times at most. The record
 * above is written when the composition ends; a composition that shows
 * nothing may never end (the window that needs it is not visible to be
 * closed). size: the composition surface; fb: the framebuffer the last
 * attempt was answered (0x0 with info_error: the query was refused); error:
 * the last frame's own error; due, damage, refused, anim: what the next turn
 * will do. Returns the line's length, 0 when there is nothing to record. */
int desk_lease_compose_stall_line(struct desktop *d, char *line, size_t size)
{
    if (!line || !size) return 0;
    line[0]=0;
    if (d->v3_lease_state!=1 || !d->v3_lease_composed || !composed_frames.begin_ns ||
        composed_frames.stalls>=DESK_COMPOSE_STALL_RECORDS) return 0;
    uint64_t now=time_now(d);
    if (d->presents!=composed_frames.presents) { composed_frames.stalls=DESK_COMPOSE_STALL_RECORDS; return 0; }   /* it presents: nothing to say */
    if (now<composed_frames.begin_ns || now-composed_frames.begin_ns<DESK_COMPOSE_STALL_NS || now<composed_frames.stall_ns) return 0;
    composed_frames.stalls++; composed_frames.stall_ns=now+DESK_COMPOSE_STALL_AGAIN_NS;
    int n=snprintf(line,size,"[desktop] lease-compose-stall ms=%u turns=%u frames=%u info_refused=%u size_wait=%u "
            "pointer_refused=%u fence_wait=%u no_damage=%u size=%ux%u fb=%ux%u info_error=%d error=%d due=%d damage=%u "
            "refused=%u anim=%d/%d/%d",
            (unsigned)((now-composed_frames.begin_ns)/1000000u),composed_frames.turns,composed_frames.frames,
            composed_frames.info,composed_frames.size,composed_frames.pointer,composed_frames.fence,composed_frames.idle,
            d->width,d->height,composed_frames.fb_w,composed_frames.fb_h,composed_frames.info_error,d->frame_error,
            desk_frame_due(d,now),d->damage.count+d->move_damage.count+d->present_damage.count,d->refused_frames,
            d->animation.active,d->animation.hold.active,d->animation.hold.preparing);
    return n>0 && (size_t)n<size ? n : 0;
}
/* fx-ptdesk: one record per repair of a lost screen, written when the last
 * owed row is presented (completion_repair_end) or once the repair has run
 * for 2 s, so the next slow return from a full-screen program explains
 * itself: how long the whole screen took and in how many frames, the rate
 * the first share was sized by and the one the repair ended with, the
 * dearest frame's work and its stall over what its pixels should cost at
 * the rate held before it (the frame thread preempted or on a cold path),
 * how many of the repair's samples were held within a factor of two
 * (redraw_frame's end), the rows still owed 1 s after its start (the
 * acceptance step reads the screen one second after the loss) and the
 * longest gap between two repair frames (the loop not served). */
static struct desk_repair_record {
    uint64_t begin_ns, last_ns, rate_begin_ps, work_max_ns, stall_max_ns, gap_max_ns, px;
    unsigned frames, held, owed_rows_1s, active, reported;
    unsigned scheduled;   /* fx-restoreframe: frames whose share the repair's bound raised (repair_schedule_fit) */
    char line[320];   /* the last record (host tests) */
} repair_record;
const char *desk_repair_record_last(void) { return repair_record.line; }   /* fx-restoreframe: host tests */
static unsigned completion_owed_rows(const struct desktop *d)
{
    /* The rows from the first owed row to the bottom of the last one. */
    if (!d->completion_owed.count) return 0;
    int top=(int)d->height, bottom=0;
    for (unsigned k=0;k<d->completion_owed.count;k++) {
        struct desk_box b=d->completion_owed.boxes[k];
        if (b.y<top) top=b.y;
        if (b.y+b.h>bottom) bottom=b.y+b.h;
    }
    return bottom>top ? (unsigned)(bottom-top) : 0;
}
static void repair_record_write(struct desktop *d, uint64_t now, int done)
{
    struct desk_repair_record *r=&repair_record;
    if (!r->active || r->reported) return;
    r->reported=1;
    uint64_t rate=d->completion_px ? d->completion_ns*1000ull/d->completion_px : 0;
    int n=snprintf(r->line,sizeof(r->line),"[desktop] repair done=%d ms=%llu frames=%u px=%llu rate_begin_ps=%llu rate_end_ps=%llu "
        "work_max_us=%llu stall_max_us=%llu held=%u owed_rows_1s=%u owed_rows=%u gap_max_us=%llu scheduled=%u screen=%ux%u\n",
        done,(unsigned long long)((now>r->begin_ns ? now-r->begin_ns : 0)/1000000ull),r->frames,(unsigned long long)r->px,
        (unsigned long long)r->rate_begin_ps,(unsigned long long)rate,(unsigned long long)(r->work_max_ns/1000ull),
        (unsigned long long)(r->stall_max_ns/1000ull),r->held,r->owed_rows_1s,completion_owed_rows(d),
        (unsigned long long)(r->gap_max_ns/1000ull),r->scheduled,d->width,d->height);
    if (n>0 && (size_t)n<sizeof(r->line)) fputs(r->line,stderr);
}
/* One repair frame: its work for `px` admitted pixels, and the rate held before it. */
static void repair_record_frame(struct desktop *d, uint64_t begin, uint64_t end, uint64_t work, uint64_t px, uint64_t kept_ps, int held)
{
    struct desk_repair_record *r=&repair_record;
    if (!r->active) return;
    if (r->frames && begin>r->last_ns && begin-r->last_ns>r->gap_max_ns) r->gap_max_ns=begin-r->last_ns;
    r->frames++; r->last_ns=end; r->px+=px; r->held+=held!=0;
    if (work>r->work_max_ns) r->work_max_ns=work;
    uint64_t due=kept_ps ? px*kept_ps/1000ull : work;
    if (work>due && work-due>r->stall_max_ns) r->stall_max_ns=work-due;
    if (!r->owed_rows_1s && end>=r->begin_ns+1000000000ull) r->owed_rows_1s=completion_owed_rows(d)+1u;   /* +1: 0 is "not reached" */
    if (end>=r->begin_ns+2000000000ull) repair_record_write(d,end,0);
}
/* fx-restoreframe: THE REPAIR'S BOUND. A repair's shares are sized by the
 * rate its own frames measure (completion_pay), and that rate is each
 * frame's wall time over the pixels it admitted, fixed work included
 * (redraw_frame's end). A sample taken while something else holds the CPU
 * (acc-indexed-ddraw-640 lost-1, images f3f4aa762 and b70c6346: the
 * shortcut worker's paced rescan, links-scan why=0x4, starts 150 ms after
 * the revoke and runs 240-310 ms beside the repair) is dearer than the
 * pixels: the share shrinks, the frame's fixed work weighs more in the next
 * sample, the share shrinks again. The first repair after the lease took
 * 599 and 633 ms there (rate 91-108 ns a pixel at its start, 185-196 at its
 * end) against 222 ms without the overlap, and twice it had painted rows
 * 0-528 of 768 when the acceptance step read the screen one second after
 * the loss. When the exclusive program loses the screen its surfaces are
 * lost (Microsoft Learn, IDirectDrawSurface7::Restore: "because the mode of
 * the graphics adapter was changed"), the desktop's mode returns and
 * WM_DISPLAYCHANGE goes to every top-level window (Microsoft Learn,
 * WM_DISPLAYCHANGE), which repaint as for any invalidated area; the user
 * never sees a partly drawn desktop for a visible time. So whatever its
 * samples say, a repair never
 * falls behind a schedule that ends repair_bound_ns after it began.
 * Each frame admits at least the owed pixels divided by the refreshes left
 * until that bound (this one included); the frame at or past the bound
 * pays everything still owed. The rate-sized share stays the rule while
 * it keeps the schedule (every measured repair of a TCG or T23 desktop at
 * its usual price: 279-336 ms), so no frame of a repair at the true price
 * of its pixels is made dearer than before; only a repair the rate would
 * spread past the bound gets larger shares. The bound is a pace: 500 ms for
 * a 1024x768 screen (the acceptance profile, the T23's panel), and the same
 * pixels a second on a larger one (833 ms at 1280x1024), where a fixed
 * 500 ms would put frames of a repair at its true price over the refresh
 * (deskopen stress seed 4 at 1280x1024: 9 frames over it instead of 1). */
#define DESK_REPAIR_BOUND_NS 500000000ull
#define DESK_REPAIR_BOUND_PX (1024ull*768ull)
static uint64_t repair_bound_ns(const struct desktop *d)
{
    uint64_t px=(uint64_t)d->width*(uint64_t)d->height;
    return px>DESK_REPAIR_BOUND_PX ? DESK_REPAIR_BOUND_NS*px/DESK_REPAIR_BOUND_PX : DESK_REPAIR_BOUND_NS;
}
static uint64_t repair_schedule_fit(struct desktop *d, const struct desk_damage *pending, uint64_t fit, uint64_t available)
{
    if (!d->completion_repair || !repair_record.active) return fit;
    uint64_t owed=0;
    for (unsigned k=0;k<pending->count;k++) owed+=(uint64_t)pending->boxes[k].w*(uint64_t)pending->boxes[k].h;
    uint64_t now=time_now(d), bound=repair_record.begin_ns+repair_bound_ns(d);
    /* Review r1 finding 2: the frames left at the cadence this repair has
     * measured, not the refreshes. A frame longer than a refresh delays the
     * next to the first refresh after its end; counting refreshes kept the
     * shares small until the bound and left the rest to one frame (94-207 ms
     * under a heavy competitor in the host model at real cadence). */
    uint64_t period=DESK_FRAME_NS;
    if (repair_record.frames && now>repair_record.begin_ns) {
        uint64_t g=(now-repair_record.begin_ns)/repair_record.frames;
        if (g>period) period=g;
    }
    uint64_t after=bound>now ? (bound-now)/period : 0;   /* the frames left after this one */
    uint64_t need=(owed+after)/(after+1u);
    if (need<=fit) return fit;
    /* Review r1 finding 1: never more than the frame's room fits at the price
     * learned before the repair (rate_begin_ps: completion_outside_rate_ps at
     * completion_repair_begin, not inflated by work beside the repair). On a
     * machine whose pixels cost more than the bound allows (a 1998 baseline
     * desktop at an estimated 500-800 ns) the bound is best effort and no
     * frame goes over the refresh (fx-animoff). */
    if (repair_record.rate_begin_ps) {
        uint64_t cap=completion_fit(available,repair_record.rate_begin_ps);
        if (need>cap) need=cap>fit ? cap : fit;
    }
    if (need<=fit) return fit;
    repair_record.scheduled++;
    return need;
}
/* fx-restoreframe item 1: THE RESTORE-FRAME RECORD. One per end of a display
 * lease, from the moment the desktop has the output back (client.c
 * v3_revoke, desk_output_regained) to the frame that presents the last row
 * of the lost screen (or 2 s), so the first desktop frame after a
 * full-screen program says where its time went: the frames' composition,
 * present and display waits (vertical blank, beam, flip: what
 * desk_accel_waited_ns counts), their other work, the time outside the
 * frames (the loop's other stages, its sleep, the shortcut worker's scan:
 * desk_restore_outside_line, desktop.c) and the rows the first frame
 * presented. input_us is what the frame latency counted before
 * fx-restoreframe: from the oldest input still unanswered (a key pressed
 * before or during the lease) to the first frame. */
static struct desk_restore_record {
    uint64_t begin_ns, first_ns, last_end_ns, input_ns;
    uint64_t frames_ns, compose_ns, present_ns, wait_ns, frame_max_ns, outside_max_ns;
    unsigned frames, refused, rows_first, active;
    char line[512];   /* the last record (host tests) */
} restore_record;
extern int desk_restore_outside_line(char *line, size_t size, uint64_t begin_ns, uint64_t end_ns, uint64_t outside_ns) __attribute__((weak));
extern void desk_restore_outside_collect(int on) __attribute__((weak));
const char *desk_restore_record_last(void) { return restore_record.line; }   /* host tests */
static void restore_record_write(struct desktop *d, uint64_t now, int done)
{
    struct desk_restore_record *r=&restore_record;
    if (!r->active) return;
    r->active=0;
    if (desk_restore_outside_collect) desk_restore_outside_collect(0);
    uint64_t total=now>r->begin_ns ? now-r->begin_ns : 0, outside=total>r->frames_ns ? total-r->frames_ns : 0;
    uint64_t other=r->frames_ns>r->compose_ns+r->present_ns+r->wait_ns ? r->frames_ns-r->compose_ns-r->present_ns-r->wait_ns : 0;
    int n=snprintf(r->line,sizeof(r->line),"[desktop] restore-frame done=%d ms=%llu first_us=%llu frames=%u refused=%u rows_first=%u "
        "frames_us=%llu compose_us=%llu present_us=%llu wait_us=%llu other_us=%llu frame_max_us=%llu outside_us=%llu outside_max_us=%llu "
        "input_us=%llu screen=%ux%u",
        done,(unsigned long long)(total/1000000ull),
        (unsigned long long)((r->first_ns>r->begin_ns ? r->first_ns-r->begin_ns : 0)/1000ull),r->frames,r->refused,r->rows_first,
        (unsigned long long)(r->frames_ns/1000ull),(unsigned long long)(r->compose_ns/1000ull),(unsigned long long)(r->present_ns/1000ull),
        (unsigned long long)(r->wait_ns/1000ull),(unsigned long long)(other/1000ull),(unsigned long long)(r->frame_max_ns/1000ull),
        (unsigned long long)(outside/1000ull),(unsigned long long)(r->outside_max_ns/1000ull),
        (unsigned long long)(r->input_ns && r->first_ns>r->input_ns ? (r->first_ns-r->input_ns)/1000ull : 0),d->width,d->height);
    if (n<=0 || (size_t)n>=sizeof(r->line)) { r->line[0]=0; return; }
    if (desk_restore_outside_line) {
        int m=desk_restore_outside_line(r->line+n,sizeof(r->line)-(size_t)n,r->begin_ns,now,outside);
        if (m>0 && (size_t)m<sizeof(r->line)-(size_t)n) n+=m;
        else r->line[n]=0;
    }
    if ((size_t)n+1<sizeof(r->line)) { r->line[n++]='\n'; r->line[n]=0; }
    fputs(r->line,stderr);
}
/* One frame of the restore window: its time, parts and display waits; the
 * record ends with the frame that leaves nothing of the lost screen owed. */
static void restore_record_frame(struct desktop *d, uint64_t begin, uint64_t end, const struct desk_frame_stats *s,
                                 uint64_t waited, int complete)
{
    struct desk_restore_record *r=&restore_record;
    if (!r->active) return;
    uint64_t since=r->last_end_ns>r->begin_ns ? r->last_end_ns : r->begin_ns;
    if (begin>since && begin-since>r->outside_max_ns) r->outside_max_ns=begin-since;
    uint64_t spent=end>begin ? end-begin : 0;
    r->frames_ns+=spent; r->compose_ns+=s->composite_ns; r->present_ns+=s->present_ns; r->wait_ns+=waited;
    if (spent>r->frame_max_ns) r->frame_max_ns=spent;
    r->last_end_ns=end;
    if (!complete) { r->refused++; return; }
    r->frames++;
    if (r->frames==1) {
        r->first_ns=end;
        /* The rows from the top that the first frame left on the screen: all
         * of them, or those above the first row the repair still owes. */
        unsigned top=d->height;
        if (d->completion_repair) for (unsigned k=0;k<d->completion_owed.count;k++)
            if (d->completion_owed.boxes[k].y>=0 && (unsigned)d->completion_owed.boxes[k].y<top) top=(unsigned)d->completion_owed.boxes[k].y;
        r->rows_first=top;
    }
    if (!d->completion_repair && !d->v3_restoring) restore_record_write(d,end,1);
    else if (end>=r->begin_ns+2000000000ull) restore_record_write(d,end,0);
}
void desk_output_regained(struct desktop *d, uint64_t now, uint64_t input_ns)
{
    if (!d) return;
    if (!now) now=1;
    d->output_regained_ns=now;
    if (restore_record.active) restore_record_write(d,now,0);   /* a lease that ended again before its restore was whole */
    restore_record=(struct desk_restore_record){.begin_ns=now,.input_ns=input_ns,.active=1};
    if (desk_restore_outside_collect) desk_restore_outside_collect(1);
}
int desk_display_returning(const struct desktop *d)
{
    /* A restore that failed for good (v3_lease_state 3) is not coming back:
     * nothing is held for it. */
    /* Review r1 finding 4: a repair counts only while the desktop owns a lit
     * output; a lease, a dark monitor or recovery text begun mid-repair
     * leaves completion_repair set without holding the links scan. */
    return d && (d->v3_lease_state==2 || (!d->v3_lease_state && (d->v3_restoring ||
            (d->completion_repair && !d->monitor_off && d->display_recovery_state!=CIUKI_DISPLAY_RECOVERY_TEXT))));
}
/* fx-animoff: THE REPAIR OF A LOST SCREEN. Rule 6 repainted a screen that
 * cannot be trusted (a mode or output re-created, the display watchdog, a
 * failed engine, a page flip taken back, the end of a display lease) whole
 * in one frame: 131 ms at 1280x1024 and 79 ms at 1024x768 at 100 ns a
 * pixel. Windows 98 repaints the desktop after a mode change or a
 * full-screen program in the same way as any invalidated area: every
 * window gets WM_NCPAINT, WM_ERASEBKGND and WM_PAINT and the screen fills
 * as they paint. Here the whole screen becomes debt, paid from the top
 * within the refresh (completion_pay); the rows not yet painted show what
 * the display shows until then. While it is owed:
 *  - no motion starts with a hold or an image (client.c animation_start_held
 *    shows the change at once, its box owed): a hold or an image taken
 *    from the RAM frame would take rows that are not the screen;
 *  - no frame plans a scroll or a direct present (direct_settling), which
 *    take RAM for the screen; a window copy pays the rows it carries
 *    first, at its destination (completion_copy_share), as for any debt;
 *  - a display generation's mark is kept over the slices (the kernel
 *    confirms a mode set only on one whole-output call, display.c
 *    display_frame_complete) and the frame after the last row presents
 *    the whole output as that call and composes nothing (as the last
 *    strip of LOGON's reveal, fx-animhw2 round 11).
 * Only the shell's desktop with a clock, and only when nothing else owns
 * the screen's state: no motion or hold (rule 6 keeps its own repaint of a
 * frozen box), no reveal, saver, magnifier, page flip or display lease. */
static int completion_repair_begin(struct desktop *d)
{
    if (d->completion_repair==2) d->completion_repair=1;
    int lost=!d->frame_valid || completion_screen_lost(d);
    if (!lost || !d->shell || !d->time_ns || !d->pixels || d->animation.active || d->animation.hold.active ||
        d->reveal.armed==1 || d->reveal.precomposed || d->saver_active || d->acc.mag_shown || d->flip_front ||
        d->v3_lease_state || d->system_paint) return 0;
    struct desk_box all={0,0,(int)d->width,(int)d->height};
    if (!d->frame_valid) { d->scanout_valid=0; d->cursor_valid=0; }
    completion_settle(d);
    d->damage.count=0; desk_damage_add(&d->damage,all,d->width,d->height);
    d->completion_repair=2;
    completion_owe(d,all);
    d->completion_row=0;
    if (repair_record.active) repair_record_write(d,time_now(d),0);   /* a screen lost again during a repair */
    repair_record=(struct desk_repair_record){.begin_ns=time_now(d),.active=1,.rate_begin_ps=completion_outside_rate_ps(d)};
    return 1;
}
/* The last row is paid: a generation whose mark was kept gets its whole
 * call with the next frame, which composes nothing. */
static void completion_repair_end(struct desktop *d)
{
    if (!d->completion_repair || d->completion_owed.count) return;
    d->completion_repair=0;   /* repair_record is written at the frame's end */
    if (d->generation_frame && d->frame_valid) {
        d->direct_settling=1;   /* through the composition path, whose presents carry present_damage */
        desk_damage_add(&d->present_damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    }
}
static int redraw_frame(struct desktop *d)
{
    frame_engine_allowed=0;
    desk_v3_present_update(d);
    lease_pointer_tick_resend(d);   /* fx-gamecursor: also records a lease that ended */
    if (d->display_recovery_state==CIUKI_DISPLAY_RECOVERY_TEXT) {
        d->output_unowned_ns=time_now(d);   /* fx-restoreframe: no frame of the desktop's while it lasts */
        d->next_frame_ns=time_now(d)+DESK_FRAME_NS; return 0;
    }
    /* Retain damage for lease return without cursor synchronization, fence
     * polls or composition against a display owned by another process. */
    if ((d->v3_lease_state && !d->v3_lease_composed)) { d->output_unowned_ns=time_now(d); return 0; }
    int composing=d->v3_lease_state && d->v3_lease_composed;
    if (composing) composed_frames.turns++;
    if (d->v3_lease_composed && d->display_info) {
        /* fx-leasecompose: the composition surface is not the leased mode's
         * yet (display_poll resizes it on the next service turn), or the
         * display query was refused. The first such attempt of a composition
         * leaves the frame due, so the turn that follows the resize presents
         * at once. Every later one is a refused frame (fx-lockspin: the
         * deadline moves, the damage is kept): when the surface cannot
         * follow (no memory for it, a refused query) this returned with the
         * old deadline on every 1 ms turn, with no record, for as long as the
         * composition lasted. The frame's outcome stays "nothing owed": the
         * display watchdog's reset cannot give the desktop a surface. */
        struct ciuki_framebuffer_info fb;
        int refused=d->display_info(d->display,&fb), first=!composed_frames.info && !composed_frames.size;
        if (refused) {
            int e=errno;
            if (composing) { composed_frames.info++; composed_frames.fb_w=composed_frames.fb_h=0; composed_frames.info_error=e ? e : refused<0 ? -refused : EIO; }
            if (!first || !composing) d->next_frame_ns=refused_frame_time(d,time_now(d));
            return 0;
        }
        if (composing) { composed_frames.fb_w=fb.width; composed_frames.fb_h=fb.height; composed_frames.info_error=0; }
        if (fb.width!=d->width || fb.height!=d->height) {
            if (composing) composed_frames.size++;
            if (!first || !composing) d->next_frame_ns=refused_frame_time(d,time_now(d));
            return 0; /* display_poll must resize the composition surface first */
        }
    }
    /* fx-lockspin: every refused or unfinished frame moves the deadline
     * forward. A session whose console is hidden (secure screen, lock,
     * another session) has its input grant suspended: the pointer GET
     * answers -EBUSY until LOGON gives the console back. Returning with the
     * old deadline left the retained damage due at once, and the loop
     * turned every 1 ms (699 turns in 2 s, 822 permille of the CPU beside
     * ACCOUNT's key derivation, acc-accounts saver-refused). The damage is
     * kept; the retry follows the fx-fsload backoff and the RESYNC that
     * returns the console ends it (input.c). */
    int sync_error=desk_pointer_sync(d);
    if (sync_error && composing) composed_frames.pointer++;
    if (sync_error) {
        if (sync_error==-EBUSY && d->pointer_position) (void)desk_reveal_concealed(d);   /* fx-animfluid round 5 */
        d->next_frame_ns=refused_frame_time(d,time_now(d)); errno=-sync_error; return -1;
    }
    desk_pointer_tick(d);
    /* fx-glwindow: the kernel stops swapping into boxes this frame covers
     * before the frame is presented (display_drawable.c). */
    desk_gpu_publish_all(d);
    if (d->recovering_fence) {
        struct ciuki_batch_reply result;
        int e=d->fence(d->display,d->recovering_fence,CIUKI_FENCE_WAIT,1,&result);
        if (e || !(result.flags&CIUKI_FENCE_CPU_SAFE)) {
            if (composing) composed_frames.fence++;
            /* fx-lockspin: a refused poll backs off; a busy engine is polled at the frame cadence. */
            d->next_frame_ns=e ? refused_frame_time(d,time_now(d)) : time_now(d)+DESK_FRAME_NS;
            return 0;
        }
        (void)d->fence(d->display,d->recovering_fence,CIUKI_FENCE_RELEASE,0,&result);
        d->recovering_fence=0; d->hw_cursor=d->hw_cursor_shown=0; d->cursor_dirty=1;
        d->scanout_valid=0;
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
        command_query(d);
    }

    if (d->monitor_off) { d->output_unowned_ns=time_now(d); d->next_frame_ns=time_now(d)+DESK_FRAME_NS; return 0; }
    if (d->saver_active) {
        d->hw_cursor=0; pointer_hide(d);
        if (d->hw_cursor_shown || d->recovering_fence) { d->next_frame_ns=time_now(d)+DESK_FRAME_NS; return 0; }
        struct desk_box b={0,0,(int)d->width,(int)d->height};
        /* fx-deskaccel round 3: the saver draws page 0: show it first. */
        if (d->flip_front && flip_land(d,time_now(d))) flip_reset(d);
        saver_scene(d,b);
        struct ciuki_rect r={0,0,0,0,d->width,d->height};
        int e=present_call(d,d->output,&r);
        if (!e) {
            d->presents++; d->damage.count=d->move_damage.count=d->present_damage.count=0;
            d->cursor_dirty=0;
        }
        d->next_frame_ns=time_now(d)+50000000ull;
        return e ? -1 : 0;
    }
    /* A shell caller can move the pointer while damaging the scene rather
     * than sending a motion event. Its old save-under still needs restoring
     * and both footprints need presentation, including the shadow. */
    if (d->cursor_valid && !d->cursor_dirty) {
        struct desk_box next, old=d->cursor_box;
        if (!desk_intersect(pointer_box(d),(struct desk_box){0,0,(int)d->width,(int)d->height},&next) ||
            next.x!=old.x || next.y!=old.y || next.w!=old.w || next.h!=old.h) d->cursor_dirty=1;
    }
    /* A client bitmap or a hidden pointer needs the software path; it draws
     * only once the hardware cursor is known hidden (f2-96). */
    if ((d->v3_cursor_id || d->v3_cursor_hidden) && d->hw_cursor) { d->hw_cursor=0; d->cursor_dirty=1; }
    if (!d->hw_cursor && d->hw_cursor_shown) pointer_hide(d);
    desk_scene_reconcile(d);
    painter_prepare(d);
    if (!d->damage.count && !d->move_damage.count && !d->present_damage.count && !d->cursor_dirty &&
        !(!d->animation.active && d->animation.hold.active) &&
        !(d->animation.active && desk_hold_pending(d))) {
        if (composing) composed_frames.idle++;
        return 0;   /* a slice or final hold commit */
    }
    /* A RESYNC/damage can precede the mode-counter service turn. Refresh
     * the existing grant query before any generation-tagged engine request;
     * an unchanged layout can still have a new framebuffer lease. */
    if (d->display_info) {
        /* f2-95: a refused query (display owned elsewhere, mode change) is
         * retried at the frame cadence, never on every 1 ms service turn. */
        struct ciuki_framebuffer_info fb;
        if (d->display_info(d->display,&fb)) {
            int e=errno; if (composing) composed_frames.info++;
            d->next_frame_ns=refused_frame_time(d,time_now(d)); errno=e; return -1;
        }
        if (fb.width!=d->width || fb.height!=d->height) {
            if (composing) composed_frames.size++;
            d->next_frame_ns=time_now(d)+DESK_FRAME_NS; errno=EAGAIN; return -1;
        }
        if (fb.generation!=d->accel_generation) {
            d->lfb_bytes_per_pixel=(fb.bpp+7)/8;
            desk_accel_reset(d,fb.generation);
        }
    }
    /* fx-picfreeze round 3: after a refused engine frame, CPU frames until
     * the quiet window ends (engine_recover); then the engine again. */
    if (d->engine_quiet_ns) {
        if (time_now(d)<d->engine_quiet_ns) d->restore_cpu_frame=1;
        else d->engine_quiet_ns=0;
    }
    frame_engine_allowed=!d->restore_cpu_frame;
    uint64_t frame_begin=time_now(d);
    accel_waited_before=desk_accel_waited_ns(d);   /* fx-animsmooth */
    uint64_t completion_waited=accel_waited_before;   /* fx-animhw2 round 9: this frame's waits for the display */
    if (d->play_frame) for (unsigned i=0;i<DESK_CLIENTS;i++) d->clients[i].play_drawn=0;
    render_cache_prepare(d);
    if (completion_repair_begin(d)) {
        /* fx-animoff: the lost screen is repainted as debt (below). */
    } else if (!d->frame_valid) {
        /* First frame, or after a render release (mode change, lease end):
         * nothing in RAM or scanout can be trusted. */
        d->scanout_valid=0; d->cursor_valid=0;
        completion_settle(d);   /* fx-animhw2 round 7: the whole frame pays every debt */
        desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
    } else if (completion_screen_lost(d)) completion_settle(d);   /* round 8: so does the recovery frame of an untrusted screen */
    if (d->completion_repair) d->direct_settling=1;   /* fx-animoff: owed RAM rows are not the screen */
    struct desk_frame_stats *s=&d->frame_stats;
    memset(s,0,sizeof(*s)); s->frames=1;
    if (painter && painter->owner==d) s->painter_slots=DESK_CLIENTS; /* the preparation scan */
    if (composing) composed_frames.frames++;
    d->animation.stats.frame_call_ns=0; d->animation.stats.frame_call_op=0;
    if (d->workload_trace) {
        desk_trace_frame(d,0,frame_begin);
        DESK_TRACE(d,DT_RATES,sprite_learned_ps,sprite_filter_learned_ps,hold_learned_ps,
            ring_stage_learned_ps,sprite_stage_learned_ps,d->vram_epoch,d->frame_service_ns);
    }
    d->animation.stats.frame_cpu_ns=process_cpu_ns(d);
    /* fx-anim3d round 3: the last frame's queued 3D copy completes (and the
     * engine goes back to the 2D owner) before this frame's first access to
     * the screen: one frame in flight, as a GL compositor's swap fence. */
    (void)desk_anim3d_fence(d);
    struct desk_damage completion_deferred={0};
    uint64_t completion_frame_px=0;   /* admitted outside repaint this frame measures */
    d->completion_paid=0;
    d->completion_landed.count=d->completion_carry.count=0;
    int completion_moved=0;   /* this frame made the copy completion planned its rows around */
    int completion_alone=!d->animation.hold.active && !d->animation.active;
    hold_frame(d,frame_begin,&completion_deferred);   /* fx-deskopen: its slice and its commit are this frame's work */
    /* The debt's own frames (no hold, no motion) measure its rate. */
    /* fx-animhw2 round 8: a frame that carries a window by copy holds both
     * of the window's outer boxes in its damage list while the copy leaves
     * a ring to compose, and its composition time includes the copy:
     * counting the boxes taught a rate four times too fast and the next
     * frames admitted that much. Round 9 (F3): such a frame measures too,
     * with the pixels it composes taken from its regions and the copy's
     * time left out (below); a window dragged from the first refresh of
     * its debt otherwise never taught the debt its rate. */
    /* fx-animhw2 round 10: so does an ordinary frame that composes enough
     * (DESK_COMPLETION_PLAIN_PX). A desktop that never had a debt had no
     * measured rate, and the first frame of an open's preparation was then
     * composed whole at any price (18 and 27 ms at 200 and 300 ns a pixel). */
    int completion_plain=d->time_ns && !d->completion_slicing && frame_damage_px(d)>=DESK_COMPLETION_PLAIN_PX;
    int completion_measures=completion_alone && (d->completion_paid==2 || completion_plain);
    /* fx-animhw2 round 11 (F1): an ordinary frame teaches only when it
     * composed what it shows. A scroll by copy, a DOS window presented from
     * its surface or a window moved by copy carry most of their damage and
     * taught a rate as cheap as 39 ns where composition costs 70. */
    int completion_ordinary=completion_measures && d->completion_paid!=2, completion_carried=d->copy_pending;
    if (completion_measures && !d->copy_pending) completion_frame_px=frame_damage_px(d);
    uint64_t copy_px=0, copy_ns=0, copy_ram_ns=0, moved_px=0;   /* this frame's window copy */
    uint64_t begin=time_now(d);
    int offscreen=0;
    if (d->accel) {
        offscreen=vram_query(d);
        command_query(d);
        uint32_t had=d->accel_caps;
        d->accel_caps=accel_query(d);
        if ((had&1u) && !(d->accel_caps&1u)) {
            /* f2-92: the engine went away while in use (quarantine). */
            d->accel_lost=1;
            for (unsigned i=0;i<DESK_VRAM_ENTRIES;i++) d->vram[i].valid=0;
            d->vram_first=d->vram_end=0;
        }
        if (d->accel_caps&~had&3u) {
            /* f2-92: activation finished after the desktop started, with an
             * unchanged mode generation. Load the hardware cursor and learn
             * the offscreen rows exactly as for a new generation (one full
             * software frame), otherwise window moves never use the engine. */
            desk_accel_reset(d,d->accel_generation);
        } else if ((d->hw_cursor || d->hw_cursor_shown) && !pointer_capable(d)) {
            /* Engine loss: hide the cursor (owed by a quarantine), then software. */
            d->hw_cursor=0; pointer_hide(d); d->cursor_dirty=1; d->scanout_valid=0;
            desk_damage_add(&d->damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
        } else if (!d->hw_cursor && pointer_capable(d) && !d->v3_cursor_id && !d->v3_cursor_hidden &&
                   frame_begin>=d->hw_cursor_retry_ns) {
            /* f2-96: the engine takes the pointer back (after a client
             * pointer or a failed request). The scanout still holds the
             * software pointer: no screen copy this frame; its footprint
             * is restored from RAM below (cursor_dirty). */
            int error=pointer_load(d);
            if (!error) d->scanout_valid=0;
            else if (!accel_retry(error)) d->hw_cursor_retry_ns=frame_begin+DESK_POINTER_RETRY_NS;
        }
        if (!d->hw_cursor && d->hw_cursor_shown) pointer_hide(d);
    }
    engine_busy_frame(d,offscreen==-EBUSY && (d->accel_caps&1u),frame_begin);   /* fx-gldemo2 */
    s->present_ns+=time_now(d)-begin;
    /* fx-animfluid: the strip of the desktop rising out of LOGON's screen. Round 5:
     * after the engine's activation, whose desk_accel_reset damages the whole screen
     * (before it, that damage reached the screen in one cut, the 137 ms first frame
     * of trial boot 57). */
    reveal_begin(d);
    /* fx-animhw2 round 10: a generation's first frame that rises in strips
     * (the desktop out of LOGON's screen, whose own frames were whole) is
     * not one call by design. */
    int generation_strips=d->generation_frame && ((d->reveal.armed==1 && d->reveal.top>0) || d->completion_repair);
    /* fx-animhw2 round 11 (F4): the frame of the last strip. A session that
     * set the user's mode at its start (desktop.c display_start:
     * display_start_mode) owes the kernel one call of the whole framebuffer
     * for that mode (src/kernel/core/display.c: a mode set awaits a
     * full_frame, display_frame_complete; the old mode returns after 10 s);
     * the strips are not that call. redraw_frame's end keeps the mark over
     * the strips and asks the next frame for it. */
    int generation_reveal=d->generation_frame && d->reveal.armed==1 && d->reveal.top<=0 && d->reveal.frames;
    /* fx-doswin3 round 3: only an unobscured DOS window changed: present
     * its damage straight from its surface (direct_present). Otherwise a
     * frame that touches its older RAM pixels recomposes them first. */
    int direct=d->direct_settling ? -1 : direct_client(d), complete=1;
    d->frame_queueing=d->batch && d->fence && (d->accel_caps&1u) &&
        (d->command_caps&CIUKI_CAP_BATCH) && !d->restore_cpu_frame;
    if (direct<0) direct_settle_damage(d);
    if (direct<0 && desk_accel_settle) desk_accel_settle(d);   /* fx-deskaccel */
    if (direct>=0 && d->flip_front && flip_land(d,frame_begin)) flip_reset(d);   /* fx-deskaccel round 3: page 0 */
    if (direct>=0) {
        completion_carried=1;
        scroll_hints_clear(d);
        begin=time_now(d);
        if (direct_present(d,direct)) complete=0;
    } else {
    /* f2-95: the frame is the region of its damage; nothing outside it is
     * composed or presented. */
    pixman_region32_t move_region, damage_region;
    region_load(d,&move_region,&d->move_damage); region_load(d,&damage_region,&d->damage);
    begin=time_now(d);
    command_capture_previous(d);
    uint64_t pointer_damage[64];
    int pointer_full=d->cursor_dirty || d->copy_pending || !d->frame_valid || !d->cursor_valid ||
                     d->hw_cursor || d->hw_cursor_shown;
    if (d->cursor_valid) {
        struct desk_box b=d->cursor_box;
        pointer_rows(b,pointer_full,&damage_region,&move_region,pointer_damage);
        pointer_under(d,b,pointer_damage,0);
        if (d->cursor_dirty) desk_damage_add(&d->present_damage,b,d->width,d->height);
    }
    struct ciuki_rect copy=d->copy_rect;
    int moving=d->copy_pending && d->frame_valid;
    /* fx-picfreeze round 3: a CPU frame (a refused engine's quiet window,
     * a new display generation) moves and scrolls in RAM, never by engine.
     * fx-gldemo2: so does a frame that found the engine held by another
     * claim (engine_busy_frame), whose refused copy would fail it. */
    int engine_copy=moving && d->accel && (d->accel_caps&1u) && d->hw_cursor && d->scanout_valid && !d->restore_cpu_frame;
    pixman_region32_t copied;pixman_region32_init(&copied);
    int scrolling=!moving && !d->direct_settling && !d->restore_cpu_frame && scroll_plan(d,&copy,&copied);
    scroll_hints_clear(d);   /* fx-deskaccel: a hint describes the frame being composed */
    if (scrolling) completion_carried=1;
    engine_copy|=scrolling;
    if (moving) {
        pixman_region32_fini(&copied);
        copy_region(d,&copied,&copy,d->copy_client);
        /* A raise, close or client update can arrive after the move was
         * planned. Never copy a source whose ownership/content changed in
         * that batch, or overwrite pixels already scheduled for repaint. */
        for(unsigned i=0;i<d->damage.count;i++) {
            struct desk_box dirty=d->damage.boxes[i],source=dirty;
            source.x+=copy.dst_x-copy.src_x;source.y+=copy.dst_y-copy.src_y;
            if(!region_cut(&copied,dirty) || !region_cut(&copied,source)) {
                pixman_region32_clear(&copied);break;
            }
        }
        if (!region_uncovered(d,&move_region,d->copy_client,0,0)) {
            pixman_region32_fini(&move_region);region_load(d,&move_region,&d->move_damage);
        }
        /* fx-animhw2 round 8: rows of the completion debt admitted where the
         * copy would put them (completion_copy_share). The copy leaves them
         * out and the move's own composition paints them, once: they are
         * no change of the source, so nothing further along is cut. */
        completion_moved=1;
        for (unsigned i=0;i<d->completion_landed.count;i++) {
            struct desk_box b=d->completion_landed.boxes[i];
            if (!region_cut(&copied,b) ||
                !pixman_region32_union_rect(&move_region,&move_region,b.x,b.y,(unsigned)b.w,(unsigned)b.h)) {
                /* No memory: nothing is copied and the whole move damage is composed. */
                pixman_region32_clear(&copied);
                pixman_region32_fini(&move_region);region_load(d,&move_region,&d->move_damage);
                break;
            }
        }
    }
    /* fx-deskaccel: an engine move carries the window on the scanout only;
     * the RAM frame is left older there (accel_backend.c) instead of being
     * memmoved too. */
    if (moving && engine_copy && desk_accel_lazy_move && desk_accel_stale_add && desk_accel_lazy_move(d)) {
        int n; const pixman_box32_t *boxes=pixman_region32_rectangles(&copied,&n);
        for (int k=0;k<n;k++) desk_accel_stale_add(d,box_region(boxes[k]));
    } else if (moving || scrolling) {
        uint64_t copy_begin=time_now(d);
        DESK_PROFILE("windows", copy_each(d,&copied,&copy,0));
        copy_ram_ns=time_now(d)-copy_begin;
    }
    if (moving) {
        /* fx-animhw2 round 9: what this frame carries and what it composes of the move. */
        pixman_region32_t ring; pixman_region32_init(&ring);
        copy_px=region_px(&copied);
        moved_px=pixman_region32_subtract(&ring,&move_region,&copied) ? region_px(&ring) : region_px(&move_region);
        pixman_region32_fini(&ring);
        if (completion_measures) completion_frame_px=moved_px+region_px(&damage_region);
    }
    /* fx-deskmotion2: with EXA markers the move copy is queued before the
     * frame is composed, and the engine copies while the CPU composes (the
     * composition reads and writes the RAM frame only); the frame waits for
     * the marker before its first screen access (marker_wait). The flip
     * decision and the beam schedule come first, as before the copy. */
    int early=moving && engine_copy && complete && d->accel_markers>0 && (d->accel_caps&CIUKI_ACCEL_CAP_MARKERS) &&
              !d->restore_cpu_frame;
    uint64_t early_ns=0;
    if (early) {
        uint64_t mark=time_now(d);
        (void)present_move(d,moving,engine_copy,scrolling,&copied,&copy,&complete);
        early_ns=time_now(d)-mark;
    }
    if (moving) region_each(d,&move_region,&copied,0);
    region_each(d,&damage_region,scrolling ? &copied : NULL,0);
    d->frame_valid=1;
    struct desk_box b;
    /* Never a software pointer while the hardware cursor may be visible. */
    int soft=!d->hw_cursor && !d->hw_cursor_shown;
    if (soft && desk_intersect(pointer_box(d),
                       (struct desk_box){0,0,(int)d->width,(int)d->height},&b)) {
        pointer_rows(b,pointer_full,&damage_region,&move_region,pointer_damage);
        pointer_under(d,b,pointer_damage,1);
        d->cursor_box=b; d->cursor_valid=1;
        if (d->cursor_dirty) desk_damage_add(&d->present_damage,b,d->width,d->height);
    } else d->cursor_valid=0;
    if (soft) d->cursor_dirty=0;
    magnifier_compose(d);   /* G25: after the software pointer, over the composed damage */
    s->composite_ns=time_now(d)-begin-early_ns;
    begin=time_now(d)-early_ns;   /* the early move copy is part of the present stage */
    if (!early) (void)present_move(d,moving,engine_copy,scrolling,&copied,&copy,&complete);
    uint64_t stage=time_now(d);
    /* exaWaitSync: the move copy has finished before the screen is touched. */
    if (complete && marker_wait(d)) { engine_failed(d); complete=0; }
    uint64_t lap=time_now(d); s->move_ns+=lap-stage; stage=lap;
    /* Move exposure excludes the exact scanout copy. General damage (new
     * client pixels, changed captions) must still overwrite that destination. */
    if (complete && moving && region_each(d,&move_region,engine_copy ? &copied : NULL,1)) complete=0;
    lap=time_now(d); s->expose_ns+=lap-stage;
    /* fx-animhw2 round 9 (F3): the copy's own cost. The CPU's copy in RAM
     * and its share of the move's present (which shows the carried pixels
     * with the ring), or the engine's copy and the wait for it. */
    if (moving) copy_ns=copy_ram_ns+s->move_ns+(engine_copy || !(copy_px+moved_px) ? 0 : (lap-stage)*copy_px/(copy_px+moved_px));
    stage=lap;
    if (complete && region_each(d,&damage_region,scrolling ? &copied : NULL,1)) complete=0;
    reveal_clip(d);   /* fx-animfluid round 5: the pointer's box above the strip waits for its strip */
    if (complete) for (unsigned i=0;i<d->present_damage.count;i++) {
        struct desk_box dirty=d->present_damage.boxes[i];
        if (region_covers(&damage_region,dirty) && !scrolling) continue;
        s->damage_px+=(uint64_t)dirty.w*dirty.h;
        if (present_box(d,dirty)) { complete=0; break; }
    }
    s->damage_ns+=time_now(d)-stage;
    pixman_region32_fini(&copied);pixman_region32_fini(&move_region); pixman_region32_fini(&damage_region);
    }
    d->direct_settling=0;
    uint64_t flush_begin=time_now(d);
    if (complete) {
        int fe=frame_flush(d);
        /* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 6): a batch
         * the kernel refused at its admission (EBUSY: another process's 3D
         * claim holds the engine, fbdev accel_inflight; EAGAIN, EINTR) did not
         * run: the screen is as it was and the frame's damage is kept for the
         * retry (f2-96 accel_retry: repeated, never an engine loss). Treating
         * it as an engine failure made every retry a whole-screen software
         * frame (786,432 pixels, 75 ms on the T23 model), which a windowed GL
         * program's next frame refused again: the desktop's typing never
         * reached the screen beside a 30 fps GL window. */
        /* fx-picfreeze round 3: a refusal at admission leaves the damage for
         * a CPU frame (engine_recover's quiet window), not for the same queued
         * stream again, which a 3D claim held for longer refused every frame. */
        if (fe) { if (!accel_retry(fe)) engine_failed(d); else { d->restore_cpu_frame=1; d->engine_refused=1; } complete=0; }
    }
    else d->frame_command_count=d->frame_command_samples=0;
    s->flush_ns+=time_now(d)-flush_begin;
    if (d->flip_frame) {
        /* fx-deskaccel round 3: show the composed page at vertical blank. */
        if (complete && flip_show(d,time_now(d))) { engine_failed(d); complete=0; }
        if (d->flip_frame) flip_reset(d);
    }
    d->frame_queueing=d->frame_command_video=0;
    /* Faults hide the hardware pointer (the kernel clears it when it stops
     * or quarantines the engine). Reconstruct with a software cursor before
     * acknowledging either launch or a display-mode change. fx-accellost: a
     * quarantine taken without the presenter owes that hide: always ask. */
    if (d->hw_cursor) {
        d->accel_caps=accel_query(d);
        if (!pointer_capable(d)) { d->hw_cursor=0; pointer_hide(d); d->cursor_dirty=1; complete=0; }
    }
    if (d->hw_cursor && d->cursor_dirty && complete) {
        /* f2-96: busy/stale answers keep the hardware owner and retry on the
         * next frame (cursor_dirty stays set; the scanout is complete). Any
         * other refusal hides the hardware cursor before software draws. */
        /* fx-t31-ui review: the tracker learns the new shape's hotspot
         * before the shape is replaced at its position. */
        if (d->cursor_loaded!=d->cursor_shape && !d->hw_colour_cursor) pointer_track_state(d);
        int error=d->cursor_loaded!=d->cursor_shape ? pointer_load(d) : 0;
        struct desk_box box=pointer_box(d);
        struct ciuki_accel_request q={.operation=CIUKI_ACCEL_CURSOR_MOVE,.rect={0,0,box.x,box.y,0,0}};
        if (d->hw_colour_cursor) {
            struct ciuki_batch_record records[2]={{.opcode=CIUKI_CMD_CURSOR_MOVE,.dx=d->mouse_x,.dy=d->mouse_y},
                {.opcode=CIUKI_CMD_CURSOR_SHOW,.flags=CIUKI_CMD_SHOW}};
            if (!error) error=command_submit(d,records,2,NULL,0);
            if (!error) d->hw_cursor_shown=1;
        } else {
            /* fx-t31-ui: before the MOVE the kernel substitutes its own
             * (newer) position into, the tracker learns this shape's
             * hotspot (a first, hidden load disarms it for this MOVE). */
            if (!error) pointer_track_state(d);
            if (!error) error=accel_call(d,&q);
            q.operation=CIUKI_ACCEL_CURSOR_SHOW; q.colour=1;
            if (!error && !(error=accel_call(d,&q))) d->hw_cursor_shown=1;
        }
        if (!error) { d->cursor_dirty=0; d->cursor_x=d->mouse_x; d->cursor_y=d->mouse_y; }
        else if (accel_retry(error)) d->hw_cursor_retries++;
        else { pointer_software(d,time_now(d)); complete=0; }
    }
    /* fx-deskmotion2: no marker outlives its frame (a failed frame too). */
    if (d->frame_marker && marker_wait(d) && complete) { engine_failed(d); complete=0; }
    /* fx-anim3d: the window image through the 3D engine (anim3d.c), after
     * the frame's own presents (the scene it uncovers, from RAM) and after
     * the frame's marker wait: the device's OPEN hands the 2D off-screen
     * cache over to the 3D heap only with the 2D engine idle (Savage
     * savage2d_cache_transfer settles a marked copy, refuses an engine it
     * cannot prove idle), so the wait is the frame's, counted here, not
     * hidden in the OPEN. */
    if (complete) desk_anim3d_frame(d,frame_begin);
    /* A close's last texture load can leave most of this slice unused.
     * Complete that preparation fence, then share the remaining budget
     * with source reduction and background staging. No visible image is
     * queued during preparation. Waiting for the next hold_frame merely
     * to notice an empty todo list adds a whole refresh to a cold start. */
    int gpu_prepared=complete && d->animation.hold.preparing && !d->animation.hold.at_end && desk_anim3d_async(d);
    int source_ready=1;
    if (gpu_prepared) {
        (void)desk_anim3d_fence(d);
        source_ready=!desk_anim3d_preparing(d) && sprite_half(d,frame_begin+DESK_HOLD_FRAME_NS);
    }
    /* fx-anim3d round 3: the staging beside an asynchronous 3D frame. */
    if (complete && source_ready && desk_anim3d_async(d)) sprite_stage_after(d,frame_begin);
    /* fx-uiperf round 2: an opening hold's 3D frames copy the scene seeded
     * ahead in what is left of their slice, as the CPU path's playback does
     * (hold_playback_reduce); deskaccel anim3d close-after-open-0ms left the
     * whole box to compose (start 111 ms against 26 ms). A CPU path's
     * opening hold (playback_staged) copies it within its slice instead. */
    if (complete && d->animation.hold.at_end && !d->animation.hold.playback_staged) hold_playback_seed(d,frame_begin+DESK_HOLD_FRAME_NS);
    if (gpu_prepared && source_ready && desk_anim3d_async(d) &&
        !d->animation.hold.todo.count && !d->animation.hold.upload.count)
        d->animation.hold.preparing=2;
    uint64_t end=time_now(d);
    s->present_ns+=end-begin;
    uint64_t input=d->frame_input_ns;
    if (complete && d->pointer_position && d->pointer_position(d,1)) complete=0;
    if (complete) {
        /* A complete repaint acknowledges restore before client callbacks
         * or a later heartbeat can be delayed or add new animation damage.
         * Failed/partial frames and live leases never reach this proof. */
        if (d->v3_restoring && desk_v3_restore_frame)
            desk_v3_restore_frame(d,d->time_ns ? time_now(d) : d->now_ns);
        for (int i=0;i<DESK_CLIENTS;i++) {
            struct desk_client *c=&d->clients[i];
            /* fx-deskopen: a frame that shows a launched window before its
             * first complete frame (its placeholder, or a Win32 window the
             * kernel shows itself) is counted (AREATEST FIRSTSHOW). */
            if (c->window && c->awaiting_frame && desk_scene_visible(d,c) && !c->collapsed && c->partial<UINT32_MAX) c->partial++;
            /* fx-deskopen: a window inside an active hold is not on the screen yet,
             * unless (fx-animfluid round 5, lead decision 2026-11-22) this frame drew
             * its own image (the open motion's sprite, taken from its first content):
             * the program's window is on the screen from the motion's first frame, so
             * its first-frame record and launch mark end there, not ~200 ms later at
             * the motion's end. */
            int imaged=d->animation.active && d->animation.client==i && !d->animation.stats.closing &&
                       d->animation.sprite.img && d->animation.sprite.shown.w>0 && d->animation.sprite.shown.h>0;
            struct desk_box held;
            if (c->launch_frame_pending && !imaged && d->animation.hold.active && desk_intersect(desk_outer(c),d->animation.hold.box,&held)) continue;
            if (c->launch_frame_pending && (imaged || desk_scene_visible(d,c)) && !c->collapsed) {
                uint64_t click=c->launch_input_ns ? c->launch_input_ns : c->launched_ns;
                if (click && (!input || click<input)) input=click;
                c->launch_frame_pending=0; c->shown_ns=end; c->shown_image=imaged;
                if (c->launch_feedback_remote && d->launch_presented) d->launch_presented(d,c->pid);
                if (d->launch_mark && !c->internal) d->launch_mark(CIUKI_LAUNCH_FRAME,c->pid,0);
                if (d->first_frame) d->first_frame(d,c,end);
            }
        }
        uint64_t start=input && input<=end ? input : frame_begin;
        /* fx-restoreframe item 3: a frame's latency starts no earlier than
         * the moment the desktop owned the output again. An input made
         * before or during a display lease (the Alt+Tab that ended it, a key
         * the program got) left frame_input_ns over the whole lease: the
         * first frame after it measured 0.9-1.0 s under TCG (turn-cost
         * frame_max_us 943103-1020655) and 94 s once on the trial machine,
         * none of it a desktop frame. */
        uint64_t owned=d->output_regained_ns>d->output_unowned_ns ? d->output_regained_ns : d->output_unowned_ns;
        if (owned && start<owned) start=owned<=frame_begin ? owned : frame_begin;
        s->frame_ns=end>=start ? end-start : 0; s->completed=1;
        latency_record(d,s->frame_ns); d->frame_input_ns=0;
        d->damage.count=d->present_damage.count=0; d->scanout_valid=1; d->restore_cpu_frame=0;
        /* fx-animhw2 round 10: the generation's first complete frame is
         * done. Its whole-output call cleared the mark (present_one); a
         * frame that went out in parts leaves a record, because the kernel
         * then has no desktop frame for this generation. */
        if (d->generation_frame && !generation_strips) {   /* round 11 (F4): kept over LOGON's strips */
            if (generation_reveal && d->display_start_mode && d->frame_valid && !d->animation.active && !d->animation.hold.active) {
                /* The screen is the desktop's now and RAM holds it (every
                 * strip was composed or precomposed into it): the next frame
                 * presents the whole output as one call (present_box) and
                 * composes nothing. Not in the last strip's own frame: on the
                 * T23 model that call is 20 ms of the 23.5 ms frame, and no
                 * strip of the reveal may run past the refresh. The pixels
                 * are those already shown: nothing on the screen moves. */
                d->direct_settling=1;   /* through the composition path, whose presents carry present_damage */
                desk_damage_add(&d->present_damage,(struct desk_box){0,0,(int)d->width,(int)d->height},d->width,d->height);
            } else {
                /* The strips of a generation the kernel waits for no whole
                 * call of (the session's own first frames, a lease return:
                 * display_present_returned accepts any present) are not
                 * recorded; any other frame that went out in parts is, a
                 * session mode set whose call could not follow is too. */
                if (!generation_reveal || d->display_start_mode)
                    fprintf(stderr,"[desktop] generation-frame generation=%u presents=%llu whole=0\n",d->accel_generation,(unsigned long long)s->presents);
                d->generation_frame=0;
            }
        }
        reveal_end(d,frame_begin,end,1);   /* fx-animfluid */
        {   /* fx-animfluid: the image's place the screen shows now (desk_animation_hold_back's) */
            struct desk_sprite *sp=&d->animation.sprite;
            sp->prev_box=d->animation.box; sp->prev_alpha=sp->alpha; sp->prev_shown=sp->shown; sp->prev_age=d->animation.last_age;
        }
        d->last_frame_ns=frame_begin;
        if (d->animation.final_cpu==1) d->animation.final_cpu=2;   /* fx-animsmooth: the open's exact last frame is shown */
        interaction_frame(d,frame_begin,end);
        animation_frame(d,frame_begin,end);   /* fx-deskmotion */
        /* fx-animhw: the frame's work beside its slice, smoothed, sizes the
         * next slice (hold_fit). */
        struct desk_hold *ah=&d->animation.hold;
        if (ah->active) {
            uint64_t total=end-frame_begin, other=total>ah->frame_stage_ns ? total-ah->frame_stage_ns : 0;
            ah->other_ns=ah->other_ns ? (ah->other_ns*3u+other)/4u : other;
        }
        ah->frame_stage_ns=0;
    } else {
        d->scanout_valid=0;
        reveal_end(d,frame_begin,time_now(d),0);   /* fx-animfluid */
        if (d->accel) d->cursor_dirty=1;
        /* The copied source no longer exists in RAM; retries reconstruct. */
        for (unsigned i=0;i<d->move_damage.count;i++)
            desk_damage_add(&d->damage,d->move_damage.boxes[i],d->width,d->height);
        /* f2-95: only an engine failure leaves scanout unknown, and those
         * paths (engine_failed, screen_copy) already damage the whole frame.
         * A refused CPU present or a lost hardware cursor keeps its damage:
         * the rows written before it are the composed pixels, so the retry
         * composes and presents the same region, not a full frame. */
    }
    d->copy_pending=0; d->move_damage.count=0;
    if (copy_watch==d) { copy_watch=NULL; d->copy_changed.count=0; }   /* fx-animhw2 round 8: the planned copy is made or given up */
    s->input_ns=d->pending_input_ns; s->input_lag_ns=d->pending_input_lag_ns;
    d->pending_input_ns=d->pending_input_lag_ns=0;
    d->stats.frames++; d->stats.damage_px+=s->damage_px; d->stats.scene_px+=s->scene_px;
    d->stats.presents+=s->presents; d->stats.lfb_bytes+=s->lfb_bytes;
    d->stats.accel_fills+=s->accel_fills; d->stats.accel_copies+=s->accel_copies;
    d->stats.accel_writes+=s->accel_writes; d->stats.accel_fallback+=s->accel_fallback;
    d->stats.cache_rows+=s->cache_rows; d->stats.scroll_hinted+=s->scroll_hinted;
    d->stats.flip_batch+=s->flip_batch; d->stats.flip_batch_refused+=s->flip_batch_refused;
    d->stats.copy_bytes+=s->copy_bytes;d->stats.compare_px+=s->compare_px;d->stats.direct_px+=s->direct_px;
    d->stats.direct_refused_frame+=s->direct_refused_frame; d->stats.direct_refused_cursor+=s->direct_refused_cursor;
    d->stats.direct_refused_damage+=s->direct_refused_damage; d->stats.direct_refused_geometry+=s->direct_refused_geometry;
    d->stats.composite_ns+=s->composite_ns; d->stats.present_ns+=s->present_ns;
    d->stats.painter_slots+=s->painter_slots;
    /* A GPU image's admission must leave time for the native service turn
     * as well as rendering. Keep the latest playback lead across motions;
     * idle cache frames do not measure an animation's service workload. */
    if (d->animation.active && !d->animation.hold.preparing) {
        d->frame_service_valid=1;
        d->frame_service_ns=frame_begin>d->now_ns ? frame_begin-d->now_ns : 0;
        if (d->frame_service_ns>DESK_FRAME_NS/4u) d->frame_service_ns=DESK_FRAME_NS/4u;
    }
    uint64_t slot=frame_begin;
    if (d->next_frame_ns && d->next_frame_ns<=frame_begin)
        slot=d->next_frame_ns+(frame_begin-d->next_frame_ns)/DESK_FRAME_NS*DESK_FRAME_NS;
    uint64_t deadline=slot+DESK_FRAME_NS;
    /* Processing overruns measure work against a full frame budget. A new
     * update arriving just before a phase boundary is not an overrun. Idle
     * slots and wake-up lateness still preserve the absolute next-slot phase. */
    uint64_t budget=frame_begin+DESK_FRAME_NS;
    if (end>budget) { s->overruns=1;s->dropped=(end-budget)/DESK_FRAME_NS+1; }
    /* fx-26: a frame that ends after the next boundary lets the next frame
     * start at once instead of waiting for the boundary after (there is no
     * vertical retrace to lock to: VBE reports no refresh, DESK_FRAME_NS).
     * The lost slot turned every frame that started late in its slot
     * (scheduler wake-up lateness, the first motion after an idle slot) and
     * ran past the boundary into a 33 ms gap, halving a drag on the T23
     * (f441c5bd: 25-47 frames a second with the CPU 40-50 % idle). Windows
     * 98 draws as soon as the window moved. The next frame still starts at
     * least one slot after this one started (the rate cap), never later than
     * the old rule; the phase then follows that start. */
    if (end>deadline) deadline=end>budget ? end : budget;
    d->stats.overruns+=s->overruns; d->stats.dropped+=s->dropped;
    s->frame_p95_ns=d->stats.frame_p95_ns; s->frame_max_ns=d->stats.frame_max_ns;
    if (complete) d->refused_frames=0;
    else {
        uint64_t retry=refused_frame_time(d,end);
        if (d->refused_frames>=DESK_REFUSED_FRAMES && retry>deadline) deadline=retry;
    }
    /* fx-deskaccel: a frame that waited for vertical blank schedules the
     * next one just before the following blank (phase lock to the refresh). */
    if (desk_accel_frame_deadline) deadline=desk_accel_frame_deadline(d,frame_begin,end,deadline);
    if (complete && d->animation.active && !d->animation.hold.preparing && d->time_ns) {
        /* Reserve the next image's work BEFORE its publication deadline.
         * Start-phase pacing adds an increase in rendering cost to the
         * displayed interval. Use completed CPU work plus one refresh,
         * and price growth with the measured current frame. For a queued
         * GPU copy this is an earlier bound than its publication; the next
         * frame's fence retains completion backpressure. The service
         * turn and a small scheduling reserve belong before that deadline
         * too; never sleep into the following display period. */
        struct desk_box next;
        int alpha;
        uint64_t work=end>frame_begin ? end-frame_begin : 0;
        uint64_t pixels=(uint64_t)d->animation.box.w*(uint64_t)d->animation.box.h;
        uint64_t estimate=work;
        if (desk_animation_place_next(d,&next,&alpha)) {
            uint64_t np=(uint64_t)next.w*(uint64_t)next.h;
            if (pixels && np>pixels) estimate=work*np/pixels;
            /* The first translucent frame changes engines. Its CPU image
             * cannot be priced from the preceding queued GPU submission. */
            if (alpha<256 && desk_anim3d_owned(d,NULL) && estimate<DESK_SPRITE_CPU_FRAME_NS)
                estimate=DESK_SPRITE_CPU_FRAME_NS;
        } else if (d->animation.hold.at_end && d->animation.hold.prefill) {
            estimate=DESK_HOLD_FRAME_NS;
        }
        uint64_t service=frame_begin>d->now_ns ? frame_begin-d->now_ns : 0;
        uint64_t lead=estimate+service+DESK_HOLD_OTHER_NS;
        deadline=end+(lead<DESK_FRAME_NS ? DESK_FRAME_NS-lead : 0);
        uint64_t ready=desk_anim3d_ready_ns(d);
        if (ready>service && ready-service>deadline) deadline=ready-service;
        /* fx-uiperf round 2 (D1): an image still at its first place, waiting
         * for its first refreshes' scene (desk_hold_first_wait), shows nothing
         * new: the next slice follows at once, as the preparation's frames
         * did, not a refresh later (deskaccel animations close-656x477: four
         * 12.6 ms slices took five refreshes, 254 ms from the click to the
         * commit against the old order's 242). */
        if (desk_hold_first_wait(d)) deadline=end;
    }
    d->next_frame_ns=deadline;
    if (complete && d->animation.hold.preparing==2) {
        d->animation.hold.preparing=3;
        /* Begin on the next display sample, not the end of this service
         * slice. Otherwise its remaining fraction of a refresh consumes
         * playback and pushes the final copy/commit one phase late. */
        uint64_t ready=d->time_ns ? (d->animation.hold.at_end ? deadline : end) : d->now_ns;
        d->animation.started=ready;
        uint64_t click=d->animation.stats.click_ns;
        d->animation.stats.prep_ns=ready>click ? ready-click : 0;
    }
    if (complete && desk_gfx_complete) for (int i=0;i<DESK_CLIENTS;i++) {
        struct desk_client *c=&d->clients[i];
        if (c->gfx_pending) desk_gfx_complete(d,i,c->minimized || c->collapsed ? -EAGAIN : 0,end,deadline);
    }
    if (complete && d->play_frame) {
        uint32_t seen[DESK_CLIENTS],sources[DESK_CLIENTS]; unsigned count=0;
        for (unsigned i=0;i<DESK_CLIENTS;i++) {
            struct desk_client *c=&d->clients[i];
            if (!c->play_dirty || !c->play_drawn || !desk_scene_visible(d,c) || c->collapsed) continue;
            c->play_dirty=0;
            unsigned j=0; while (j<count && seen[j]!=c->pid) j++;
            if (!c->pid) continue;
            if (j==count) { seen[count]=c->pid; sources[count++]=0; }
            sources[j] |= c->gl_present_request ? 2u : 1u;
        }
        for (unsigned i=0;i<count;i++) d->play_frame(d,seen[i],sources[i]);
    }
    if(complete && desk_v3_present_complete)desk_v3_present_complete(d);
    /* fx-deskopen: a committed hold's rows served this frame's present. */
    if (d->animation.hold.committed) desk_hold_drop(d);
    if (d->workload_trace) desk_trace_frame(d,1,end);
    /* What this frame kept back is the debt from now on. It goes back
     * into the damage list too, so everything that asks whether the
     * screen is settled sees it. A refused frame showed nothing: what it
     * admitted stays owed. */
    /* fx-animhw2 round 8: rows were planned around a copy (some admitted at
     * its destination, some booked as carried there) and the frame made
     * no copy (the engine was reset, the frame went another way): every
     * one of those rows is still owed where it was. */
    if (!completion_moved)
        for (unsigned k=0;k<d->completion_carry.count;k++)
            desk_damage_add(&completion_deferred,d->completion_carry.boxes[k],d->width,d->height);
    d->completion_landed.count=d->completion_carry.count=0;
    for (unsigned k=0;k<completion_deferred.count;k++)
        desk_damage_add(&d->damage,completion_deferred.boxes[k],d->width,d->height);
    if (complete) d->completion_owed=completion_deferred;
    else for (unsigned k=0;k<completion_deferred.count;k++)
        desk_damage_add(&d->completion_owed,completion_deferred.boxes[k],d->width,d->height);
    if (complete) completion_repair_end(d);   /* fx-animoff */
    if (!d->completion_owed.count) playback_debt=0;   /* fx-uiperf round 2 */
    if (completion_frame_px && complete) {
        /* The frame's work for the pixels it composed and presented: all of
         * it, less the waits for the display (vertical blank, beam, flip)
         * and the window copy's own time. */
        uint64_t work=end>frame_begin ? end-frame_begin : 0, waited=desk_accel_waited_ns(d);
        waited=waited>completion_waited ? waited-completion_waited : 0;
        work=work>waited ? work-waited : 0;
        work=work>copy_ns ? work-copy_ns : 0;
        if (completion_ordinary) {
            /* Round 11 (F1, F2): by the pixels it composed (scene_px, not
             * its damage), and one frame never dominates what was kept: a
             * frame preempted or on a cold path measured 2-40 times the
             * usual price and throttled the next open for 8-33 refreshes.
             * Its sample is held within a factor of two of the kept rate
             * and moves that rate by a quarter (DESK_COMPLETION_ORDINARY_WEIGHT),
             * as copy_ps follows a cheaper copy. A machine that really
             * changed (another depth, the engine lost) is followed within a
             * few frames: twelve frames reach 98 % of a threefold price. */
            uint64_t px=s->scene_px, kept=completion_learnt_ps(d);
            if (!completion_carried && px>=DESK_COMPLETION_PLAIN_PX) {
                uint64_t ps=work*1000ull/px;
                if (!kept) { d->completion_ns+=ps*px/1000ull; d->completion_px+=px; }
                else {
                    if (ps>kept*2u) ps=kept*2u;
                    if (ps<kept/2u) ps=kept/2u;
                    ps=(kept*(DESK_COMPLETION_ORDINARY_WEIGHT-1u)+ps)/DESK_COMPLETION_ORDINARY_WEIGHT;
                    d->completion_ns=ps*d->completion_px/1000ull;
                }
            }
        } else {
            /* fx-ptdesk: a debt frame's sample is averaged in at its pixels'
             * weight as before (a dearer one thus counts at once: the next
             * share must fit the refresh at the true price, round11-cheap).
             * One over twice the rate kept before it may be a stall (the
             * frame thread preempted, a cold path): from then on, until a
             * sample is back within three quarters of the rate, a cheaper
             * sample replaces the rate, no faster than halving it a frame.
             * Averaged, after one repair frame preempted for 150 ms (the
             * shortcut worker lent the normal step while its rescan held the
             * icon cache, desktop.c links_priority_lend) the rate stood at
             * the ceiling (DESK_HOLD_RATE_MAX_PS: two rows of 1024 a
             * refresh) and the small shares that followed, each carrying the
             * frame's fixed work, diluted it only slowly: the lease-2 screen
             * of acc-t23 runs 167903c6 and 16c7892f showed 94 rows a second
             * after the loss (deskopen_test.c ptdesk_lease_repair: 24-268
             * frames, 12-54 without the stall).
             * Only a lost screen's repair (repair_record.active, set by
             * completion_repair_begin and kept to its last frame) marks a
             * stall: the other debt (a raise's refocus, a late invalidation)
             * keeps the plain average, which test_deskaccel test_anim3d's
             * round 2/5 drag comparison holds within 0.05 ms (the lead,
             * 2026-12-09: the unrestricted mark raised the T23 model's
             * refocus from 14.25 to 18.67 ms). */
            uint64_t kept=completion_learnt_ps(d), px=completion_frame_px, ps=work*1000ull/px; int held=0;
            if (!repair_record.active) d->completion_dear=0;
            else if (kept && ps>kept*2u) d->completion_dear=1;
            if (kept && d->completion_dear && ps<kept) {
                if (ps<kept/2u) { ps=kept/2u; held=1; }
                if (ps*4u>=kept*3u) d->completion_dear=0;
                d->completion_ns=ps*(d->completion_px+px)/1000ull; d->completion_px+=px;
            } else { d->completion_ns+=work; d->completion_px+=px; }
            repair_record_frame(d,frame_begin,end,work,px,kept,held);
        }
    }
    /* fx-ptdesk: the repair's record, once its last row went out (or it ended otherwise). */
    if (repair_record.active && !d->completion_repair) { repair_record_write(d,end,!d->completion_owed.count); repair_record.active=0; }
    if (restore_record.active) {   /* fx-restoreframe item 1 */
        uint64_t waited=desk_accel_waited_ns(d);
        restore_record_frame(d,frame_begin,end,s,waited>completion_waited ? waited-completion_waited : 0,complete);
    }
    /* fx-animhw2 round 9 (F3): the price of a carried pixel, from every
     * frame that moved a window by copy. A dearer frame counts at once, a
     * cheaper one by a quarter: the debt's share is never sized by a copy
     * cheaper than the last one was. */
    if (completion_moved && complete && copy_px>=DESK_COPY_MEASURED_PX) {
        uint64_t ps=copy_ns*1000ull/copy_px;
        if (ps<DESK_COPY_MIN_PS) ps=DESK_COPY_MIN_PS;
        d->copy_ps=!d->copy_ps || ps>d->copy_ps ? ps : (d->copy_ps*3u+ps)/4u;
    }
    /* The budgeted mode ends with the completion it belongs to: the hold
     * done and its debt paid, whatever else keeps repainting. */
    if (!d->animation.hold.active && !d->completion_owed.count && complete) {
        d->completion_slicing=0;
        d->completion_dear=0;   /* fx-ptdesk */
        /* fx-animhw2 round 10 (finding 5): the rate measured so far (by this
         * episode's frames, or by an ordinary frame) is kept, at the weight
         * of one measurement (DESK_COMPLETION_MEASURED_PX), so the next
         * episode's first frame is sized by it and later frames, tens of
         * thousands of pixels each, replace it at once. Cleared, an open's
         * first frame was composed whole at any price (18 and 27 ms where
         * a pixel costs 200 and 300 ns). */
        if (d->completion_px>DESK_COMPLETION_MEASURED_PX) {
            d->completion_ns=d->completion_ns/d->completion_px*DESK_COMPLETION_MEASURED_PX+
                d->completion_ns%d->completion_px*DESK_COMPLETION_MEASURED_PX/d->completion_px;
            d->completion_px=DESK_COMPLETION_MEASURED_PX;
        }
    }
    return complete ? 0 : -1;
}
uint64_t desk_launch_wait(const struct desktop *d, uint64_t now)
{
    /* A stalled app must not make the desktop poll faster forever. */
    for (int i=0; i<DESK_CLIENTS; i++) {
        const struct desk_client *c=&d->clients[i];
        /* Worker completions and Win32 channel input wake the loop themselves;
         * kernel-owned feedback must not enable legacy startup polling. */
        if (c->channel>=0 && c->awaiting_frame && !c->launch_feedback_remote && !c->spawn_pending && now>=c->launched_ns &&
            now-c->launched_ns<5000000000ull) return 1000000;
    }
    return 10000000;
}
