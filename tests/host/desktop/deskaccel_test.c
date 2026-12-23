/* fx-deskaccel: hardware-composited desktop, host evidence.
 *
 * The production compositor (apps/desktop/compositor.c) and the 2D backend
 * (apps/desktop/accel_backend.c) run over a fake display whose 2D engine is
 * the backend's own CPU model of the EXA operations (desk_accel_software:
 * Solid, Copy with EXA directions, UploadToScreen) on a 1024x2048 video
 * memory (scanout rows 0-767, engine-only rows 768-2047, as the T23's
 * SuperSavage IX/C offers them). Virtual time with the T23 rates of
 * t23_cpu_model_test.c, plus the engine's own execution time, which is on
 * the desktop's critical path because the kernel's legacy engine requests
 * are synchronous (owner.c copy_rect/fill_rect sync before returning).
 *
 * Diagnostics, not gates of the hardware (AGENTS.md driver rule 1): the
 * engine model's pixels are compared with the software composition.
 *
 *   ENGINE_NS_PX 10  engine pixel (32 bpp blit/fill/host write executed by
 *                    the engine), assumption; sensitivity printed at 5/20.
 *   REFRESH_NS 16700000  the panel's refresh (the backend measures it).
 *   VT_LINES 806, VSYNC_LINE 771  the CRTC's vertical total and sync start
 *                    (VESA DMT 1024x768 at 60 Hz): a retrace starts at line
 *                    771, scan line 0 follows 35 lines (0.725 ms) later
 *                    (round 6; round 2-5: a 0.6 ms blank before line 0).
 *   RECORD_US        round 6: per batch record, the kernel executor's
 *                    validation, native call or swdib replay and engine sync
 *                    beyond ENGINE_US (0 in the round 1-5 tables; the T23
 *                    profile calibrates it on the a92b2aa0 drag record).
 * SPDX-License-Identifier: MIT */
#include "fake.h"
#include "../../../apps/libdeskui/deskui.h"
#include "../../../apps/desktop/accel_backend.h"
#include "../../../apps/desktop/anim3d.h"
#include "../../../apps/libdeskui/wait_time.h"
#include <ciuki/display_batch.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef ANIMHW2_PARENT
/* The only adapter for the API absent from the frozen parent. This is the
 * parent's desktop.c:334-342 wake policy, not a production source patch. */
static uint64_t desk_animation_wake(struct desktop *dp, uint64_t now)
{
    if (!desk_frame_due(dp,now) && dp->next_frame_ns<=now)
        dp->next_frame_ns+=(1+(now-dp->next_frame_ns)/DESK_FRAME_NS)*DESK_FRAME_NS;
    return desk_frame_time(dp,now);
}
/* fx-uiperf round 3: the round-3 rule and records the frozen parent lacks
 * (it keeps the 3D path; no measurement is kept). */
static int desk_anim3d_cpu_yield_disabled;
static void desk_anim3d_first_note(int gpu, int opening, int prestaged, uint64_t ns) { (void)gpu; (void)opening; (void)prestaged; (void)ns; }
#endif

/* Account for actual allocation/free calls, independent of LeakSanitizer's
 * ptrace-dependent process-exit check. Keep only the two implicated sites;
 * fixture surfaces and unrelated caches are outside this ledger. */
#undef malloc
#undef calloc
#undef free
enum { ALLOC_HALF, ALLOC_STATE, ALLOC_KINDS };
static uint64_t reduced_outputs, reduced_outputs0;
#ifndef ANIMHW2_PARENT
extern void (*desk_sprite_reduce_hook)(uint64_t);
static void reduced_work(uint64_t outputs) { reduced_outputs+=outputs; }
#endif
static struct { void *p; size_t bytes; unsigned kind; } live_allocs[64];
static struct { unsigned allocated, freed; size_t live_bytes; } alloc_counts[ALLOC_KINDS];
static void allocation_balanced(void)
{
    for (unsigned i=0;i<ALLOC_KINDS;i++) {
        assert(alloc_counts[i].allocated==alloc_counts[i].freed);
        assert(!alloc_counts[i].live_bytes);
    }
}
static void allocation_report(void)
{
    allocation_balanced();
    printf("PASS fx-u13leak allocations: half=%u/%u state=%u/%u live_bytes=0\n",
           alloc_counts[ALLOC_HALF].allocated,alloc_counts[ALLOC_HALF].freed,
           alloc_counts[ALLOC_STATE].allocated,alloc_counts[ALLOC_STATE].freed);
}
static void *allocation_record(void *p, size_t bytes, const char *file, const char *function)
{
    unsigned kind;
    if (!p) return p;
    if (strstr(file,"apps/desktop/compositor.c") && !strcmp(function,"sprite_half")) {
        kind=ALLOC_HALF;
#ifdef ANIMHW2_PARENT
        reduced_outputs+=bytes/4u; /* the parent computes every row at allocation */
#endif
    }
    else if (strstr(file,"apps/desktop/accel_backend.c") && !strcmp(function,"state")) kind=ALLOC_STATE;
    else return p;
    for (unsigned i=0;i<sizeof(live_allocs)/sizeof(*live_allocs);i++) if (!live_allocs[i].p) {
        live_allocs[i].p=p; live_allocs[i].bytes=bytes; live_allocs[i].kind=kind;
        alloc_counts[kind].allocated++; alloc_counts[kind].live_bytes+=bytes;
        return p;
    }
    assert(!"fx-u13leak allocation ledger full");
    return p;
}
void *deskaccel_malloc(size_t bytes, const char *file, const char *function)
{ return allocation_record(malloc(bytes),bytes,file,function); }
void *deskaccel_calloc(size_t count, size_t bytes, const char *file, const char *function)
{
    void *p=calloc(count,bytes);
    return allocation_record(p,p ? count*bytes : 0,file,function);
}
void deskaccel_free(void *p)
{
    if (p) for (unsigned i=0;i<sizeof(live_allocs)/sizeof(*live_allocs);i++) if (live_allocs[i].p==p) {
        unsigned kind=live_allocs[i].kind;
        alloc_counts[kind].freed++; alloc_counts[kind].live_bytes-=live_allocs[i].bytes;
        live_allocs[i].p=NULL;
        break;
    }
    free(p);
}
#define malloc(n) deskaccel_malloc((n),__FILE__,__func__)
#define calloc(n,s) deskaccel_calloc((n),(s),__FILE__,__func__)
#define free(p) deskaccel_free(p)

#define ENTRY_US 3.0
#define COMPOSE_NS 12.0
#define LFB_NS_B 7.46
#define WRITE_NS_B 7.46
#define RAM_NS_B 1.67
#define CMP_NS_B 3.0
#define ENGINE_US 2.0
#define REFRESH_NS 16700000ull
#define VT_LINES 806ull
#define VSYNC_LINE 771ull
#define BEAM_FIRST_NS ((VT_LINES-VSYNC_LINE)*REFRESH_NS/VT_LINES)
#define ROW_SCAN_NS(r) (BEAM_FIRST_NS+(uint64_t)(r)*REFRESH_NS/VT_LINES)
static double engine_ns_px=10.0, record_us=0.0;
/* fx-deskmotion: the T23 profile's composition and swdib replay costs (the
 * defaults are the round 1-6 constants). */
static double compose_ns=COMPOSE_NS, replay_ns_b=LFB_NS_B;
/* fx-animhw: CIUKI_ACCEL_WRITE as the kernel runs it (grants.c accel_write):
 * the rows go through one 4 KiB staging page, a band at a time, and each
 * band is a separate presenter call (lock, present_begin, the driver's
 * write and its idle wait). write_ns_b is the host-data rate (the Savage:
 * BCI host-data words, uncached MMIO writes), band_us each band's own cost.
 * The defaults are the round 1-6 constants (no band cost). */
static double write_ns_b=WRITE_NS_B, band_us=0.0;
/* fx-animfluid round 4: a kernel whose off-screen WRITE is a write-combined
 * CPU copy (CIUKI_ACCEL_CAP_OFFSCREEN_WC; fbdev.c offscreen_cpu_write): each
 * 4 KiB band costs its copy from user memory into the staging page (RAM),
 * its copy into video memory at the row present's rate (the same CPU store
 * into WC memory: 6.33 ns a byte on the T23, LFB_NS_B in the model) and
 * WC_BAND_US of presenter lock, engine check and drain; no engine work. */
#define WC_BAND_US 4.0
static int offscreen_wc;
static int refresh_supported=1;

static struct desktop d;
static uint64_t vnow;
static int timed_frame;
/* fx-animsmooth (smooth_run below): the trial machine's clock, other tasks and turn work */
static int smooth_trial;                  /* 1: the desktop's clock in whole milliseconds (the code before fx-animsmooth) */
static uint64_t smooth_turn_ns;           /* the turn's work before each frame (heartbeat, input settings, IPC) */
static uint64_t intf_period, intf_burst;  /* device-level work (PIO reads, SMIs): a burst of intf_burst every intf_period */
/* the focused program still starting, at the compositor's own level 9: round
 * robin, a burst of peer_burst every peer_period while the desktop runs, unless
 * the compositor's frame boost (abi.h CIUKI_PRIORITY_FRAME) is granted */
static uint64_t peer_period, peer_burst;
static int smooth_boost, smooth_boosted;
/* fx-u13anim: include the native millisecond poll and a cold preparation
 * delay. The older replay advanced straight to exact ns deadlines and
 * charged no time for the image/hold captured outside a frame. */
static int u13_replay, u13_preparing, u13_cold, u13_prep_only;
/* upd13c netlog 3501-3502: 149142 image pixels, sprite_max_us=13858;
 * 7 frames in 203 ms, busy_us=81931, gap_max_us=22242. Count scalar
 * sampling/blending as well as RAM traffic; reproduce the native sleep
 * decision after post-render work crosses its next-frame deadline. */
static int animhw2_replay, animhw2_diagnostic;
static uint64_t injected_present_ns, injected_present_cost;
static uint64_t diagnostic_producer_ns=300000000ull;
static int qualified_rgb565; /* admitted-GPU regressions, separate from the 32-bit hardware replay */
static const uint64_t animhw2_sprite_ps=45000;
static unsigned animhw2_overdue;
#ifndef ANIMHW2_PARENT
static void trace_flush_wait(void);
static void trace_arm_wait(void);
#endif
static unsigned u13_queued;
static uint64_t u13_click_write_px;   /* fx-hostred: k.write_px when the open's click turn began */
static unsigned u13_exact_queued;
static int u13_composed, u13_browser, u13_repaint;
static int u13_producer=-1;
static unsigned u13_repaints;
/* Only publication events can advance displayed motion. CPU frames publish
 * at return; queued images publish from the simulated completion event. */
static struct {
    int observing, alpha;
    struct desk_box box;
    uint64_t first, last, gap;
    unsigned frames, repeats;
} u13_motion;
static void u13_displayed(struct desk_box box, int alpha, uint64_t at)
{
    if (!u13_motion.observing) return;
    if (u13_motion.frames) {
        if (at<u13_motion.last) return;
        if (!memcmp(&box,&u13_motion.box,sizeof(box)) && alpha==u13_motion.alpha) {
            u13_motion.repeats++; return;
        }
        uint64_t gap=at-u13_motion.last;
        if (gap>u13_motion.gap) u13_motion.gap=gap;
    } else u13_motion.first=at;
    u13_motion.box=box; u13_motion.alpha=alpha;
    u13_motion.last=at; u13_motion.frames++;
    if (getenv("U13_TRACE")) printf("PUBLISH at=%llu box=%d,%d,%d,%d alpha=%d\n",
                                   (unsigned long long)at,box.x,box.y,box.w,box.h,alpha);
}
static uint64_t u13_sprite_px0, u13_sprite_extra_ps;
static uint64_t u13_prepare_ns;
static void u13_prepare_begin(void);
static void u13_prepare_end(void);
static uint64_t smooth_wall_of(uint64_t start, uint64_t work);
static int smooth_frame_boost(unsigned ms) { smooth_boosted=ms>0; return 0; }
static uint32_t *video;              /* 1024 x 4096 video memory (rows [0, vram_rows) offered) */
/* fx-anim3d round 4: the video rows the fake kernel offers (OFFSCREEN, FLIP,
 * the batch's video target): 2048 for every scenario of before, 3791 for the
 * 2D comparison over a resident maximised window (the T23's 16 MiB: the
 * screen's 768 rows and the 12,382,208-byte off-screen heap the 3D client
 * takes whole, savage2d_cache_transfer). */
static uint32_t vram_rows=2048;
static struct desk_accel_surface model;
static unsigned caps=3;
static int vblank_supported=1, fail_copy_at, copy_count, flip_supported=1;
/* Round 3: the first row the display shows (CIUKI_ACCEL_FLIP); writes that
 * reached the shown page during a flip frame, or while page 1 was shown. */
static uint32_t display_row, cache_epoch=1;
static uint64_t front_writes;
static struct {
    uint64_t entries, engine_ops, engine_px, write_px, vblank_ns, vblanks, flips;
    uint64_t spin_ns, records, batches;   /* round 6: user-space waits on the clock; batch records and batches */
    uint64_t replay_bytes;   /* round 5: batch records swdib replays with the CPU (not native) */
    /* fx-deskmotion2: marked copies (EXA markers): queued pixels, and the
     * CPU time spent waiting for the engine (WAIT_MARKER, or a kernel access
     * that syncs first: a CPU present, a batch, a synchronous request). */
    uint64_t marked_px, marker_ns, markers;
    uint64_t write_bands;   /* fx-animhw: 4 KiB staging bands of CIUKI_ACCEL_WRITE */
    uint64_t wc_px, wc_bands;   /* fx-animfluid round 4: off-screen WRITE pixels/bands copied write-combined */
    uint64_t gpu_ns;   /* fx-anim3d: the 3D backend's time (fake_gpu below), on the desktop's thread */
} k, t0;
/* fx-deskmotion2: the engine's own timeline. A marked copy starts when the
 * engine is free (at once, or after the copies queued before it) and runs
 * engine_ns_px a pixel while the CPU goes on; markers_off models a kernel
 * without them (COPY ignores the flag and completes before returning). */
static uint64_t engine_busy_until;
static int markers_off;
static uint64_t memcmp_bytes, cmp0;
int __real_memcmp(const void *, const void *, size_t);
int __wrap_memcmp(const void *a, const void *b, size_t n) { memcmp_bytes+=n; return __real_memcmp(a,b,n); }
static struct desk_frame_stats f0;

static double frame_cost_ns(void)
{
    const struct desk_frame_stats *f=&d.frame_stats;
    return (double)(k.entries-t0.entries)*ENTRY_US*1000.0+(double)(f->scene_px-f0.scene_px)*compose_ns+
        (double)(f->lfb_bytes-f0.lfb_bytes)*LFB_NS_B+(double)(k.write_px-t0.write_px)*4.0*write_ns_b+(double)(k.write_bands-t0.write_bands)*band_us*1000.0+
        (double)(f->copy_bytes-f0.copy_bytes)*RAM_NS_B+(double)(memcmp_bytes-cmp0)*CMP_NS_B+
        (double)(k.engine_ops-t0.engine_ops)*ENGINE_US*1000.0+(double)(f->compare_px-f0.compare_px)*8.0*CMP_NS_B+
        (double)(k.engine_px-t0.engine_px)*engine_ns_px+(double)(k.vblank_ns-t0.vblank_ns)+
        (double)(k.replay_bytes-t0.replay_bytes)*replay_ns_b+(double)(k.spin_ns-t0.spin_ns)+
        (double)(k.records-t0.records)*record_us*1000.0+(double)(k.marker_ns-t0.marker_ns)+
        (double)(k.wc_px-t0.wc_px)*4.0*(LFB_NS_B+RAM_NS_B)+(double)(k.wc_bands-t0.wc_bands)*WC_BAND_US*1000.0+
        (double)(k.gpu_ns-t0.gpu_ns)+(double)injected_present_cost+
        /* Source reduction: 4 reads + 1 write per output, plus scalar
         * arithmetic. 45 ns/output is an explicit estimate, not a measured
         * reduction benchmark. Count source area even for a tiny first frame. */
        (animhw2_replay ? (double)(reduced_outputs-reduced_outputs0)*(20.0*RAM_NS_B+45.0) : 0)+
        /* An opaque sheet uses row memcpy, not the scalar scaler/blender. */
        (double)(d.animation.sprite.px>u13_sprite_px0 ? d.animation.sprite.px-u13_sprite_px0 : 0)*
        (d.animation.sprite.slide && d.animation.sprite.alpha>=256 ? 0 : u13_sprite_extra_ps)/1000.0;
}
/* fx-anim3d: the 3D backend's work in an idle turn (the calibration) takes
 * that turn's time (idle below); its work in the click's turn (the device's
 * OPEN in desk_anim3d_prepare) delays the first frame (animation_run). */
static int idle_step;
static uint64_t idle_gpu_ns, click_gpu_ns;
static uint64_t preparation_work_ns, preparation_source_px;
static uint64_t u13_click_ns;   /* fx-uiperf round 2: the click's virtual time (first_move_ms) */
static void u13_prepare_begin(void)
{
    if (!u13_replay) return;
    u13_preparing=1; u13_click_ns=vnow;
    if (animhw2_replay) {
        t0=k; f0=d.frame_stats; cmp0=memcmp_bytes;
        u13_sprite_px0=d.animation.sprite.px; reduced_outputs0=reduced_outputs;
        timed_frame=1;
    }
}
static void u13_prepare_end(void)
{
    if (!u13_preparing) return;
    if (animhw2_replay) {
        uint64_t work=(uint64_t)frame_cost_ns(); timed_frame=0;
        preparation_work_ns=work;
        preparation_source_px=(reduced_outputs-reduced_outputs0)*4u;
        vnow=smooth_wall_of(vnow,work);
    } else vnow+=u13_prepare_ns;
    u13_preparing=0;
}
static uint64_t vclock(void) { return timed_frame ? vnow+(uint64_t)frame_cost_ns() : vnow+idle_gpu_ns+click_gpu_ns; }
/* fbdev's exaWaitSync: the kernel waits for a queued marked copy before any
 * CPU access to the frame buffer or another synchronous engine request. */
static void model_settle(void)
{
    uint64_t now=vclock();
    if (engine_busy_until>now) k.marker_ns+=engine_busy_until-now;
}

/* ---- beam race (round 2): which rows of the dragged window a refresh shows
 * new and which old. Blanks start at multiples of REFRESH_NS (the model's
 * VBLANK); row r is scanned ROW_SCAN_NS(r) later (round 6: the CRTC model).
 * Each engine copy writes its rows in its own direction (EXA ydir), one row
 * per width*engine_ns. A refresh that shows some rows of the moved window new
 * and others old is a torn frame. */
static int tear_window=-1, tear_variant;
static struct { int row; uint64_t at; } tear_rows[4096];
static unsigned tear_count;
static uint64_t torn_frames, tear_frames, torn_down;
/* Round 3: a write that lands in the page being shown: in a flip frame, or
 * while page 1 is shown, that is a defect (the beam may scan it). */
static void front_check(int32_t y, uint32_t h)
{
    if ((d.flip_frame || display_row) && y<(int32_t)display_row+768 && y+(int64_t)h>(int64_t)display_row) front_writes++;
}
static void tear_record(const struct ciuki_rect *r, int ydir, uint64_t start)
{
    /* Only rows of the page being shown race the beam (round 3). */
    if (tear_window<0 || !timed_frame || r->dst_y<(int32_t)display_row || r->dst_y>=(int32_t)display_row+768) return;
    int y0=r->dst_y-(int)display_row;
    struct desk_box o=d.clients[tear_window].frame;   /* the window itself, not its shadow */
    if (r->dst_x<o.x || y0<o.y || r->dst_x+(int)r->width>o.x+o.w || y0+(int)r->height>o.y+o.h) return;
    uint64_t per=(uint64_t)((double)r->width*engine_ns_px);
    for (uint32_t n=0;n<r->height && tear_count<4096;n++) {
        int row=y0+(int)(ydir<0 ? r->height-1-n : n);
        tear_rows[tear_count].row=row; tear_rows[tear_count++].at=start+(n+1)*per;
    }
}
static int tear_frame_end(int down)
{
    if (!tear_count) return 0;
    uint64_t first=UINT64_MAX, last=0;
    for (unsigned i=0;i<tear_count;i++) { if (tear_rows[i].at<first) first=tear_rows[i].at; if (tear_rows[i].at>last) last=tear_rows[i].at; }
    int torn=0;
    for (uint64_t c=first-first%REFRESH_NS;c<=last && !torn;c+=REFRESH_NS) {
        unsigned fresh=0, old=0;
        for (unsigned i=0;i<tear_count;i++) {
            uint64_t beam=c+ROW_SCAN_NS(tear_rows[i].row);
            if (tear_rows[i].at<=beam) fresh++; else old++;
        }
        torn=fresh && old;
        if (torn && getenv("DESKACCEL_TEAR")) {
            fprintf(stderr,"torn variant=%d down=%d cycle+%.3fms rows=%u fresh=%u old=%u copy=%d,%d->%d,%d\n",tear_variant,down,(double)(first-c)/1e6,tear_count,fresh,old,
                d.copy_rect.src_x,d.copy_rect.src_y,d.copy_rect.dst_x,d.copy_rect.dst_y);
            int prev=-1;
            for (unsigned i=0;i<tear_count;i++) if (tear_rows[i].row!=prev+1 || i+1==tear_count) {
                uint64_t beam=c+ROW_SCAN_NS(tear_rows[i].row);
                fprintf(stderr,"  row %d at +%.3fms beam +%.3fms\n",tear_rows[i].row,(double)(tear_rows[i].at-c)/1e6,(double)(beam-c)/1e6);
                prev=tear_rows[i].row;
            } else prev=tear_rows[i].row;
        }
    }
    tear_frames++; torn_frames+=(unsigned)torn; if (torn && down) torn_down++;
    tear_count=0;
    return torn;
}

/* ---- fake display ---- */
static void text_upload(const struct ciuki_rect *);
static const uint32_t *surface_of(int surface, unsigned *stride)
{
    if (surface==d.output) { *stride=d.width; return d.pixels; }
    for (int i=0;i<DESK_CLIENTS;i++)
        if (d.clients[i].window && d.clients[i].surface==surface && d.clients[i].pixels) { *stride=d.clients[i].info.width; return d.clients[i].pixels; }
    assert(!"unknown surface"); return NULL;
}
static void gpu_2d(void);   /* fx-anim3d round 3: a 2D request while the 3D claim is parked */
/* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 6): another process's
 * windowed GL program (fx-glwindow) renders `render` ns of controls each
 * `period`, then its swap copies its window (`copy`). Its claim is parked from
 * its first control: round 3's kernel kept it parked until the display
 * worker's release, 20 ms (SAVAGE3D_MESA_HOLD_US) after its last queued work,
 * and refused every request of the desktop meanwhile (fbdev accel_inflight);
 * round 4's gives the engine back when the swap's copy completed
 * (R3D_WINDOW_RELEASE) and lets the desktop's CPU row presents through the
 * parked claim while nothing it queued writes the scanout (fbdev.c
 * present_begin_cpu), i.e. except during the copy. Engine requests and
 * batches still wait for its controls (the claim is the client's). */
/* fx-gldemo2 (T23 upd12q boot 70): `held`: Graphics Demo's windowed cube,
 * whose claim the kernel never gives back while it renders (its window's
 * region had no published box, so no swap copy released it, and every frame's
 * controls re-armed SAVAGE3D_MESA_HOLD_US): every engine request and batch is
 * refused for as long as it runs. Its jobs run `active` ns of each period
 * (resumed: the presenter is the job's); between them the claim is parked.
 * `old_kernel`: fbdev before fx-gldemo2, whose CPU present (fbdev_present,
 * grant_present's path) and the desktop's cursor requests did not pass a
 * parked claim and whose CACHE_EPOCH read was refused with the rest; the new
 * one lets the CPU present and the pointer through the parked claim and makes
 * a present tile wait for a running job (grants.c GRANT_PRESENT_CLAIM_WAIT_MS),
 * modelled as that wait. cursor_*: the hardware pointer's moves. */
static struct { int on, fixed, held, old_kernel; uint64_t start, period, render, copy, hold, active, refused_cpu, refused_engine, waited_ns;
                uint64_t cursor_moves, cursor_refused, cursor_at; } fgl;
static uint64_t vclock(void);
static int fgl_refuses(int cpu)
{
    if (!fgl.on) return 0;
    uint64_t now=vclock();
    if (now<fgl.start) return 0;
    uint64_t ph=(now-fgl.start)%fgl.period, copy_end=fgl.render+fgl.copy;
    int no=fgl.held ? !cpu || fgl.old_kernel || ph<fgl.active :
           !fgl.fixed ? ph<copy_end+fgl.hold : cpu ? ph>=fgl.render && ph<copy_end : ph<copy_end;
    if (no) { if (cpu) fgl.refused_cpu++; else fgl.refused_engine++; }
    return no;
}
/* fx-gldemo2: the new kernel's present tile waits for the running job instead of refusing. */
static int fgl_cpu_refused(void)
{
    if (!fgl_refuses(1)) return 0;
    if (!fgl.held || fgl.old_kernel) return 1;
    uint64_t ph=(vclock()-fgl.start)%fgl.period, wait=fgl.active-ph;
    fgl.refused_cpu--; fgl.waited_ns+=wait; k.marker_ns+=wait;
    return 0;
}
static int present(int display, int surface, const struct ciuki_rect *r)
{
    if (fgl_cpu_refused()) return -EBUSY;
    (void)display; k.entries++; model_settle(); gpu_2d();
    if (injected_present_ns && timed_frame && d.animation.active && !d.animation.hold.preparing) {
        injected_present_cost+=injected_present_ns; injected_present_ns=0;
    }
    unsigned stride; const uint32_t *src=surface_of(surface,&stride);
    assert(r->dst_y>=0 && r->dst_y+(int64_t)r->height<=768);   /* the CPU present reaches visible rows only */
    front_check(r->dst_y,r->height);
    text_upload(r);
    for (uint32_t y=0;y<r->height;y++)
        for (uint32_t x=0;x<r->width;x++)
            video[((uint32_t)r->dst_y+y)*1024u+(uint32_t)r->dst_x+x]=src[((uint32_t)r->src_y+y)*stride+(uint32_t)r->src_x+x]&0xffffffu;
    return 0;
}
/* Round 4: the batched command transport (DISPLAY_COMMANDS/BATCH/FENCE)
 * over the same video memory, executed by the kernel's own batch validator
 * and software DIB executor (batch.c, swdib.c) as a driver whose native
 * opcodes are batch_native. Target 1 is the scanout (rows 0-767), target 2
 * the engine-only rows 768-2047 (fbdev.c video_target_snapshot). */
static int batch_on;
static uint32_t batch_native=(1u<<CIUKI_CMD_FILL)|(1u<<CIUKI_CMD_WRITE)|(1u<<CIUKI_CMD_MONO)|
                             (1u<<CIUKI_CMD_INVERT)|(1u<<CIUKI_CMD_KEYED);
static struct {
    uint64_t batches, records[16], flip_records[16], page1_records[16], refused;
} bk;
static struct desk_box text_box;   /* a text window's content: CPU/engine uploads into it are counted */
static uint64_t text_upload_px;
static void text_upload(const struct ciuki_rect *r)
{
    if (!text_box.w) return;
    int32_t y=r->dst_y;
    if (y>=768) { if (!d.flip_page || y<(int32_t)d.flip_page || y>=(int32_t)d.flip_page+768) return; y-=(int32_t)d.flip_page; }
    struct desk_box cut;
    if (desk_intersect(text_box,(struct desk_box){r->dst_x,y,(int)r->width,(int)r->height},&cut)) text_upload_px+=(uint64_t)cut.w*cut.h;
}
static int display_info(int display, struct ciuki_framebuffer_info *out)
{
    (void)display; k.entries++;
    *out=(struct ciuki_framebuffer_info){.size=sizeof(*out),.width=d.width,.height=d.height,
        .bpp=qualified_rgb565 || (u13_replay && !animhw2_replay) || (getenv("DESKACCEL_BPP") && atoi(getenv("DESKACCEL_BPP"))==16) ? 16u : 32u,.generation=55};
    if (batch_on) {
        out->red_size=out->blue_size=out->bpp==16 ? 5 : 8;
        out->green_size=out->bpp==16 ? 6 : 8;
        out->red_pos=out->bpp==16 ? 11 : 16; out->green_pos=out->bpp==16 ? 5 : 8;
    }
    return 0;
}
static int commands_info(int fd, uint32_t generation, struct ciuki_command_info *out)
{
    if (fd!=7 || generation!=55) fprintf(stderr,"commands tuple fd=%d generation=%u lease=%d composed=%d\n",fd,generation,d.v3_lease_state,d.v3_lease_composed);
    assert(fd==7 && generation==55); k.entries++;
    /* fbdev_command_info: MONO/INVERT/KEYED are advertised only when native. */
    *out=(struct ciuki_command_info){.size=sizeof(*out),.version=1,.native_commands=batch_native,
        .capabilities=CIUKI_CAP_BATCH|((batch_native>>CIUKI_CMD_MONO&1u) ? CIUKI_CAP_MONO : 0u)|
            ((batch_native>>CIUKI_CMD_INVERT&1u) ? CIUKI_CAP_INVERT : 0u)|((batch_native>>CIUKI_CMD_KEYED&1u) ? CIUKI_CAP_KEYED : 0u)};
    return 0;
}
static int fence_service(int fd, uint64_t id, uint16_t action, uint32_t timeout, struct ciuki_batch_reply *reply)
{
    assert(fd==7 && id && action==CIUKI_FENCE_RELEASE && !timeout);
    *reply=(struct ciuki_batch_reply){.size=64,.version=1,.state=2,.fence=id,.flags=CIUKI_FENCE_CPU_SAFE}; return 0;
}
static uint32_t batch_live_rows(void);   /* round 5 (below, with the 3D model) */
/* fx-picfreeze round 3: -errno for every batch (refuse_batches) or every
 * request but QUERY (refuse_engine), as the kernel answers at admission:
 * an empty reply, nothing executed (display_batch.c submit). refused_calls
 * counts the refused batches and drawing requests (not the queries, the
 * retrace wait or the hardware cursor, which a CPU frame still uses).
 * fx-gldemo2 merge: refuse_probe 0, the claim was taken after the frame's
 * OFFSCREEN and CACHE_EPOCH queries (both answered: the frame meets the
 * refusal in its drawing requests, fx-picfreeze's path); 1, the claim was
 * held when the frame began (OFFSCREEN answers EBUSY, fbdev.c
 * fbdev_render3d_claimed; CACHE_EPOCH still answers through any claim,
 * fx-gldemo2's kernel): the frame is a CPU frame before it draws
 * (compositor.c engine_busy_frame). */
static int refuse_batches, refuse_engine, refuse_probe;
/* upd13c (trial machine boot 106, after a 3D game): the driver refuses only the records that copy from the
 * cached off-screen rows or into them (Savage owner.c command_target after savage2d_cache_transfer gave the rows back: no
 * proof yet), and the executor's replay over the unmapped video target answers EAGAIN (batch.c); every other
 * batch is served. Refused until the desktop learns its caches again (a reset: the re-upload proves them). */
static int refuse_cached; static unsigned refuse_cached_resets;
static uint64_t refused_calls;
static int batch_service(int fd, const void *wire, uint32_t bytes, struct ciuki_batch_reply *reply)
{
    assert(fd==7);
    if (fgl_refuses(0)) return -EBUSY;   /* fx-anim3d round 4: a batch needs the engine claim */
    int refusal=refuse_batches ? refuse_batches : refuse_engine;
    if (refusal) { refused_calls++; *reply=(struct ciuki_batch_reply){.size=64,.version=1,.error=refusal}; return refusal; }
    k.entries++; model_settle(); gpu_2d();   /* fbdev batch_begin: marker_settle */
    struct display_batch *b=calloc(1,sizeof(*b)); assert(b);
    b->blob=wire; assert(!display_batch_header(wire,bytes,&b->header));
    b->targets[0]=(struct swdib_target){.identity=video,.rights=3,.kind=CIUKI_TARGET_SCANOUT,.device={.width=d.width,.height=768,
        .pitch=4096,.size=4096u*768u,.mapped=(void *)video,.bpp=32,.red_size=8,.red_pos=16,.green_size=8,.green_pos=8,.blue_size=8,.generation=55}};
    if (b->header.target_count==2) {
        b->targets[1]=b->targets[0]; b->targets[1].kind=CIUKI_TARGET_VIDEO; b->targets[1].offset=768u*4096u;
        b->targets[1].cache_epoch=cache_epoch;
        uint32_t live=batch_live_rows();   /* round 5: the kept rows only beside a device that keeps them */
        b->targets[1].device.height=live-768; b->targets[1].device.size=4096u*(live-768);
        b->targets[1].device.mapped=(uint8_t *)(video+768u*1024u);
    }
    assert(!display_batch_validate(b));
    if (refuse_cached && d.engine_resets==refuse_cached_resets) {
        for (unsigned i=0;i<b->header.record_count;i++) {
            struct swdib_command c; display_batch_command(b,i,&c);
            if (c.record->dst==2 || c.record->src==2) {   /* owner.c command_target: a video dst, or a COPY's video src */
                free(b); refused_calls++; *reply=(struct ciuki_batch_reply){.size=64,.version=1,.error=-EAGAIN}; return -EAGAIN;
            }
        }
    }
    int e=0; unsigned done=0;
    for (unsigned i=0;i<b->header.record_count;i++) {
        struct swdib_command c; display_batch_command(b,i,&c);
        const struct ciuki_batch_record *r=c.record;
        /* A record the driver does not do natively is replayed by swdib on a
         * mapped target only: the kernel's video target has no CPU mapping
         * (fbdev.c video_target_snapshot), so such a record fails there. */
        if (!(batch_native&(1u<<r->opcode)) && (r->dst==2 || r->src==2)) { bk.refused++; e=-EIO; break; }
        int32_t row=r->dy+(r->dst==2 ? 768 : 0);
        front_check(row,r->dh);
        bk.records[r->opcode&15]++;
        if (d.flip_frame) bk.flip_records[r->opcode&15]++;
        if (r->dst==2 && d.flip_page && row>=(int32_t)d.flip_page && row<(int32_t)d.flip_page+768) bk.page1_records[r->opcode&15]++;
        if (r->opcode==CIUKI_CMD_WRITE) text_upload(&(struct ciuki_rect){0,0,r->dx,row,r->dw,r->dh});
        /* fx-deskmotion2: a COPY record of the scanout races the beam as a
         * COPY request does (the round 4-6 tables did not check it). The
         * virtual clock already holds the records before this one. */
        if (r->opcode==CIUKI_CMD_COPY && r->dst==1 && batch_native&(1u<<CIUKI_CMD_COPY)) {
            struct ciuki_rect q={r->sx,r->sy+(r->src==2 ? 768 : 0),r->dx,r->dy,r->dw,r->dh};
            tear_record(&q,q.dst_y>q.src_y ? -1 : 1,vclock());
        }
        swdib_execute(&c,NULL,NULL);
        /* Round 5: a native record is an engine operation; any other is the
         * kernel's swdib replay, CPU stores to the mapped scanout. Both end
         * with the per-record sync of batch.c (ENGINE_US). */
        k.engine_ops++; k.records++; done++;
        if (batch_native&(1u<<r->opcode)) k.engine_px+=(uint64_t)r->dw*r->dh;
        else k.replay_bytes+=(uint64_t)r->dw*r->dh*4u;
    }
    bk.batches++; k.batches++;
    *reply=(struct ciuki_batch_reply){.size=64,.version=1,.state=2,.fence=bk.batches,.completed=done,
        .first_uncompleted=e ? done : UINT32_MAX,.flags=CIUKI_FENCE_CPU_SAFE|(e ? CIUKI_FENCE_PARTIAL_DIRTY : 0),
        .admitted=b->header.record_count,.generation=55,.error=e};
    free(b); return e;
}
/* ---- fx-anim3d: the 3D backend of large window animations (anim3d.h) ----
 * A model of sdk/mesa/compositor.c over the Savage DRM, priced at the T23
 * figures the model assumes (docs/design/window-animations.md 16.3); the
 * real stream through Mesa and the verifier is tests/host/mesa_anim3d_test.c.
 * Its draw writes the image exactly as the CPU path's nearest sampling does
 * (compositor.c sprite_paint), so the oracle's software scene stays the
 * reference for every frame; its present copies the box to the screen.
 *   GPU_FILL_PS 7000    3D textured opaque fill a pixel (SuperSavage IX: one
 *                       pixel a clock at 143 MHz, AnandTech's SuperSavage
 *                       MX/IX review; GPU_FILL_PS from the environment for
 *                       the sensitivity rows)
 *   GPU_COPY_PS         the BCI box copy a pixel (engine_ns_px: 13 ns on the
 *                       T23 profile, measured)
 *   GPU_JOB_US 60       one DRM request through the display worker
 *   GPU_MESA_US 150     Mesa's submission of a frame's strip quads
 *   GPU_OPEN_US 7000    heap reservation, guard pages, DRI1 screen, Mesa context
 *   GPU_CLOSE_US 3000   idle proof, guard check, the rows given back
 *   GPU_TEXEL_NS 20     Mesa's texstore and tiling a texel
 *   GPU_UPLOAD_NS_B 32  the kernel's uncached store into the card heap a byte
 *                       (as the T23's CPU-replayed WRITE records): round 1,
 *                       and round 2 with GPU_UPLOAD_UC=1 (no MTRR range)
 * fx-anim3d round 2 (lead decisions 2026-11-22 items 1 and 4):
 *   upload, write-combined: the transport's copy into the job's arena
 *                       (RAM_NS_B) and the kernel's write-combined copy
 *                       into the card heap at the row present's rate
 *                       (LFB_NS_B: the same CPU store into WC video memory,
 *                       6.33 ns a byte on the T23, 7.46 in the model)
 *   GPU_ZERO_BYTES      the planes the kernel zero-fills at OPEN (front,
 *                       back, depth and guards of the 1024x768x32/Z16
 *                       layout; savage3d_owner.c mesa_open, the texture
 *                       heap is zeroed at first use), at the engine's
 *                       measured rate (engine_ns_px a 32-bit pixel: the T23's
 *                       copy rate; no fill rate was measured, a solid fill
 *                       writes half the bytes), synchronously in the OPEN */
static double gpu_fill_ps=7000.0;
#define GPU_JOB_US 60.0
#define GPU_MESA_US 150.0
#define GPU_OPEN_US 7000.0
#define GPU_CLOSE_US 3000.0
#define GPU_TEXEL_NS 20.0
#define GPU_UPLOAD_NS_B 32.0
/* fx-anim3d round 3 (lead decisions 2026-11-22 11:32 items 1 and 2):
 *   no fill at OPEN: every page of the client's planes is zeroed by the
 *                       kernel at its first use (savage3d_owner.c lazy_zero:
 *                       a write-combined CPU store, LFB_NS_B a byte, in the
 *                       draw's or probe's CONTROL, the desktop's thread); the
 *                       model keeps the front plane's 4 KiB pages (16 a
 *                       64 KiB tile row of 32x16-pixel 2 KiB tiles)
 *   GPU_ASYNC (default 1, display3d.cfg present_overlap=1 as on the trial
 *                       machine's Quake III boots): PRESENT_BOXES with
 *                       CIUKI_DRM_PRESENT_ASYNC queues the copy behind the
 *                       draw; the engine's time (the textured fill and the
 *                       box copy) runs on its own clock and the desktop's
 *                       finish waits for what is left of it. A 2D request
 *                       while the claim is parked (work queued, no finish)
 *                       is refused by the kernel (fbdev accel_inflight): the
 *                       model counts it (gk.unfenced must stay 0).
 *   textures: each strip's texels are a snapshot of the image's rows at its
 *                       upload (gk.tex), drawn from there, so a strip left
 *                       stale shows its old pixels and fails the oracle. */
static int gpu_upload_uc;   /* GPU_UPLOAD_UC=1: round 1's uncached upload */
static int gpu_async=1;     /* GPU_ASYNC=0: present_overlap off, every copy synchronous */
static struct {
    int open, query_error, open_error, draw_error, fail_frame, probe_error, finish_error;
    unsigned opens, closes, loads, strips, frames, probes, retains, finishes, async_frames, unfenced;
    unsigned clears; uint64_t cleared_px;   /* round 4: engine fills of front-plane boxes */
    const uint32_t *img; uint32_t stride, w, h;
    uint32_t *front;
    uint32_t *tex;                  /* round 3: the strips' texels (w x h, the image's layout) */
    uint64_t loaded;                /* round 3: strips uploaded at least once */
    uint8_t touched[768];           /* round 3: front-plane pages used since OPEN */
    uint64_t px, zeroed_bytes;
    int inflight;                   /* round 3: work queued since the last finish (the claim parked) */
    uint32_t keep;                  /* round 5: the off-screen rows the open device leaves to the 2D path */
    unsigned keep_opens;            /* round 5: OPENs that left rows to the 2D path */
    double engine_until, engine_pending;   /* round 3: the engine's clock (ns), its queued draw time */
    struct desk_box pending_copy;
    uint64_t submitted_ns, completed_ns;
    unsigned queued_exact, published_exact, discarded;
} gk;
static uint64_t gpu_extra_delay_ns;
static int u13_fence_error, u13_interrupt, u13_late_damage;
static uint32_t gpu_before_exact[1024u*768u];
static struct desk_box u13_gpu_box;
static int u13_gpu_alpha, u13_gpu_motion;
static uint32_t *animhw2_gpu_before, *animhw2_gpu_expected;
static unsigned animhw2_gpu_oracles;
static void gpu_copy(int32_t x1, int32_t y1, int32_t x2, int32_t y2);
static void gpu_publish(void)
{
    struct desk_box b=gk.pending_copy;
    if (!b.w) return;
    gpu_copy(b.x,b.y,b.x+b.w,b.y+b.h);
    if (animhw2_gpu_expected) {
        for (int y=0;y<b.h;y++) for (int x=0;x<b.w;x++)
            assert((video[(display_row+(unsigned)(b.y+y))*1024u+(unsigned)(b.x+x)]&0xffffffu)==
                   (animhw2_gpu_expected[(size_t)y*(size_t)b.w+(size_t)x]&0xffffffu));
        animhw2_gpu_oracles++;
    }
    free(animhw2_gpu_before); free(animhw2_gpu_expected);
    animhw2_gpu_before=animhw2_gpu_expected=NULL;
    if (u13_gpu_motion) u13_displayed(u13_gpu_box,u13_gpu_alpha,gk.completed_ns);
    u13_gpu_motion=0;
    gk.pending_copy=(struct desk_box){0};
    gk.published_exact+=gk.queued_exact; gk.queued_exact=0;
}
static void gpu_revoke_pending(void)
{
    if (!gk.pending_copy.w) return;
    free(animhw2_gpu_before); free(animhw2_gpu_expected);
    animhw2_gpu_before=animhw2_gpu_expected=NULL;
    gk.pending_copy=(struct desk_box){0}; gk.queued_exact=0; gk.discarded++;
    u13_gpu_motion=0; gk.engine_until=0;
}
static void gpu_display_at(uint64_t now)
{
    if (gk.pending_copy.w && (double)now>=gk.engine_until) gpu_publish();
}
static uint64_t gpu_offscreen_refusals;
static int gpu_heap_held(void) { return gk.open; }
/* Round 5 (savage3d_owner.c reserve_heap, owner.c savage2d_cache_transfer):
 * the end of the video rows the 2D path has: all of them without a device,
 * the kept rows beside one that keeps them, none beside one that took the
 * whole heap. */
static uint32_t vram_live(void) { return !gk.open ? vram_rows : 768u+gk.keep; }
static int gpu_rows_refused(int32_t y, uint32_t h) { return y>=768 && (uint64_t)(uint32_t)y+h>vram_live(); }
static uint32_t batch_live_rows(void) { return gk.open && gk.keep ? vram_live() : vram_rows; }
/* fx-animsmooth: the next gpu_cal_slow_left calibration samples (idle turns)
 * take gpu_cal_slow times their time: another task held the CPU while they
 * ran (trial upd12p: Quake III loading, the first sample 2.56 times the fill
 * the model's engine gives). */
static double gpu_cal_slow=1.0;
static unsigned gpu_cal_slow_left;
static void gpu_charge(double ns)
{
    if (idle_step && gpu_cal_slow_left) ns*=gpu_cal_slow;
    if (idle_step) idle_gpu_ns+=(uint64_t)ns;
    else if (!timed_frame) click_gpu_ns+=(uint64_t)ns;
    else k.gpu_ns+=(uint64_t)ns;
}
/* round 3: the desktop's clock where the 3D work is charged */
static double gpu_now(void) { return (double)vclock(); }
/* round 3: the CPU waits for the engine (a transfer, a probe's glFinish, a finish) */
static void gpu_wait_engine(void)
{
    double now=gpu_now()+(double)(idle_step ? idle_gpu_ns : 0)+(double)(!timed_frame && !idle_step ? click_gpu_ns : 0);
    if (gk.engine_until>now) gpu_charge(gk.engine_until-now);
    gpu_publish();
    gk.engine_until=0;
}
/* round 3: a parked claim refuses the desktop's 2D requests (fbdev) */
static void gpu_2d(void) { if (gk.inflight) gk.unfenced++; }
static uint32_t gpu_tile(uint32_t w) { uint32_t t=8; while (t<w) t<<=1; return t>512u ? 512u : t; }
static uint32_t gpu_need(uint32_t w, uint32_t h)
{
    uint32_t t=gpu_tile(w), cols=(w+t-1)/t, rows=(h+61)/62, b=t*64u*4u;
    return rows*cols*(b<65536u ? 65536u : b);
}
/* round 3: the front plane's pages under [x, x+w) x [y, y+h): those used for
 * the first time are zeroed by the kernel (CPU, write-combined). */
static void gpu_touch(int32_t x, int32_t y, int32_t w, int32_t h)
{
    if (w<=0 || h<=0) return;
    unsigned fresh=0;
    for (int32_t ty=y/16;ty*16<y+h && ty<48;ty++) {
        unsigned p0=(unsigned)((x/32)*2048)/4096u, p1=(unsigned)(((x+w-1)/32)*2048+2047)/4096u;
        for (unsigned p=p0;p<=p1 && p<16;p++) if (!gk.touched[ty*16+p]) { gk.touched[ty*16+p]=1; fresh++; }
    }
    gk.zeroed_bytes+=(uint64_t)fresh*4096u;
    gpu_charge((double)fresh*4096.0*LFB_NS_B);
}
/* The 1024x768x32/Z16 layout in the T23's 12,382,208-byte heap: 4,485,120
 * bytes of card texture heap until round 4; round 5: the desktop's client has
 * one colour plane (no back plane: 3 MiB and its 8 KiB guard gap more of
 * texture heap, 7,639,040 bytes), and keeping `keep` rows of 4096 bytes for
 * the 2D path moves the heap's start (and so the texture heap's) by them,
 * page aligned (savage3d_owner.c keep_base, mesa_open); ENOMEM below the
 * kernel's SAVAGE3D_TEXTURE_MIN (256 KiB). */
#define GPU_T23_TEXTURE 7639040u
static int gpu_layout(uint32_t keep, uint32_t *texture)
{
    uint64_t kept=(uint64_t)keep*4096u;
    if (keep>3023u || kept+256u*1024u>GPU_T23_TEXTURE) return -ENOMEM;
    *texture=GPU_T23_TEXTURE-(uint32_t)kept;
    return 0;
}
/* Round 5: the desktop's strip content hash (anim3d.c strip_hash), two
 * 32-bit multiply lanes a pixel on the T23's Pentium III-M: about 2 ns a
 * byte (1.13 GHz, about 8 cycles a 4-byte pixel), on the desktop's thread. */
#define GPU_HASH_NS_B 2.0
static uint64_t gpu_hashed_bytes;
static void gpu_hash(uint64_t bytes) { gpu_hashed_bytes+=bytes; gpu_charge((double)bytes*GPU_HASH_NS_B); }
static int gpu_query(void *c, uint32_t w, uint32_t h, uint32_t gen, uint32_t keep, uint32_t *texture)
{
    (void)c; (void)gen; gpu_charge(GPU_JOB_US*1000.0);
    if (gk.query_error) return gk.query_error;
    assert(w==1024 && h==768);
    return gpu_layout(keep,texture);
}
static int gpu_open(void *c, uint32_t w, uint32_t h, uint32_t gen, uint32_t keep)
{
    (void)c; (void)w; (void)h; (void)gen;
    gpu_charge(GPU_OPEN_US*1000.0);
    if (gk.open_error) return gk.open_error;
    assert(!gk.open);
    uint32_t texture=0;
    if (gpu_layout(keep,&texture)) return -ENOMEM;
    /* the 2D off-screen rows past the kept ones become the 3D heap (the take
     * advances the cache epoch whether rows are kept or not) */
    gk.open=1; gk.opens++; cache_epoch++; gk.keep=keep; gk.keep_opens+=keep>0;
    memset(gk.touched,0,sizeof(gk.touched)); gk.loaded=0; gk.strips=gk.loads=0; gk.inflight=0; gk.engine_until=gk.engine_pending=0;
    if (!gk.front) { gk.front=calloc(1024u*768u,4); assert(gk.front); }
    if (!gk.tex) { gk.tex=calloc(1024u*768u,4); assert(gk.tex); }
    return 0;
}
static int gpu_image(void *c, const uint32_t *px, uint32_t stride, uint32_t w, uint32_t h)
{
    (void)c; assert(gk.open && px && w && h && w<=1024 && h<=768);
    gk.img=px; gk.stride=stride; gk.w=w; gk.h=h;
    uint32_t t=gpu_tile(w);
    gk.strips=((w+t-1)/t)*((h+61)/62); gk.loads=0; gk.loaded=0;
    return (int)gk.strips;
}
static int gpu_retain(void *c, const uint32_t *px, uint32_t stride, uint32_t w, uint32_t h)
{
    (void)c; assert(gk.open && px);
    if (!gk.strips || w!=gk.w || h!=gk.h) return -EINVAL;
    gk.img=px; gk.stride=stride; gk.retains++;
    return (int)gk.strips;
}
static int gpu_load(void *c, unsigned k_)
{
    (void)c; assert(gk.open && k_<gk.strips);
    gpu_wait_engine();   /* savage3d_mesa_transfer: the engine idle first */
    uint32_t t=gpu_tile(gk.w), cols=(gk.w+t-1)/t;
    double bytes=(double)t*64.0*4.0;
    gpu_charge((double)t*64.0*GPU_TEXEL_NS+bytes*(gpu_upload_uc ? GPU_UPLOAD_NS_B : RAM_NS_B+LFB_NS_B)+GPU_JOB_US*1000.0);
    /* the strip's texels: its image rows and the seam rows either side */
    uint32_t r=k_/cols, x0=(k_%cols)*t, cw=gk.w-x0<t ? gk.w-x0 : t;
    int y0=(int)(r*62u)-1, y1=(int)(r*62u)+63;
    for (int y=y0<0 ? 0 : y0;y<y1 && y<(int)gk.h;y++)
        memcpy(gk.tex+(size_t)y*gk.w+x0,gk.img+(size_t)y*gk.stride+x0,(size_t)cw*4u);
    if (!(gk.loaded>>k_&1u)) { gk.loaded|=1ull<<k_; gk.loads++; }
    gk.inflight=1;   /* its trigger draw (cm_comp_load) is queued: the claim parked */
    return 0;
}
static int gpu_draw(void *c, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c; assert(gk.open && gk.loads==gk.strips);
    gpu_charge(GPU_MESA_US*1000.0+GPU_JOB_US*1000.0);
    gpu_touch(x,y,w,h);
    double fill=(double)w*h*gpu_fill_ps/1000.0;
    if (gpu_async) gk.engine_pending+=fill; else gpu_charge(fill);
    gk.inflight=1;
    if (gk.draw_error && gk.frames+1>=(unsigned)gk.fail_frame) return gk.draw_error;
    /* compositor.c sprite_paint's opaque nearest sampling, from the whole box,
     * of the strips' texels (round 3: what they held at their upload), and as
     * sprite_paint from the 2x2-averaged half image (sprite_half) once the box
     * is at most half the image's size (round 3: the 3D engine now draws such
     * frames too, before the CPU's fade). */
    struct desk_box b=d.animation.box;
    int sw=(int)gk.w, sh=(int)gk.h;
    const uint32_t *src=gk.tex; size_t stride=gk.w;
    static uint32_t *half; static size_t half_px;
    if (b.w*2<=sw && b.h*2<=sh && sw>=4 && sh>=4) {
        int hw=sw/2, hh=sh/2;
        if ((size_t)hw*(size_t)hh>half_px) { free(half); half_px=(size_t)hw*(size_t)hh; half=malloc(half_px*4u); assert(half); }
        for (int yy=0;yy<hh;yy++) {
            const uint32_t *ra=gk.tex+(size_t)(2*yy)*gk.w, *rb=ra+gk.w;
            for (int xx=0;xx<hw;xx++) {
                uint32_t p=ra[2*xx], q=ra[2*xx+1], r2=rb[2*xx], t2=rb[2*xx+1];
                uint32_t c_rb=((p&0xff00ffu)+(q&0xff00ffu)+(r2&0xff00ffu)+(t2&0xff00ffu)+0x020002u)>>2&0xff00ffu;
                uint32_t c_g=((p&0x00ff00u)+(q&0x00ff00u)+(r2&0x00ff00u)+(t2&0x00ff00u)+0x000200u)>>2&0x00ff00u;
                half[(size_t)yy*(size_t)hw+(size_t)xx]=c_rb|c_g;
            }
        }
        src=half; sw=hw; sh=hh; stride=(size_t)hw;
    }
    uint32_t step=(uint32_t)(((uint64_t)sw<<16)/(uint64_t)b.w);
    uint32_t x0=(uint32_t)(((uint64_t)(x-b.x)*(uint64_t)sw<<16)/(uint64_t)b.w);
    for (int yy=y;yy<y+h;yy++) {
        int sy=(int)((int64_t)(yy-b.y)*sh/b.h);
        const uint32_t *row=src+(size_t)sy*stride;
        uint32_t fx=x0;
        for (int xx=0;xx<w;xx++,fx+=step) { uint32_t sx=fx>>16; gk.front[(size_t)yy*1024u+(size_t)(x+xx)]=row[sx<(uint32_t)sw ? sx : (uint32_t)sw-1u]; }
    }
    gk.px+=(uint64_t)w*(uint64_t)h;
    return 0;
}
/* Round 2: an opening motion's last frame, the image at scale one, nearest
 * (cm_comp_draw_exact): the same copy as gpu_draw at the image's own size. */
static unsigned gpu_exact;
static int gpu_draw_exact(void *c, int32_t x, int32_t y, int32_t w, int32_t h)
{
    assert(gk.open && (uint32_t)w==gk.w && (uint32_t)h==gk.h);
    gpu_exact++;
    return gpu_draw(c,x,y,w,h);
}
/* The calibration's probe (and round 3's plane use): Mesa's submission, its
 * command buffer and the event wait (two requests), the quads' fill and the
 * pages used for the first time; nothing reaches the screen. glFinish waits
 * for the engine. */
static int gpu_probe(void *c, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c; assert(gk.open && gk.loads>=1 && x>=0 && y>=0 && x+w<=1024 && y+h<=768 && w>0 && h>0);
    gpu_wait_engine();
    gpu_charge(GPU_MESA_US*1000.0+2.0*GPU_JOB_US*1000.0+(double)w*h*gpu_fill_ps/1000.0);
    gpu_touch(x,y,w,h);
    gk.probes++; gk.inflight=1;
    if (idle_step && gpu_cal_slow_left) gpu_cal_slow_left--;   /* fx-animsmooth: that sample is done */
    return gk.probe_error;
}
static void gpu_copy(int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    for (int y=y1;y<y2;y++) for (int x=x1;x<x2;x++) video[(display_row+(uint32_t)y)*1024u+(uint32_t)x]=gk.front[(size_t)y*1024u+(size_t)x]&0xffffffu;
    gk.frames++;
}
static int gpu_present(void *c, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    (void)c; assert(gk.open && x1>=0 && y1>=0 && x2<=1024 && y2<=768 && x1<x2 && y1<y2);
    /* the copy completes before the call returns, the engine given back */
    gpu_charge(GPU_JOB_US*1000.0);
    gk.engine_until=(gk.engine_until>gpu_now() ? gk.engine_until : gpu_now())+gk.engine_pending; gk.engine_pending=0;
    gpu_wait_engine();
    gpu_charge(ENGINE_US*1000.0+(double)(x2-x1)*(y2-y1)*engine_ns_px);
    gpu_copy(x1,y1,x2,y2);
    gk.inflight=0;
    return 0;
}
static int gpu_present_async(void *c, int32_t x1, int32_t y1, int32_t x2, int32_t y2)
{
    if (!gpu_async) return gpu_present(c,x1,y1,x2,y2);
    (void)c; assert(gk.open && x1>=0 && y1>=0 && x2<=1024 && y2<=768 && x1<x2 && y1<y2);
    gpu_charge(GPU_JOB_US*1000.0);
    double start=gk.engine_until>gpu_now() ? gk.engine_until : gpu_now();
    assert(!gk.pending_copy.w);
    gk.engine_until=start+gk.engine_pending+ENGINE_US*1000.0+(double)(x2-x1)*(y2-y1)*engine_ns_px+gpu_extra_delay_ns; gk.engine_pending=0;
    gk.pending_copy=(struct desk_box){x1,y1,x2-x1,y2-y1};
    if (u13_replay) {
        assert(!animhw2_gpu_before && !animhw2_gpu_expected);
        animhw2_gpu_before=malloc((size_t)(x2-x1)*(size_t)(y2-y1)*4u); assert(animhw2_gpu_before);
        for (int y=y1;y<y2;y++)
            memcpy(animhw2_gpu_before+(size_t)(y-y1)*(size_t)(x2-x1),
                   video+(display_row+(unsigned)y)*1024u+(unsigned)x1,(size_t)(x2-x1)*4u);
    }
    u13_gpu_box=d.animation.box; u13_gpu_alpha=d.animation.sprite.alpha;
    u13_gpu_motion=u13_motion.observing && !d.animation.hold.preparing;
    gk.submitted_ns=(uint64_t)gpu_now(); gk.completed_ns=(uint64_t)gk.engine_until;
    gk.queued_exact=d.animation.box.w==d.animation.to.w && d.animation.box.h==d.animation.to.h && d.animation.hold.at_end;
    if (gk.queued_exact) memcpy(gpu_before_exact,video+(size_t)display_row*1024u,sizeof(gpu_before_exact));
    if (gk.queued_exact && getenv("U13_PREMATURE_COPY")) gpu_copy(x1,y1,x2,y2);
    gk.inflight=1; gk.async_frames++;
    return 1;
}
static int gpu_finish(void *c)
{
    (void)c; assert(gk.open);
    gpu_charge(GPU_JOB_US*1000.0);
    /* round 3: the kernel closed the desktop's client meanwhile (another
     * client's OPEN): every request of it is refused (one shot here) */
    if (gk.finish_error) {
        int e=gk.finish_error; gk.finish_error=0;
        if (e==-EACCES) { /* revoked owner: its queued pixels are never published */
            gpu_revoke_pending();
        }
        return e;
    }
    gpu_wait_engine();
    gk.inflight=0; gk.finishes++;
    return 0;
}
/* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 4): the engine's
 * solid fill of a front-plane box (cm_comp_clear: Mesa's SAVAGE_CMD_CLEAR,
 * one BCI rectangle fill a cliprect). The CPU pays Mesa's submission and one
 * request; the fill runs on the engine's clock, queued behind what was sent
 * before (the next transfer or finish waits for it), at half the T23's
 * measured copy rate a pixel (a fill writes the bytes a copy reads and
 * writes; no fill rate was measured on the trial machine). The box is whole
 * pages of whole tiles (anim3d.c clear_box), so the kernel marks every page
 * it covers clean and zeroes none with the CPU. */
static int gpu_clear(void *c, int32_t x, int32_t y, int32_t w, int32_t h)
{
    (void)c; assert(gk.open && x>=0 && y>=0 && w>0 && h>0 && x+w<=1024 && y+h<=768);
    assert(!(x&63) && !(y&15) && (!((x+w)&63) || x+w==1024) && (!((y+h)&15) || y+h==768));
    gpu_charge(GPU_MESA_US*1000.0+GPU_JOB_US*1000.0);
    for (int32_t ty=y/16;ty*16<y+h && ty<48;ty++)
        for (unsigned p=(unsigned)x/64u;p<(unsigned)(x+w)/64u && p<16;p++) gk.touched[ty*16+p]=1;
    for (int32_t yy=y;yy<y+h;yy++) memset(gk.front+(size_t)yy*1024u+(size_t)x,0,(size_t)w*4u);
    double start=gk.engine_until>gpu_now() ? gk.engine_until : gpu_now();
    gk.engine_until=start+(double)w*(double)h*engine_ns_px/2.0;
    gk.inflight=1; gk.clears++; gk.cleared_px+=(uint64_t)w*(uint64_t)h;
    return 0;
}
static void gpu_close(void *c)
{
    (void)c; gpu_charge(GPU_CLOSE_US*1000.0);
    /* the rows come back (round 5: a device that kept rows gives back rows
     * the desktop placed nothing in, and the kept ones are as they were: no
     * new epoch, as owner.c's return of a partial take) */
    if (gk.open) { gpu_wait_engine(); gk.open=0; gk.closes++; if (!gk.keep) cache_epoch++; gk.keep=0; gk.inflight=0; }
}
static const struct desk_gpu_backend fake_gpu={.name="t23-model",.query=gpu_query,.texture_need=gpu_need,.open=gpu_open,
    .image=gpu_image,.load=gpu_load,.probe=gpu_probe,.draw=gpu_draw,.draw_exact=gpu_draw_exact,.present=gpu_present,.close=gpu_close,
    .present_async=gpu_present_async,.finish=gpu_finish,.retain=gpu_retain,.clear=gpu_clear};
/* round 4: round 3's backend, without the engine's fill (the plane pages used
 * through probe draws, the kernel zeroing them with the CPU): item 4's "before" */
static const struct desk_gpu_backend fake_gpu_r3={.name="t23-model-r3",.query=gpu_query,.texture_need=gpu_need,.open=gpu_open,
    .image=gpu_image,.load=gpu_load,.probe=gpu_probe,.draw=gpu_draw,.draw_exact=gpu_draw_exact,.present=gpu_present,.close=gpu_close,
    .present_async=gpu_present_async,.finish=gpu_finish,.retain=gpu_retain};
static int service(int display, const struct ciuki_accel_request *q)
{
    int cursor_op=q->operation==CIUKI_ACCEL_CURSOR_SET || q->operation==CIUKI_ACCEL_CURSOR_MOVE || q->operation==CIUKI_ACCEL_CURSOR_SHOW;
    if (fgl.on && fgl.held && !fgl.old_kernel && (cursor_op || q->operation==CIUKI_ACCEL_CACHE_EPOCH)) {
        /* fx-gldemo2: the pointer's registers and the epoch counter pass a
         * parked claim (fbdev.c render3d_claim_parked); a running job holds
         * the presenter, the pointer's request is refused then and retried. */
        if (cursor_op && fgl_refuses(1)) { fgl.refused_cpu--; fgl.cursor_refused++; return -EBUSY; }
    } else if (q->operation!=CIUKI_ACCEL_QUERY && fgl_refuses(0)) {   /* fx-anim3d round 4: fbdev accel_inflight */
        if (cursor_op) fgl.cursor_refused++;
        return -EBUSY;
    }
    if (q->operation!=CIUKI_ACCEL_QUERY && refuse_engine && q->operation!=CIUKI_ACCEL_CACHE_EPOCH &&
        (refuse_probe || q->operation!=CIUKI_ACCEL_OFFSCREEN)) {   /* fx-picfreeze round 3: drawing requests are counted */
        if (q->operation==CIUKI_ACCEL_COPY || q->operation==CIUKI_ACCEL_COPY_MARK || q->operation==CIUKI_ACCEL_FILL ||
            q->operation==CIUKI_ACCEL_WRITE || q->operation==CIUKI_ACCEL_FLIP || q->operation==CIUKI_ACCEL_WAIT_MARKER) refused_calls++;
        return refuse_engine;
    }
    if (q->operation==CIUKI_ACCEL_CURSOR_MOVE && (caps&2u)) { fgl.cursor_moves++; fgl.cursor_at=vclock(); }
    (void)display; k.entries++;
    if (q->operation!=CIUKI_ACCEL_QUERY) gpu_2d();   /* fx-anim3d round 3 */
    const struct desk_accel_backend *e=&desk_accel_software;
    switch (q->operation) {
    case CIUKI_ACCEL_QUERY: return (int)(caps|((caps&1u) && !markers_off ? CIUKI_ACCEL_CAP_MARKERS : 0u)|   /* fx-deskmotion2 */
                                         ((caps&1u) && offscreen_wc ? CIUKI_ACCEL_CAP_OFFSCREEN_WC : 0u));   /* fx-animfluid round 4 */
    case CIUKI_ACCEL_OFFSCREEN: return !(caps&1u) ? 0 : (int)(vram_live()<<16|768u);
    case CIUKI_ACCEL_CACHE_EPOCH: return (int)cache_epoch;
    case CIUKI_ACCEL_VBLANK: {
        if (!vblank_supported || !(caps&1u)) return -EOPNOTSUPP;
        uint64_t now=vclock(), phase=now%REFRESH_NS;
        /* VerticalRetraceWait: out of a retrace in progress, then to the next start. */
        uint64_t wait=REFRESH_NS-phase;
        k.vblank_ns+=wait; k.vblanks++;
        if (!timed_frame) vnow+=wait; /* real preparation/idle wait, never free */
        return (int)(wait/1000u);
    }
    case CIUKI_ACCEL_REFRESH:
        /* Round 6 (fbdev.c refresh_query): period, then total << 16 | sync start. */
        if (!refresh_supported) return -EINVAL;   /* a kernel before round 6 */
        return q->colour==CIUKI_REFRESH_PERIOD ? (int)(REFRESH_NS/1000u) :
               q->colour==CIUKI_REFRESH_LINES ? (int)(VT_LINES<<16|VSYNC_LINE) : -EINVAL;
    case CIUKI_ACCEL_FLIP: {
        /* fbdev.c + savage owner/ddx: row 0 or a 32-row aligned page wholly
         * inside the engine-only rows, of the current epoch; AdjustFrame,
         * then VerticalRetraceWait: shown from the next blank, returned there. */
        if (!flip_supported || !(caps&1u)) return -EOPNOTSUPP;
        const struct ciuki_rect *r=&q->rect;
        if (r->dst_x || r->width!=d.width || r->height!=d.height || r->dst_y<0) return -EINVAL;
        if (r->dst_y && (r->dst_y<768 || r->dst_y+768>(int32_t)vram_live() || (r->dst_y&31))) return -EINVAL;
        if (r->dst_y && q->background!=cache_epoch) return -EAGAIN;
        model_settle();   /* savage_ddx_flip: WaitMarker before AdjustFrame */
        uint64_t now=vclock(), wait=REFRESH_NS-now%REFRESH_NS;
        k.vblank_ns+=wait; k.vblanks++; k.flips++;
        display_row=(uint32_t)r->dst_y;
        return (int)(wait/1000u);
    }
    case CIUKI_ACCEL_COPY: case CIUKI_ACCEL_COPY_MARK: {
        if (q->operation==CIUKI_ACCEL_COPY_MARK && markers_off) return -EINVAL;   /* a kernel before fx-deskmotion2 */
        if (!(caps&1u)) return -EOPNOTSUPP;
        if (fail_copy_at && ++copy_count==fail_copy_at) { caps=0; display_row=0; return -EIO; }   /* owner.c fault(): row 0 shown */
        const struct ciuki_rect *r=&q->rect;
        int marked=q->operation==CIUKI_ACCEL_COPY_MARK;
        /* fx-anim3d: the off-screen rows are the 3D heap while its device is open. */
        if (gpu_heap_held() && (gpu_rows_refused(r->src_y,r->height) || gpu_rows_refused(r->dst_y,r->height))) { gpu_offscreen_refusals++; return -EAGAIN; }
        if (!marked) model_settle();   /* owner.c copy_rect: queued behind, then synced */
        uint64_t start=vclock();
        if (marked && engine_busy_until>start) start=engine_busy_until;
        tear_record(r,r->dst_y>r->src_y ? -1 : 1,start);
        front_check(r->dst_y,r->height);
        assert(!e->prepare_copy(&model,r->dst_x>r->src_x ? -1 : 1,r->dst_y>r->src_y ? -1 : 1));
        e->copy(&model,r->src_x,r->src_y,r->dst_x,r->dst_y,(int)r->width,(int)r->height);
        assert(!e->done_copy(&model));
        k.engine_ops++;
        if (!marked) { k.engine_px+=(uint64_t)r->width*r->height; return 0; }
        /* fx-deskmotion2: queued; the engine finishes it on its own clock. */
        engine_busy_until=start+(uint64_t)((double)r->width*r->height*engine_ns_px);
        k.marked_px+=(uint64_t)r->width*r->height;
        return (int)++k.markers;
    }
    case CIUKI_ACCEL_WAIT_MARKER: {
        if (markers_off) return -EINVAL;   /* a kernel before fx-deskmotion2 */
        assert(q->colour && q->colour<=k.markers);
        uint64_t now=vclock(), wait=engine_busy_until>now ? engine_busy_until-now : 0;
        k.marker_ns+=wait;
        return (int)(wait/1000u);
    }
    case CIUKI_ACCEL_FILL: {
        if (!(caps&1u)) return -EOPNOTSUPP;
        model_settle();
        const struct ciuki_rect *r=&q->rect;
        assert(r->dst_y+(int64_t)r->height<=768);   /* fbdev_fill_to clips to the visible frame */
        front_check(r->dst_y,r->height);
        assert(!e->prepare_solid(&model,q->colour&0xffffffu));
        e->solid(&model,r->dst_x,r->dst_y,r->dst_x+(int)r->width,r->dst_y+(int)r->height);
        assert(!e->done_solid(&model));
        k.engine_ops++; k.engine_px+=(uint64_t)r->width*r->height;
        return 0;
    }
    case CIUKI_ACCEL_WRITE: {
        if (!(caps&1u)) return -EOPNOTSUPP;
        model_settle();
        const struct ciuki_rect *r=&q->rect;
        if (gpu_heap_held() && gpu_rows_refused(r->dst_y,r->height)) { gpu_offscreen_refusals++; return -EAGAIN; }   /* fx-anim3d */
        const uint32_t *src=(const uint32_t *)(uintptr_t)((uint64_t)q->write.pixels_hi<<32|q->write.pixels_lo);
        uint32_t pitch=q->write.stride/4u;
        front_check(r->dst_y,r->height);
        text_upload(r);
        uint32_t *rows=malloc((size_t)r->width*r->height*4); assert(rows);
        for (uint32_t y=0;y<r->height;y++) for (uint32_t x=0;x<r->width;x++)
            rows[y*r->width+x]=src[((uint32_t)r->src_y+y)*pitch+(uint32_t)r->src_x+x]&0xffffffu;
        assert(!e->upload(&model,r->dst_x,r->dst_y,(int)r->width,(int)r->height,rows,r->width));
        free(rows);
        if (offscreen_wc && r->dst_y>=768) {
            /* fx-animfluid round 4: the CPU copies the bands write-combined; no engine. */
            uint32_t tile=r->width>1024u ? 1024u : r->width;
            for (uint32_t x=0;x<r->width;x+=tile) {
                uint32_t tw=r->width-x<tile ? r->width-x : tile, band=1024u/tw;
                k.wc_bands+=(r->height+band-1)/band;
            }
            k.wc_px+=(uint64_t)r->width*r->height;
            return 0;
        }
        k.engine_ops++; k.write_px+=(uint64_t)r->width*r->height; k.engine_px+=(uint64_t)r->width*r->height;
        {   /* grants.c accel_write: tiles of at most 1024 pixels, bands of one page */
            uint32_t tile=r->width>1024u ? 1024u : r->width;
            for (uint32_t x=0;x<r->width;x+=tile) {
                uint32_t tw=r->width-x<tile ? r->width-x : tile, band=1024u/tw;
                k.write_bands+=(r->height+band-1)/band;
            }
        }
        return 0;
    }
    case CIUKI_ACCEL_CURSOR_SET: case CIUKI_ACCEL_CURSOR_MOVE: case CIUKI_ACCEL_CURSOR_SHOW:
        return caps&2u ? 0 : -EOPNOTSUPP;
    default: return -EINVAL;
    }
}

/* ---- scene ---- */
static void photo(uint32_t *p, unsigned w, unsigned h, unsigned seed)
{
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++) {
        unsigned r=(x*3u+y+seed)&255u, g=((x*y)>>6^(y*5u+seed))&255u, b=((x^y)*7u+seed*13u)&255u;
        p[y*w+x]=r<<16|g<<8|b;
    }
}
static int window_new(int ch, int surf, unsigned w, unsigned h, int x, int y, int image)
{
    fake_channel(ch); int i=desk_add_client(&d,ch); assert(i>=0);
    struct ciuki_message m; desk_message(&m,DESK_HELLO,4); m.sender_pid=42+i; desk_receive(&d,i,&m);
    fake_surface(surf,w,h,0x123456);
    desk_message(&m,DESK_CREATE_WINDOW,20); m.sender_pid=42+i; m.fd_count=1; m.fds[0]=surf;
    desk_put32(m.data+4,w); desk_put32(m.data+8,h); desk_put32(m.data+12,4); memcpy(m.data+16,"Pict",4);
    desk_receive(&d,i,&m); assert(d.clients[i].window);
    desk_move(&d,i,x,y);
    uint32_t *p=(uint32_t *)d.clients[i].pixels;
    if (image) photo(p,w,h,(unsigned)i*37u);
    else for (unsigned n=0;n<w*h;n++) p[n]=0xffffff;
    return i;
}
static void client_damage(int i, struct desk_box b)
{
    struct ciuki_message m; desk_message(&m,DESK_DAMAGE,20); m.sender_pid=d.clients[i].pid;
    desk_put32(m.data+4,(uint32_t)b.x); desk_put32(m.data+8,(uint32_t)b.y);
    desk_put32(m.data+12,(uint32_t)b.w); desk_put32(m.data+16,(uint32_t)b.h);
    desk_receive(&d,i,&m);
}
/* Round 6: the backend's wait on the clock (desk_accel_copy_wait) advances
 * the virtual clock; weak, so the round-5 backend (the "before" build of the
 * T23 profile) links too. */
extern void (*desk_accel_spin_hook)(struct desktop *, uint64_t) __attribute__((weak));
static void model_spin(struct desktop *dp, uint64_t until)
{
    (void)dp;
    uint64_t now=vclock();
    if (until>now) k.spin_ns+=until-now;
}
static int model_output_create(uint32_t w, uint32_t h, uint32_t format)
{
    assert(format==CIUKI_SURFACE_XRGB8888);
    for (int fd=100;fd<FAKE_FDS;fd++) if (fake_fd_free(fd)) {
        fake_surface(fd,w,h,0); return fd;
    }
    errno=ENOMEM; return -1;
}
static void *model_output_map(int fd, int prot)
{
    assert(prot==PROT_READ || prot==(PROT_READ|PROT_WRITE));
    return fake_ops.map(fd,PROT_READ);
}
static void setup(int engine)
{
    allocation_balanced();   /* a new desk_init must not abandon the last session */
    if (&desk_accel_spin_hook) desk_accel_spin_hook=model_spin;
    fake_reset(); struct desk_ops ops=fake_ops; ops.present=present;
    desk_init(&d,&ops,1024,768); d.display=7; d.time_ns=vclock; d.display_info=display_info;
    d.lfb_bytes_per_pixel=qualified_rgb565 || (u13_replay && !animhw2_replay) || (getenv("DESKACCEL_BPP") && atoi(getenv("DESKACCEL_BPP"))==16) ? 2 : 4;
    if (u13_replay) {
        d.ops.map=model_output_map; d.output_create=model_output_create;
        d.output=model_output_create(d.width,d.height,CIUKI_SURFACE_XRGB8888);
        d.pixels=d.ops.map(d.output,PROT_READ|PROT_WRITE);
    } else { d.pixels=calloc((size_t)d.width*d.height,4); assert(d.pixels); }
    memset(video,0,(size_t)1024*4096*4);
    caps=engine ? 3u : 0u; fail_copy_at=copy_count=0; memset(&k,0,sizeof(k)); memcmp_bytes=0; engine_busy_until=0;
    display_row=0; front_writes=0; desk_accel_flip_mode=0; cache_epoch=1; flip_supported=1;
    memset(&bk,0,sizeof(bk)); text_box=(struct desk_box){0,0,0,0}; text_upload_px=0;
    if (batch_on) { d.commands=commands_info; d.batch=batch_service; d.fence=fence_service; }
    if (engine) { d.accel=service; desk_accel_reset(&d,55); }
    desk_shell_enable(&d);
    snprintf(d.sh.cfg.wallpaper,sizeof(d.sh.cfg.wallpaper),"builtin:%s",desk_builtin_wallpapers[0].id);
    desk_shell_apply(&d); assert(!desk_shell_wallpaper_update(&d));
    d.mouse_x=1000; d.mouse_y=700; d.realtime_second=36000;
    vnow=1000000000ull;
}
static void teardown(void)
{
    /* Closing a retained 3D device learns the returned 2D rows and can create
     * accel_state. Do it while the desktop/output is live, before release. */
    desk_anim3d_reset();
    for (int i=0;i<DESK_CLIENTS;i++) desk_drop_client(&d,i);
    desk_render_release(&d); assert(!d.accel_state);
    allocation_balanced();
    if (d.output_create) {
        struct ciuki_surface_info info; assert(!d.ops.info(d.output,&info));
        assert(!d.ops.unmap(d.pixels,info.allocation_bytes)); assert(!d.ops.close(d.output));
    } else free(d.pixels);
    sh_icons_free(&d); free(d.sh.wall); free(d.sh.autoplay.workspace);
    assert(!fake_live());
}
/* The scanout equals the software composition of the scene; the RAM frame
 * too, except in the backend's stale boxes. */
static unsigned oracle_checks;
static void check(const char *where)
{
    /* Check completed scanout, never queue admission. The animation replay
     * separately accounts for this completion time against its frame period. */
    if (gk.pending_copy.w && !u13_replay) {
        if (vnow<gk.completed_ns) vnow=gk.completed_ns;
        gpu_display_at(vnow);
    }
    uint32_t *expected=calloc((size_t)d.width*d.height,4); assert(expected);
    struct desktop *o=malloc(sizeof(d)); assert(o); *o=d;
    o->pixels=expected; o->accel_state=NULL; o->hw_cursor=d.hw_cursor;
    desk_composite(o,(struct desk_box){0,0,(int)d.width,(int)d.height});
    struct desk_box pending=u13_replay ? gk.pending_copy : (struct desk_box){0};
    if (pending.w) {
        /* Checking a queued image must not make the CPU wait for it.
         * Snapshot its pixel oracle now, compare scanout at the real
         * completion event, and prove that its pixels have not arrived yet.
         * Native turn work can then overlap the outstanding GPU job. */
        assert(animhw2_gpu_before && !animhw2_gpu_expected);
        animhw2_gpu_expected=malloc((size_t)pending.w*(size_t)pending.h*4u); assert(animhw2_gpu_expected);
        for (int y=0;y<pending.h;y++)
            memcpy(animhw2_gpu_expected+(size_t)y*(size_t)pending.w,
                   expected+(size_t)(pending.y+y)*d.width+(size_t)pending.x,(size_t)pending.w*4u);
    }
    /* fx-deskopen: an active hold is part of the scene (its frozen image and
     * the bands), so the oracle composes exactly what the screen must show. */
    /* fx-animoff: a screen lost outside a motion (an engine reset, the end
     * of a lease) is repaired as debt within the refresh budget
     * (compositor.c completion_repair_begin): until the repair ends, the
     * rows still owed show what the lost screen held, on the scanout and in
     * the RAM frame. Every other pixel is the scene.
     * fx-uiperf round 2 (D1): equally the repaint a playback frame kept back
     * beside the hold's staging (compositor.c hold_ration_outside, the
     * completion invariant's rule 5), as the old preparation frames kept it
     * back: owed rows, paid in the next refreshes.
     * fx-uiperf round 3 (review finding 4): only that playback debt
     * (desk_completion_playback_debt), not every frame with completion
     * slicing, and its owed rows are still checked: the scanout shows what
     * the RAM frame holds there (the RAM check below takes them from it). A
     * repair's owed rows keep their exemption on the scanout: it holds the
     * lost screen there, which the RAM frame does not (owed 1; playback 2). */
    uint8_t *owed=NULL;
#ifndef ANIMHW2_PARENT   /* the frozen parent (test_animhw2.py) has no debt and no repair */
    if (d.completion_repair || (d.completion_slicing && desk_completion_playback_debt(&d))) {
        owed=calloc((size_t)d.width*d.height,1); assert(owed);
        for (unsigned i=0;i<d.completion_owed.count;i++) {
            struct desk_box b=d.completion_owed.boxes[i];
            for (int y=b.y;y<b.y+b.h;y++) if (y>=0 && y<(int)d.height) for (int x=b.x;x<b.x+b.w;x++) if (x>=0 && x<(int)d.width)
                owed[(size_t)y*d.width+(size_t)x]=d.completion_repair ? 1 : 2;
        }
        for (size_t p=0;p<(size_t)d.width*d.height;p++) if (owed[p]) expected[p]=d.pixels[p];   /* (the RAM check below) */
    }
#endif
    for (unsigned y=0;y<d.height;y++) for (unsigned x=0;x<d.width;x++) {
        if (owed && owed[y*d.width+x]==1) continue;   /* a repair's: the lost screen */
        /* (a playback debt's owed pixel: expected holds the RAM frame's, see above) */
        uint32_t want=expected[y*d.width+x]&0xffffffu, got=video[(display_row+y)*1024u+x];   /* the page shown */
        if (pending.w && x>=(unsigned)pending.x && x<(unsigned)(pending.x+pending.w) &&
            y>=(unsigned)pending.y && y<(unsigned)(pending.y+pending.h)) {
            size_t p=(size_t)(y-(unsigned)pending.y)*(size_t)pending.w+x-(unsigned)pending.x;
            assert((got&0xffffffu)==(animhw2_gpu_before[p]&0xffffffu));
            got=gk.front[(size_t)y*1024u+x]&0xffffffu; /* queued pixels, not scanout coverage */
        }
        if (want!=got) {
            fprintf(stderr,"%s: scanout %u,%u got=%06x expected=%06x caps=%u page=%u owed=%d\n",where,x,y,got,want,caps,display_row,owed && owed[y*d.width+x]);
            fprintf(stderr,"  hold active=%d sprite=%d box=%d,%d %dx%d anim active=%d box=%d,%d %dx%d alpha=%d shown=%d,%d %dx%d held=%u\n",
                    d.animation.hold.active,d.animation.hold.sprite,d.animation.hold.box.x,d.animation.hold.box.y,d.animation.hold.box.w,d.animation.hold.box.h,
                    d.animation.active,d.animation.box.x,d.animation.box.y,d.animation.box.w,d.animation.box.h,d.animation.sprite.alpha,
                    d.animation.sprite.shown.x,d.animation.sprite.shown.y,d.animation.sprite.shown.w,d.animation.sprite.shown.h,d.animation.stats.held_frames);
            abort();
        }
    }
    struct desk_box stale[64]; unsigned n=desk_accel_stale_boxes(&d,stale,64); assert(n<=64);
    for (unsigned i=0;i<n;i++) for (int y=stale[i].y;y<stale[i].y+stale[i].h;y++)
        memcpy(expected+(size_t)y*d.width+stale[i].x,d.pixels+(size_t)y*d.width+stale[i].x,(size_t)stale[i].w*4);
    /* fx-anim3d: the image the 3D engine shows is not in RAM (anim3d.h). */
    struct desk_box gpu;
    if (desk_anim3d_owned(&d,&gpu)) for (int y=gpu.y;y<gpu.y+gpu.h;y++)
        memcpy(expected+(size_t)y*d.width+gpu.x,d.pixels+(size_t)y*d.width+gpu.x,(size_t)gpu.w*4);
    if (memcmp(expected,d.pixels,(size_t)d.width*d.height*4)) {
        for (unsigned p=0;p<d.width*d.height;p++) if (expected[p]!=d.pixels[p]) {
            fprintf(stderr,"%s: RAM %u,%u got=%06x expected=%06x stale=%u\n",where,p%d.width,p/d.width,d.pixels[p],expected[p],n); break;
        }
        abort();
    }
    /* The shallow oracle borrows the live sprite. Release only an image
     * owned by its copy, never the borrowed prepared half image. */
    if (o->animation.sprite.half!=d.animation.sprite.half) free(o->animation.sprite.half);
    free(owed); free(o); free(expected); oracle_checks++;
}
static void idle(uint64_t ns)
{
    for (uint64_t end=vnow+ns;vnow<end;vnow+=1000000ull) {
        vnow+=click_gpu_ns; click_gpu_ns=0;   /* fx-anim3d: 3D work outside a frame takes its time */
        d.now_ns=vnow;
        if (desk_frame_due(&d,vnow)) assert(!desk_redraw(&d));
        else if (!d.damage.count && !d.move_damage.count && !d.present_damage.count) {
            idle_step=1; (void)desk_accel_cache_step(&d,vnow); idle_step=0;
            vnow+=idle_gpu_ns; idle_gpu_ns=0;
        }
    }
}
static uint64_t smooth_wall_of(uint64_t start, uint64_t work);   /* fx-animsmooth (below) */
static double timed(void)    /* one frame on the virtual clock; returns its cost in ns */
{
    u13_sprite_px0=d.animation.sprite.px; reduced_outputs0=reduced_outputs; injected_present_cost=0;
    memset(&d.frame_stats,0,sizeof(d.frame_stats)); f0=d.frame_stats; t0=k; cmp0=memcmp_bytes; timed_frame=1;
    int e=desk_redraw(&d);
    double cost=frame_cost_ns(); timed_frame=0;
    /* fx-animsmooth: other tasks' bursts inside the frame stretch its wall time (smooth_wall). */
    uint64_t wall=smooth_wall_of(vnow,(uint64_t)cost)-vnow; vnow+=wall;
    assert(!e || caps!=3u);
    return (double)wall;
}
struct result {
    double fps, frame_ms, ram_bytes, lfb_bytes, scene_px, engine_px, compare_bytes, proof_px, vblank_ms, input_max_ms;
    double records, batches, spin_ms, input_avg_ms, band_steps;   /* round 6, per frame */
    double replay_bytes, present_ms;   /* fx-deskmotion, per frame: swdib replays, the present stage */
    double marked, marker_ms;   /* fx-deskmotion2, per frame: marked copies, the CPU's wait for them */
    double sample_max_ms;       /* fx-deskmotion2: the longest an input waited for the frame that samples it */
    uint64_t frames, vblanks, torn, torn_down, bands, flips, front_writes, lazy_moves;
};
static void print(const char *name, const char *variant, const struct result *r)
{
    printf("TABLE %s %s frames_per_s=%.1f modeled_frame_ms=%.2f ram_copy_bytes_per_frame=%.0f lfb_bytes_per_frame=%.0f "
           "scene_px_per_frame=%.0f engine_px_per_frame=%.0f compared_bytes_per_frame=%.0f proof_px_per_frame=%.0f "
           "vblank_wait_ms_per_frame=%.2f input_to_frame_max_ms=%.1f torn_frames=%llu torn_downward=%llu banded_moves=%llu "
           "flips=%llu front_writes=%llu\n",
           name,variant,r->fps,r->frame_ms,r->ram_bytes,r->lfb_bytes,r->scene_px,r->engine_px,r->compare_bytes,
           r->proof_px,r->vblank_ms,r->input_max_ms,(unsigned long long)r->torn,(unsigned long long)r->torn_down,
           (unsigned long long)r->bands,(unsigned long long)r->flips,(unsigned long long)r->front_writes);
}

/* ---- 1/4. full-drag window movement ---- */
/* flip: desk_accel_flip_mode (0 auto: flips when the measured engine row is
 * within 10 % of a scan line; 1 always; -1 never). */
/* Round 5 (T23 5aa45cc4, drag-0918: moves=0, 56 MB uploaded in 3.8 s): drag the
 * About window, a built-in window the desktop paints itself, with its summary
 * read (the Up time row ticks every second). DESKACCEL_ABOUT_BEFORE=1 measures
 * code that never copies built-in windows (the round-5 targets are not asserted). */
static int drag_about;
static int drag_window(unsigned w, unsigned h)
{
    if (!drag_about) return window_new(10,20,w,h,8,DESK_TOPBAR+4,1);
    int win=desk_internal_open(&d,DESK_INTERNAL_ABOUT); assert(win>=0);
    d.sh.want_reload&=~2;   /* the system read (desktop.c) is not linked: its result */
    snprintf(d.sh.about.cpu,sizeof(d.sh.about.cpu),"Intel Pentium III-M 1133 MHz");
    d.sh.about.uptime_s=3600; d.sh.about.uptime_ns=vnow;
    desk_damage_add(&d.damage,desk_outer(&d.clients[win]),d.width,d.height);
    desk_move(&d,win,8,DESK_TOPBAR+4);
    return win;
}
static struct result drag(unsigned w, unsigned h, int lazy, int vblank, int checks, int banded, int flip)
{
    setup(1); desk_accel_lazy_disabled=!lazy; vblank_supported=vblank; desk_accel_band_disabled=!banded;
    desk_accel_flip_mode=flip;
    int win=drag_window(w,h);
    torn_frames=tear_frames=torn_down=0; tear_count=0; tear_variant=lazy*4+vblank*2+banded;
    idle(3000000000ull);   /* wallpaper and window caches reach video memory */
    check("drag setup");
    struct result r={0};
    uint64_t begin=vnow, end=begin+3000000000ull, next_input=begin, pending=0, lag_max=0;
    double busy=0, ram=0, lfb=0, scene=0, eng=0, cmp=0, proof=0, vbl=0, recs=0, bats=0, spin=0, lag_sum=0, replay=0, pres=0;
    uint64_t frames=0, vblanks=k.vblanks, lags=0, marked=0, sample_max=0; double marker_ns=0;
    int dx=8, dy=6; unsigned rnd=12345;
    /* fx-deskmotion: DESKACCEL_SPEED scales the pointer's travel per 10 ms
     * report (1: 1,000 px/s; the T23 drags of upd12e moved 2-3 times that). */
    if (getenv("DESKACCEL_SPEED")) { int m=atoi(getenv("DESKACCEL_SPEED")); if (m>0 && m<8) { dx*=m; dy*=m; } }
    d.drag=win;
    while (vnow<end) {
        d.now_ns=vnow;
        while (vnow>=next_input) {
            struct desk_box f=d.clients[win].frame;
            if (f.x+dx<0 || f.x+f.w+dx>(int)d.width) dx=-dx;
            if (f.y+dy<DESK_TOPBAR || f.y+f.h+dy>(int)d.height-DESK_TASKBAR_H) dy=-dy;
            desk_move(&d,win,f.x+dx,f.y+dy);
            if (!pending) pending=next_input;
            next_input+=10000000ull;
        }
        if (desk_frame_due(&d,vnow)) {
            int down=d.copy_pending && d.copy_rect.dst_y>d.copy_rect.src_y;
            /* fx-deskmotion2: the input's wait for the frame that samples it. */
            if (pending && vnow-pending>sample_max) sample_max=vnow-pending;
            tear_window=win; double c=timed(); tear_window=-1; busy+=c; frames++;
            (void)tear_frame_end(down);
            ram+=(double)d.frame_stats.copy_bytes; lfb+=(double)d.frame_stats.lfb_bytes; scene+=(double)d.frame_stats.scene_px;
            eng+=(double)(k.engine_px-t0.engine_px); cmp+=(double)(memcmp_bytes-cmp0); proof+=(double)d.frame_stats.compare_px;
            vbl+=(double)(k.vblank_ns-t0.vblank_ns);
            recs+=(double)(k.records-t0.records); bats+=(double)(k.batches-t0.batches); spin+=(double)(k.spin_ns-t0.spin_ns);
            replay+=(double)(k.replay_bytes-t0.replay_bytes); pres+=c-(double)(d.frame_stats.scene_px-f0.scene_px)*compose_ns;
            marked+=k.markers-t0.markers; marker_ns+=(double)(k.marker_ns-t0.marker_ns);
            if (pending) { uint64_t lag=vnow-pending; if (lag>lag_max) lag_max=lag; lag_sum+=(double)lag; lags++; pending=0; }
            if (checks && frames%checks==0) check("drag frame");
            continue;
        }
        uint64_t wake=desk_frame_time(&d,vnow); if (wake>next_input) wake=next_input;
        if (wake<=vnow) wake=vnow+1000000ull;
        rnd=rnd*1103515245u+12345u;
        vnow=wake+(uint64_t)((rnd>>16)%2000u)*1000ull;   /* scheduler lateness 0-2 ms */
    }
    if (getenv("DESKACCEL_DEBUG")) fprintf(stderr,"drag %ux%u lazy=%d frames=%llu span_ms=%llu damage=%u move=%u copy=%d\n",w,h,lazy,
        (unsigned long long)frames,(unsigned long long)((vnow-begin)/1000000u),d.damage.count,d.move_damage.count,d.copy_pending);
    while (d.damage.count || d.move_damage.count || d.copy_pending) {   /* the last motion's frame */
        uint64_t due=desk_frame_time(&d,vnow); if (due>vnow) vnow=due;
        d.now_ns=vnow; (void)timed();
    }
    check("drag end");
    /* The button release (input.c) ends the drag and repaints the window. */
    d.drag=-1; desk_damage_add(&d.damage,desk_outer(&d.clients[win]),d.width,d.height);
    idle(2000000000ull);   /* the drag ended: idle turns recompose the stale rows */
    struct desk_box b[64]; assert(!desk_accel_stale_boxes(&d,b,64));
    assert(!display_row && !d.flip_front);   /* round 3: page 0 shown again after the moves */
    check("drag settled");
    r.flips=k.flips; r.front_writes=front_writes;
    assert(!front_writes);
    double s=(double)(vnow-begin)/1e9;
    (void)s;
    r.frames=frames; r.fps=frames/3.0; r.frame_ms=frames ? busy/1e6/frames : 0;
    r.ram_bytes=frames ? ram/frames : 0; r.lfb_bytes=frames ? lfb/frames : 0; r.scene_px=frames ? scene/frames : 0;
    r.engine_px=frames ? eng/frames : 0; r.compare_bytes=frames ? cmp/frames : 0; r.proof_px=frames ? proof/frames : 0;
    r.vblank_ms=frames ? vbl/1e6/frames : 0; r.input_max_ms=lag_max/1e6; r.vblanks=k.vblanks-vblanks;
    r.records=frames ? recs/frames : 0; r.batches=frames ? bats/frames : 0; r.spin_ms=frames ? spin/1e6/frames : 0;
    r.input_avg_ms=lags ? lag_sum/1e6/lags : 0;
    r.replay_bytes=frames ? replay/frames : 0; r.present_ms=frames ? pres/1e6/frames : 0;
    r.marked=frames ? (double)marked/frames : 0; r.marker_ms=frames ? marker_ns/1e6/frames : 0;
    r.sample_max_ms=sample_max/1e6;
    r.torn=torn_frames; r.torn_down=torn_down;
    struct desk_accel_stats st; memset(&st,0,sizeof(st)); desk_accel_stats(&d,&st); r.bands=st.band_moves;
    r.band_steps=frames ? (double)st.band_steps/frames : 0;
    int measure_only=drag_about && getenv("DESKACCEL_ABOUT_BEFORE");
    if (banded && lazy && vblank && !r.flips && !measure_only) assert(st.band_moves>0 && !st.band_nofit);
    if (lazy) assert(measure_only || (st.lazy_moves>0 && r.ram_bytes==0.0));
    else assert(measure_only || r.ram_bytes>(double)w*h);
    /* Round 6: the T23 profile's "before" run (DESKACCEL_TAG) reproduces the hardware's refresh_us=0. */
    if (vblank && lazy && !measure_only && !getenv("DESKACCEL_TAG"))
        assert((st.vblank_waits>0 || st.flips>0) && st.refresh_ns>16000000ull && st.refresh_ns<17400000ull);
    r.lazy_moves=st.lazy_moves;
    assert(st.flips==r.flips && !st.flip_errors);
    char line[512]; int n=desk_accel_record_line(&d,line,sizeof(line)); assert(n>0 && (size_t)n<512);
    if (lazy && vblank) printf("RECORD %s",line);
    if (getenv("DESKACCEL_DEBUG")) {
        fprintf(stderr,"records by opcode:");
        for (unsigned o=0;o<16;o++) if (bk.records[o]) fprintf(stderr," %u=%llu",o,(unsigned long long)bk.records[o]);
        fprintf(stderr," batches=%llu frames=%llu\n",(unsigned long long)bk.batches,(unsigned long long)frames);
    }
    teardown(); desk_accel_lazy_disabled=0; vblank_supported=1; desk_accel_band_disabled=0; desk_accel_flip_mode=0;
    return r;
}

/* ---- 2. wallpaper exposure (minimise a photo window) ---- */
extern int desk_span_match_disabled;   /* compositor.c, round 2 */
static struct result exposure(int spans)
{
    setup(1); desk_span_match_disabled=!spans;
    int win=window_new(10,20,800,600,100,DESK_TOPBAR+20,1);
    idle(3000000000ull); check("exposure setup");
    assert(d.vram[0].kind==DESK_VRAM_BACKGROUND && d.vram[0].valid);
    desk_minimize(&d,win);
    struct result r={0}; double busy=0; uint64_t rows0=d.stats.cache_rows;
    for (uint64_t until=vnow+400000000ull;vnow<until;) {
        d.now_ns=vnow; desk_animation_tick(&d);
        if (desk_frame_due(&d,vnow)) { busy+=timed(); r.frames++; r.lfb_bytes+=(double)d.frame_stats.lfb_bytes; r.scene_px+=(double)d.frame_stats.scene_px; r.engine_px+=(double)(k.engine_px-t0.engine_px); }
        else vnow+=1000000ull;
    }
    idle(500000000ull); check("exposure end");
    r.frame_ms=busy/1e6; r.input_max_ms=(double)(d.stats.cache_rows-rows0);   /* rows served from the off-screen wallpaper */
    teardown(); desk_span_match_disabled=0;
    return r;
}

/* ---- 3. Files thumbnails ---- */
static struct result thumbnails(void)
{
    setup(1);
    int win=window_new(10,20,760,520,120,DESK_TOPBAR+30,0);
    idle(2000000000ull); check("thumbnails setup");
    struct result r={0}; double busy=0;
    uint32_t *p=(uint32_t *)d.clients[win].pixels, thumb[96*72];
    for (unsigned t=0;t<24;t++) {
        unsigned col=t%6, row=t/6, x=16+col*120, y=40+row*110;
        photo(thumb,96,72,t*11u);
        for (unsigned j=0;j<72;j++) memcpy(p+(y+j)*760+x,thumb+j*96,96*4);
        client_damage(win,(struct desk_box){(int)x,(int)y,96,72});
        for (uint64_t until=vnow+40000000ull;vnow<until;) {
            d.now_ns=vnow;
            if (desk_frame_due(&d,vnow)) { busy+=timed(); r.frames++; r.lfb_bytes+=(double)d.frame_stats.lfb_bytes; r.scene_px+=(double)d.frame_stats.scene_px; r.engine_px+=(double)(k.engine_px-t0.engine_px); }
            else vnow+=1000000ull;
        }
    }
    check("thumbnails end");
    r.frame_ms=r.frames ? busy/1e6/r.frames : 0; r.lfb_bytes/=r.frames; r.scene_px/=r.frames; r.engine_px/=r.frames;
    teardown();
    return r;
}

/* Round 2: DESK_SCROLL, the ScrollWindowEx hint (dest rectangle in surface
 * coordinates; its pixels came from dest - (dx, dy)). */
static void client_scroll(int i, struct desk_box b, int dx, int dy)
{
    struct ciuki_message m; desk_message(&m,DESK_SCROLL,4+DESK_SCROLL_BYTES); m.sender_pid=d.clients[i].pid;
    desk_put32(m.data+4,(uint32_t)b.x); desk_put32(m.data+8,(uint32_t)b.y);
    desk_put32(m.data+12,(uint32_t)b.w); desk_put32(m.data+16,(uint32_t)b.h);
    desk_put32(m.data+20,(uint32_t)dx); desk_put32(m.data+24,(uint32_t)dy);
    desk_receive(&d,i,&m);
    assert(d.clients[i].window);   /* a refused packet drops the client */
}
/* ---- 3. scrolling (16 rows a frame), right after a drag (stale rows) ---- */
static struct result scrolling(int after_drag, int hinted)
{
    setup(1);
    int win=window_new(10,20,800,600,100,DESK_TOPBAR+20,1);
    idle(3000000000ull);
    if (after_drag) { d.drag=win; for (int s=1;s<=10;s++) { desk_move(&d,win,100+s*4,DESK_TOPBAR+20+s*2); (void)timed(); } d.drag=-1; }
    struct result r={0}; double busy=0, cmp=0, proof=0; unsigned accelerated=0;
    uint32_t *p=(uint32_t *)d.clients[win].pixels, fresh[800*16];
    for (unsigned f=0;f<40;f++) {
        memmove(p,p+16*800,(size_t)(600-16)*800*4);
        photo(fresh,800,16,1000u+f); memcpy(p+(600-16)*800,fresh,sizeof(fresh));
        if (hinted) { client_scroll(win,(struct desk_box){0,0,800,584},0,-16); client_damage(win,(struct desk_box){0,584,800,16}); }
        else client_damage(win,(struct desk_box){0,0,800,600});
        uint64_t copies=d.stats.accel_copies;
        busy+=timed(); r.frames++;
        if (d.stats.accel_copies>copies) accelerated++;
        r.lfb_bytes+=(double)d.frame_stats.lfb_bytes; r.scene_px+=(double)d.frame_stats.scene_px;
        r.engine_px+=(double)(k.engine_px-t0.engine_px); cmp+=(double)(memcmp_bytes-cmp0); proof+=(double)d.frame_stats.compare_px;
        vnow+=REFRESH_NS;
        if (f%10==9) check("scroll");
    }
    r.frame_ms=busy/1e6/r.frames; r.lfb_bytes/=r.frames; r.scene_px/=r.frames; r.engine_px/=r.frames;
    r.compare_bytes=cmp/r.frames; r.proof_px=proof/r.frames; r.vblank_ms=accelerated;
    if (getenv("DESKACCEL_DEBUG")) fprintf(stderr,"scroll after_drag=%d accelerated=%u\n",after_drag,accelerated);
    assert(accelerated>=38);   /* after a drag: at most the first frame is composed in software */
    if (hinted) assert(d.stats.scroll_hinted>=38);
    teardown();
    return r;
}
/* Round 2: hints that do not describe the surface cost time, never pixels.
 * 1. A wrong translation: every row fails its proof and is composed.
 * 2. Damage still pending when the scroll arrives (the client painted, then
 *    scrolled before the desktop composed): the rows that carry the painted
 *    pixels fail the proof, the rest are copied.
 * 3. Two scrolls of the same rectangle before a frame add up.
 * 4. Refused packets: a source outside the surface, a zero translation. */
static void unpublished_scroll(void)
{
    const char *selected=getenv("DESKACCEL_SCROLL_HINT");
    unsigned first=selected ? (unsigned)atoi(selected) : 0, end=selected ? first+1 : 2;
    assert(first<2);
    for (unsigned hinted=first;hinted<end;hinted++) {
        setup(1);
        (void)window_new(10,20,80,40,120,DESK_TOPBAR+40,1);
        idle(3000000000ull);
        int win=window_new(11,21,80,40,120,DESK_TOPBAR+40,0);
        struct desk_client *c=&d.clients[win];
        struct desk_box b=desk_content(c);
        assert(b.w==80 && b.h==40 && d.scanout_valid && d.hw_cursor);
        /* Direct first paint is still in progress when its placeholder
         * activates. Its 80x39 unpublished rows happen to match a one-row
         * translation of the underlying scene (the review's 3,120 pixels).
         * Neither the explicit hint nor the inferred planner may publish it. */
        uint32_t *p=(uint32_t *)c->pixels;
        for (int y=0;y<39;y++) memcpy(p+(size_t)y*80,d.pixels+(size_t)(b.y+y+1)*d.width+b.x,80*4);
        c->awaiting_frame=1; c->placeholder=1; c->launch_feedback_remote=0;
        c->scroll_hint=(int)hinted; c->scroll_dx=0; c->scroll_dy=-1;
        c->scroll_dest=(struct desk_box){0,0,80,39};
        assert(desk_client_erased(c) && desk_scene_visible(&d,c));
        desk_damage_add(&d.damage,b,d.width,d.height);
        (void)timed();
        check("unpublished first-paint scroll");
        assert(!d.frame_stats.scroll_hinted);
        for (int y=b.y;y<b.y+b.h;y++) for (int x=b.x;x<b.x+b.w;x++)
            assert(d.pixels[(size_t)y*d.width+x]==desk_theme->face);
        /* Publishing a complete frame still enables the ordinary painter. */
        client_damage(win,(struct desk_box){0,0,80,40});
        (void)timed(); check("published first paint after scroll refusal");
        assert(!c->awaiting_frame);
        teardown();
        printf("PASS fx-uiperf round 5 scroll: hinted=%u refuses 3120 unpublished first-paint pixels, then publishes DAMAGE\n",hinted);
    }
}
static void scroll_hints(void)
{
    setup(1);
    int win=window_new(10,20,640,400,120,DESK_TOPBAR+40,1);
    idle(3000000000ull); check("hints setup");
    uint32_t *p=(uint32_t *)d.clients[win].pixels;
    uint64_t hinted=d.stats.scroll_hinted, copies;
    /* 1 */
    memmove(p,p+8*640,(size_t)(400-8)*640*4); photo(p+(400-8)*640,640,8,77);
    client_scroll(win,(struct desk_box){0,0,640,376},0,-24);   /* claims 24, moved 8 */
    client_damage(win,(struct desk_box){0,376,640,16});
    client_damage(win,(struct desk_box){0,392,640,8});
    copies=d.stats.accel_copies; idle(50000000ull); check("wrong hint");
    assert(d.stats.scroll_hinted==hinted);
    /* 2 */
    for (unsigned y=100;y<140;y++) for (unsigned x=50;x<300;x++) p[y*640+x]=0xff00ffu;
    client_damage(win,(struct desk_box){50,100,250,40});
    memmove(p+12*640,p,(size_t)(400-12)*640*4); photo(p,640,12,78);
    client_scroll(win,(struct desk_box){0,12,640,388},0,12);
    client_damage(win,(struct desk_box){0,0,640,12});
    copies=d.stats.accel_copies; idle(50000000ull); check("hint over pending damage");
    assert(d.stats.scroll_hinted==hinted+1 && d.stats.accel_copies>copies);
    /* 3 */
    for (int k=0;k<2;k++) {
        memmove(p,p+10*640,(size_t)(400-10)*640*4); photo(p+(400-10)*640,640,10,79u+(unsigned)k);
        client_scroll(win,(struct desk_box){0,0,640,390},0,-10);
        client_damage(win,(struct desk_box){0,390,640,10});
    }
    assert(d.clients[win].scroll_hint==1 && d.clients[win].scroll_dy==-20);
    idle(50000000ull); check("combined hints");
    assert(d.stats.scroll_hinted==hinted+2);
    /* 4: refused (the protocol drops the connection for a malformed packet) */
    struct desk_packet q; struct ciuki_message m; struct ciuki_surface_info info=d.clients[win].info;
    desk_message(&m,DESK_SCROLL,4+DESK_SCROLL_BYTES);
    desk_put32(m.data+4,0); desk_put32(m.data+8,0); desk_put32(m.data+12,640); desk_put32(m.data+16,390);
    desk_put32(m.data+20,0); desk_put32(m.data+24,(uint32_t)-10);
    assert(desk_parse(&m,1,&info,&q) && q.scroll_dy==-10 && q.height==390);
    desk_put32(m.data+24,(uint32_t)-11); assert(!desk_parse(&m,1,&info,&q));   /* source rows 11..400 */
    desk_put32(m.data+24,0); assert(!desk_parse(&m,1,&info,&q));               /* no translation */
    desk_put32(m.data+24,(uint32_t)-10); m.length=4+DESK_SCROLL_BYTES-4; assert(!desk_parse(&m,1,&info,&q));
    teardown();
    puts("PASS fx-deskaccel scroll hints: wrong translation composed, pending damage composed, combined hints, refused packets");
}

/* ---- 5. fallbacks ---- */
static void fallback_software(void)
{
    setup(0);   /* VESA without an engine */
    int win=window_new(10,20,640,480,40,DESK_TOPBAR+10,1);
    idle(500000000ull); check("software setup");
    for (int s=1;s<=12;s++) { desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6); (void)timed(); check("software move"); }
    struct desk_accel_stats st; desk_accel_stats(&d,&st);
    assert(desk_accel_select(&d)==&desk_accel_software && !st.lazy_moves && !st.vblank_waits);
    teardown();
    puts("PASS fx-deskaccel fallback: no engine selects the software backend; moves keep the RAM copy; frames equal the oracle");
}
static void fallback_quarantine(void)
{
    setup(1);
    int win=window_new(10,20,640,480,40,DESK_TOPBAR+10,1);
    idle(3000000000ull); check("quarantine setup");
    d.drag=win;
    for (int s=1;s<=6;s++) { desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6); (void)timed(); }
    struct desk_box b[64]; assert(desk_accel_stale_boxes(&d,b,64));   /* lazy RAM while the engine works */
    fail_copy_at=copy_count+1;   /* the engine faults on the next copy: caps 0 (quarantine) */
    desk_move(&d,win,40+7*8,DESK_TOPBAR+10+7*6); (void)timed();
    for (int s=8;s<=12;s++) { desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6); (void)timed(); }
    d.drag=-1;
    for (unsigned n=0;n<4;n++) { vnow+=REFRESH_NS; if (desk_frame_due(&d,vnow)) (void)timed(); }
    assert(desk_accel_select(&d)==&desk_accel_software && !desk_accel_stale_boxes(&d,b,64));
    check("quarantine recovered");
    /* fx-savagehang: the kernel's bounded 2D reset/activation finishes in
     * the same generation. desktop.c acknowledges accel_lost each turn;
     * the compositor must relearn the returned engine/cursor/cache rows. */
    uint32_t generation=d.accel_generation;
    caps=3; fail_copy_at=0; d.accel_lost=0;
    uint64_t operations=k.engine_ops;
    d.drag=win;
    for (int s=13;s<=20;s++) {
        desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6); (void)timed();
        check("quarantine acceleration restored");
    }
    d.drag=-1;
    assert(d.accel_generation==generation && (d.accel_caps&3u)==3u && d.hw_cursor &&
        desk_accel_select(&d)==&desk_accel_engine && k.engine_ops>operations);
    teardown();
    puts("PASS fx-deskaccel fallback: an engine fault mid-drag recomposes the stale rows, later frames are software and equal the oracle");
    puts("PASS fx-savagehang desktop recovery: same generation, returned 2D capabilities reload cursor/cache and engine drawing resumes, every scanout equals the software oracle");
}
static void fallback_vblank(void)
{
    setup(1); vblank_supported=0; flip_supported=0;   /* a driver with neither DDX entry */
    int win=window_new(10,20,640,480,40,DESK_TOPBAR+10,1);
    idle(3000000000ull);
    for (int s=1;s<=6;s++) { desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6); (void)timed(); }
    struct desk_accel_stats st; desk_accel_stats(&d,&st);
    assert(!st.vblank_waits && k.vblanks==0);
    char line[400]; assert(desk_accel_record_line(&d,line,sizeof(line))>0 && strstr(line,"vbl=off"));
    check("vblank refused");
    teardown(); vblank_supported=1;
    puts("PASS fx-deskaccel fallback: a driver without a retrace wait (-EOPNOTSUPP) is never asked again; moves stay accelerated");
}
/* Round 3: page flipping falls back without losing a frame.
 * 1. A driver without CIUKI_ACCEL_FLIP (-EOPNOTSUPP): asked once, then the
 *    banded copy (retrace wait); frames equal the oracle.
 * 2. An engine fault while page 1 is shown: the driver shows row 0
 *    (owner.c fault), the desktop repaints it in software.
 * 3. The off-screen rows change hands (3D) while page 1 is shown: the
 *    kernel showed row 0 first; the desktop repaints it, later moves flip
 *    from a new page 1.
 * 4. The idle return to page 0 when the moves stop. */
static void fallback_flip(void)
{
    setup(1); flip_supported=0; desk_accel_flip_mode=1;
    int win=window_new(10,20,640,480,40,DESK_TOPBAR+10,1);
    idle(3000000000ull); d.drag=win;
    for (int s=1;s<=8;s++) { desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6); (void)timed(); }
    struct desk_accel_stats st; desk_accel_stats(&d,&st);
    assert(!k.flips && !st.flips && st.band_moves>0 && !display_row);
    check("flip refused");
    char line[512]; assert(desk_accel_record_line(&d,line,sizeof(line))>0 && strstr(line,"flips=0") && strstr(line,"ferr=0"));
    teardown();
    /* 2 */
    setup(1); desk_accel_flip_mode=1;
    win=window_new(10,20,640,480,40,DESK_TOPBAR+10,1);
    idle(3000000000ull); d.drag=win;
    int s=1;
    for (;s<=9 && !display_row;s++) { desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6); (void)timed(); check("flip move"); }
    assert(display_row && d.flip_front && !front_writes);
    fail_copy_at=copy_count+1;
    desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6); (void)timed();
    assert(!display_row && !d.flip_front);
    d.drag=-1;
    for (unsigned n=0;n<4;n++) { vnow+=REFRESH_NS; if (desk_frame_due(&d,vnow)) (void)timed(); }
    check("fault on page 1");
    teardown();
    /* 3 */
    setup(1); desk_accel_flip_mode=1;
    win=window_new(10,20,640,480,40,DESK_TOPBAR+10,1);
    idle(3000000000ull); d.drag=win;
    for (s=1;s<=9 && !display_row;s++) { desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6); (void)timed(); }
    assert(display_row);
    cache_epoch++; display_row=0;   /* fbdev_render3d_enter: scanout_home_locked, then the rows change hands */
    for (int t=0;t<240*1024;t++) video[768*1024+t]=0x00cc00;
    for (int t=0;t<6;t++) { desk_move(&d,win,40+(s+t)*8,DESK_TOPBAR+10+(s+t)*6); (void)timed(); check("rows taken"); }
    uint64_t flips=k.flips;
    assert(flips>0 && !front_writes);
    /* 4 */
    d.drag=-1; desk_damage_add(&d.damage,desk_outer(&d.clients[win]),d.width,d.height);
    idle(1000000000ull);
    assert(!display_row && !d.flip_front);
    check("landed");
    idle(4000000000ull);
    assert(!d.flip_page);   /* released after idle seconds */
    teardown();
    puts("PASS fx-deskaccel fallback: no flip entry (bands), a fault or a 3D takeover while page 1 is shown (row 0 repainted), idle return to page 0 and page release");
}

/* Round 4: text in flip frames goes through the batched MONO/INVERT/KEYED
 * path, never uploaded. A photo window is dragged with page flipping forced
 * while a text window (two-colour rows) changes every frame:
 * 1. moving flip frames compose page 1 (the video target) and page 0 (the
 *    scanout target) alternately; the text rows are MONO records there;
 * 2. the drag pauses while page 1 is shown: the next frames are still flip
 *    frames (page 0 hidden); an inverted caret is an INVERT record and other
 *    small edits KEYED records, against the page brought up to date;
 * 3. no write reaches the page being shown, every shown page equals the
 *    software composition, and no pixel of the text window is uploaded
 *    (CPU present, engine WRITE request or WRITE record).
 * copy_native adds COPY to the native set (the page sync and span copies are
 * then batch records too). Variant refuse: FILL not native: page-1 frames
 * leave the batch to the plain path (the text is uploaded there, as before
 * round 4), counted as fbref in the record line. */
static void text_glyphs(uint32_t *p, unsigned w, unsigned h, unsigned seed)
{
    for (unsigned y=0;y<h;y++) for (unsigned x=0;x<w;x++)
        p[y*w+x]=((y%12)<9 && (x%8)<6 && ((x/8*7u+y/12*13u+seed)%5u)<2 && (((x*3u+y)^seed)&1u)) ? 0x000000u : 0xffffffu;
}
/* Round 5 item 2: a two-colour text window (600x400, non-antialiased glyphs)
 * repainted whole every frame at the T23 engine rate: the plain path (before:
 * the Savage advertised no MONO, rows went up as CPU/engine writes) against
 * the Savage's round-5 native set FILL|COPY|MONO (rows as colour expansion). */
static struct result text_repaint(int mono)
{
    uint32_t saved=batch_native;
    batch_native=(1u<<CIUKI_CMD_FILL)|(1u<<CIUKI_CMD_COPY)|(1u<<CIUKI_CMD_MONO);
    batch_on=mono; engine_ns_px=14.4; setup(1);
    if (mono) assert(d.command_caps&CIUKI_CAP_MONO);
    int txt=window_new(11,21,600,400,200,DESK_TOPBAR+60,0);
    uint32_t *tp=(uint32_t *)d.clients[txt].pixels;
    idle(3000000000ull); check("text setup");
    struct result r={0}; double busy=0, lfb=0, eng=0, replay=0; uint64_t r0=k.replay_bytes;
    for (unsigned s=1;s<=60;s++) {
        text_glyphs(tp,600,400,s);
        client_damage(txt,(struct desk_box){0,0,600,400});
        uint64_t due=desk_frame_time(&d,vnow); if (due>vnow) vnow=due;
        d.now_ns=vnow; uint64_t rb=k.replay_bytes;
        busy+=timed(); lfb+=(double)d.frame_stats.lfb_bytes; eng+=(double)(k.engine_px-t0.engine_px);
        replay+=(double)(k.replay_bytes-rb);
        if (s%15==0) check("text frame");
    }
    (void)r0;
    r.frames=60; r.frame_ms=busy/1e6/60.0; r.fps=r.frame_ms>16.7 ? 1000.0/r.frame_ms : 60.0;
    r.lfb_bytes=lfb/60.0+replay/60.0; r.engine_px=eng/60.0; r.compare_bytes=replay/60.0;
    teardown(); batch_on=0; batch_native=saved; engine_ns_px=10.0;
    return r;
}
static void flip_text(int copy_native, int refuse)
{
    uint32_t saved=batch_native;
    if (copy_native) batch_native|=1u<<CIUKI_CMD_COPY;
    if (refuse) batch_native&=~(1u<<CIUKI_CMD_FILL);
    batch_on=1; setup(1); desk_accel_flip_mode=1;
    assert(d.command_caps&CIUKI_CAP_MONO);
    int win=window_new(10,20,640,480,40,DESK_TOPBAR+10,1);
    int txt=window_new(11,21,180,200,826,DESK_TOPBAR+300,0);
    uint32_t *tp=(uint32_t *)d.clients[txt].pixels;
    idle(3000000000ull); check("flip text setup");
    text_box=desk_content(&d.clients[txt]);
    d.drag=win;
    uint64_t flips=k.flips; int page1_frames=0;
    for (int s=1;s<=11 || (!d.flip_front && s<=14);s++) {   /* ends with page 1 shown */
        desk_move(&d,win,40+s*8,DESK_TOPBAR+10+s*6);
        text_glyphs(tp,180,200,(unsigned)s);
        client_damage(txt,(struct desk_box){0,0,180,200});
        int hidden1=!d.flip_front;
        (void)timed(); check("flip text move");
        if (hidden1 && d.flip_front) page1_frames++;
        if (getenv("DESKACCEL_DEBUG")) fprintf(stderr,"flip text s=%d front=%d row=%u flips=%llu page=%u mono=%llu p1=%llu refused=%llu fb=%llu\n",s,d.flip_front,display_row,
            (unsigned long long)k.flips,d.flip_page,(unsigned long long)bk.flip_records[CIUKI_CMD_MONO],(unsigned long long)bk.page1_records[CIUKI_CMD_MONO],
            (unsigned long long)bk.refused,(unsigned long long)d.stats.flip_batch);
    }
    assert(k.flips>flips && page1_frames>0 && d.flip_front && display_row);
    uint64_t page1_mono=bk.page1_records[CIUKI_CMD_MONO], flip_mono=bk.flip_records[CIUKI_CMD_MONO];
    /* 2: page 1 is shown; the drag pauses, the caret blinks, a word changes. */
    uint64_t inv=bk.flip_records[CIUKI_CMD_INVERT], keyed=bk.flip_records[CIUKI_CMD_KEYED];
    for (unsigned y=20;y<36;y++) for (unsigned x=60;x<62;x++) tp[y*180+x]^=0xffffffu;
    client_damage(txt,(struct desk_box){60,20,2,16});
    assert(d.flip_front); (void)timed(); check("flip text caret");
    assert(!d.flip_front);   /* the caret frame showed page 0; one more move shows page 1 */
    desk_move(&d,win,40+15*8,DESK_TOPBAR+10+15*6); (void)timed(); check("flip text move");
    assert(d.flip_front);
    for (unsigned y=60;y<70;y++) for (unsigned x=10;x<40;x++) tp[y*180+x]=((x+y)%3) ? 0xffffffu : 0xc00000u;   /* a red word */
    client_damage(txt,(struct desk_box){10,60,30,10});
    (void)timed(); check("flip text word");
    assert(!d.flip_front);
    d.drag=-1;
    idle(1000000000ull);
    assert(!display_row && !d.flip_front);
    check("flip text landed");
    struct desk_accel_stats st; desk_accel_stats(&d,&st);
    char line[512]; assert(desk_accel_record_line(&d,line,sizeof(line))>0);
    printf("RECORD flip-text%s%s %s",copy_native ? "-copy" : "",refuse ? "-refused" : "",line);
    printf("TABLE flip-text%s%s flips=%llu page1_frames=%d mono_flip_records=%llu mono_page1_records=%llu "
           "invert_flip_records=%llu keyed_flip_records=%llu text_upload_px=%llu flip_batch=%llu flip_batch_refused=%llu front_writes=%llu\n",
           copy_native ? "-copy" : "",refuse ? "-refused" : "",(unsigned long long)(k.flips-flips),page1_frames,
           (unsigned long long)flip_mono,(unsigned long long)page1_mono,
           (unsigned long long)(bk.flip_records[CIUKI_CMD_INVERT]-inv),(unsigned long long)(bk.flip_records[CIUKI_CMD_KEYED]-keyed),
           (unsigned long long)text_upload_px,(unsigned long long)d.stats.flip_batch,(unsigned long long)d.stats.flip_batch_refused,
           (unsigned long long)front_writes);
    assert(!front_writes && !bk.refused && !st.flip_errors);
    assert(bk.flip_records[CIUKI_CMD_INVERT]>inv && bk.flip_records[CIUKI_CMD_KEYED]>keyed);   /* page 0 hidden: scanout target */
    if (refuse) {
        assert(d.stats.flip_batch_refused>0 && !page1_mono && text_upload_px>0 && strstr(line,"fbref=0")==NULL);
    } else {
        assert(page1_mono>0 && flip_mono>page1_mono && !text_upload_px && d.stats.flip_batch>0 && !d.stats.flip_batch_refused);
        if (copy_native) assert(bk.records[CIUKI_CMD_COPY]>0);
    }
    teardown(); batch_on=0; batch_native=saved; desk_accel_flip_mode=0;
}

/* ---- EXA model and off-screen manager units ---- */
static void exa_model(void)
{
    enum { W=64, H=48 };
    static uint32_t a[W*H], ref[W*H];
    struct desk_accel_surface s={a,W,W,H,0,0,0,0};
    const struct desk_accel_backend *e=&desk_accel_software;
    for (unsigned i=0;i<W*H;i++) a[i]=ref[i]=i*2654435761u&0xffffffu;
    /* Overlapping copies in all four directions equal memmove of rows. */
    static const int moves[][4]={{3,4,9,13},{9,13,3,4},{10,2,2,9},{2,9,10,2}};
    for (unsigned m=0;m<4;m++) {
        int sx=moves[m][0],sy=moves[m][1],dx=moves[m][2],dy=moves[m][3],w=40,h=30;
        assert(!e->prepare_copy(&s,dx>sx ? -1 : 1,dy>sy ? -1 : 1)); e->copy(&s,sx,sy,dx,dy,w,h); assert(!e->done_copy(&s));
        uint32_t tmp[W*H]; memcpy(tmp,ref,sizeof(tmp));
        for (int y=0;y<h;y++) memcpy(ref+(dy+y)*W+dx,tmp+(sy+y)*W+sx,(size_t)w*4);
        assert(!memcmp(a,ref,sizeof(a)));
    }
    assert(!e->prepare_solid(&s,0x123456)); e->solid(&s,5,6,25,16); assert(!e->done_solid(&s));
    for (int y=6;y<16;y++) for (int x=5;x<25;x++) ref[y*W+x]=0x123456;
    assert(!memcmp(a,ref,sizeof(a)));
    e->solid(&s,60,40,70,50); assert(e->done_solid(&s)==-EINVAL);   /* outside: latched, nothing written */
    assert(!memcmp(a,ref,sizeof(a)));
    uint32_t up[8*3], down[8*3]; for (unsigned i=0;i<24;i++) up[i]=0xa00000u+i;
    assert(!e->upload(&s,7,9,8,3,up,8) && !e->download(&s,7,9,8,3,down,8) && !memcmp(up,down,sizeof(up)));
    assert(e->upload(&s,60,9,8,3,up,8)==-EINVAL);
    puts("PASS fx-deskaccel EXA model: PrepareCopy/Copy in four overlap directions, PrepareSolid/Solid with an error latch, Upload/Download");
}
static void offscreen_manager(void)
{
    setup(1);
    d.vram_first=768; d.vram_end=2048;   /* 1280 rows */
    desk_accel_offscreen_reset(&d);
    uint32_t bg=desk_accel_place(&d,0,768,0);
    assert(bg!=UINT32_MAX && bg>=768 && bg+768<=2048);
    d.vram[0].kind=DESK_VRAM_BACKGROUND;
    uint32_t w1=desk_accel_place(&d,1,300,0); assert(w1!=UINT32_MAX); d.vram[1].kind=DESK_VRAM_WINDOW;
    assert(w1+300<=bg || w1>=bg+768);
    assert(desk_accel_place(&d,1,300,1)==w1);   /* kept */
    /* 1280-768-300 = 212 rows left: a 400-row window evicts the removable one (EXA's cost rule). */
    uint32_t w2=desk_accel_place(&d,2,400,0); assert(w2!=UINT32_MAX); d.vram[2].kind=DESK_VRAM_WINDOW;
    struct desk_accel_stats st; desk_accel_stats(&d,&st);
    assert(st.areas_evicted==1 && d.vram[1].kind==DESK_VRAM_NONE);
    assert(desk_accel_place(&d,1,600,0)==UINT32_MAX);   /* the locked wallpaper is never kicked out */
    desk_accel_stats(&d,&st); assert(st.place_failures==1);
    d.vram[2].kind=DESK_VRAM_NONE;   /* the compositor dropped it: its area returns on the next placement */
    assert(desk_accel_place(&d,1,500,0)!=UINT32_MAX);
    d.vram_epoch++; desk_accel_offscreen_reset(&d);   /* a new epoch starts an empty manager */
    assert(desk_accel_place(&d,1,1280,0)!=UINT32_MAX);
    memset(d.vram,0,sizeof(d.vram));
    teardown();
    puts("PASS fx-deskaccel EXA off-screen manager: locked wallpaper, removable windows, cost eviction, returned areas, epoch reset");
}

/* Round 2: three window cache slots beside the wallpaper. Four windows of
 * 300x150 on the T23 layout (1,280 engine rows: 768 wallpaper + 512 free):
 * the three front-most are cached, the fourth is not (no slot left). */
static void cache_slots(void)
{
    setup(1);
    int w[4];
    for (int i=0;i<4;i++) w[i]=window_new(30+i,60+i,300,150,40+i*60,40+i*130,1);
    idle(4000000000ull);
    assert(d.vram[0].kind==DESK_VRAM_BACKGROUND && d.vram[0].valid);
    unsigned cached=0, back=0;
    for (int s=1;s<DESK_VRAM_ENTRIES;s++)
        if (d.vram[s].kind==DESK_VRAM_WINDOW && d.vram[s].valid) { cached++; if (d.vram[s].client==w[0]) back=1; }
    assert(DESK_VRAM_ENTRIES-1==3 && cached==3 && !back);
    /* Raising the back window gives it a slot at the next placement review. */
    desk_focus(&d,w[0]); idle(2000000000ull);
    cached=back=0;
    for (int s=1;s<DESK_VRAM_ENTRIES;s++)
        if (d.vram[s].kind==DESK_VRAM_WINDOW && d.vram[s].valid) { cached++; if (d.vram[s].client==w[0]) back=1; }
    assert(cached==3 && back);
    check("cache slots");
    teardown();
    puts("PASS fx-deskaccel cache slots: wallpaper plus three window caches in the EXA off-screen area");
}

/* ---- round 6: the T23 profile ----
 * T23 a92b2aa0 cp-1249 (test build of round 5): the About drag ran at 28-30
 * fps, `interact kind=drag frames=56 present_us=1611000 requests=1841` and
 * `deskaccel moves=55 waits=55 wait_us=501764 refresh_us=0 band_steps=406
 * rate_ns_kpx=12951`: per frame 28.8 ms of presenting, of which 9.1 ms
 * retrace wait and about 3 ms engine copy, and 33 requests (25 batches).
 * The profile: the Savage's native batch set (FILL, COPY, MONO; WRITE is a
 * swdib replay), the engine at 13 ns/pixel, and RECORD_US per batch record
 * calibrated so that the round-5 code reproduces that present time. */
#define T23_ENGINE_NS 13.0
#define T23_RECORD_US 25.0
/* fx-deskmotion (T23 upd12e, legacy/local/physical/da2b6d17/drag-2056.log):
 * composition 206,000 us for 4,763,544 pixels = 43.2 ns/pixel (the drag of
 * line 212); the kernel's CPU row present `[display] present ... us=6078
 * bytes=960000` = 6.33 ns/byte (rep movsl into the write-combined frame
 * buffer, the row path swdib now replays WRITE with); the per-pixel replay
 * loop 40 ns/byte: the present time of the two big drags of that log less
 * their engine copy (saved_kib/4 pixels at that record's rate_ns_kpx),
 * spin_us, wait_us and 25 us per request, divided by their composed bytes
 * (scene_px x 4): line 202 (present 1,321 ms, spin 228 ms, wait 43 ms,
 * 72,698 KiB at 12.45 ns, 923 requests, 4,848,187 px) leaves 795 ms =
 * 41.0 ns/byte; line 212 (1,420 ms, 326 ms, 6 ms, 88,850 KiB at 12.89 ns,
 * 763 requests, 4,763,544 px) leaves 776 ms = 40.7 ns/byte. The hardware drags moved 2-3 times faster than the
 * default 1,000 px/s (DESKACCEL_SPEED=3 reproduces 33-35 fps). */
#define T23_COMPOSE_NS 43.2
#define T23_ROWS_NS_B 6.33
#define T23_PIXELS_NS_B 40.0
static void t23_profile_begin(void)
{
    compose_ns=T23_COMPOSE_NS; replay_ns_b=swdib_row_paths ? T23_ROWS_NS_B : T23_PIXELS_NS_B;
    if (getenv("T23_COMPOSE_NS")) compose_ns=atof(getenv("T23_COMPOSE_NS"));
    if (getenv("T23_REPLAY_NS_B")) replay_ns_b=atof(getenv("T23_REPLAY_NS_B"));
    if (getenv("T23_RECORD_US")) { record_us=atof(getenv("T23_RECORD_US")); }
    batch_on=1; batch_native=(1u<<CIUKI_CMD_FILL)|(1u<<CIUKI_CMD_COPY)|(1u<<CIUKI_CMD_MONO);
    engine_ns_px=T23_ENGINE_NS; if (!getenv("T23_RECORD_US")) record_us=T23_RECORD_US;
}
static void t23_profile_end(uint32_t native)
{ batch_on=0; batch_native=native; engine_ns_px=10.0; record_us=0.0; compose_ns=COMPOSE_NS; replay_ns_b=LFB_NS_B; }
static void print_t23(const char *name, const char *tag, const struct result *r)
{
    printf("TABLE t23 %s %s frames_per_s=%.1f modeled_frame_ms=%.2f vblank_wait_ms_per_frame=%.2f spin_ms_per_frame=%.2f "
           "records_per_frame=%.1f batches_per_frame=%.1f band_steps_per_frame=%.1f lfb_bytes_per_frame=%.0f "
           "engine_px_per_frame=%.0f input_to_frame_avg_ms=%.1f input_to_frame_max_ms=%.1f torn_frames=%llu flips=%llu "
           "replay_bytes_per_frame=%.0f present_ms_per_frame=%.2f scene_px_per_frame=%.0f marked_per_frame=%.1f marker_wait_ms_per_frame=%.2f "
           "input_to_sample_max_ms=%.1f\n",
           name,tag,r->fps,r->frame_ms,r->vblank_ms,r->spin_ms,r->records,r->batches,r->band_steps,r->lfb_bytes,r->engine_px,
           r->input_avg_ms,r->input_max_ms,(unsigned long long)r->torn,(unsigned long long)r->flips,
           r->replay_bytes,r->present_ms,r->scene_px,r->marked,r->marker_ms,r->sample_max_ms);
}
/* Start menu open and close (the menu interactions of the trial log). */
static struct result start_menu(void)
{
    setup(1); idle(3000000000ull);
    struct result r={0}; double busy=0, recs=0, bats=0, lfb=0;
    for (unsigned i=0;i<20;i++) {
        if (i%2==0) desk_menu_open(&d,SH_MENU_START,0,0); else desk_menu_close(&d);
        d.now_ns=vnow;
        uint64_t due=desk_frame_time(&d,vnow); if (due>vnow) vnow=due;
        double c=timed(); busy+=c; r.frames++;
        recs+=(double)(k.records-t0.records); bats+=(double)(k.batches-t0.batches); lfb+=(double)d.frame_stats.lfb_bytes;
        if (i%5==0) check("start menu");
        vnow+=50000000ull;
    }
    r.frame_ms=busy/1e6/r.frames; r.records=recs/r.frames; r.batches=bats/r.frames; r.lfb_bytes=lfb/r.frames;
    teardown();
    return r;
}
/* ---- fx-deskmotion: window animations on the T23 profile ----
 * Each animation runs as the desktop loop runs it: desk_animation_tick at
 * every wake, a wake at the next refresh of the animation's clock
 * (desktop.c), a frame when damage is due. Every frame is checked against
 * the software scene (check). Measured: frames, first-to-last frame span,
 * the worst and average modelled frame cost, composed pixels, swdib replay
 * bytes and engine operations per frame. */
static void anim_resizable(int i)
{
    struct desk_client *c=&d.clients[i];
    c->resizable=1; c->min_width=160; c->min_height=120; c->max_width=2048; c->max_height=2048; c->step_width=c->step_height=1;
}
/* first_ms: the first frame (the window's own change: an exposure, a resize);
 * max_ms/avg_ms/scene_px/replay_bytes/engine_ops: the later, outline-only frames. */
/* fx-deskopen round 2: work_max_ms, a frame's cost without its waits for the
 * beam, the retrace and engine markers (wait_max_ms: the longest of those). */
struct anim_result {
    unsigned frames, playback_frames, repeated, empty_turns;
    double span_ms, first_ms, max_ms, avg_ms, scene_px, replay_bytes, engine_ops, lag_max_ms, commit_ms, work_max_ms, wait_max_ms;
    double progress_gap_ms, playback_ms, completion_max_ms, sample_gap_ms, preparation_max_ms, preparation_work_ms;
    unsigned preparation_frames;
    double extend_ms;   /* fx-uiperf round 2: the record's extend_ms (the image waited, D1) */
};
/* fx-animhw: the last "[desktop] animate" record, as the T23 console shows it. */
/* fx-animsmooth: the attribution record (compositor.c); a weak stub lets
 * this harness replay the code before fx-animsmooth too (SMOOTH_TAG=before) */
__attribute__((weak)) int desk_animation_time_line(struct desktop *dp, char *line, size_t size) { (void)dp; (void)line; (void)size; return 0; }
static char anim_record[768];
static char anim_time_record[512];   /* fx-animsmooth: "[desktop] animate-time" */
static unsigned long long record_field(const char *line, const char *name)
{
    char key[32]; snprintf(key,sizeof(key)," %s=",name);
    const char *p=strstr(line,key);
    return p ? strtoull(p+strlen(key),NULL,10) : 0;   /* a field the record of an older desktop lacks */
}
static int anim_allow_immediate;   /* fx-animfluid: animations_hw's 800x600 rows */
static int anim_open_paints;       /* fx-animsmooth: the opened program paints in the open's turn and at its third frame */
static int anim_close_removes;     /* fx-anim3d round 3: a close removes the window as client.c does (anim3d_hw) */
static uint64_t anim_tail_ns=300000000ull;   /* fx-anim3d round 4: the idle time after a row (item 5: a close right after) */
enum { ANIM_MINIMISE, ANIM_RESTORE, ANIM_MAXIMISE, ANIM_UNMAXIMISE, ANIM_OPEN, ANIM_CLOSE, ANIM_SHEET, ANIM_MINIMISE_DRAG };
#ifndef ANIMHW2_PARENT
static void check_reduced_image(const struct desk_sprite *s)
{
    assert(s->half && !s->half_pending && s->half_rows==s->half_h);
    for (int y=0;y<s->half_h;y++) for (int x=0;x<s->half_w;x++) {
        uint32_t expected=0;
        for (unsigned shift=0;shift<24;shift+=8) {
            unsigned sum=2;
            for (int j=0;j<2;j++) for (int i=0;i<2;i++)
                sum+=(s->img[(size_t)(y*2+j)*(size_t)s->img_w+(size_t)(x*2+i)]>>shift)&255u;
            expected|=(sum/4u)<<shift;
        }
        assert(s->half[(size_t)y*(size_t)s->half_w+(size_t)x]==expected);
    }
}
#endif
static struct anim_result animation_run(int win, int what, int other)
{
    struct anim_result r={0};
    uint64_t source_begin=reduced_outputs;
#ifndef ANIMHW2_PARENT
    desk_sprite_reduce_hook=reduced_work;
#endif
    int replaced=0;
    d.now_ns=vnow;
    if (what!=ANIM_SHEET && what!=ANIM_RESTORE) desk_focus(&d,win);   /* a taskbar click minimises the active window */
    if (what!=ANIM_OPEN) u13_prepare_begin();
    switch (what) {
    case ANIM_MINIMISE: case ANIM_RESTORE: case ANIM_MINIMISE_DRAG: desk_minimize(&d,win); break;
    case ANIM_MAXIMISE: case ANIM_UNMAXIMISE: desk_zoom(&d,win); break;
    case ANIM_OPEN: {
        /* fx-deskopen: a launched window, out of the scene before its first
         * frame, opens when its first DAMAGE arrives (client_frame_ready). */
        struct desk_client *c=&d.clients[win];
        c->awaiting_frame=1; c->placeholder=0; c->animated=0; c->launch_zoomed=0; c->window_ns=vnow;
        if (animhw2_diagnostic) { c->launched_ns=vnow; c->launch_frame_pending=0; c->shown_ns=c->damage_ns=0; }
        desk_damage_add(&d.damage,desk_outer(c),d.width,d.height);
        idle(animhw2_diagnostic ? diagnostic_producer_ns : 300000000ull); check("open: hidden before its first frame");
        d.now_ns=vnow; u13_prepare_begin(); u13_click_write_px=k.write_px;
        client_damage(win,(struct desk_box){0,0,(int)c->info.width,(int)c->info.height});
        if (anim_open_paints) {
            /* fx-animsmooth: the program paints again in the open's own turn
             * (a dialog's controls after its background): new pixels the image
             * taken at the open does not show */
            uint32_t *px=(uint32_t *)c->pixels; unsigned w=c->info.width, h=c->info.height;
            for (unsigned y=h/4;y<h/2;y++) for (unsigned x=w/4;x<w/2;x++) px[y*w+x]=0x3366ccu;
            client_damage(win,(struct desk_box){(int)(w/4),(int)(h/4),(int)(w/4),(int)(h/4)});
        }
        break;
    }
    case ANIM_SHEET: desk_animate_open(&d,win); break;
    case ANIM_CLOSE:
        d.clients[win].animated=1;
        if (anim_close_removes) {
            /* fx-anim3d round 3: as client.c removes a closed window: its focus
             * goes, the motion starts, its removal damage (its own: no change of
             * the scene behind it inside its frame) and the window leaves the
             * scene (animation_run brings it back after the row). */
            if (d.focus==win) desk_focus(&d,-1);
            desk_animate_close(&d,win);
            desk_damage_owner(&d,win); desk_damage_add(&d.damage,desk_outer(&d.clients[win]),d.width,d.height); desk_damage_owner(&d,-1);
            d.clients[win].window=0;
        } else desk_animate_close(&d,win);
        break;
    }
    if (u13_replay && !animhw2_diagnostic && what==ANIM_OPEN && d.animation.hold.prefill==1 && d.animation.hold.vram_slot) {
        /* no cache upload on the first frame's preparation path. fx-hostred
         * (lead decision D1): with a clock the prefill leaves its image's part
         * in todo, and the playback slices copy and transfer it with the rest
         * of the scene (compositor.c hold_stage_part): nothing is queued, and
         * nothing reached video memory in the click's turn. */
        if (d.animation.hold.fill_defer) assert(!d.animation.hold.upload.count && k.write_px==u13_click_write_px);
        else assert(d.animation.hold.upload.count);
        u13_queued++;
    }
    u13_prepare_end();
#ifndef ANIMHW2_PARENT
    if (u13_replay && d.animation.hold.active && d.animation.sprite.img)
        assert(reduced_outputs==source_begin && !d.animation.sprite.half_pending);
#endif
    vnow+=click_gpu_ns; click_gpu_ns=0;   /* fx-anim3d: the click's 3D work before the first frame */
    if (!d.animation.active && anim_allow_immediate) {
        /* fx-animfluid round 2: an image larger than a refresh's budget: the
         * change in one frame, no motion (the record says so). */
        idle(300000000ull); check("immediate change");
        snprintf(anim_record,sizeof(anim_record),"immediate frames=0 fps=0 frame_max_us=0\n");
        return r;
    }
    if (!d.animation.active) fprintf(stderr,"animation %d did not start (focus=%d win=%d minimized=%d modal=%d)\n",what,d.focus,win,
                                     d.clients[win].minimized,desk_modal_target(&d,win));
    assert(d.animation.active);
    static const int kinds[]={DESK_ANIM_MINIMISE,DESK_ANIM_RESTORE,DESK_ANIM_MAXIMISE,DESK_ANIM_RESTORE,DESK_ANIM_OPEN,
                              DESK_ANIM_CLOSE,DESK_ANIM_SHEET,DESK_ANIM_MINIMISE};
    assert(d.animation.kind==kinds[what]);
    uint64_t first=0, last=0, next_input=vnow, pending=0, lag_max=0; double sum=0;
    int dx=8;
    /* fx-deskopen: the window of an open, restore or maximise is not on the
     * screen before the bands end (shown_px counts its frames before that). */
    uint64_t shown_early=0;
    uint64_t sample_start=0, playback_start=0;
    memset(&u13_motion,0,sizeof(u13_motion)); u13_motion.observing=u13_replay;
    while (d.animation.active || d.damage.count || d.move_damage.count || d.present_damage.count || d.copy_pending ||
           d.animation.hold.active) {   /* fx-animfluid: a hold left after its motion commits with the next frame */
        gpu_display_at(vnow);
        d.now_ns=vnow;
        /* fx-uiperf round 2 (lead decision D1): a motion that plays from its
         * click stages in its playback frames; the producer repaints through
         * them as it repainted through the preparation's. */
        int producer_staging=d.animation.hold.preparing;
#ifndef ANIMHW2_PARENT
        /* fx-integ13v: this state exists only in the current production tree;
         * the frozen parent producer still repaints during preparation. */
        producer_staging|=d.animation.hold.playback_staged && d.animation.active;
#endif
        if (u13_producer>=0 && producer_staging) {
            struct desk_client *p=&d.clients[u13_producer];
            uint32_t colour=(++u13_repaints&1u) ? 0x2266aau : 0xaa6622u;
            for (unsigned y=0;y<p->info.height;y++) for (unsigned x=0;x<p->info.width;x++)
                ((uint32_t *)p->pixels)[y*p->info.width+x]=colour;
            client_damage(u13_producer,(struct desk_box){0,0,(int)p->info.width,(int)p->info.height});
        }
        desk_animation_tick(&d);
        if (what==ANIM_MINIMISE_DRAG && d.animation.active) while (vnow>=next_input) {
            /* the pointer drags another window meanwhile: one report a 10 ms */
            struct desk_box f=d.clients[other].frame; if (f.x+dx<0 || f.x+f.w+dx>(int)d.width) dx=-dx;
            desk_move(&d,other,f.x+dx,f.y); if (!pending) pending=next_input; next_input+=10000000ull;
        }
        if (desk_frame_due(&d,vnow)) {
            uint64_t ops=k.engine_ops, rep=k.replay_bytes, begin=vnow, recs=k.records, cmpb=memcmp_bytes, waits=k.vblank_ns+k.spin_ns+k.marker_ns;
            unsigned async_before=gk.async_frames;
            unsigned exact_before=gpu_exact;
            unsigned published_before=gk.published_exact;
            int held=d.animation.hold.active;
            int preparing=d.animation.hold.preparing;
            int playing=d.animation.active && !preparing;
#ifndef ANIMHW2_PARENT
            /* fx-uiperf round 2 (lead decision D1): a motion that plays from
             * its click makes the halved image in its playback frames' slices
             * (compositor.c hold_playback_reduce); only a prepared motion
             * (the 3D engine's) has it before playback. */
            if (u13_replay && playing && d.animation.sprite.img && !d.animation.sprite.slide &&
                d.animation.sprite.img_w>=4 && d.animation.sprite.img_h>=4 && !d.animation.hold.playback_staged)
                assert(d.animation.sprite.half && !d.animation.sprite.half_pending);
#endif
            if (smooth_turn_ns) {
                vnow+=smooth_turn_ns;
                /* Native now_ns belongs to the service sample, not the
                 * later renderer entry. Retain the measured service lead. */
            }
            struct timespec hc0, hc1; clock_gettime(CLOCK_THREAD_CPUTIME_ID,&hc0);
            uint64_t staged0=d.animation.hold.staged_px, hold0=d.animation.stats.hold_ns;
#ifndef ANIMHW2_PARENT
            int had_half=d.animation.sprite.half!=NULL;
#endif
            (void)staged0; (void)hold0;
            double c=timed();
#ifndef ANIMHW2_PARENT
            if (u13_replay && !had_half && d.animation.sprite.half)
                check_reduced_image(&d.animation.sprite);
            if (u13_replay && d.animation.sprite.half_pending)
                assert(!d.animation.sprite.half && (d.animation.hold.preparing || d.animation.hold.playback_staged));
#endif
            uint64_t complete=gk.pending_copy.w && gk.completed_ns>vnow ? gk.completed_ns : vnow;
            double completion_ms=(double)(complete-begin-smooth_turn_ns)/1e6;
            if (getenv("U13_TRACE"))
                printf("TRACE start=%llu complete=%llu prepare=%d active=%d cpu_ms=%.3f stage_ms=%.3f composite_ms=%.3f present_ms=%.3f sprite_px=%llu scene_px=%llu copy_bytes=%llu lfb_bytes=%llu replay_bytes=%llu gpu_ms=%.3f\n",
                       (unsigned long long)begin,(unsigned long long)complete,preparing,playing,c/1e6,
                       (double)(d.animation.stats.hold_ns-hold0)/1e6,(double)d.frame_stats.composite_ns/1e6,
                       (double)d.frame_stats.present_ns/1e6,(unsigned long long)(d.animation.sprite.px-u13_sprite_px0),
                       (unsigned long long)d.frame_stats.scene_px,(unsigned long long)d.frame_stats.copy_bytes,
                       (unsigned long long)d.frame_stats.lfb_bytes,(unsigned long long)(k.replay_bytes-rep),(double)(k.gpu_ns-t0.gpu_ns)/1e6);
            if (preparing) {
                r.preparation_frames++;
                r.preparation_work_ms+=c/1e6;
                if (completion_ms>r.preparation_max_ms) r.preparation_max_ms=completion_ms;
            }
            if (completion_ms>r.completion_max_ms) r.completion_max_ms=completion_ms;
            if (u13_replay && !preparing && playing) {
                if (!playback_start) playback_start=d.animation.started;
                if (sample_start) {
                    double gap=(double)(begin-sample_start)/1e6;
                    if (gap>r.sample_gap_ms) r.sample_gap_ms=gap;
                }
                sample_start=begin;
                /* A queued draw is observed by gpu_publish, never here.
                 * The final open's later hold bookkeeping is not motion.
                 * fx-uiperf round 2 (lead decision D1): a close plays from its
                 * click, and its first frames show the window where it is
                 * (its snapshot at its own size) while they stage what the
                 * first moves uncover (compositor.c hold_first_due): the
                 * screen does not change, as during the old preparation, so
                 * it is no motion sample (counted from it, the first move's
                 * gap would charge the playback with that still frame; the
                 * first move itself is earlier than the old order's, see the
                 * fx-uiperf report). */
                int still_first=(what==ANIM_CLOSE || what==ANIM_MINIMISE || what==ANIM_MINIMISE_DRAG) && d.animation.active && !u13_motion.frames &&
                                d.animation.box.w==d.animation.sprite.img_w && d.animation.box.h==d.animation.sprite.img_h && d.animation.sprite.alpha>=256;
                if (gk.async_frames==async_before && !still_first && (d.animation.active || !d.animation.hold.at_end))
                    u13_displayed(d.animation.active ? d.animation.box : (struct desk_box){0},
                                  d.animation.active ? d.animation.sprite.alpha : 0,vnow);
            }
            if (u13_replay && what==ANIM_OPEN && gpu_exact>exact_before && gk.inflight) {
                assert(d.animation.active && d.animation.hold.active);
                assert(gk.pending_copy.w && gk.published_exact==published_before);
                assert(!memcmp(gpu_before_exact,video+(size_t)display_row*1024u,sizeof(gpu_before_exact)));
                /* An unfenced exact copy is also absent from scanout. */
                uint32_t *screen=malloc(1024u*768u*4u); assert(screen);
                memcpy(screen,video+(size_t)display_row*1024u,1024u*768u*4u);
                d.now_ns=vnow; desk_animation_tick(&d);
                unsigned finishes=gk.finishes;
                assert(!desk_accel_cache_step(&d,vnow));
                assert(gk.finishes==finishes && gk.pending_copy.w);
                /* An early loop tick cannot commit a queued exact image.
                 * The next redraw must fence it first. */
                assert(d.animation.active && d.animation.hold.active);
                assert(!memcmp(screen,video+(size_t)display_row*1024u,1024u*768u*4u)); free(screen);
                u13_exact_queued++;
                if (u13_fence_error) {
                    gk.finish_error=u13_fence_error;
                    if (u13_fence_error==-EACCES) {
                        /* Ownership is revoked at this event, before device
                         * completion, not later when a fence observes it. */
                        assert(vnow<gk.completed_ns);
                        gpu_revoke_pending();
                    }
                }
                if (u13_interrupt) {
                    /* Interruption must complete the old work before its
                     * image/texture ownership can change. */
                    unsigned published=gk.published_exact;
                    desk_animate_close(&d,win);
                    assert(!gk.pending_copy.w && gk.published_exact==published+1);
                    desk_damage_owner(&d,win);
                    desk_damage_add(&d.damage,desk_outer(&d.clients[win]),d.width,d.height);
                    desk_damage_owner(&d,-1);
                    d.clients[win].window=0;
                    u13_interrupt=0; replaced=1;
                }
                if (u13_late_damage) {
                    /* A real first paint can arrive after the exact GPU
                     * frame was queued. Keep its original workload and
                     * invalidate the whole backing before completion. */
                    struct desk_client *late=&d.clients[win];
                    ((uint32_t *)late->pixels)[0]^=0x00ffffffu;
                    client_damage(win,(struct desk_box){0,0,(int)late->info.width,(int)late->info.height});
                    assert(d.animation.hold.todo.count);
                    u13_late_damage=0; replaced=1;
                }
                if (u13_fence_error || replaced) continue; /* next frame observes the new scene/fence */
            }
            clock_gettime(CLOCK_THREAD_CPUTIME_ID,&hc1);
#ifdef DESK_HAS_FRAME_BOOST
            if (getenv("SMOOTH_DEBUG"))
                fprintf(stderr,"smooth frame %u host_us=%.0f model_ms=%.2f scene_px=%llu staged_px=%llu hold_ms=%.2f composite_ms=%.2f present_ms=%.2f lfb_kib=%llu copy_kib=%llu replay_kib=%llu box=%dx%d alpha=%d held=%d cover=%d final=%d gpucover=%d img=%dx%d to=%dx%d\n",
                        r.frames,((double)(hc1.tv_sec-hc0.tv_sec)*1e9+(double)(hc1.tv_nsec-hc0.tv_nsec))/1e3,c/1e6,
                        (unsigned long long)d.frame_stats.scene_px,(unsigned long long)(d.animation.hold.staged_px-staged0),
                        (double)(d.animation.stats.hold_ns-hold0)/1e6,(double)d.frame_stats.composite_ns/1e6,(double)d.frame_stats.present_ns/1e6,
                        (unsigned long long)(d.frame_stats.lfb_bytes/1024),(unsigned long long)(d.frame_stats.copy_bytes/1024),
                        (unsigned long long)((k.replay_bytes-rep)/1024),d.animation.box.w,d.animation.box.h,d.animation.sprite.alpha,held,d.animation.hold.cpu_cover,d.animation.final_cpu,d.animation.hold.gpu_cover.w,d.animation.sprite.img_w,d.animation.sprite.img_h,d.animation.to.w,d.animation.to.h);
#endif
            if (getenv("ANIM_DEBUG"))
                fprintf(stderr,"anim %d frame %u records=%llu cmp_kib=%llu compare_px=%llu held=%d->%d cost_ms=%.2f scene_px=%llu copy_kib=%llu replay_kib=%llu engine_ops=%llu engine_px=%llu waits_us=%llu lfb_kib=%llu entries=%llu wc_px=%llu\n",what,r.frames,
                        (unsigned long long)(k.records-recs),(unsigned long long)((memcmp_bytes-cmpb)/1024),(unsigned long long)d.frame_stats.compare_px,held,
                        d.animation.hold.active,c/1e6,(unsigned long long)d.frame_stats.scene_px,(unsigned long long)(d.frame_stats.copy_bytes/1024),
                        (unsigned long long)((k.replay_bytes-rep)/1024),(unsigned long long)(k.engine_ops-ops),(unsigned long long)(k.engine_px-t0.engine_px),(unsigned long long)((k.vblank_ns+k.spin_ns+k.marker_ns-waits)/1000),
                        (unsigned long long)(d.frame_stats.lfb_bytes/1024),(unsigned long long)(k.entries-t0.entries),(unsigned long long)(k.wc_px-t0.wc_px));
            double waited=(double)(k.vblank_ns+k.spin_ns+k.marker_ns-waits)/1e6;
            if (getenv("ANIM_DEBUG") && waited>16.0)
                fprintf(stderr,"WAIT kind=%d total_us=%.0f vblank_us=%llu spin_us=%llu marker_us=%llu\n",what,waited*1000.0,
                        (unsigned long long)((k.vblank_ns-t0.vblank_ns)/1000u),
                        (unsigned long long)((k.spin_ns-t0.spin_ns)/1000u),
                        (unsigned long long)((k.marker_ns-t0.marker_ns)/1000u));
            if (waited>r.wait_max_ms) r.wait_max_ms=waited;
            if (c/1e6-waited>r.work_max_ms) r.work_max_ms=c/1e6-waited;
            /* Preparation has its own cost gate, but is not a playback
             * frame or part of playback duration/average, just as in the
             * production animate record. Keep the maximum over ALL work. */
            if (c/1e6>r.max_ms) r.max_ms=c/1e6;
            if (!preparing) {
                if (r.frames++) {
                    sum+=c;
                    r.scene_px+=(double)d.frame_stats.scene_px; r.engine_ops+=(double)(k.engine_ops-ops);
                    r.replay_bytes+=(double)(k.replay_bytes-rep);
                } else r.first_ms=c/1e6;
                if (!first) first=vnow;
                last=begin;
            }
            /* fx-deskopen: the frame that put the held change on the screen. */
            if (held && !d.animation.hold.active) r.commit_ms=c/1e6;
            /* input-to-frame after the first frame (an input during that
             * frame waits for it: the window's own exposure). fx-deskopen
             * round 2: a drag over a window that is closing or minimising
             * releases the part of its box it covers (compositor.c
             * hold_frame) and is never held back by the commit. */
            if (pending) { if (r.frames>1 && pending>=first && vnow-pending>lag_max) lag_max=vnow-pending; pending=0; }
            check("animation frame");
            if (anim_open_paints && what==ANIM_OPEN && r.frames==3 && d.animation.active) {
                /* and again during the motion, a later turn */
                struct desk_client *oc=&d.clients[win]; uint32_t *px=(uint32_t *)oc->pixels; unsigned w=oc->info.width, h=oc->info.height;
                for (unsigned y=h/2;y<h*3/4;y++) for (unsigned x=w/2;x<w*3/4;x++) px[y*w+x]=0xcc6633u;
                d.now_ns=vnow; client_damage(win,(struct desk_box){(int)(w/2),(int)(h/2),(int)(w/4),(int)(h/4)});
            }
            if ((what==ANIM_OPEN || what==ANIM_RESTORE || what==ANIM_MAXIMISE || what==ANIM_UNMAXIMISE) && d.animation.active &&
                d.animation.hold.active) {
                /* the held box still shows its frozen image: compare the screen to it outside the band rows */
                struct desk_hold *h=&d.animation.hold;
                /* fx-animfluid round 2: outside the window image now drawn */
                struct desk_box sp=d.animation.sprite.shown;
                for (int y=h->box.y;y<h->box.y+h->box.h;y++) {
                    for (int x=h->box.x;x<h->box.x+h->box.w;x++) {
                        if (x>=sp.x && x<sp.x+sp.w && y>=sp.y && y<sp.y+sp.h) continue;
                        if ((video[(display_row+(unsigned)y)*1024u+(unsigned)x]&0xffffffu)!=(h->under[(size_t)(y-h->box.y)*(size_t)h->box.w+(size_t)(x-h->box.x)]&0xffffffu)) shown_early++;
                    }
                }
            }
            if (animhw2_replay && d.animation.active) {
                /* turn-cost 3494: frame-prep=125ms/258, pause=122ms/258;
                 * use 1 ms after the frame, including poll rounding.
                 * No tick between redraw and this native sleep decision. */
                vnow+=1000000ull;
                int overdue=d.next_frame_ns<=vnow;
                if (overdue) animhw2_overdue++;
                uint64_t wake;
                if (getenv("ANIMHW2_OLD_WAKE")) {
                    /* Negative control: the former production policy. */
                    if (!desk_frame_due(&d,vnow) && d.next_frame_ns<=vnow)
                        d.next_frame_ns+=(1+(vnow-d.next_frame_ns)/DESK_FRAME_NS)*DESK_FRAME_NS;
                    wake=desk_frame_time(&d,vnow);
                } else wake=desk_animation_wake(&d,vnow);
                if (wake>vnow) vnow+=(uint64_t)du_wait_ms(vnow,wake)*1000000ull;
                else vnow+=1000000ull; /* production overdue poll timeout */
            }
            continue;
        }
        uint64_t wake=desk_frame_time(&d,vnow);
        if (u13_replay && wake<=vnow) {
            /* Same production no-redraw phase rule as desktop_pause_ns. */
            if (getenv("ANIMHW2_OLD_WAKE")) {
                d.next_frame_ns+=(1+(vnow-d.next_frame_ns)/DESK_FRAME_NS)*DESK_FRAME_NS;
                wake=desk_frame_time(&d,vnow);
            } else wake=desk_animation_wake(&d,vnow);
            r.empty_turns++;
        }
        if (d.animation.active && !u13_replay) {
            uint64_t age=vnow>=d.animation.started ? vnow-d.animation.started : 0;
            uint64_t tick=d.animation.started+(age/DESK_FRAME_NS+1)*DESK_FRAME_NS;
            /* fx-animhw: desktop.c desktop_pause_ns: a frame deadline also for a zoom waiting for its slices.
             * fx-anim3d round 2: and for present damage, as desktop_pause_ns (an image waiting for
             * its 3D strips asks for its frames with one pixel of it). */
            if (!(d.damage.count || d.move_damage.count || d.present_damage.count || d.copy_pending || desk_hold_pending(&d)) || tick<wake) wake=tick;
        }
        if (what==ANIM_MINIMISE_DRAG && d.animation.active && next_input<wake) wake=next_input;
        if (u13_replay) {
            int ms=du_wait_ms(vnow,wake);
            vnow+=(uint64_t)(ms>0 ? ms : 1)*1000000ull;
        } else vnow=wake>vnow ? wake : vnow+1000000ull;
    }
    gpu_display_at(vnow);
    if (u13_replay) {
        r.playback_frames=u13_motion.frames; r.repeated=u13_motion.repeats;
        r.progress_gap_ms=(double)u13_motion.gap/1e6;
        r.playback_ms=playback_start && u13_motion.last>=playback_start ? (double)(u13_motion.last-playback_start)/1e6 : 0;
    }
    u13_motion.observing=0;
    preparation_source_px=(reduced_outputs-source_begin)*4u;
    assert(!d.animation.hold.active);   /* fx-deskopen: the held change is on the screen by the end */
    if (shown_early) fprintf(stderr,"animation %d: %llu pixels of the new scene shown before the bands ended\n",what,(unsigned long long)shown_early);
    assert(!shown_early);
    r.span_ms=(double)(last>first ? last-first : 0)/1e6+r.first_ms; r.lag_max_ms=(double)lag_max/1e6;
    if (r.frames>1) { unsigned n=r.frames-1; r.avg_ms=sum/1e6/n; r.scene_px/=n; r.replay_bytes/=n; r.engine_ops/=n; }
    /* The desktop's "[desktop] animate" record (desktop.c writes it to the console). */
    char line[sizeof(anim_record)];
    unsigned ready=d.animation.stats.ready, closing=d.animation.stats.closing;
    uint64_t recorded=d.animation.stats.frames, prepared=d.animation.stats.prep_ns;
    int n=desk_animation_line(&d,line,sizeof(line));
    /* A replacement can cancel the old record before a new motion is
     * admitted. This case checks ownership/pixels, not a timing verdict. */
    if (!n && replaced) n=snprintf(line,sizeof(line),"[desktop] animate kind=interrupted\n");
    if (!n) fprintf(stderr,"animation record missing: kind=%d ready=%u closing=%u frames=%llu prep_us=%llu active=%d hold=%d preparing=%d\n",
        what,ready,closing,(unsigned long long)recorded,(unsigned long long)(prepared/1000u),d.animation.active,
        d.animation.hold.active,d.animation.hold.preparing);
    assert(n>0 && strstr(line,"[desktop] animate kind=") && !desk_animation_line(&d,line,sizeof(line)));
    printf("RECORD %s",line);
    memcpy(anim_record,line,sizeof(anim_record));
    r.extend_ms=(double)record_field(anim_record,"extend_ms");   /* fx-uiperf round 2 */
    /* fx-animsmooth: the attribution line desktop.c writes after it */
    anim_time_record[0]=0;
    if (desk_animation_time_line(&d,anim_time_record,sizeof(anim_time_record))>0) printf("RECORD %s",anim_time_record);
#ifndef ANIMHW2_PARENT
    char worst[512];
    if (desk_animation_worst_line(&d,worst,sizeof(worst))>0) printf("RECORD %s",worst);
#endif
    idle(anim_tail_ns); check("animation end");
    assert(!d.animation.active);
    if (what==ANIM_CLOSE && anim_close_removes && !d.clients[win].window) {
        /* the window back for the next row (as a program that opened it again) */
        d.clients[win].window=1;
        desk_damage_add(&d.damage,desk_outer(&d.clients[win]),d.width,d.height);
        desk_focus(&d,win);
        idle(300000000ull); check("closed window back");
    }
    return r;
}
static void print_anim(const char *name, const char *tag, const struct anim_result *r)
{
    printf("TABLE t23 animation-%s %s frames=%u span_ms=%.1f first_frame_ms=%.2f outline_frame_max_ms=%.2f outline_frame_avg_ms=%.2f "
           "outline_scene_px_per_frame=%.0f outline_replay_bytes_per_frame=%.0f outline_engine_ops_per_frame=%.1f input_to_frame_max_ms=%.1f commit_frame_ms=%.2f "
           "work_max_ms=%.2f wait_max_ms=%.2f\n",
           name,tag,r->frames,r->span_ms,r->first_ms,r->max_ms,r->avg_ms,r->scene_px,r->replay_bytes,r->engine_ops,r->lag_max_ms,r->commit_ms,r->work_max_ms,r->wait_max_ms);
}
static void animations(const char *tag)
{
    /* Current Savage capability (N905/N3250), not the pre-WC kernel.
     * The historical upload path remains covered by animations_hw. */
    int saved_wc=offscreen_wc; offscreen_wc=1;
    /* The switch: Safe Mode and Effects' "Animate windows, menus and lists" off. */
    /* fx-animfluid round 2: a window whose maximised image fits a refresh in part
     * (an 800x600 one is never drawn smaller than its frame: no part of its
     * maximise fits the T23's budget, docs/design/window-animations.md section 12). */
    setup(1); int win=window_new(10,20,400,300,100,DESK_TOPBAR+20,1); anim_resizable(win); idle(2000000000ull);
    d.now_ns=vnow; d.safe_mode=1; desk_minimize(&d,win); assert(!d.animation.active && d.clients[win].minimized);
    desk_minimize(&d,win); assert(!d.animation.active); d.safe_mode=0;
    struct appearance saved=desk_appearance; int saved_active=desk_appearance_active;
    ap_default(&desk_appearance,5); desk_appearance.effects|=AP_NO_WINDOW_ANIMATION; desk_appearance_active=1;
    desk_zoom(&d,win); assert(!d.animation.active && d.clients[win].zoomed); desk_zoom(&d,win);
    desk_appearance.effects&=(uint16_t)~AP_NO_WINDOW_ANIMATION; desk_zoom(&d,win); assert(d.animation.active); desk_zoom(&d,win);
    desk_appearance=saved; desk_appearance_active=saved_active;
    idle(500000000ull); d.now_ns=vnow; desk_animation_tick(&d); assert(!d.animation.active); idle(100000000ull); check("animation switch");
    /* No animation for a window that never zoomed open; its close is plain. */
    d.clients[win].animated=0; desk_animate_close(&d,win); assert(!d.animation.active);
    teardown();
    puts("PASS fx-deskmotion animations off in Safe Mode and with Effects' switch cleared; only animated windows zoom closed");

    /* fx-animfluid round 2: the self-test's program window (CiukNote, 656x477): its
     * image fits a T23 refresh; an 800x600 window closes and minimises at once
     * (animations_hw reports those rows). */
    setup(1); win=window_new(10,20,656,477,100,DESK_TOPBAR+20,1); anim_resizable(win);
    int owned=window_new(11,21,360,200,0,0,0);
    desk_move(&d,owned,320,DESK_TOPBAR+220);
    int other=window_new(12,22,400,300,520,DESK_TOPBAR+300,1);
    idle(3000000000ull); check("animation setup");
    struct anim_result r[8];
    r[0]=animation_run(win,ANIM_MINIMISE,-1);
    r[1]=animation_run(win,ANIM_RESTORE,-1);
    /* fx-animfluid round 2: maximise from a 400x300 window (the image of the
     * 656x477 one is above the budget at both ends: shown at once). */
    anim_resizable(other);
    r[2]=animation_run(other,ANIM_MAXIMISE,-1);
    r[3]=animation_run(other,ANIM_UNMAXIMISE,-1);
    /* The same 400x300 window remains the drag workload below. */
    r[4]=animation_run(win,ANIM_OPEN,-1);
    r[5]=animation_run(win,ANIM_CLOSE,-1);
    d.clients[owned].owner_id=d.clients[win].window_id;   /* owned only for its sheet (it would make win modal) */
    r[6]=animation_run(owned,ANIM_SHEET,-1);
    d.clients[owned].owner_id=0;
    r[7]=animation_run(win,ANIM_MINIMISE_DRAG,other);
    teardown();
    const char *names[]={"minimise-656x477","restore-656x477","maximise-400x300","restore-from-maximise-400x300","open-656x477",
                         "close-656x477","sheet-360x200","minimise-while-dragging-400x300"};
    /* A window dragged during an animation keeps moving by engine copy,
     * each input on screen within two refreshes of the desktop's work.
     * fx-deskopen round 2: plus the copy's own wait for the beam (fx-deskaccel
     * round 6 desk_accel_copy_wait, under one refresh: the CPU idles there;
     * HEAD 4ce2a93c8 measures 25.8 ms frames and 33.1 ms here with it). */
    int strict=swdib_row_paths && !getenv("DESKACCEL_REPORT");   /* the targets hold for the row replays; the per-pixel "before" only prints */
    /* fx-animfluid round 2: a drag across a minimising window keeps moving, each
     * input on the screen within two refreshes plus the copy's own beam wait (the
     * work of those frames is reported: 20-22 ms in the T23 model, an open point
     * of docs/design/window-animations.md section 12). */
    int drag_ok=r[7].lag_max_ms<3*DESK_FRAME_NS/1e6+r[7].wait_max_ms && r[7].wait_max_ms<DESK_FRAME_NS/1e6;
    if (strict && !drag_ok) print_anim("minimise-while-dragging-400x300 FAILED",tag,&r[7]);
    assert(!strict || drag_ok);
    for (unsigned i=0;i<8;i++) {
        print_anim(names[i],tag,&r[i]);
        if (!strict) continue;
        /* fx-deskopen round 2: a dialog (the owned sheet) moves in 120 ms. */
        /* fx-uiperf round 2 (D1, as the motions below): the staging frames
         * belong to the motion, at this model's cadence; the old order's
         * sheet: 10 frames over 114 ms after 45 ms of preparation. */
        /* fx-uiperf round 3 (review finding 6): the click-to-commit span is
         * capped at its measured value plus 10 ms (click_cap_ms below), not
         * the old bound plus the wait; the frame count stays a cadence check. */
        static const double click_cap_ms[7]={238.0,231.0,320.0,210.0,210.0,264.0,144.0};
        if (r[i].span_ms>click_cap_ms[i<7 ? i : 0] && i<7)
            fprintf(stderr,"%s: click to commit %.1f ms over its %.0f ms cap\n",names[i],r[i].span_ms,click_cap_ms[i]);
        if (i==6) assert(r[i].frames>=6 && r[i].frames<=1u+(unsigned)(r[i].span_ms/10.0) && r[i].span_ms>=100.0 &&
                         r[i].span_ms<=click_cap_ms[6]);
        /* fx-animfluid round 3: the maximise draws its image filtered (bilinear,
         * about 70 ns a pixel in this model against 40), which leaves less of each
         * frame to stage the window at its new size: two more refreshes wait at
         * the end (19-20 frames, a span of 300-320 ms); every frame stays within a
         * refresh (the assert below). */
        else if (i==2) assert(r[i].frames>=12 && r[i].frames<=20 && r[i].span_ms>=180.0 && r[i].span_ms<=320.0);
        /* fx-uiperf round 2 (lead decision D1): the motion plays from its click
         * and stages the scene behind it in its playback frames. The old order
         * spent those frames before the motion as its preparation, outside
         * this count (prep_us 45-134 ms on these rows before the change), so
         * its bound of 18 frames assumed the scene staged first. The frames
         * the staging adds now belong to the motion: the span from the click
         * to the commit stays within 300 ms plus the time the image waited
         * (extend_ms, at most DESK_ANIM_EXTEND_NS: a close or minimise holds
         * at its first place until its first refreshes' scene is staged), and
         * the frames keep this model's cadence (the old order's rows: 16-17
         * frames over 183-193 ms, one every 10.7-11.5 ms). From the click to
         * the commit (prep_us plus span before): minimise 228 against 263 ms,
         * restore 220/305, maximise 200/327, restore from maximised 200/333,
         * open 200/283, sheet 133/159; the close 254 against 242 ms (its
         * first move earlier, 71.8 against 74.5 ms; its clock starts one
         * refresh before that move, within the wait D1 allows).
         * fx-uiperf round 3 (review finding 6): each span (click to commit,
         * the wait included) capped at those measured values plus 10 ms
         * (click_cap_ms), not 300 ms plus the wait (up to 550 ms). */
        else if (i<7) assert(r[i].frames>=12 && r[i].frames<=1u+(unsigned)(r[i].span_ms/10.0) && r[i].span_ms>=180.0 &&
                             r[i].span_ms<=click_cap_ms[i] && r[i].extend_ms<=DESK_ANIM_EXTEND_NS/1e6);   /* + the commit frame */
        /* fx-animfluid round 2 (directive target): every frame of the plain motions,
         * the first and the commit included, within one refresh on the T23 profile:
         * the window image (its scaling and row present) and the staging beside it
         * are both budgeted per frame. */
        if (i<7) assert(r[i].max_ms<DESK_FRAME_NS/1e6 && r[i].first_ms<DESK_FRAME_NS/1e6 && r[i].commit_ms>0.0 && r[i].commit_ms<DESK_FRAME_NS/1e6);
        if (i==7) assert(r[i].work_max_ms<25.0 && r[i].commit_ms<20.0);
    }
    /* Every record carries the image's figures. */
    if (strict) puts("PASS fx-animfluid window image motions: minimise, restore, maximise, open, close and sheet at the refresh rate, every frame within one refresh on the T23 profile, frames equal the software scene");
    if (strict) puts("PASS fx-deskopen held animations: no pixel of a window before its motion ends, the change composed off screen and committed in one frame (a drag across a minimising window keeps moving)");
    offscreen_wc=saved_wc;
}
/* ---- fx-animhw: the trial machine as upd12j measured it ----
 * T23 upd12j (identity dc333585, build 1dd6a41d74fe), boot netlog
 * legacy/local/physical/unknown/net/boot-000040-dc333585-40b6a4072311767a.log
 * (private, read in place; figures only):
 *  - composition: the 29 menu records `[desktop] interact kind=menu`
 *    (lines with engine_ops=0, all damage presented by batches) give
 *    composite_us/scene_px 89-143 ns, least squares 95 ns a pixel (R2 0.79),
 *    against the 43.2 of the upd12e drag (fx-deskmotion);
 *  - the batch present of CPU-replayed WRITE records: damage_us against
 *    replay_kib of the same records, least squares 32 ns a byte (R2 0.58),
 *    against the 6.33 ns of the kernel's own row present;
 *  - CIUKI_ACCEL_WRITE into off-screen rows (the hold's slices, compositor.c
 *    hold_upload): the Savage write_rect is BCI host data (one uncached
 *    MMIO store a pixel at 32 bpp) behind one savage_ddx_sync a 4 KiB band
 *    (grants.c accel_write), and the animate record does not split it out;
 *    T23HW_WRITE_NS_B and T23HW_BAND_US are fitted so that the code of
 *    1dd6a41d74fe reproduces the 188 held records: open median 38 fps,
 *    frame_max_us 28,000; close 36 fps, 33,000 (an1 below). */
#define T23HW_COMPOSE_NS 95.0
#define T23HW_REPLAY_NS_B 32.0
#define T23HW_WRITE_NS_B 40.0
#define T23HW_BAND_US 30.0
static void t23hw_profile_begin(void)
{
    t23_profile_begin();
    compose_ns=T23HW_COMPOSE_NS; replay_ns_b=T23HW_REPLAY_NS_B; write_ns_b=T23HW_WRITE_NS_B; band_us=T23HW_BAND_US;
    if (getenv("T23HW_COMPOSE_NS")) compose_ns=atof(getenv("T23HW_COMPOSE_NS"));
    if (getenv("T23HW_REPLAY_NS_B")) replay_ns_b=atof(getenv("T23HW_REPLAY_NS_B"));
    if (getenv("T23HW_WRITE_NS_B")) write_ns_b=atof(getenv("T23HW_WRITE_NS_B"));
    if (getenv("T23HW_BAND_US")) band_us=atof(getenv("T23HW_BAND_US"));
}
static void t23hw_profile_end(uint32_t native) { t23_profile_end(native); write_ns_b=WRITE_NS_B; band_us=0.0; }
/* Every animation the self-test opens and closes (a 656x477 program window,
 * CiukNote's in the upd12j shots) and the 800x600 ones of the fx-deskopen
 * table, on the calibrated profile; the self-test's own rules on the
 * record (apps/areatest/model.c: anim_fps_low under 50, anim_frame_slow at
 * 20 ms) and the directive's: every frame within one refresh. Returns the
 * number of records that miss the directive's target. */
static int animations_hw(const char *tag, int strict)
{
    /* gate: the windows of the self-test (whose held box fits the video
     * memory beside the locked wallpaper: 512 rows at 1024x768x32); the
     * 800x600 rows are reported (their commit presents the rows video
     * memory cannot hold with the CPU: decision in docs/validation/fx-animhw.md). */
    /* fx-animfluid round 4: with the write-combined off-screen WRITE (the
     * kernel of this round on the Savage) the 800x600 close and minimise move
     * the window's image (a ring hold) and are gated: every frame within a
     * refresh, an image drawn (image=1). gate 2: gated only with offscreen_wc. */
    static const struct { const char *name; unsigned w, h; int what, gate; } runs[]={
        {"open-656x477",656,477,ANIM_OPEN,1},{"close-656x477",656,477,ANIM_CLOSE,1},
        {"minimise-656x477",656,477,ANIM_MINIMISE,1},{"restore-656x477",656,477,ANIM_RESTORE,1},
        {"open-608x455",608,455,ANIM_OPEN,1},{"close-608x455",608,455,ANIM_CLOSE,1},
        {"open-800x600",800,600,ANIM_OPEN,0},{"close-800x600",800,600,ANIM_CLOSE,2},
        {"minimise-800x600",800,600,ANIM_MINIMISE,2},{"restore-800x600",800,600,ANIM_RESTORE,0},
        {"maximise-800x600",800,600,ANIM_MAXIMISE,0},{"restore-from-maximise",800,600,ANIM_UNMAXIMISE,0}};
    int missed=0, win=-1; unsigned w=0, h=0;
    for (unsigned i=0;i<sizeof(runs)/sizeof(runs[0]);i++) {
        if (runs[i].w!=w || runs[i].h!=h) {
            if (win>=0) teardown();
            setup(1); w=runs[i].w; h=runs[i].h;
            /* a photograph under it (the wallpaper) and another program window */
            (void)window_new(12,22,400,300,520,DESK_TOPBAR+300,1);
            win=window_new(10,20,w,h,100,DESK_TOPBAR+20,0); anim_resizable(win);
            idle(3000000000ull); check("animhw setup");
        }
        int gate=runs[i].gate==1 || (runs[i].gate==2 && offscreen_wc);
        anim_allow_immediate=!gate;
        struct anim_result r=animation_run(win,runs[i].what,-1);
        anim_allow_immediate=0;
        unsigned long long fps=record_field(anim_record,"fps"), frame=record_field(anim_record,"frame_max_us"),
            frames=record_field(anim_record,"frames"), commit=record_field(anim_record,"commit_us");
        int immediate=!strncmp(anim_record,"immediate",9);
        int image=!immediate && record_field(anim_record,"image")>0;
        int ok=immediate || (fps>=55 && frame<=DESK_FRAME_NS/1000);
        if (runs[i].gate==2 && offscreen_wc) ok=ok && image && frames>=12;   /* the window's image moves */
        printf("TABLE t23hw animation-%s %s frames=%llu fps=%llu frame_max_us=%llu commit_us=%llu work_max_ms=%.2f span_ms=%.1f "
               "hold_us=%llu extend_ms=%llu image=%d cap=%llu ring_px_max=%llu ring_rows=%llu wc=%d self_test=%s target=%s%s\n",
               runs[i].name,tag,frames,fps,frame,commit,r.work_max_ms,r.span_ms,record_field(anim_record,"hold_us"),
               record_field(anim_record,"extend_ms"),image,record_field(anim_record,"cap"),record_field(anim_record,"ring_px_max"),
               record_field(anim_record,"ring_rows"),offscreen_wc,fps<50 ? "anim_fps_low" : frame>=20000 ? "anim_frame_slow" : "pass",
               immediate ? "immediate" : ok ? "met" : "missed",gate ? "" : " (reported)");
        missed+=!ok && gate;
        if (strict && !ok) fprintf(stderr,"fx-animhw: %s misses one frame a refresh: %s",runs[i].name,anim_record);
    }
    teardown();
    return missed;
}
/* ---- fx-anim3d: maximised windows through the 3D engine (anim3d.h) ----
 * The calibrated T23 profile (t23hw, the round-4 kernel with write-combined
 * off-screen rows) and the 3D backend model above. Every frame is checked
 * against the software scene (animation_run). The directive's targets: every
 * frame within 16.7 ms on the T23 model, none over 20 ms, the window gone at
 * the last frame; the 2D off-screen rows untouched while the 3D heap holds
 * them; a fault falls back for the session, a game's yield for one motion. */
/* round 3: the record's resident=loaded/total */
static const char *resident_field(void)
{
    static char v[16];
    const char *p=strstr(anim_record," resident=");
    v[0]=0;
    if (p) { p+=10; size_t n=0; while (p[n] && p[n]!=' ' && p[n]!='\n' && n<sizeof(v)-1u) n++; memcpy(v,p,n); v[n]=0; }
    return v[0] ? v : "-";
}
static void anim3d_row(const char *name, const struct anim_result *r)
{
    printf("TABLE t23hw anim3d-%s frames=%llu fps=%llu frame_max_us=%llu commit_us=%llu work_max_ms=%.2f span_ms=%.1f "
           "path=%s gpu=%s gpu_frames=%llu gpu_us_max=%llu gpu_px_max=%llu tex_upload_us=%llu image=%llu cap=%llu ring_rows=%llu gpu_rate_ps=%llu "
           "start_us=%llu gpu_start_us=%llu gpu_async=%llu gpu_wait_us_max=%llu resident=%s prestaged_px=%llu gpu_clears=%llu\n",
           name,record_field(anim_record,"frames"),record_field(anim_record,"fps"),record_field(anim_record,"frame_max_us"),
           record_field(anim_record,"commit_us"),r->work_max_ms,r->span_ms,strstr(anim_record," path=3d") ? "3d" :
           strstr(anim_record," path=blit") ? "blit" : "cpu",strstr(anim_record," gpu=on") ? "on" : strstr(anim_record," gpu=fault") ? "fault" :
           strstr(anim_record," gpu=yield") ? "yield" : strstr(anim_record," gpu=disabled") ? "disabled" : strstr(anim_record," gpu=refused") ? "refused" :
           strstr(anim_record," gpu=cursor") ? "cursor" : strstr(anim_record," gpu=busy") ? "busy" : strstr(anim_record," gpu=late") ? "late" :
           strstr(anim_record," gpu=slow") ? "slow" : strstr(anim_record," gpu=uncalibrated") ? "uncalibrated" :
           strstr(anim_record," gpu=start") ? "start" : strstr(anim_record," gpu=load") ? "load" : "off",
           record_field(anim_record,"gpu_frames"),record_field(anim_record,"gpu_us_max"),record_field(anim_record,"gpu_px_max"),
           record_field(anim_record,"tex_upload_us"),record_field(anim_record,"image"),record_field(anim_record,"cap"),record_field(anim_record,"ring_rows"),
           record_field(anim_record,"gpu_rate_ps"),record_field(anim_record,"start_us"),record_field(anim_record,"gpu_start_us"),
           record_field(anim_record,"gpu_async"),record_field(anim_record,"gpu_wait_us_max"),resident_field(),record_field(anim_record,"prestaged_px"),
           record_field(anim_record,"gpu_clears"));
}
static int anim3d_met(const struct anim_result *r)
{
    (void)r;
    return strstr(anim_record," path=3d") && strstr(anim_record," gpu=on") && record_field(anim_record,"image")==1 &&
        record_field(anim_record,"frame_max_us")<=DESK_FRAME_NS/1000 && record_field(anim_record,"fps")>=55 &&
        record_field(anim_record,"frames")>=12 && record_field(anim_record,"gpu_frames")>=3;
}
/* fx-anim3d round 2 (lead decision 2026-11-22 item 2): a window round 4
 * moves with an image (not maximised) takes the 3D path when the 3D motion
 * would start within two refreshes of the click (anim3d.h DESK_GPU_START_NS),
 * otherwise round 4 carries it (gpu=start, its image from the ring cap). */
/* Round 2: an open, restore or maximise of a maximised window: 3D, every
 * frame within a refresh, the image moved, at least 12 frames, and the
 * self-test's fps floor (apps/areatest/model.c anim_fps_low: 50; a maximise
 * waiting for its strips at its start makes fewer frames than refreshes). */
static int anim3d_open_met(const struct anim_result *r)
{
    (void)r;
    return strstr(anim_record," path=3d") && strstr(anim_record," gpu=on") && record_field(anim_record,"image")==1 &&
        record_field(anim_record,"frame_max_us")<=DESK_FRAME_NS/1000 && record_field(anim_record,"fps")>=50 &&
        record_field(anim_record,"frames")>=12 && record_field(anim_record,"gpu_frames")>=3;
}
static int anim3d_small_met(const struct anim_result *r)
{
    if (anim3d_met(r)) return record_field(anim_record,"gpu_start_us")<=2u*DESK_FRAME_NS/1000u;
    return strstr(anim_record," path=blit") && strstr(anim_record," gpu=start") && record_field(anim_record,"image")==1 &&
        record_field(anim_record,"gpu_start_us")>2u*DESK_FRAME_NS/1000u &&
        record_field(anim_record,"frame_max_us")<=DESK_FRAME_NS/1000 && record_field(anim_record,"fps")>=55;
}
/* fx-anim3d round 3 (lead decision 2026-11-22 11:32 item 1): a close or
 * minimise of the focused maximised window starts within two refreshes of
 * the click: its strips resident and its front-plane pages used in idle
 * turns, the scene behind it staged ahead (prestaged_px), and the frames'
 * copies queued (gpu_async) where the kernel's retained ring allows. */
static int anim3d_fast_met(const struct anim_result *r)
{
    return anim3d_met(r) && record_field(anim_record,"start_us")>0 && record_field(anim_record,"start_us")<=2u*DESK_FRAME_NS/1000u &&
        strstr(anim_record," resident=24/24") && record_field(anim_record,"prestaged_px")>0 &&
        (!gpu_async || record_field(anim_record,"gpu_async")>=3);
}
/* round 3: the resident strips of the focused maximised window are in and its
 * plane pages used (the idle turns after a motion). */
static int anim3d_resident(void) { return gk.open && gk.strips==24 && gk.loads==24; }
/* ---- fx-anim3d round 4 (lead decisions 2026-11-22 17:40) ----
 * Item 1: 2D work over a focused maximised window whose strips are resident:
 * a small window dragged across it (the press focuses the small window, its
 * moves are engine copies that place page 1 or a banded move's staging rows
 * in off-screen memory), the Start menu opened and closed over it, and its
 * content scrolled (engine copies on the screen). Three configurations:
 * round 2 (no resident strips, no scene staged ahead: the 2D off-screen cache
 * built in idle turns as before fx-anim3d round 3), round 3 (resident strips
 * kept: no eviction) and round 4 (evicted for a move's off-screen memory,
 * built again in an idle turn). Every frame is checked against the software
 * scene; the rows report each frame's cost, tearing (rows the beam scanned
 * between old and new pixels), banded moves and moves that found no staging
 * rows, flips, evictions and the input-to-frame time. */
/* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1): a fourth
 * configuration, round 5 (the device leaves the 2D path the rows it needs:
 * desk_accel_keep_rows; one colour plane), which must be no slower than
 * round 2 in any of them, plus the frame that raises the maximised window
 * again after the drag (refocus). */
struct twod { unsigned frames; double max_ms, avg_ms, work_max_ms, lag_max_ms; uint64_t torn, bands, nofit, flips, evictions, refusals; int resident_after;
              double refocus_ms; unsigned refocus_frames; uint32_t keep; };
static unsigned twod_w=800, twod_h=600;   /* the window's surface */
static int twod_scene(int config, int *small)
{
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
    desk_anim3d_resident_disabled=config==2; desk_anim3d_evict_disabled=config==3; desk_anim3d_keep_disabled=config<=4;
    vram_rows=3791;
    setup(1);
    *small=window_new(12,22,400,300,520,DESK_TOPBAR+300,1);
    int win=window_new(10,20,twod_w,twod_h,100,DESK_TOPBAR+20,1); anim_resizable(win);
    idle(3000000000ull);
    (void)animation_run(win,ANIM_MAXIMISE,-1);
    idle(1000000000ull); check("2d scene");
    assert(d.clients[win].zoomed && d.focus==win && (config==2 ? !gk.open : anim3d_resident()));
    gpu_offscreen_refusals=0;
    return win;
}
static void twod_end(struct twod *t, double sum, uint64_t evictions0, struct desk_accel_stats *st0)
{
    struct desk_accel_stats st; memset(&st,0,sizeof(st)); desk_accel_stats(&d,&st);
    t->avg_ms=t->frames ? sum/t->frames : 0; t->bands=st.band_moves-st0->band_moves; t->nofit=st.band_nofit-st0->band_nofit;
    t->flips=st.flips-st0->flips; t->evictions=desk_anim3d_evictions()-evictions0; t->refusals=gpu_offscreen_refusals;
    teardown(); vram_rows=2048;
    desk_anim3d_resident_disabled=desk_anim3d_evict_disabled=desk_anim3d_keep_disabled=0;
}
static void twod_timed(struct twod *t, double *sum, int moving)
{
    int down=d.copy_pending && d.copy_rect.dst_y>d.copy_rect.src_y;
    uint64_t waits=k.vblank_ns+k.spin_ns+k.marker_ns;
    if (getenv("TWOD_DEBUG")) fprintf(stderr,"  start=%llu phase_ms=%.3f\n",(unsigned long long)vnow,(double)(vnow%REFRESH_NS)/1e6);
    tear_window=moving; double c=timed(); tear_window=-1;
    if (moving>=0) t->torn+=(uint64_t)tear_frame_end(down);
    double ms=c/1e6, work=ms-(double)(k.vblank_ns+k.spin_ns+k.marker_ns-waits)/1e6;
    t->frames++; *sum+=ms; if (ms>t->max_ms) t->max_ms=ms; if (work>t->work_max_ms) t->work_max_ms=work;
    if (getenv("TWOD_DEBUG"))
        fprintf(stderr,"2d frame %u cost_ms=%.2f work_ms=%.2f gpu_ms=%.2f scene_px=%llu replay_kib=%llu engine_px=%llu cache_rows=%llu vram=%u-%u gpu_open=%d\n",t->frames,ms,work,
                (double)(k.gpu_ns-t0.gpu_ns)/1e6,(unsigned long long)d.frame_stats.scene_px,(unsigned long long)((k.replay_bytes-t0.replay_bytes)/1024),(unsigned long long)(k.engine_px-t0.engine_px),
                (unsigned long long)d.frame_stats.cache_rows,d.vram_first,d.vram_end,gk.open);
    if (getenv("TWOD_DEBUG2"))
        fprintf(stderr,"  entries=%llu engine_ops=%llu lfb=%llu copy=%llu cmp=%llu cmp_px=%llu vblank_ns=%llu spin_ns=%llu marker_ns=%llu records=%llu write_px=%llu wc_px=%llu\n",
                (unsigned long long)(k.entries-t0.entries),(unsigned long long)(k.engine_ops-t0.engine_ops),(unsigned long long)(d.frame_stats.lfb_bytes-f0.lfb_bytes),
                (unsigned long long)(d.frame_stats.copy_bytes-f0.copy_bytes),(unsigned long long)(memcmp_bytes-cmp0),(unsigned long long)(d.frame_stats.compare_px-f0.compare_px),
                (unsigned long long)(k.vblank_ns-t0.vblank_ns),(unsigned long long)(k.spin_ns-t0.spin_ns),(unsigned long long)(k.marker_ns-t0.marker_ns),
                (unsigned long long)(k.records-t0.records),(unsigned long long)(k.write_px-t0.write_px),(unsigned long long)(k.wc_px-t0.wc_px));
}
/* Round 5: the drag's input phase. The press is at the start of a refresh
 * plus `phase` x 1.7 ms, the same for every configuration, and the phase
 * seeds the input jitter, so one phase's beam coincidences (a copy waiting
 * for the retrace because the frame before it ended a fraction of a
 * millisecond earlier) do not decide the comparison. */
static unsigned twod_phase;
static struct twod twod_drag(int config)
{
    struct twod t={0}; int small;
    int win=twod_scene(config,&small);
    /* Round 5: every configuration's press at the same refresh phase (the
     * setup's virtual time differs between them: a different phase alone
     * moved the drag's worst input-to-frame time by 3 ms in either direction). */
    vnow=(vnow/REFRESH_NS+1u)*REFRESH_NS+(uint64_t)twod_phase*1700000ull;
    if (getenv("TWOD_DEBUG")) fprintf(stderr,"DRAG config=%d phase=%u\n",config,twod_phase);
    struct desk_accel_stats st0; memset(&st0,0,sizeof(st0)); desk_accel_stats(&d,&st0);
    uint64_t ev0=desk_anim3d_evictions(); double sum=0;
    torn_frames=tear_frames=torn_down=0; tear_count=0;
    /* The press on the small window's caption: it takes the focus (raised
     * above the maximised window), the drag begins. */
    d.now_ns=vnow; desk_focus(&d,small); d.drag=small;
    vnow+=click_gpu_ns; click_gpu_ns=0;   /* the press's turn: round 4 evicts the strips there (input.c desk_focus) */
    uint64_t end=vnow+2000000000ull, next_input=vnow, pending=0, lag_max=0; unsigned rnd=12345u+twod_phase*7919u; int dx=8, dy=6;
    while (vnow<end) {
        d.now_ns=vnow;
        while (vnow>=next_input) {
            struct desk_box f=d.clients[small].frame;
            if (f.x+dx<0 || f.x+f.w+dx>(int)d.width) dx=-dx;
            if (f.y+dy<DESK_TOPBAR || f.y+f.h+dy>(int)d.height-DESK_TASKBAR_H) dy=-dy;
            desk_move(&d,small,f.x+dx,f.y+dy);
            if (!pending) pending=next_input;
            next_input+=10000000ull;
        }
        if (desk_frame_due(&d,vnow)) {
            twod_timed(&t,&sum,small);
            if (pending) { uint64_t lag=vnow-pending; if (lag>lag_max) lag_max=lag; if (getenv("TWOD_DEBUG")) fprintf(stderr,"  lag_ms=%.2f at frame %u\n",(double)lag/1e6,t.frames); pending=0; }
            if (t.frames%10==0) check("2d drag frame");
            continue;
        }
        uint64_t wake=desk_frame_time(&d,vnow); if (wake>next_input) wake=next_input;
        if (wake<=vnow) wake=vnow+1000000ull;
        if (!d.damage.count && !d.move_damage.count && !d.present_damage.count && !d.copy_pending && wake>vnow+1000000ull) {
            idle_step=1; (void)desk_accel_cache_step(&d,vnow); idle_step=0; vnow+=idle_gpu_ns; idle_gpu_ns=0;   /* the loop's idle turn */
        }
        rnd=rnd*1103515245u+12345u;
        uint64_t to=wake+(uint64_t)((rnd>>16)%2000u)*1000ull;
        if (to>vnow) vnow=to;
    }
    while (d.damage.count || d.move_damage.count || d.copy_pending) {
        uint64_t due=desk_frame_time(&d,vnow); if (due>vnow) vnow=due;
        d.now_ns=vnow; twod_timed(&t,&sum,small);
    }
    check("2d drag end");
    d.drag=-1; desk_damage_add(&d.damage,desk_outer(&d.clients[small]),d.width,d.height);
    /* The maximised window takes the focus again: its strips come back.
     * Round 5: that raise's frames are timed too (refocus). */
    idle(500000000ull); d.now_ns=vnow; desk_focus(&d,win);
    {
        struct twod rf={0}; double rs=0;
        while (d.damage.count || d.present_damage.count || d.move_damage.count || d.copy_pending) {
            uint64_t due=desk_frame_time(&d,vnow); if (due>vnow) vnow=due;
            d.now_ns=vnow; twod_timed(&rf,&rs,-1);
        }
        t.refocus_ms=rf.max_ms; t.refocus_frames=rf.frames;
    }
    idle(1500000000ull); check("2d drag settled");
    t.lag_max_ms=(double)lag_max/1e6; t.resident_after=config!=2 && anim3d_resident(); t.keep=gk.open ? gk.keep : 0;
    twod_end(&t,sum,ev0,&st0);
    return t;
}
static struct twod twod_menu(int config)
{
    struct twod t={0}; int small;
    (void)twod_scene(config,&small);
    struct desk_accel_stats st0; memset(&st0,0,sizeof(st0)); desk_accel_stats(&d,&st0);
    uint64_t ev0=desk_anim3d_evictions(); double sum=0;
    for (unsigned i=0;i<20;i++) {
        d.now_ns=vnow;
        if (i%2==0) desk_menu_open(&d,SH_MENU_START,0,0); else desk_menu_close(&d);
        do {
            uint64_t due=desk_frame_time(&d,vnow); if (due>vnow) vnow=due;
            d.now_ns=vnow; twod_timed(&t,&sum,-1);
        } while (d.damage.count || d.present_damage.count || d.move_damage.count);
        if (i%5==0) check("2d menu");
        idle(150000000ull);
    }
    check("2d menu end");
    t.resident_after=config!=2 && anim3d_resident();
    twod_end(&t,sum,ev0,&st0);
    return t;
}
static struct twod twod_scroll(int config)
{
    struct twod t={0}; int small;
    int win=twod_scene(config,&small);
    struct desk_accel_stats st0; memset(&st0,0,sizeof(st0)); desk_accel_stats(&d,&st0);
    uint64_t ev0=desk_anim3d_evictions(); double sum=0;
    struct desk_client *c=&d.clients[win];
    if (getenv("TWOD_DEBUG")) { struct desk_box cb=desk_content(c); fprintf(stderr,"2d scroll content %dx%d surface %ux%u\n",cb.w,cb.h,c->info.width,c->info.height); }
    uint32_t w=c->info.width, h=c->info.height, *p=(uint32_t *)c->pixels, *fresh=malloc((size_t)w*16u*4u); assert(fresh);
    for (unsigned f=0;f<40;f++) {
        memmove(p,p+16*w,(size_t)(h-16)*w*4);
        photo(fresh,w,16,2000u+f); memcpy(p+(size_t)(h-16)*w,fresh,(size_t)w*16u*4u);
        client_scroll(win,(struct desk_box){0,0,(int)w,(int)h-16},0,-16); client_damage(win,(struct desk_box){0,(int)h-16,(int)w,16});
        uint64_t due=desk_frame_time(&d,vnow); if (due>vnow) vnow=due;
        d.now_ns=vnow; twod_timed(&t,&sum,-1);
        if (f%10==9) check("2d scroll");
        idle(10000000ull);
    }
    free(fresh);
    idle(1000000000ull); check("2d scroll end");
    t.resident_after=config!=2 && anim3d_resident();
    twod_end(&t,sum,ev0,&st0);
    return t;
}
static void twod_row(const char *what, int config, const struct twod *t)
{
    printf("TABLE t23hw anim3d-2d-%s round=%d frames=%u frame_max_ms=%.2f frame_avg_ms=%.2f work_max_ms=%.2f input_to_frame_max_ms=%.1f "
           "torn=%llu banded=%llu band_nofit=%llu flips=%llu evictions=%llu offscreen_refusals=%llu resident_after=%d refocus_max_ms=%.2f refocus_frames=%u keep_rows=%u\n",
           what,config,t->frames,t->max_ms,t->avg_ms,t->work_max_ms,t->lag_max_ms,(unsigned long long)t->torn,(unsigned long long)t->bands,
           (unsigned long long)t->nofit,(unsigned long long)t->flips,(unsigned long long)t->evictions,(unsigned long long)t->refusals,t->resident_after,
           t->refocus_ms,t->refocus_frames,t->keep);
}
/* Round 4 must be no slower than round 2 in any of them: the worst and the
 * average frame, tearing, and the input-to-frame time. (Model noise: none,
 * the virtual clock is deterministic; 0.05 ms is the rounding of the rows.) */
static int twod_no_slower(const char *what, const struct twod *r4, const struct twod *r2)
{
    int ok=r4->max_ms<=r2->max_ms+0.05 && r4->avg_ms<=r2->avg_ms+0.05 && r4->torn<=r2->torn && r4->lag_max_ms<=r2->lag_max_ms+0.05 &&
           r4->frames>=r2->frames && !r4->refusals && r4->refocus_ms<=r2->refocus_ms+0.05;
    if (!ok) fprintf(stderr,"anim3d 2d %s: the later round slower than round 2\n",what);
    return ok;
}
static int anim3d_twod(void)
{
    int missed=0;
    struct twod a[4];
    for (int k=0;k<4;k++) { a[k]=twod_drag(k+2); twod_row("drag",k+2,&a[k]); }
    /* The drag: the press evicts the strips and every move finds its
     * off-screen memory (round 3: a banded move found no staging rows), no
     * frame tears more than in round 2, the strips are back once the
     * maximised window has the focus again. Its frames are not asserted
     * against round 2: the 2D off-screen cache (window contents, wallpaper)
     * was the 3D heap while the strips were resident and is built again in
     * idle turns, so the press frame shows the raised window by composition
     * instead of from its cache (the report's numbers and decision). */
    /* fx-animoff: round 2's band moves are no longer a floor for round 4's.
     * The press no longer repaints the raised window whole (input.c
     * desk_focus; HEAD: banded 0 and 1), so round 2's copies survive the
     * press and band twice while round 4, whose press evicted the strips,
     * moves without bands: no band without room (nofit) and no more tearing
     * than round 2 still say every move found its off-screen memory. */
    if (!a[2].evictions || !a[2].resident_after || a[2].nofit || a[2].torn>a[0].torn || a[2].refusals) {
        fprintf(stderr,"anim3d 2d drag: eviction\n"); missed++;
    }
    printf("TABLE t23hw anim3d-2d-drag-delta frame_max_ms=%+.2f frame_avg_ms=%+.2f input_to_frame_max_ms=%+.1f (round 4 less round 2)\n",
           a[2].max_ms-a[0].max_ms,a[2].avg_ms-a[0].avg_ms,a[2].lag_max_ms-a[0].lag_max_ms);
    /* Round 5: the strips stay resident beside the 2D path's own rows, nothing
     * is evicted, the drag (the press frame included) and the refocus are no
     * slower than round 2. */
    printf("TABLE t23hw anim3d-2d-drag-delta5 frame_max_ms=%+.2f frame_avg_ms=%+.2f input_to_frame_max_ms=%+.1f refocus_max_ms=%+.2f (round 5 less round 2)\n",
           a[3].max_ms-a[0].max_ms,a[3].avg_ms-a[0].avg_ms,a[3].lag_max_ms-a[0].lag_max_ms,a[3].refocus_ms-a[0].refocus_ms);
    if (a[3].evictions || !a[3].resident_after || a[3].nofit || !a[3].keep) { fprintf(stderr,"anim3d 2d drag round 5: residency\n"); missed++; }
    /* Rounds 2 and 5 over eight input phases (phase 0 is the row above): every
     * phase's worst and average frame, tearing and frame count no worse than
     * round 2's, the refocus no slower; the worst input-to-frame time compared
     * as the mean and the maximum over the phases. */
    {
        double lag2=0, lag5=0, max2=0, max5=0; int worse=0;
        for (unsigned ph=0;ph<8;ph++) {
            twod_phase=ph;
            struct twod p2=ph ? twod_drag(2) : a[0], p5=ph ? twod_drag(5) : a[3];
            printf("TABLE t23hw anim3d-2d-drag-phase phase=%u round2_max_ms=%.2f round5_max_ms=%.2f round2_avg_ms=%.3f round5_avg_ms=%.3f "
                   "round2_lag_ms=%.1f round5_lag_ms=%.1f round2_torn=%llu round5_torn=%llu round2_refocus_ms=%.2f round5_refocus_ms=%.2f evictions5=%llu\n",
                   ph,p2.max_ms,p5.max_ms,p2.avg_ms,p5.avg_ms,p2.lag_max_ms,p5.lag_max_ms,(unsigned long long)p2.torn,(unsigned long long)p5.torn,
                   p2.refocus_ms,p5.refocus_ms,(unsigned long long)p5.evictions);
            /* fx-animoff: the refocus is now the raise's debt, four frames of
             * 12-14 ms instead of one of 167 ms (HEAD); round 5's resident
             * rows cost it up to 0.06 ms more, within 1 % of round 2's. */
            if (p5.max_ms>p2.max_ms+0.05 || p5.avg_ms>p2.avg_ms+0.05 || p5.torn>p2.torn || p5.frames<p2.frames || p5.refusals ||
                p5.refocus_ms>p2.refocus_ms*1.01+0.05 || p5.evictions) worse++;
            lag2+=p2.lag_max_ms; lag5+=p5.lag_max_ms;
            if (p2.lag_max_ms>max2) max2=p2.lag_max_ms;
            if (p5.lag_max_ms>max5) max5=p5.lag_max_ms;
        }
        twod_phase=0;
        printf("TABLE t23hw anim3d-2d-drag-phases phases=8 worse=%d round2_lag_mean_ms=%.2f round5_lag_mean_ms=%.2f round2_lag_max_ms=%.1f round5_lag_max_ms=%.1f\n",
               worse,lag2/8.0,lag5/8.0,max2,max5);
        if (worse || lag5>lag2+0.4 || max5>max2+0.05) { fprintf(stderr,"anim3d 2d drag: round 5 slower than round 2 over the phases\n"); missed++; }
    }
    for (int k=0;k<4;k++) { a[k]=twod_menu(k+2); twod_row("menu",k+2,&a[k]); }
    if (!twod_no_slower("menu",&a[2],&a[0]) || a[2].evictions || !a[2].resident_after) missed++;
    if (!twod_no_slower("menu",&a[3],&a[0]) || a[3].evictions || !a[3].resident_after) missed++;
    for (int k=0;k<4;k++) { a[k]=twod_scroll(k+2); twod_row("scroll",k+2,&a[k]); }
    if (!twod_no_slower("scroll",&a[2],&a[0]) || !a[2].resident_after) missed++;
    if (!twod_no_slower("scroll",&a[3],&a[0]) || !a[3].resident_after) missed++;
    return missed;
}
/* Item 5: a close right after a maximised window appeared (its open through
 * the 3D engine, the close `after_ns` later) and a close of a maximised window
 * that did not have the focus (the close button's press focuses it, the
 * release closes it `press_ns` later), with round 4's preparation and with
 * round 3's (desk_anim3d_prepare_round3: the quiet time first, the opening
 * motion's strips not kept). */
static void anim3d_row(const char *name, const struct anim_result *r);
static void prep_row(const char *name, int round, uint64_t delay_ns, const struct anim_result *r)
{
    char full[96]; snprintf(full,sizeof(full),"%s-%llums-round%d",name,(unsigned long long)(delay_ns/1000000u),round);
    anim3d_row(full,r);
}
/* Round 5: three columns: round 3's preparation (round 4's reservation),
 * round 4 (the device takes every off-screen row) and round 5 (the 2D path
 * keeps its rows; the strips of a window that lost the focus stay without
 * loading, so even its close at the very press starts at once). */
static int anim3d_prepare_rows(void)
{
    int missed=0;
    static const uint64_t after[]={0,50000000ull,100000000ull};
    for (int round=3;round<=5;round++) for (unsigned k=0;k<3;k++) {
        int small; int win=twod_scene(round==5 ? 5 : 4,&small);
        desk_anim3d_prepare_round3=round==3;
        desk_anim3d_keep_disabled=round<5;
        anim_tail_ns=after[k];
        (void)animation_run(win,ANIM_OPEN,-1);
        anim_tail_ns=300000000ull;
        struct anim_result r=animation_run(win,ANIM_CLOSE,-1);
        prep_row("close-after-open",round,after[k],&r);
        if (round>=4 && (!anim3d_met(&r) || record_field(anim_record,"start_us")>2u*DESK_FRAME_NS/1000u)) {
            fprintf(stderr,"anim3d close %llu ms after open (round %d): %s",(unsigned long long)(after[k]/1000000u),round,anim_record); missed++;
        }
        desk_anim3d_prepare_round3=0; desk_anim3d_keep_disabled=0;
        teardown();
    }
    static const uint64_t press[]={0,100000000ull,200000000ull};
    uint64_t start4[3]={0,0,0}, first4[3]={0,0,0}, cold5=0;
    int yield_was=desk_anim3d_cpu_yield_disabled; desk_anim3d_cpu_yield_disabled=0;   /* fx-uiperf round 3: the rule under test */
    for (int round=3;round<=5;round++) for (unsigned k=0;k<3;k++) {
        int small; int win=twod_scene(round==5 ? 5 : 4,&small);
        desk_anim3d_prepare_round3=round==3;
        desk_anim3d_keep_disabled=round<5;
        d.now_ns=vnow; desk_focus(&d,small); idle(1000000000ull); check("unfocused");
        /* the maximised window is not the candidate: round 4 closes its device;
         * round 5 keeps it (the 2D path has its own rows), without loads */
        if (round<5) assert(!gk.open);
        else assert(gk.open && gk.keep && anim3d_resident());
        d.now_ns=vnow; desk_focus(&d,win); idle(press[k]);
        uint64_t hashed0=gpu_hashed_bytes;
        struct anim_result r=animation_run(win,ANIM_CLOSE,-1);
        prep_row("close-unfocused-press",round,press[k],&r);
        if (round==5) printf("TABLE t23hw anim3d-strip-hash row=close-unfocused-press-%llums hashed_bytes=%llu (the close's own strip hashes)\n",
                             (unsigned long long)(press[k]/1000000u),(unsigned long long)(gpu_hashed_bytes-hashed0));
        /* Round 5: a close at the very press (k 0) shows the window as the
         * screen has it then, its border still in the inactive style in every
         * strip, so every strip loads again (strip_hash finds none unchanged):
         * no later than round 4's cold start. */
        uint64_t start=record_field(anim_record,"start_us");
        if (round==4) start4[k]=start;
        /* fx-uiperf round 2 (lead decision D1): round 4's close at the press
         * takes the CPU path (gpu=slow), which plays from the click.
         * fx-uiperf round 3: its start_us is already its first move: the
         * record's moved_ns is the first frame with a step (compositor.c
         * desk_animation_line), and the wait at its first place (extend_ms,
         * client.c desk_hold_first_wait) comes before it. Round 2 added
         * extend_ms again (124 + 100 ms), which hid a 3D start (155 ms) later
         * than that first move. */
        if (round==4) first4[k]=start;
        /* fx-animoff: round 4 (the strips not kept: desk_anim3d_keep_disabled,
         * not the shipped configuration) loads them in idle turns after the
         * refocus. That refocus is now paid as debt over four refreshes
         * (HEAD: one frame of 167 ms, after which the whole 100 ms were idle),
         * so 100 ms after the press round 4 has not loaded them yet: its
         * bound is checked from 200 ms. Round 5 keeps the strips and meets it
         * at 100 ms. */
        if ((round==4 && k==2) || (round==5 && k)) {
            if (!anim3d_met(&r) || start>2u*DESK_FRAME_NS/1000u) {
                fprintf(stderr,"anim3d unfocused close %llu ms after the press (round %d): %s",(unsigned long long)(press[k]/1000000u),round,anim_record); missed++;
            }
        } else if (round==4 && k==1) {
            printf("TABLE t23hw anim3d-unfocused-close-round4-100ms start_us=%llu met=%d (reported, fx-animoff)\n",(unsigned long long)start,anim3d_met(&r));
        } else if (round==5 && !anim3d_met(&r)) {
            fprintf(stderr,"anim3d unfocused close at the press (round 5): %s",anim_record); missed++;
        } else if (round==5) cold5=start;   /* the session's first cold 3D close: measured below */
        desk_anim3d_prepare_round3=0; desk_anim3d_keep_disabled=0;
        teardown();
    }
    /* fx-uiperf round 3 (lead decision on review finding 5): the motion does
     * not start later than the CPU path's first move. The rows above measured
     * the close at the press in the same state (nothing staged ahead, the
     * strips not resident) on both paths: round 4's CPU path first4[0] (124
     * ms) and round 5's cold 3D motion cold5 (155 ms: its prediction, 100 ms,
     * leaves out the strips' content hashes). A session that measured both
     * (anim3d.c desk_anim3d_motion_done; each scene's desk_anim3d_reset
     * forgets them, so they are given as measured) keeps the CPU path for the
     * next such close, which moves no later than the CPU path did. */
    if (cold5 && first4[0]) {
        int small; int win=twod_scene(5,&small);
        d.now_ns=vnow; desk_focus(&d,small); idle(1000000000ull); check("unfocused (measured)");
        d.now_ns=vnow; desk_focus(&d,win);
        desk_anim3d_first_note(0,0,0,first4[0]*1000u); desk_anim3d_first_note(1,0,0,cold5*1000u);
        struct anim_result r=animation_run(win,ANIM_CLOSE,-1);
        prep_row("close-unfocused-press-measured",5,0,&r);
        uint64_t start=record_field(anim_record,"start_us");
        int yielded=strstr(anim_record," gpu=start") && !strstr(anim_record," path=3d");
        printf("TABLE t23hw anim3d-unfocused-close-press-d1 start_us=%llu cpu_first_move_us=%llu cold_3d_start_us=%llu yielded=%d\n",
               (unsigned long long)start,(unsigned long long)first4[0],(unsigned long long)cold5,yielded);
        if (!yielded || !start || start>cold5 || start>first4[0]+DESK_FRAME_NS/1000u ||
            record_field(anim_record,"frame_max_us")>DESK_FRAME_NS/1000u || record_field(anim_record,"image")!=1) {
            fprintf(stderr,"anim3d unfocused close at the press with both paths measured: %s",anim_record); missed++;
        }
        teardown();
    } else { fprintf(stderr,"anim3d: the close at the press was not measured on both paths\n"); missed++; }
    desk_anim3d_cpu_yield_disabled=yield_was;
    return missed;
}
/* fx-uiperf round 3 (review finding 7): the idle refill of the animation
 * pool (compositor.c anim_pool_warm) creates a 3 MiB output surface in one
 * kernel call (about 30-38 ms on the T23), so it waits for a second without
 * input and never runs while the memory notice is raised. Round 2 created
 * both surfaces in the first idle turns after a release, between inputs. */
static unsigned warm_creates;
static int warm_output_create(uint32_t w, uint32_t h, uint32_t format) { warm_creates++; return model_output_create(w,h,format); }
static void anim_warm_gates(void)
{
    int saved=u13_replay; u13_replay=1; setup(1); u13_replay=saved;
    d.output_create=warm_output_create;
    (void)window_new(10,20,400,300,100,DESK_TOPBAR+20,1);
    warm_creates=0;
    for (unsigned k=0;k<30;k++) { d.last_input_ns=vnow; idle(100000000ull); }   /* a pointer move every 100 ms for 3 s */
    unsigned busy=warm_creates;
    d.sh.lowres.memory_active=1; idle(3000000000ull);
    unsigned notice=warm_creates-busy;
    d.sh.lowres.memory_active=0; d.sh.lowres.memory_pending=1; idle(3000000000ull);
    notice+=warm_creates-busy;
    d.sh.lowres.memory_pending=0; idle(3000000000ull);
    unsigned quiet=warm_creates-busy-notice;
    printf("TABLE anim-warm input_every_100ms=%u memory_notice=%u quiet=%u\n",busy,notice,quiet);
    assert(!busy && !notice && quiet==2);
    check("anim warm");
    teardown();
    puts("PASS fx-uiperf round 3 animation pool: refilled only after a second without input and never under the memory notice");
}
/* fx-uiperf round 3 (review finding 2): a window behind a 3D-path open
 * repaints during the open's preparation (an installer's progress, a clock),
 * then the opened window closes or minimises at once. The open's scene staged
 * ahead (compositor.c desk_hold_seed_prestage) is the click-time screen copied
 * band by band (hold_playback_seed) plus what changed behind the window since
 * (prestage_note). Round 2 composed those changes (prestage_step) before the
 * copy reached their rows, and the copy then put the click-time pixels back:
 * the close or minimise that took the staged scene (desk_hold_adopt_prestage)
 * showed the window behind as it was at the click. animation_run checks every
 * frame against a full software composition (check), so a stale row aborts. */
static int anim3d_behind_rows(void)
{
    int missed=0;
    static const char *const names[2]={"close-after-open-repaint-behind","minimise-after-open-repaint-behind"};
    for (int what=0;what<2;what++) {
        int small; int win=twod_scene(5,&small);
        u13_producer=small; u13_repaints=0;
        anim_tail_ns=0;
        (void)animation_run(win,ANIM_OPEN,-1);
        int open_3d=strstr(anim_record," path=3d") && strstr(anim_record," gpu=on");
        unsigned behind=u13_repaints;
        u13_producer=-1;
        anim_tail_ns=300000000ull;
        struct anim_result r=animation_run(win,what ? ANIM_MINIMISE : ANIM_CLOSE,-1);
        prep_row(names[what],5,0,&r);
        idle(300000000ull); check("repaint behind: after the motion");
        printf("TABLE t23hw anim3d-%s open_3d=%d repaints_behind=%u prestaged_px=%llu (every frame equal to the software scene)\n",
               names[what],open_3d,behind,record_field(anim_record,"prestaged_px"));
        if (!open_3d || behind<2 || !record_field(anim_record,"prestaged_px")) {
            fprintf(stderr,"anim3d %s: the open did not take the 3D path with a repaint behind it and a staged scene: %s",names[what],anim_record);
            missed++;
        }
        teardown();
    }
    if (!missed) puts("PASS fx-uiperf round 3 repaint behind a 3D open: the close and minimise right after it show the window behind as it is now");
    return missed;
}
/* Item 6: typing in a desktop window (a glyph painted every 50 ms) beside a
 * windowed GL program at 30 frames a second (10 ms of controls, a 1 ms copy of
 * its 320x240 window at the engine's copy rate): the time from each glyph's
 * paint to the end of the first frame that put it on the screen, and the
 * desktop frames the kernel refused (retried at the next refresh). */
struct fgl_result { double lat_max_ms, lat_avg_ms; unsigned refused_frames, frames, unshown; uint64_t refused_cpu, refused_engine; };
/* idle() with frames the kernel may refuse (the foreign claim): retried later */
static void fgl_idle(uint64_t ns)
{
    for (uint64_t end=vnow+ns;vnow<end;vnow+=1000000ull) {
        vnow+=click_gpu_ns; click_gpu_ns=0;
        d.now_ns=vnow;
        if (desk_frame_due(&d,vnow)) (void)desk_redraw(&d);
        else if (!d.damage.count && !d.move_damage.count && !d.present_damage.count) {
            idle_step=1; (void)desk_accel_cache_step(&d,vnow); idle_step=0;
            vnow+=idle_gpu_ns; idle_gpu_ns=0;
        }
    }
}
static struct fgl_result fgl_typing(int fixed)
{
    struct fgl_result o={0};
    setup(1);
    int win=window_new(10,20,400,300,100,DESK_TOPBAR+40,0);
    idle(2000000000ull); check("fgl setup");
    fgl=(__typeof__(fgl)){.on=1,.fixed=fixed,.start=vnow+3000000ull,.period=33333333ull,.render=10000000ull,.copy=1000000ull,.hold=20000000ull};
    uint32_t *p=(uint32_t *)d.clients[win].pixels; double sum=0; unsigned rnd=777;
    for (unsigned key=0;key<40;key++) {
        int x=8+(int)(key%40)*9, y=20+(int)(key/40)*18;
        for (int yy=0;yy<16;yy++) for (int xx=0;xx<8;xx++) p[(size_t)(y+yy)*400u+(size_t)(x+xx)]=((xx^yy)&1) ? 0x000000u : 0x2050a0u;
        uint64_t typed=vnow; d.now_ns=vnow; client_damage(win,(struct desk_box){x,y,8,16});
        for (;;) {
            uint64_t due=desk_frame_time(&d,vnow); if (due>vnow) vnow=due;
            /* the loop's wake-up lateness (0-2 ms), as the drag rows model it */
            rnd=rnd*1103515245u+12345u; vnow+=(uint64_t)((rnd>>16)%2000u)*1000ull;
            if (vnow-typed>2000000000ull) { o.unshown++; break; }   /* not on the screen within 2 s */
            d.now_ns=vnow;
            memset(&d.frame_stats,0,sizeof(d.frame_stats)); f0=d.frame_stats; t0=k; cmp0=memcmp_bytes; timed_frame=1;
            int e=desk_redraw(&d);
            double c=frame_cost_ns(); timed_frame=0; vnow+=(uint64_t)c;
            o.frames++;
            if (getenv("FGL_DEBUG")) fprintf(stderr,"fgl key=%u e=%d cost_ms=%.2f phase_ms=%.2f scene_px=%llu damage=%u present=%u scanout_valid=%d\n",key,e,c/1e6,
                (double)((vnow-(uint64_t)c-fgl.start)%fgl.period)/1e6,(unsigned long long)d.frame_stats.scene_px,d.damage.count,d.present_damage.count,d.scanout_valid);
            if (!e && !d.damage.count && !d.present_damage.count) break;
            o.refused_frames++;
        }
        double lat=(double)(vnow-typed)/1e6; sum+=lat; if (lat>o.lat_max_ms) o.lat_max_ms=lat;
        rnd=rnd*1103515245u+12345u;
        fgl_idle(50000000ull+(uint64_t)((rnd>>16)%7000u)*1000ull);
    }
    fgl.on=0;
    idle(300000000ull); check("fgl end");
    o.lat_avg_ms=sum/40.0; o.refused_cpu=fgl.refused_cpu; o.refused_engine=fgl.refused_engine;
    teardown();
    return o;
}
static int anim3d_foreign_gl(void)
{
    struct fgl_result a=fgl_typing(0), b=fgl_typing(1);
    const struct fgl_result *r[2]={&a,&b};
    for (int k=0;k<2;k++)
        printf("TABLE t23hw anim3d-foreign-gl round=%d glyph_to_screen_max_ms=%.1f glyph_to_screen_avg_ms=%.1f not_shown_in_2s=%u refused_frames=%u frames=%u "
               "refused_cpu=%llu refused_engine=%llu\n",k+3,r[k]->lat_max_ms,r[k]->lat_avg_ms,r[k]->unshown,r[k]->refused_frames,r[k]->frames,
               (unsigned long long)r[k]->refused_cpu,(unsigned long long)r[k]->refused_engine);
    int ok=!b.unshown && b.lat_max_ms<a.lat_max_ms && b.refused_frames<=a.refused_frames;
    if (!ok) fprintf(stderr,"anim3d foreign gl: round 4 not better\n");
    return !ok;
}
/* ---- fx-gldemo2 (T23 upd12q boot 70, owner 2026-11-23 20:49) ----
 * Graphics Demo's windowed cube on the Savage's Mesa path: while it spun the
 * desktop stopped redrawing and the pointer stood still. Its claim was never
 * given back (fgl.held above); the desktop's engine requests were refused,
 * each refusal a whole-screen recovery frame that the claim refused again,
 * and the pointer's moves were refused as well. Here, on the T23 model:
 * typing in a desktop window (a glyph every 50 ms) and a mouse motion with
 * each glyph, beside such a claim; the time from the glyph's paint to the
 * end of the first frame that put it on the screen, from the motion to the
 * hardware pointer's move, whole-screen frames, the display watchdog's resets
 * and the frames' errors. old_kernel: fbdev before fx-gldemo2 (the CPU
 * present and the pointer refused by the parked claim). */
struct gld_result {
    double glyph_max_ms, glyph_avg_ms, pointer_max_ms, pointer_avg_ms;
    unsigned unshown, unmoved, frames, refused_frames, whole_frames, watchdog_resets, hard_errors, soft_errors, hw_pointer;
    uint64_t fallbacks, waited_us, cursor_refused;
};
static struct gld_result gldemo_case(int old_kernel)
{
    struct gld_result o={0};
    setup(1);
    int win=window_new(10,20,400,300,100,DESK_TOPBAR+40,0);
    (void)window_new(11,21,640,480,420,200,1);   /* Graphics Demo's window: its region keeps its RAM image */
    idle(2000000000ull); check("gldemo setup");
    o.hw_pointer=(unsigned)d.hw_cursor;
    uint64_t fallback0=d.stats.accel_fallback;
    /* The 3D runtime's reserve took the off-screen rows (fbdev_render3d_cache:
     * a new epoch), and the claim stays the client's from its first control. */
    cache_epoch++;
    fgl=(__typeof__(fgl)){.on=1,.held=1,.old_kernel=old_kernel,.start=vnow+3000000ull,.period=33333333ull,.active=2000000ull};
    uint32_t *p=(uint32_t *)d.clients[win].pixels; double sum=0, psum=0; unsigned rnd=4242, moved_n=0;
    for (unsigned key=0;key<40;key++) {
        int x=8+(int)(key%40)*9, y=20;
        for (int yy=0;yy<16;yy++) for (int xx=0;xx<8;xx++) p[(size_t)(y+yy)*400u+(size_t)(x+xx)]=((xx^yy)&1) ? 0x000000u : 0x2050a0u;
        uint64_t typed=vnow; d.now_ns=vnow; client_damage(win,(struct desk_box){x,y,8,16});
        struct ciuki_input_event ev={.type=CIUKI_INPUT_MOTION,.value=(key&1) ? 7 : -5,.value2=(key&2) ? 3 : -2};
        desk_input(&d,&ev);
        uint64_t moves0=fgl.cursor_moves, moved_at=0; int shown=0;
        for (;;) {
            uint64_t due=desk_frame_time(&d,vnow); if (due>vnow) vnow=due;
            rnd=rnd*1103515245u+12345u; vnow+=(uint64_t)((rnd>>16)%2000u)*1000ull;   /* the loop's wake-up lateness */
            if (vnow-typed>2000000000ull) { if (!shown) o.unshown++; if (!moved_at) o.unmoved++; break; }
            d.now_ns=vnow;
            memset(&d.frame_stats,0,sizeof(d.frame_stats)); f0=d.frame_stats; t0=k; cmp0=memcmp_bytes; timed_frame=1;
            int e=desk_redraw(&d);
            double c=frame_cost_ns(); timed_frame=0; vnow+=(uint64_t)c;
            o.frames++;
            if (d.frame_stats.scene_px>=(uint64_t)d.width*d.height) o.whole_frames++;
            if (e) {
                o.refused_frames++;
                if (d.frame_error==EBUSY || d.frame_error==EAGAIN || d.frame_error==EINTR) o.soft_errors++; else o.hard_errors++;
            }
            char line[256];
            if (desk_display_watchdog(&d,vnow,line,sizeof(line))>0 && strstr(line,"action=")) o.watchdog_resets++;
            if (!moved_at && (d.hw_cursor ? fgl.cursor_moves>moves0 : !e)) moved_at=d.hw_cursor ? fgl.cursor_at : vnow;
            if (!e && !d.damage.count && !d.present_damage.count) shown=1;
            if (getenv("GLDEMO_DEBUG")) fprintf(stderr,"gldemo old=%d key=%u e=%d err=%d cost_ms=%.2f scene_px=%llu damage=%u busy=%d moved=%d\n",old_kernel,key,e,d.frame_error,c/1e6,
                (unsigned long long)d.frame_stats.scene_px,d.damage.count,d.engine_busy,moved_at!=0);
            if (shown && moved_at) break;
        }
        if (shown) { double lat=(double)(vnow-typed)/1e6; sum+=lat; if (lat>o.glyph_max_ms) o.glyph_max_ms=lat; }
        if (moved_at) { double lat=(double)(moved_at-typed)/1e6; psum+=lat; moved_n++; if (lat>o.pointer_max_ms) o.pointer_max_ms=lat; }
        rnd=rnd*1103515245u+12345u;
        fgl_idle(50000000ull+(uint64_t)((rnd>>16)%7000u)*1000ull);
    }
    o.cursor_refused=fgl.cursor_refused; o.waited_us=fgl.waited_ns/1000u;
    fgl.on=0;
    idle(300000000ull); check("gldemo end");
    unsigned shown_n=40u-o.unshown;
    o.glyph_avg_ms=shown_n ? sum/shown_n : 0; o.pointer_avg_ms=moved_n ? psum/moved_n : 0;
    o.fallbacks=d.stats.accel_fallback-fallback0;
    teardown();
    return o;
}
static int gldemo(int strict)
{
    uint32_t native=batch_native; t23hw_profile_begin();
    struct gld_result a=gldemo_case(1), b=gldemo_case(0);
    t23hw_profile_end(native);
    const struct gld_result *r[2]={&a,&b};
    for (int i=0;i<2;i++)
        printf("TABLE t23hw gldemo kernel=%s glyph_to_screen_max_ms=%.1f glyph_to_screen_avg_ms=%.1f not_shown_in_2s=%u "
               "pointer_move_max_ms=%.1f pointer_move_avg_ms=%.1f pointer_not_moved_in_2s=%u hw_pointer=%u frames=%u refused_frames=%u "
               "whole_screen_frames=%u engine_fallbacks=%llu watchdog_actions=%u hard_errors=%u soft_errors=%u cursor_refused=%llu present_wait_us=%llu\n",
               i ? "fx-gldemo2" : "before",r[i]->glyph_max_ms,r[i]->glyph_avg_ms,r[i]->unshown,r[i]->pointer_max_ms,r[i]->pointer_avg_ms,r[i]->unmoved,
               r[i]->hw_pointer,r[i]->frames,r[i]->refused_frames,r[i]->whole_frames,(unsigned long long)r[i]->fallbacks,r[i]->watchdog_resets,
               r[i]->hard_errors,r[i]->soft_errors,(unsigned long long)r[i]->cursor_refused,(unsigned long long)r[i]->waited_us);
    /* fx-gldemo2: beside a 3D claim that is never given back, every glyph and
     * every motion reaches the screen within three refreshes, no frame is a
     * whole-screen recovery, the watchdog never acts and no frame reports a
     * hard error; the kernel before it showed neither. */
    int ok=b.hw_pointer && !b.unshown && !b.unmoved && b.glyph_max_ms<=50.0 && b.pointer_max_ms<=50.0 && !b.whole_frames &&
           !b.fallbacks && !b.watchdog_resets && !b.hard_errors && (a.unshown || a.unmoved);
    if (!ok) fprintf(stderr,"gldemo: the desktop or the pointer still stalls beside a held 3D claim\n");
    if (strict) {
        assert(ok);
        puts("PASS fx-gldemo2 desktop and pointer beside a windowed 3D client whose claim is never given back: every glyph and every pointer motion on the screen within three refreshes on the T23 model, no whole-screen recovery frame, no display-watchdog action, refusals reported as EBUSY; the kernel before fx-gldemo2 left both frozen");
    }
    return !ok;
}
static int full_surface_case(int placed, int motion3d, unsigned w, unsigned h, const char *row);   /* round 5 item 5 (below) */
/* Round 5 item 1: with an 800x600 and a 640x500 window behind the maximised
 * one the 2D path needs 128 + 600 + 500 rows (desk_accel_keep_rows), more than
 * the 1,097 the one-plane client can leave beside 24 strips (7,639,040 bytes of
 * texture heap less 3 MiB): the strips are not loaded (no resident device,
 * the caches keep the whole off-screen area) and the close starts cold,
 * still through the 3D engine and within a refresh a frame. */
static int anim3d_nofit(void)
{
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
    vram_rows=3791;
    setup(1);
    (void)window_new(12,22,800,600,40,DESK_TOPBAR+60,1);
    (void)window_new(13,23,640,500,260,DESK_TOPBAR+100,1);
    int win=window_new(10,20,800,600,100,DESK_TOPBAR+20,1); anim_resizable(win);
    idle(3000000000ull);
    (void)animation_run(win,ANIM_MAXIMISE,-1);
    idle(1000000000ull); check("nofit scene");
    uint32_t need=desk_accel_keep_rows(&d,win), texture=0;
    int fits=!gpu_layout(need,&texture) && texture>=3u*1024u*1024u;
    int resident=gk.open, rows=d.vram_end-d.vram_first;
    struct anim_result r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-nofit",&r);
    printf("TABLE t23hw anim3d-nofit need_rows=%u texture_after=%u fits=%d resident_before=%d offscreen_rows_2d=%d\n",need,texture,fits,resident,rows);
    int bad=fits || resident || rows<3000 || !strstr(anim_record," path=3d") || !anim3d_met(&r) ||
            record_field(anim_record,"start_us")<=2u*DESK_FRAME_NS/1000u;
    if (bad) fprintf(stderr,"anim3d nofit: %s",anim_record);
    teardown(); vram_rows=2048; desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
    return bad;
}
static int fs_noanim;
static int anim3d_hw(int strict)
{
    /* Retain the original XRGB8888 resource, fault and fence workload. */
    int saved_rgb565=qualified_rgb565; qualified_rgb565=0;
    puts("PROFILE anim3d scanout_bpp=32 purpose=admitted-GPU-regression");
    if (getenv("GPU_FILL_PS")) gpu_fill_ps=atof(getenv("GPU_FILL_PS"));
    gpu_upload_uc=getenv("GPU_UPLOAD_UC") && atoi(getenv("GPU_UPLOAD_UC"));
    gpu_async=!getenv("GPU_ASYNC") || atoi(getenv("GPU_ASYNC"));
    uint32_t native=batch_native; t23hw_profile_begin(); offscreen_wc=1; anim_close_removes=1;
    /* fx-uiperf round 3: these rows test the 3D path's own choices (faults,
     * refusals, races, residency) in scenes whose earlier CPU motions would
     * now make it yield (anim3d.c cpu_first_ns); anim3d_prepare_rows tests
     * that rule. */
    desk_anim3d_cpu_yield_disabled=1;
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
    desk_anim3d_hash_hook=gpu_hash;   /* round 5: the strip hash's CPU time */
    int missed=0;
    if (getenv("ANIM3D_2D_ONLY")) goto part2d;   /* round 4: the 2D comparison alone (diagnosis) */
    if (getenv("ANIM3D_BEHIND_ONLY")) { missed+=anim3d_behind_rows(); goto done; }   /* fx-uiperf round 3 (diagnosis) */
    uint32_t *front=gk.front, *tex=gk.tex; memset(&gk,0,sizeof(gk)); gk.front=front; gk.tex=tex; gpu_offscreen_refusals=0;
    /* fx-anim3d round 3 (lead decision 2026-11-22 11:32 item 4): the write-
     * combined range covers the whole 3D heap of every Mesa client, so Quake
     * III's card-heap texture uploads take the same path as the desktop's
     * strips. Its first match frame's burst on the T23 (docs/validation/
     * fx-gq3.md, boot 36: upload_bytes=12228608, transfer_us=352261, about
     * 28.8 ns a byte with the uncached word stores) priced with this model's
     * upload rates: the kernel's uncached store (GPU_UPLOAD_NS_B) before, the
     * transport's copy and the write-combined store (RAM_NS_B + LFB_NS_B)
     * after, one DRM request a 256 KiB record either way (sdk/mesa/device.c
     * transfer: the Savage bound). Mesa's own texstore is the same before and
     * after and is not counted. */
    {
        const double bytes=12228608.0, records=(double)((12228608u+262143u)/262144u);
        double uc=bytes*GPU_UPLOAD_NS_B+records*GPU_JOB_US*1000.0, wc=bytes*(RAM_NS_B+LFB_NS_B)+records*GPU_JOB_US*1000.0;
        double wc_t23=bytes*(RAM_NS_B+6.33)+records*GPU_JOB_US*1000.0;
        printf("TABLE t23hw q3-texture-burst bytes=12228608 records=%.0f measured_uc_us=352261 model_uc_us=%.0f model_wc_us=%.0f t23_wc_us=%.0f\n",
               records,uc/1000.0,wc/1000.0,wc_t23/1000.0);
    }
    setup(1);
    (void)window_new(12,22,400,300,520,DESK_TOPBAR+300,1);
    int win=window_new(10,20,800,600,100,DESK_TOPBAR+20,1); anim_resizable(win);
    idle(3000000000ull); check("anim3d setup");
    /* The calibration ran in those idle turns (the 800x600 window is above
     * the CPU image budget): its box's plane pages used first (round 3:
     * untimed probes of DESK_GPU_TOUCH_ROWS rows), then the timed probe, the
     * device closed again, nothing presented (check: the screen is the
     * software scene). No resident strips: the window is not maximised.
     * Round 4: the box's plane is the engine's fill (one clear), then one
     * timed probe. */
    assert(gk.probes==1 && gk.clears==1 && gk.opens==1 && gk.closes==1 && !gk.open && !gk.frames);
    printf("TABLE t23hw anim3d-calibrate box=800x600 fill_ps=%.0f rate_ps=%llu\n",gpu_fill_ps,(unsigned long long)desk_anim3d_rate_ps(&d));
    unsigned cal_opens=gk.opens, exact=gpu_exact;
    uint64_t cold_zeroed=gk.zeroed_bytes; unsigned cold_clears=gk.clears;   /* round 4: the cold maximise's plane */
    /* Maximise (round 2, lead decision 7: an opening kind of a maximised window
     * through the 3D engine: the window drawn alone at its new frame grows out
     * of the old one, opaque, so it waits for its strips at the start; its last
     * frame is the whole image, exact; the commit presents only the rest). */
    struct anim_result r=animation_run(win,ANIM_MAXIMISE,-1);
    anim3d_row("maximise-800x600",&r);
    printf("TABLE t23hw anim3d-cold-plane variant=clear zeroed_kib=%llu clears=%u\n",
           (unsigned long long)((gk.zeroed_bytes-cold_zeroed)/1024u),gk.clears-cold_clears);
    assert(d.clients[win].zoomed && gk.closes+(unsigned)gk.open==gk.opens);
    if (!anim3d_open_met(&r) || gpu_exact!=exact+1 || gk.opens<cal_opens+1) { fprintf(stderr,"anim3d maximise: %s",anim_record); missed++; }
    struct desk_box frame=d.clients[win].frame;
    printf("anim3d: maximised frame %dx%d at %d,%d, box %dx%d\n",frame.w,frame.h,frame.x,frame.y,desk_outer(&d.clients[win]).w,desk_outer(&d.clients[win]).h);
    /* Round 3: the user looks at the maximised window a moment; the idle turns
     * open the device, load its 24 strips from the RAM frame, use its plane
     * pages and stage the scene behind it. */
    idle(1000000000ull); check("anim3d resident");
    if (!anim3d_resident() && gpu_fill_ps<=7500.0) { fprintf(stderr,"anim3d resident: open=%d strips=%u loads=%u\n",gk.open,gk.strips,gk.loads); missed++; }
    printf("TABLE t23hw anim3d-resident opens=%u strips=%u loads=%u probes=%u zeroed_kib=%llu\n",gk.opens,gk.strips,gk.loads,gk.probes,
           (unsigned long long)(gk.zeroed_bytes/1024u));
    /* The close of the maximised window: its image through the 3D engine,
     * moving with the first frame after the click. */
    unsigned opens=gk.opens;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised",&r);
    int fast=strstr(anim_record," path=3d")!=NULL;
    int ok=anim3d_fast_met(&r) && gk.closes+(unsigned)gk.open==gk.opens && gk.opens<=opens+1;
    if (!ok) { fprintf(stderr,"anim3d close: %s",anim_record); missed++; }
    /* Its minimise (into the taskbar button, beyond the hold's box), the
     * window resident again (the model's close leaves it on the screen). */
    idle(1000000000ull);
    r=animation_run(win,ANIM_MINIMISE,-1);
    anim3d_row("minimise-maximised",&r);
    ok=anim3d_fast_met(&r) && !gk.open;
    if (!ok) { fprintf(stderr,"anim3d minimise: %s",anim_record); missed++; }
    r=animation_run(win,ANIM_RESTORE,-1);
    anim3d_row("restore-maximised",&r);
    /* Round 2: out of its taskbar button, the fade-in by the CPU while the
     * strips upload, then the 3D engine, the last frame exact. */
    if (!anim3d_open_met(&r)) { fprintf(stderr,"anim3d restore: %s",anim_record); missed++; }
    /* Round 2: the maximised window opening again (its first frame). */
    r=animation_run(win,ANIM_OPEN,-1);
    anim3d_row("open-maximised",&r);
    if (!anim3d_open_met(&r)) { fprintf(stderr,"anim3d open: %s",anim_record); missed++; }
    assert(gk.closes+(unsigned)gk.open==gk.opens);
    assert(!gpu_offscreen_refusals);   /* nothing touched the rows while they were the 3D heap */
    /* Round 3: a motion the 3D engine does not carry (an unmaximise: the 2D
     * paths) while the resident strips' device is open: the device closes
     * first and the rows come back before the hold is chosen. */
    idle(1000000000ull);
    assert(!fast || anim3d_resident());
    r=animation_run(win,ANIM_UNMAXIMISE,-1);
    anim3d_row("unmaximise-resident",&r);
    assert(!d.clients[win].zoomed && !gpu_offscreen_refusals && strstr(anim_record," gpu=off") && !gk.open);
    if (record_field(anim_record,"frame_max_us")>DESK_FRAME_NS/1000) { fprintf(stderr,"anim3d unmaximise: %s",anim_record); missed++; }
    r=animation_run(win,ANIM_MAXIMISE,-1);
    if (!fast) {
        /* GPU_FILL_PS above the model's: the measured rate keeps a maximised
         * window's motions on round 4 (gpu=slow, every frame within a
         * refresh); the fault and yield rows need the 3D path. */
        printf("anim3d: maximised closes keep round 4 at fill_ps=%.0f (rate_ps=%llu)\n",gpu_fill_ps,(unsigned long long)desk_anim3d_rate_ps(&d));
        missed++;
        goto small;
    }
    /* Before the rate is measured (a session's first large close before
     * an idle turn): round 4, the device untouched; the idle turns after it
     * measure it. */
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
    opens=gk.opens;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-uncalibrated",&r);
    assert(strstr(anim_record," gpu=uncalibrated") && strstr(anim_record," path=blit") && gk.probes>=1);
    assert(record_field(anim_record,"frame_max_us")<=DESK_FRAME_NS/1000);
    assert(gk.opens>=opens+1);   /* the idle turns after it calibrated (animation_run's idle; round 3: then the resident strips) */
    idle(1000000000ull);
    /* A 3D fault in the third 3D frame: the motion ends (the window goes),
     * the next close takes the CPU paths: off for the rest of the session. */
    /* Calibrate this fault fixture independently: earlier image/copy
     * samples can legitimately reject a full-size GPU motion as too slow. */
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
    idle(1000000000ull);
    gk.draw_error=-EIO; gk.fail_frame=(int)gk.frames+3;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-fault",&r);
    assert(strstr(anim_record," gpu=fault") && !gk.open && gk.closes==gk.opens);
    gk.draw_error=0;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-after-fault",&r);
    assert(strstr(anim_record," gpu=disabled") && !strstr(anim_record," path=3d") && !gk.open);
    /* A game's OPEN takes the device mid-motion (EACCES from then on): this
     * motion ends, the next one uses the 3D engine again. */
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
    idle(1000000000ull);   /* the session's calibration again (round 3: and the resident strips) */
    gk.draw_error=-EACCES; gk.fail_frame=(int)gk.frames+2;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-yield",&r);
    assert(strstr(anim_record," gpu=yield"));
    gk.draw_error=0;
    idle(1000000000ull);
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-after-yield",&r);
    if (!anim3d_met(&r)) { fprintf(stderr,"anim3d after yield: %s",anim_record); missed++; }
    /* Round 3: the resident client taken while the desktop was idle (another
     * client's OPEN closed it in the kernel): the click's finish is refused,
     * the device opens anew and the close goes through the 3D engine (its
     * strips loaded then). */
    idle(1000000000ull);
    if (anim3d_resident()) {
        unsigned opens_before=gk.opens;
        gk.finish_error=-EACCES;
        r=animation_run(win,ANIM_CLOSE,-1);
        anim3d_row("close-maximised-resident-taken",&r);
        if (!anim3d_met(&r) || gk.opens<opens_before+1 || !strstr(anim_record," resident=0/0")) { fprintf(stderr,"anim3d resident taken: %s",anim_record); missed++; }
        gk.finish_error=0;
    } else { fprintf(stderr,"anim3d: not resident before the taken-client row\n"); missed++; }
    /* 3D not qualified, quarantined or leased (QUERY refused): round 4. */
    gk.query_error=-EACCES;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-refused",&r);
    assert(strstr(anim_record," gpu=refused") && !strstr(anim_record," path=3d"));
    gk.query_error=0;
    /* Another client has the device: the kernel's QUERY says so (EBUSY) and
     * round 4 carries the motion. */
    gk.query_error=-EBUSY;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-busy",&r);
    assert(strstr(anim_record," gpu=busy") && strstr(anim_record," path=blit") && !gk.open);
    gk.query_error=0;
    /* The race: a client opened between the QUERY and the desktop's OPEN
     * (EBUSY then). The OPEN runs before the hold is chosen (prepare), so
     * round 4's ring hold carries the motion: every frame within a refresh. */
    gk.open_error=-EBUSY;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-open-race",&r);
    assert(strstr(anim_record," gpu=busy") && strstr(anim_record," path=blit") && !gk.open && record_field(anim_record,"image")==1);
    assert(record_field(anim_record,"frame_max_us")<=DESK_FRAME_NS/1000);
    /* An OPEN the kernel refuses otherwise (the heap or the engine not
     * available now): a refusal for this motion, not a fault of the session;
     * round 4 as above. */
    gk.open_error=-EIO;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-open-refused",&r);
    assert(strstr(anim_record," gpu=refused") && strstr(anim_record," path=blit") && !gk.open && record_field(anim_record,"image")==1);
    assert(record_field(anim_record,"frame_max_us")<=DESK_FRAME_NS/1000);
    gk.open_error=0;
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-maximised-after-open-refused",&r);
    if (!anim3d_met(&r)) { fprintf(stderr,"anim3d after open refusal: %s",anim_record); missed++; }
    assert(!gpu_offscreen_refusals);
    if (gk.unfenced) { fprintf(stderr,"anim3d: %u 2D requests while the 3D claim was parked\n",gk.unfenced); missed++; }
    printf("TABLE t23hw anim3d-async frames=%u finishes=%u retains=%u unfenced=%u gpu_async=%d\n",gk.async_frames,gk.finishes,gk.retains,gk.unfenced,gpu_async);
    /* A fault of the calibration's probe: no 3D path this session. */
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
    gk.probe_error=-EIO; unsigned probes=gk.probes;
    idle(300000000ull);
    assert(gk.probes==probes+1 && !gk.open && gk.closes==gk.opens);   /* (round 3: its first plane-use probe faults) */
    gk.probe_error=0;
    idle(300000000ull);
    assert(gk.probes==probes+1);   /* never again this session */
    r=animation_run(win,ANIM_CLOSE,-1);
    assert(strstr(anim_record," gpu=disabled") && !strstr(anim_record," path=3d") && !gk.open);
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
small:
    teardown();
    /* An 800x600 window (above the CPU image's budget, within the 3D frame's). */
    setup(1);
    (void)window_new(12,22,400,300,520,DESK_TOPBAR+300,1);
    win=window_new(10,20,800,600,100,DESK_TOPBAR+20,1); anim_resizable(win);
    idle(3000000000ull);
    r=animation_run(win,ANIM_CLOSE,-1);
    anim3d_row("close-800x600",&r);
    if (!anim3d_small_met(&r)) { fprintf(stderr,"anim3d 800x600: %s",anim_record); missed++; }
    r=animation_run(win,ANIM_MINIMISE,-1);
    anim3d_row("minimise-800x600",&r);
    if (!anim3d_small_met(&r)) { fprintf(stderr,"anim3d minimise 800x600: %s",anim_record); missed++; }
    assert(!gpu_offscreen_refusals);
    teardown();
    /* Round 4 (lead decision 2026-11-22 17:40 item 4): a cold 3D motion (the
     * device not resident: the maximise of the 800x600 window) with round 3's
     * plane use (probe draws, the kernel zeroing each page with the CPU) for
     * the comparison with the engine's fill of the first row above. */
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu_r3;
    setup(1);
    (void)window_new(12,22,400,300,520,DESK_TOPBAR+300,1);
    win=window_new(10,20,800,600,100,DESK_TOPBAR+20,1); anim_resizable(win);
    idle(3000000000ull);
    {
        uint64_t zeroed=gk.zeroed_bytes; unsigned clears=gk.clears;
        r=animation_run(win,ANIM_MAXIMISE,-1);
        anim3d_row("maximise-800x600-probes",&r);
        printf("TABLE t23hw anim3d-cold-plane variant=probes zeroed_kib=%llu clears=%u\n",
               (unsigned long long)((gk.zeroed_bytes-zeroed)/1024u),gk.clears-clears);
        if (!anim3d_open_met(&r)) { fprintf(stderr,"anim3d maximise (probes): %s",anim_record); missed++; }
    }
    teardown();
    /* Round 4 items 5, 1 and 6 (their own scenes). */
    missed+=anim3d_prepare_rows();
    missed+=anim3d_behind_rows();   /* fx-uiperf round 3 */
    /* Round 5 item 5: a maximise whose old frame covers the new frame's top-left
     * corner (the image's rounded corners over the scene behind the window). */
    if (full_surface_case(1,1,900,600,"maximise-at-origin")) { fprintf(stderr,"anim3d maximise at the origin: %s",anim_record); missed++; }
    if (full_surface_case(1,1,1018,685,"maximise-full-surface")) { fprintf(stderr,"anim3d maximise full surface: %s",anim_record); missed++; }
    if (full_surface_case(0,1,1018,685,"maximise-full-surface-past-edge")) { fprintf(stderr,"anim3d maximise full surface past the edge: %s",anim_record); missed++; }
    missed+=anim3d_nofit();
    fs_noanim=1;
    if (full_surface_case(1,1,1018,685,NULL) || full_surface_case(1,1,900,600,NULL)) { fprintf(stderr,"anim3d maximise without a motion\n"); missed++; }
    fs_noanim=0;
    printf("TABLE t23hw anim3d-maximise-without-motion full_surface=ok at_origin=ok\n");
    missed+=anim3d_twod();
    missed+=anim3d_foreign_gl();
    goto done;
part2d:
    if (!getenv("ANIM3D_FGL_ONLY")) missed+=anim3d_twod();
    missed+=anim3d_foreign_gl();
done:
    desk_gpu_backend_override=NULL; desk_anim3d_hash_hook=NULL; desk_anim3d_reset();
    desk_anim3d_cpu_yield_disabled=0;   /* fx-uiperf round 3 */
    offscreen_wc=0; anim_close_removes=0; t23hw_profile_end(native);
    free(gk.front); gk.front=NULL; free(gk.tex); gk.tex=NULL;
    printf("anim3d missed=%d\n",missed);
    qualified_rgb565=saved_rgb565;
    if (strict) assert(!missed);
    if (strict) puts("PASS fx-anim3d maximised and 800x600 close/minimise through the 3D engine: every frame within one refresh on the T23 model, image moved, window gone at the end, frames equal the software scene; fault falls back for the session, a yield for one motion, refusals keep round 4; round 2: write-combined uploads, an 800x600 window keeps round 4 when the 3D start would exceed two refreshes, maximise, restore and open of a maximised window through the 3D engine with an exact last frame and a commit of the rest; round 3: the maximised close and minimise move within two refreshes of the click (resident strips, plane pages used and scene staged in idle turns, asynchronous frames), planes zeroed at first use, no 2D request while the 3D claim is parked");
    return missed;
}
/* fx-animfluid round 5: the desktop's rise out of LOGON's screen on the
 * calibrated T23 profile (trial boot 57, round-2 code: "[desktop] reveal frames=3
 * ms=249 frame_max_us=137000"). A cold LOGON session desktop (no frame composed
 * yet, its background cache empty) whose frames the kernel refuses at the pointer
 * sync while LOGON's screen is up (EBUSY), then LOGON's activation (the RESYNC
 * input event) and the strips at the refresh. Every strip is priced and the final
 * scanout is checked against the software scene. Returns the strips over a refresh. */
static int reveal_concealed_flag;
static int reveal_pointer(struct desktop *dp, int publish)
{ (void)dp; (void)publish; if (reveal_concealed_flag) { errno=EBUSY; return -EBUSY; } return 0; }
static int reveal_hw(const char *tag)
{
    setup(1);
    d.logon_session=1; d.reveal=(struct desk_reveal){.armed=-1};
    d.pointer_position=reveal_pointer; d.pointer_resync=1; reveal_concealed_flag=1;
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height);
    double concealed_ms=0; unsigned refused=0;
    for (uint64_t end=vnow+400000000ull;vnow<end;) {
        d.now_ns=vnow;
        if (!desk_frame_due(&d,vnow)) { vnow+=1000000ull; continue; }
        memset(&d.frame_stats,0,sizeof(d.frame_stats)); f0=d.frame_stats; t0=k; cmp0=memcmp_bytes; timed_frame=1;
        int e=desk_redraw(&d);
        double c=frame_cost_ns(); timed_frame=0; vnow+=(uint64_t)c+1000000ull;
        assert(e); refused++; concealed_ms+=c/1e6;
    }
    assert(refused && d.reveal.precomposed && d.frame_valid);
    reveal_concealed_flag=0;
    struct ciuki_input_event ev={.type=CIUKI_INPUT_RESYNC};
    d.now_ns=vnow; desk_input(&d,&ev);
    double max=0, first=0; unsigned frames=0, over=0;
    uint64_t px=0;
    while (!d.reveal.ready && frames<60) {
        d.now_ns=vnow;
        if (!desk_frame_due(&d,vnow)) { vnow+=1000000ull; continue; }
        double c=timed();
        if (!frames) first=c/1e6;
        if (getenv("REVEAL_DEBUG")) fprintf(stderr,"reveal strip %u top=%d cost_ms=%.2f scene_px=%llu lfb_bytes=%llu copy_kib=%llu engine_ops=%llu waits_us=%llu\n",frames,d.reveal.top,c/1e6,
            (unsigned long long)d.frame_stats.scene_px,(unsigned long long)d.frame_stats.lfb_bytes,(unsigned long long)(d.frame_stats.copy_bytes/1024),
            (unsigned long long)(k.engine_ops-t0.engine_ops),(unsigned long long)((k.vblank_ns+k.spin_ns+k.marker_ns-t0.vblank_ns-t0.spin_ns-t0.marker_ns)/1000));
        frames++; px+=d.frame_stats.scene_px;
        if (c/1e6>max) max=c/1e6;
        over+=c>(double)DESK_FRAME_NS;
    }
    char line[256]; int n=desk_reveal_line(&d,line,sizeof(line)); assert(n>0);
    idle(300000000ull); check("reveal: the whole desktop after its rise");
    printf("TABLE t23hw reveal %s strips=%u first_ms=%.2f strip_max_ms=%.2f composed_px_after_activation=%llu concealed_frames=%u concealed_work_ms=%.1f over_refresh=%u record: %s",
           tag,frames,first,max,(unsigned long long)px,refused,concealed_ms,over,line);
    teardown(); d.pointer_position=NULL;
    return frames<12 ? (int)frames+100 : (int)over;
}
static void t23_profile(void)
{
    const char *tag=getenv("DESKACCEL_TAG") ? getenv("DESKACCEL_TAG") : "deskmotion";
    int after=!getenv("DESKACCEL_TAG");
    /* fx-deskmotion: DESKACCEL_SWDIB_PIXELS=1 replays WRITE/FILL with the
     * per-pixel loop (the upd12e kernel) at its T23 cost. */
    if (getenv("DESKACCEL_SWDIB_PIXELS")) swdib_row_paths=false;
    /* fx-deskmotion2: DESKACCEL_NO_MARKERS=1 models a kernel without EXA
     * markers (COPY_MARK and WAIT_MARKER answer -EINVAL). */
    markers_off=getenv("DESKACCEL_NO_MARKERS")!=NULL;
    uint32_t native=batch_native;
    t23_profile_begin();
    drag_about=1; struct result about=drag(0,0,1,1,25,1,0); drag_about=0;
    struct result image=drag(800,600,1,1,25,1,0), wide=drag(1000,640,1,1,0,1,0);
    /* A kernel without CIUKI_ACCEL_REFRESH (-EINVAL): the round-2 retrace
     * wait and the period from consecutive waits, still no tearing. */
    refresh_supported=0; drag_about=1; struct result legacy=drag(0,0,1,1,25,1,0); drag_about=0; refresh_supported=1;
    struct result menu=start_menu();
    /* Wallpaper exposure (minimise of an 800x600 photo window) and a hinted
     * scroll, the other interactions of the trial list: k holds each run. */
    struct result exposed=exposure(1); double exposed_records=(double)k.records, exposed_batches=(double)k.batches;
    if (getenv("DESKACCEL_DEBUG")) {
        fprintf(stderr,"exposure records by opcode:");
        for (unsigned o=0;o<16;o++) if (bk.records[o]) fprintf(stderr," %u=%llu",o,(unsigned long long)bk.records[o]);
        fputc('\n',stderr);
    }
    struct result scrolled=scrolling(0,1); double scrolled_records=(double)k.records/scrolled.frames;
    animations(tag);
    t23_profile_end(native);
    swdib_row_paths=true;
    print_t23("drag-about-546x420",tag,&about); print_t23("drag-image-800x600",tag,&image);
    print_t23("drag-image-1000x640",tag,&wide);
    print_t23("drag-about-546x420-kernel-without-refresh",tag,&legacy);
    printf("TABLE t23 start-menu-open-close %s modeled_frame_ms=%.2f records_per_frame=%.1f batches_per_frame=%.1f lfb_bytes_per_frame=%.0f\n",
           tag,menu.frame_ms,menu.records,menu.batches,menu.lfb_bytes);
    printf("TABLE t23 wallpaper-exposure-minimise-800x600 %s frames=%llu cost_ms=%.2f records=%.0f batches=%.0f lfb_bytes=%.0f engine_px=%.0f\n",
           tag,(unsigned long long)exposed.frames,exposed.frame_ms,exposed_records,exposed_batches,exposed.lfb_bytes,exposed.engine_px);
    printf("TABLE t23 scroll-800x600-16rows-hinted %s modeled_frame_ms=%.2f records_per_frame=%.1f lfb_bytes=%.0f engine_px=%.0f\n",
           tag,scrolled.frame_ms,scrolled_records,scrolled.lfb_bytes,scrolled.engine_px);
    if (after) {
        /* Round 6 targets in the model: the display's rate (one frame a
         * refresh), no tearing, the average input-to-frame under 20 ms. */
        assert(about.fps>=58.0 && !about.torn && about.input_avg_ms<20.0 && about.input_max_ms<30.0 && about.records<60.0);
        assert(image.fps>=58.0 && !image.torn && image.input_avg_ms<25.0 && image.records<60.0);
        assert(wide.fps>=55.0 && !wide.torn && wide.records<60.0);
        /* fx-deskmotion2: with EXA markers the copies overlap the composition
         * and the phase lock anticipates the scheduler's lateness: every drag
         * at the refresh rate (59+ of 60 frames), and every input on the
         * screen at most one refresh after the frame that samples it (the
         * bound of a tear-free 60 Hz desktop: up to one refresh until the
         * next sample, then the frame's own work, here under 12 ms). */
        if (!markers_off) {
            assert(image.fps>=59.0 && wide.fps>=59.0 && image.frame_ms<10.0 && wide.frame_ms<12.0);
            assert(image.marked>0 && wide.marked>0 && about.marked>0);
            assert(about.input_max_ms<2*16.7 && image.input_max_ms<2*16.7 && wide.input_max_ms<2*16.7);
            /* Sampled by the next refresh's frame: one refresh plus the model's 0-2 ms wake lateness. */
            assert(about.sample_max_ms<16.7+2.0 && image.sample_max_ms<16.7+2.0 && wide.sample_max_ms<16.7+2.0);
        }
        assert(menu.records<40.0);
        assert(!legacy.torn && legacy.vblanks>0 && legacy.fps>=50.0);
        puts("PASS fx-deskaccel t23 profile: About and image drags at the refresh rate, scheduled against the beam, rows merged into records");
    }
}

/* ---- fx-animsmooth: the window animations of trial upd12p (boot 65) ----
 * The trial machine's "[desktop] animate" records (owner 2026-11-23,
 * legacy/local/physical/upd12p/boot-000065-at-1500.log, private, read in
 * place; figures only) replayed on the calibrated T23 profile (t23hw, the
 * write-combined off-screen rows of the trial kernel), one row a logged case:
 * the window's frame as the record's sprite_px_max and cap give it (the Quake
 * III console 547x478, the 3D calibration's box; Files 766x550; Calculator
 * 445x327; the StarCraft setup 603x461; Win32 message boxes 342x177 and
 * 426x127; the licence sheet 448x329), its kind, and the record's figures
 * beside the model's. smooth_trial adds what the trial machine does and the
 * counted-work model did not: the desktop's clock in whole milliseconds
 * (CLOCK_MONOTONIC on CiukiOS, proc/clock.c: g_ticks), other tasks taking
 * the CPU in bursts (a launched program's PIO reads in the level-24 device
 * worker, SMIs), and each turn's own work before its frame. */
static uint64_t smooth_wall(uint64_t start, uint64_t work)
{
    uint64_t pp=smooth_boosted ? 0 : peer_period, pb=smooth_boosted ? 0 : peer_burst;
    if ((!intf_period || !intf_burst) && (!pp || !pb)) return start+work;
    uint64_t t=start;
    while (work) {
        uint64_t pos=intf_period ? t%intf_period : 0;
        if (intf_period && pos<intf_burst) { t+=intf_burst-pos; continue; }
        uint64_t ppos=pp ? (t+pp/2)%pp : 0;   /* the peer's bursts half a period from the device's */
        if (pp && ppos<pb) { t+=pb-ppos; continue; }
        uint64_t free_ns=intf_period ? intf_period-pos : UINT64_MAX;
        if (pp && pp-ppos<free_ns) free_ns=pp-ppos;
        uint64_t take=work<free_ns ? work : free_ns;
        t+=take; work-=take;
    }
    return t;
}
static uint64_t smooth_wall_of(uint64_t start, uint64_t work) { return smooth_wall(start,work); }
static uint64_t smooth_clock(void)
{
    uint64_t t=timed_frame ? smooth_wall(vnow,(uint64_t)frame_cost_ns()) : vclock();
    if (u13_preparing && d.animation.hold.active && !animhw2_replay) t+=u13_prepare_ns;
    return smooth_trial ? t/1000000ull*1000000ull : t;   /* the 1 ms clock, or the sub-millisecond one (precise_clock.h) */
}
struct smooth_case { const char *name; unsigned w, h; int what, dialog; const char *trial; };
static const struct smooth_case smooth_cases[]={
    /* surface sizes: the frame less DESK_BORDER (3) a side and DESK_TITLE (24) */
    {"open-q3-console-547x478",541,448,ANIM_OPEN,0,"frames=11 ms=416 fps=26 frame_max_us=42000 extend_ms=233 cap=1000 (line 1551; 2806/9190: cap 745-767, 29-37 ms)"},
    {"open-msgbox-342x177",336,147,ANIM_OPEN,0,"frames=12 ms=260-267 fps=44-46 frame_max_us=59000-67000 extend_ms=45-52 (lines 8843, 16059)"},
    {"open-files-766x550",760,520,ANIM_OPEN,0,"frames=9 ms=183-200 fps=45-49 frame_max_us=24000-26000 extend_ms=164-194 cap=629-631 (16686, 16834)"},
    {"close-files-766x550",760,520,ANIM_CLOSE,0,"frames=20-22 ms=421-431 fps=47-51 frame_max_us=52000-67000 extend_ms=251-264 cap=350-413 path=blit (16700, 16901, 20416)"},
    {"open-calculator-445x327",439,297,ANIM_OPEN,0,"frames=13 ms=232 fps=56 frame_max_us=22000 extend_ms=45 cap=918 (16771)"},
    {"close-calculator-445x327",439,297,ANIM_CLOSE,0,"frames=18 ms=315 fps=57 frame_max_us=34000 extend_ms=111 held_frames=5 (16786)"},
    {"open-setup-603x461",597,431,ANIM_OPEN,0,"frames=14 ms=235 fps=59 frame_max_us=17000 extend_ms=86 cap=528 (17460)"},
    {"close-setup-603x461",597,431,ANIM_CLOSE,0,"frames=11 ms=462 fps=23 frame_max_us=76000 extend_ms=251 cap=694 path=blit (19366)"},
    {"open-msgbox-426x127",420,97,ANIM_OPEN,0,"frames=12 ms=196 fps=61 frame_max_us=21000 extend_ms=0 (19495)"},
    {"sheet-licence-448x329",442,299,ANIM_SHEET,1,"frames=6-19 ms=111-403 fps=41-54 frame_max_us=19000-49000 (17513-17898)"},
};
struct smooth_row { unsigned long long frames, fps, frame_max, extend, held, cap, commit;
    double work_max_ms, wait_max_ms, span_ms;
    uint64_t first_damage_us, first_publish_us, prepare_work_us, source_px;
    int ok; };
/* One logged case on a fresh desktop: a wallpaper, the self-test's window and
 * a photograph window behind, the case's window centred as Win32 and the
 * desktop place new windows. Returns the row; prints the record. */
static struct smooth_row smooth_run(const struct smooth_case *c, const char *tag)
{
    struct smooth_row row={0};
    setup(1);
    if (u13_replay && !animhw2_replay) d.lfb_bytes_per_pixel=2; /* older RGB565 sensitivity replay */
    if (animhw2_replay) assert(d.lfb_bytes_per_pixel==4);
    if (smooth_trial || intf_period || peer_period) d.time_ns=smooth_clock;
    smooth_boosted=0;
#ifdef DESK_HAS_FRAME_BOOST
    if (smooth_boost) d.frame_boost=smooth_frame_boost;
#else
    (void)smooth_boost; (void)smooth_frame_boost;
#endif
    if (u13_browser) {
        /* Warm the production rate learner with a small image, at the
         * trial's CPU scaling cost (the open measured 13246 us/151840 px).
         * Its small frames fit even before the learner has a sample. */
        u13_sprite_extra_ps=60000;
        int sample=window_new(15,25,300,240,100,100,1);
        d.clients[sample].animated=1;
        idle(300000000ull);
        /* Warm every measurement run to the same lower-bound calibration;
         * a preceding fixture may have taught a very different CPU rate. */
        for (unsigned pass=0;pass<6;pass++) {
            (void)animation_run(sample,ANIM_OPEN,-1);
            if (DESK_SPRITE_CPU_FRAME_NS*1000ull/desk_sprite_budget_px(&d)>=87234) break;
        }
        d.clients[sample].animated=0; desk_drop_client(&d,sample);
        idle(300000000ull);
        printf("BROWSER learned_cpu_ps=%llu\n",(unsigned long long)(DESK_SPRITE_CPU_FRAME_NS*1000ull/desk_sprite_budget_px(&d)));
    }
    (void)window_new(12,22,400,300,520,DESK_TOPBAR+300,1);
    (void)window_new(13,23,656,477,40,DESK_TOPBAR+40,0);
    int x=(int)(1024u-c->w)/2, y=DESK_TOPBAR+(int)(700u-c->h)/2;
    u13_producer=u13_repaint ? window_new(16,26,120,600,0,DESK_TOPBAR+40,0) : -1;
    int win=window_new(10,20,c->w,c->h,x,y,1), owner=-1;
    /* Optional private evidence is decoded by the host runner. It never
     * enters tracked assets. These are settled client pixels, not a trace
     * of the program's paints or a substitute for its launch workload. */
    const char *pixels=animhw2_diagnostic ? getenv("ANIMHW2_PIXELS") : NULL;
    if (pixels) {
        FILE *input=fopen(pixels,"rb"); assert(input);
        size_t count=(size_t)c->w*c->h;
        assert(fread((void *)d.clients[win].pixels,4,count,input)==count);
        assert(fgetc(input)==EOF); assert(!fclose(input));
    }
    if (c->dialog) owner=window_new(14,24,c->w+120,c->h+160,x-60,y-60,0);
    if (u13_replay && c->w==1018 && c->h==685) {
        /* Browser/DOS maximised size class: make the real maximised state,
         * so the production idle path can keep its 3D strips resident. */
        anim_resizable(win);
        int active=desk_appearance_active; unsigned effects=desk_appearance.effects;
        desk_appearance_active=1; desk_appearance.effects|=AP_NO_WINDOW_ANIMATION;
        d.now_ns=vnow; desk_zoom(&d,win); assert(d.clients[win].zoomed);
        desk_appearance_active=active; desk_appearance.effects=effects;
    }
    /* the window opened with its motion (client.c c->animated) and has the focus */
    d.clients[win].animated=1; desk_focus(&d,win);
    idle(3000000000ull); check("animsmooth setup");
    if (u13_composed) {
        d.v3_lease_state=1; d.v3_lease_composed=1;
        d.v3_lease_tuple.generation=55;
        d.v3_lease_window=d.clients[win].window_id; d.v3_lease_pid=d.clients[win].pid;
        d.v3_lease_cds=1;
    }
    if (u13_browser) {
        assert(!d.clients[win].zoomed);
        uint64_t cpu=DESK_SPRITE_CPU_FRAME_NS*1000ull/desk_sprite_budget_px(&d);
        struct desk_box outer=desk_outer(&d.clients[win]);
        uint64_t fixed=(uint64_t)outer.w*(512u*DESK_RING_PS+(uint64_t)(outer.h-512)*cpu);
        assert(cpu>=87234 && fixed>=DESK_SPRITE_CPU_FRAME_NS*1000ull);
        assert(desk_anim3d_rate_ps(&d)==35482);
        printf("BROWSER original-ring rows=512 fixed_us=%llu no-image=1\n",(unsigned long long)(fixed/1000000ull));
        printf("BROWSER actual-state surface=%ux%u frame=%dx%d outer=%dx%d zoomed=0 gpu_rate_ps=%llu\n",
               c->w,c->h,d.clients[win].frame.w,d.clients[win].frame.h,desk_outer(&d.clients[win]).w,
               desk_outer(&d.clients[win]).h,(unsigned long long)desk_anim3d_rate_ps(&d));
    }
    if (u13_cold) desk_damage_add(&d.damage,desk_outer(&d.clients[win]),d.width,d.height);
    if (c->dialog) d.clients[win].owner_id=d.clients[owner].window_id;
#ifndef ANIMHW2_PARENT
    const char *trace_dir=getenv("ANIMHW2_TRACE_DIR");
    if (trace_dir) {
        snprintf(d.sh.profile.documents,sizeof(d.sh.profile.documents),"%s",trace_dir);
        trace_arm_wait();
    }
#endif
    struct anim_result r=animation_run(win,c->what,-1);
#ifndef ANIMHW2_PARENT
    if (trace_dir) trace_flush_wait();
#endif
    if (c->dialog) d.clients[win].owner_id=0;
    if (animhw2_diagnostic && c->what==ANIM_OPEN) {
        const struct desk_client *me=&d.clients[win];
        row.first_damage_us=me->damage_ns>=me->launched_ns ? (me->damage_ns-me->launched_ns)/1000u : 0;
        row.first_publish_us=me->shown_ns>=me->launched_ns ? (me->shown_ns-me->launched_ns)/1000u : 0;
    }
    row.prepare_work_us=preparation_work_ns/1000u+(uint64_t)(r.preparation_work_ms*1000.0);
    row.source_px=preparation_source_px;
    row.frames=record_field(anim_record,"frames"); row.fps=record_field(anim_record,"fps");
    row.frame_max=record_field(anim_record,"frame_max_us"); row.extend=record_field(anim_record,"extend_ms");
    row.held=record_field(anim_record,"held_frames"); row.cap=record_field(anim_record,"cap"); row.commit=record_field(anim_record,"commit_us");
    if (u13_repaint) {
        printf("REPAINT turns=%u preparation_frames=%u preparation_max_ms=%.3f\n",u13_repaints,r.preparation_frames,r.preparation_max_ms);
        /* fx-uiperf round 2 (D1): no preparation frames on the CPU path; the
         * repaint shares the playback frames, each within the refresh. */
        assert(u13_repaints>=3 && (r.preparation_frames>=3 || (!r.preparation_frames && r.completion_max_ms<=(double)DESK_FRAME_NS/1e6)));
        /* (D1: the end may wait for its last slices, at most DESK_ANIM_EXTEND_NS:
         * repeated frames there are that wait, recorded as extend_ms) */
        assert(record_field(anim_record,"image") && r.playback_frames>=11 &&
               (!r.repeated || (!r.preparation_frames && record_field(anim_record,"extend_ms")*1000000ull<=DESK_ANIM_EXTEND_NS)));
        assert(record_field(anim_time_record,"prep_us")<(DESK_ANIM_NS+DESK_ANIM_EXTEND_NS)/1000u);
        /* D1's target: the click's turn is the preparation, within one
         * refresh plus the replay's synthetic cold click work (u13_prepare_ns) */
        if (!r.preparation_frames) assert(record_field(anim_time_record,"prep_us")*1000ull<=u13_prepare_ns+DESK_FRAME_NS);
        /* fx-uiperf: the click's turn split (click/timing/hold/take/cover/seed) is in the record */
        { const char *split=strstr(anim_time_record," prep_split_us="); unsigned v[6];
          assert(split && sscanf(split," prep_split_us=%u/%u/%u/%u/%u/%u",&v[0],&v[1],&v[2],&v[3],&v[4],&v[5])==6);
          assert((uint64_t)v[1]+v[2]+v[3]+v[4]+v[5]<=record_field(anim_time_record,"prep_us")+1000u); }
        assert(r.preparation_max_ms<=(double)DESK_FRAME_NS/1e6);
    }
    u13_producer=-1;
    row.work_max_ms=r.work_max_ms; row.wait_max_ms=r.wait_max_ms; row.span_ms=r.span_ms;
    /* The directive's target: every frame within a refresh (the desktop's
     * clock measures whole milliseconds on the trial machine: 16 ms is the
     * largest reading inside 16.7 ms), at the refresh rate. */
    row.ok=row.frame_max<=(smooth_trial ? 16000u : DESK_FRAME_NS/1000u) && row.fps>=58 && row.frames>=(c->what==ANIM_SHEET ? 6u : 12u);
    if (u13_replay) {
        uint64_t duration=c->what==ANIM_SHEET ? DESK_ANIM_DIALOG_NS : DESK_ANIM_NS;
        /* fx-uiperf round 2 (lead decision D1, 2026-12-09): on the CPU path a
         * motion plays from its click (no preparation frames) and stages its
         * scene in its playback. The old order hid that staging before the
         * motion, inside prep_us; now the click's turn is the program's own
         * work plus at most one refresh (asserted below), and what staging is
         * left shows as:
         *  - a close or minimise holding the window where it is until what
         *    its first moves uncover is staged (held_frames, extend_ms: on
         *    the screen the old preparation, shorter, so first_move_ms is
         *    earlier than the old order's, see the fx-uiperf report), never
         *    in mid-motion: still no repeated frame once it moves;
         *  - an open or restore waiting at its end for its last slices
         *    (repeated frames there, extend_ms).
         * Both within DESK_ANIM_EXTEND_NS, the wait D1 allows; the playback
         * then lasts its duration plus that wait. Rows with preparation
         * frames (the 3D path) keep the old criteria. */
        int d1=!r.preparation_frames && row.extend*1000000ull<=DESK_ANIM_EXTEND_NS;
        uint64_t wait=d1 ? row.extend*1000000ull : 0;
        int d1_end_wait=d1 && c->what!=ANIM_CLOSE && c->what!=ANIM_MINIMISE && c->what!=ANIM_MINIMISE_DRAG;
        row.ok=row.ok && r.first_ms<=(double)DESK_FRAME_NS/1e6 && r.max_ms<=(double)DESK_FRAME_NS/1e6 &&
            (!row.held || d1) && (!r.repeated || d1_end_wait) && r.playback_frames>=(c->what==ANIM_SHEET ? 6u : 11u) &&
            (r.preparation_frames || record_field(anim_time_record,"prep_us")*1000ull<=u13_prepare_ns+DESK_FRAME_NS) &&
            r.progress_gap_ms<=(double)(DESK_FRAME_NS+1000000ull)/1e6 && r.playback_ms<=(double)(duration+wait)/1e6+2.0*(double)DESK_FRAME_NS/1e6 &&
            r.completion_max_ms<=(double)DESK_FRAME_NS/1e6 && r.sample_gap_ms<=(double)(DESK_FRAME_NS+smooth_turn_ns)/1e6+1.0;
        /* fx-uiperf round 2 (D1): first_move_ms, from the click to the first
         * frame that shows the motion (the screen's first change). */
        printf("CADENCE %s playback_frames=%u repeated=%u empty_turns=%u sample_gap_ms=%.3f progress_gap_ms=%.3f playback_ms=%.3f completion_max_ms=%.3f prep_us=%llu first_move_ms=%.1f\n",
               c->name,r.playback_frames,r.repeated,r.empty_turns,r.sample_gap_ms,r.progress_gap_ms,r.playback_ms,r.completion_max_ms,record_field(anim_time_record,"prep_us"),
               u13_motion.frames && u13_motion.first>=u13_click_ns ? (double)(u13_motion.first-u13_click_ns)/1e6 : -1.0);
        if (u13_browser) assert(strstr(anim_record," gpu=slow") && record_field(anim_record,"image") &&
                                record_field(anim_record,"sprite_px_max") && record_field(anim_record,"ring_px_max") &&
                                record_field(anim_record,"ring_rows")>512);
        if (u13_composed) assert(record_field(anim_time_record,"boost"));
    }
    printf("TABLE animsmooth %s %s frames=%llu fps=%llu frame_max_us=%llu work_max_ms=%.2f wait_max_ms=%.2f span_ms=%.1f extend_ms=%llu "
           "held_frames=%llu cap=%llu commit_us=%llu path=%s prestaged_px=%llu stage_us=%llu target=%s | trial: %s\n",
           c->name,tag,row.frames,row.fps,row.frame_max,row.work_max_ms,row.wait_max_ms,row.span_ms,row.extend,row.held,row.cap,row.commit,
           strstr(anim_record," path=3d") ? "3d" : strstr(anim_record," path=blit") ? "blit" : "cpu",record_field(anim_record,"prestaged_px"),
           record_field(anim_time_record,"stage_us"),row.ok ? "met" : "missed",c->trial);
    d.v3_lease_state=d.v3_lease_composed=0;
    if (u13_composed) {
        d.animation.active=1; d.animation.stats.click_ns=vnow;
        d.v3_lease_state=1; d.v3_lease_composed=1;
        desk_animation_boost(&d); assert(smooth_boosted);
        d.v3_lease_composed=0; desk_animation_boost(&d); assert(!smooth_boosted);
        d.v3_lease_composed=1; vnow+=601000000ull;
        desk_animation_boost(&d); assert(!smooth_boosted);
        d.animation.active=0; d.v3_lease_state=d.v3_lease_composed=0;
        puts("PASS composed boost: competing game excluded, exclusive lease unboosted, 600 ms limit ends renewal");
    }
    u13_sprite_extra_ps=animhw2_replay ? animhw2_sprite_ps : 0;
    teardown();
    return row;
}
/* fx-animsmooth: the 3D calibration taken under load (trial upd12p: rate_ps
 * 31549 against the model's 20237, gpu=start/slow for every large close of
 * the session). The first sample 2.56 times slow; later samples
 * (DESK_GPU_CAL_AGAIN_NS apart) at the engine's rate. Returns the rate after
 * the first sample and after 61 s of idle turns, and the maximised close's
 * record then. */
static void calibration_under_load(uint64_t *first_ps, uint64_t *later_ps, char *record, size_t size)
{
    uint32_t native=batch_native; t23hw_profile_begin(); offscreen_wc=1; anim_close_removes=1;
    desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
    uint32_t *front=gk.front, *tex=gk.tex; memset(&gk,0,sizeof(gk)); gk.front=front; gk.tex=tex;
    gpu_cal_slow=2.56; gpu_cal_slow_left=1;
    setup(1);
    (void)window_new(12,22,400,300,520,DESK_TOPBAR+300,1);
    int win=window_new(10,20,800,600,100,DESK_TOPBAR+20,1); anim_resizable(win);
    d.clients[win].animated=1;
    idle(3000000000ull);
    *first_ps=desk_anim3d_rate_ps(&d);
    /* maximised without a motion (Effects' switch), then the user works 61 s */
    struct appearance saved=desk_appearance; int saved_active=desk_appearance_active;
    ap_default(&desk_appearance,5); desk_appearance.effects|=AP_NO_WINDOW_ANIMATION; desk_appearance_active=1;
    d.now_ns=vnow; desk_zoom(&d,win); assert(d.clients[win].zoomed);
    desk_appearance=saved; desk_appearance_active=saved_active;
    for (unsigned k=0;k<61;k++) idle(1000000000ull);
    *later_ps=desk_anim3d_rate_ps(&d);
    (void)animation_run(win,ANIM_CLOSE,-1);
    snprintf(record,size,"%s",anim_record);
    teardown();
    gpu_cal_slow=1.0; gpu_cal_slow_left=0;
    desk_anim3d_reset(); desk_gpu_backend_override=NULL;
    anim_close_removes=0; offscreen_wc=0; t23hw_profile_end(native);
}
static int animsmooth(const char *tag, int strict)
{
    uint32_t native=batch_native; t23hw_profile_begin(); offscreen_wc=1; anim_close_removes=1;
    desk_anim3d_reset(); desk_gpu_backend_override=NULL;
    int missed=0;
    const char *only=getenv("SMOOTH_CASE");
    for (unsigned i=0;i<sizeof(smooth_cases)/sizeof(smooth_cases[0]);i++) {
        if (only && !strstr(smooth_cases[i].name,only)) continue;
        struct smooth_row r=smooth_run(&smooth_cases[i],tag);
        if (!r.ok) { missed++; if (strict) fprintf(stderr,"fx-animsmooth: %s %s misses a frame a refresh: %s",smooth_cases[i].name,tag,anim_record); }
    }
    if (!only) {
        /* fx-animsmooth: an open whose program paints new pixels in the open's
         * own turn and again during the motion (every frame checked against the
         * software scene: the image taken at the open must not stay on the screen
         * where the window changed) */
        anim_open_paints=1;
        struct smooth_row r=smooth_run(&smooth_cases[0],"paints");
        struct smooth_row f=smooth_run(&smooth_cases[2],"paints");
        anim_open_paints=0;
        if (!r.ok || !f.ok) missed++;
    }
    anim_close_removes=0; offscreen_wc=0; t23hw_profile_end(native);
    return missed;
}

/* fx-u13anim: the self-test's window-size classes, including Control Panel
 * (control.h), Task Manager (view.h), System Configuration and Welcome
 * (accessories headers), the Files frame and a maximised window. This uses
 * the same production compositor and pixel oracle as every animation above.
 * RGB565 scanout is charged at two bytes/pixel; engine/offscreen traffic
 * keeps the older 32-bit price as a conservative bound. */
static int u13anim(void)
{
    static const struct smooth_case cases[]={
        {"control-open",560,436,ANIM_OPEN,0,"Control Panel"},
        {"control-close",560,436,ANIM_CLOSE,0,"Control Panel"},
        {"tasks-open",560,420,ANIM_OPEN,0,"Task Manager"},
        {"tasks-close",560,420,ANIM_CLOSE,0,"Task Manager"},
        {"msconfig-open",600,410,ANIM_OPEN,0,"System Configuration"},
        {"msconfig-close",600,410,ANIM_CLOSE,0,"System Configuration"},
        {"welcome-open",600,400,ANIM_OPEN,0,"Welcome"},
        {"welcome-close",600,400,ANIM_CLOSE,0,"Welcome"},
        {"calculator-open",440,300,ANIM_OPEN,0,"Calculator"},
        {"calculator-close",440,300,ANIM_CLOSE,0,"Calculator"},
        {"files-open",760,520,ANIM_OPEN,0,"Files"},
        {"files-close",760,520,ANIM_CLOSE,0,"Files"},
        {"large-open",800,600,ANIM_OPEN,0,"large accessory/browser"},
        {"large-close",800,600,ANIM_CLOSE,0,"large accessory/browser"},
        {"maximised-open",1018,685,ANIM_OPEN,0,"maximised browser/DOS"},
        {"maximised-close",1018,685,ANIM_CLOSE,0,"maximised browser/DOS"},
        /* Trial shots: 816x717 outer, 806x707 frame, 800x680 content;
         * normal window, no maximised residency, measured GPU rejection. */
        {"browser-netsurf-close",800,680,ANIM_CLOSE,0,"browser.netsurf: slow GPU, normal window"},
        {"browser-local-page-close",800,680,ANIM_CLOSE,0,"browser.local_page: slow GPU, normal window"},
        {"repainting-files-open",760,520,ANIM_OPEN,0,"sustained outside repaint during preparation"},
        {"composed-files-open",760,520,ANIM_OPEN,0,"held CDS mode, competing game"},
        {"sheet-open",442,299,ANIM_SHEET,1,"owned dialog"},
    };
    uint32_t native=batch_native; t23hw_profile_begin(); offscreen_wc=1; anim_close_removes=1;
    u13_replay=1; u13_prepare_ns=animhw2_replay ? 0 : 72000000ull;
    smooth_boost=1; smooth_turn_ns=1500000ull;
    intf_period=15000000ull; intf_burst=1500000ull;
    peer_period=20000000ull; peer_burst=10000000ull;
    int missed=0; unsigned tested=0, exact_expected=0;
    const char *only=getenv("U13_CASE");
    for (unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        if (only && !strstr(cases[i].name,only)) continue;
        tested++;
        if (animhw2_replay) u13_sprite_extra_ps=animhw2_sprite_ps;
        u13_repaint=strstr(cases[i].name,"repainting-")!=NULL; u13_repaints=0;
        u13_browser=strstr(cases[i].name,"browser-")!=NULL;
        u13_composed=strstr(cases[i].name,"composed-")!=NULL;
        gpu_fill_ps=u13_browser ? 22272.0 : 7000.0;
        if (cases[i].w==1018 && cases[i].what==ANIM_OPEN) exact_expected=1;
        /* Also qualify a later calibrated GPU on the recorded 32-bit mode.
         * Its cold close must reserve the CPU work or keep the 2D ring. */
        desk_anim3d_reset(); desk_gpu_backend_override=cases[i].w==1018 || u13_browser ? &fake_gpu : NULL;
        struct smooth_row r=smooth_run(&cases[i],animhw2_replay ? "animhw2-32bpp-poll-ms" : "u13anim-16bpp-poll-ms");
        if (!r.ok && !u13_prep_only) missed++;
        if (cases[i].what==ANIM_CLOSE) {
            desk_anim3d_reset();
            u13_cold=1;
            r=smooth_run(&cases[i],"u13anim-cold-close");
            if (animhw2_replay && cases[i].w==1018) {
                /* Retained textures may now wait for background staging,
                 * then move on the GPU. Keep the same cold damage, format,
                 * completed-pixel oracle and every timing gate. */
                assert(record_field(anim_record,"image"));
                assert((strstr(anim_record," path=blit") && strstr(anim_record," gpu=slow")) ||
                       (strstr(anim_record," path=3d") && record_field(anim_record,"gpu_frames")));
            }
            if (!r.ok) missed++;
            u13_cold=0;
        }
    }
    assert(tested);
    if (!only) assert(u13_queued); /* at least one capped image transferred in frame slices */
    if (exact_expected) assert(u13_exact_queued);
    smooth_turn_ns=intf_period=intf_burst=peer_period=peer_burst=0;
    gpu_fill_ps=7000.0; u13_browser=u13_composed=u13_repaint=0;
    desk_anim3d_reset(); desk_gpu_backend_override=NULL;
    u13_replay=0; u13_prepare_ns=0; anim_close_removes=0;
    offscreen_wc=0; t23hw_profile_end(native);
    return missed;
}

/* An openly synthetic diagnostic. Inputs never contain fps/frame maxima:
 * they are compared by Python after this unmodified production path runs.
 * Unknown application content and scheduling traces stay unknown. */
static void animhw2_check(void)
{
    animhw2_replay=animhw2_diagnostic=u13_replay=1;
    offscreen_wc=1; anim_close_removes=1; u13_prepare_ns=0;
    unsigned w=0,h=0,close=0;
    const char *spec=getenv("ANIMHW2_SIZE");
    assert(spec && sscanf(spec,"%u,%u,%u",&w,&h,&close)==3 && w && h && close<=1);
    if (getenv("ANIMHW2_PRODUCER_US")) diagnostic_producer_ns=strtoull(getenv("ANIMHW2_PRODUCER_US"),NULL,10)*1000u;
    if (getenv("ANIMHW2_PRESENT_US")) injected_present_ns=strtoull(getenv("ANIMHW2_PRESENT_US"),NULL,10)*1000u;
    struct smooth_case c={"diagnostic",w,h,close ? ANIM_CLOSE : ANIM_OPEN,0,"content=synthetic geometry=source-default"};
    uint32_t native=batch_native; t23hw_profile_begin();
    u13_sprite_extra_ps=animhw2_sprite_ps;
    smooth_boost=1; smooth_turn_ns=1500000ull;
    intf_period=15000000ull; intf_burst=1500000ull;
    peer_period=20000000ull; peer_burst=10000000ull;
    desk_anim3d_reset(); desk_gpu_backend_override=NULL; /* boot-113 gpu=off/uncalibrated */
    struct smooth_row r=smooth_run(&c,"animhw2-diagnostic");
    printf("DIAGNOSTIC w=%u h=%u close=%u frames=%llu fps=%llu frame_max_us=%llu "
           "first_damage_us=%llu first_publish_us=%llu prepare_work_us=%llu source_px=%llu "
           "image=%llu area=%s refresh=%s\n",w,h,close,r.frames,r.fps,r.frame_max,
           (unsigned long long)r.first_damage_us,(unsigned long long)r.first_publish_us,
           (unsigned long long)r.prepare_work_us,(unsigned long long)r.source_px,
           record_field(anim_record,"image"),r.fps<50 ? "F" : r.frame_max>=20000 ? "T" : r.frames<11 ? "N" : "pass",
           r.ok ? "pass" : "fail");
    t23hw_profile_end(native);
}

/* Explicit finish/arrange must also drain a partly prepared GPU image,
 * without relying on a later animation heartbeat to release its ownership. */
static void u13anim_finish_preparation(void)
{
    for (unsigned loading=0;loading<2;loading++) {
        desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
        setup(1); d.time_ns=smooth_clock; d.frame_boost=smooth_frame_boost;
        int win=window_new(10,20,1018,685,3,DESK_TOPBAR,1); anim_resizable(win);
        int active=desk_appearance_active; unsigned effects=desk_appearance.effects;
        desk_appearance_active=1; desk_appearance.effects|=AP_NO_WINDOW_ANIMATION;
        d.now_ns=vnow; desk_zoom(&d,win);
        desk_appearance_active=active; desk_appearance.effects=effects;
        d.clients[win].animated=1; idle(3000000000ull);
        unsigned closes=gk.closes;
        d.now_ns=vnow; desk_animate_open(&d,win);
        assert(d.animation.hold.preparing && desk_anim3d_preparing(&d) && gk.open);
        for (unsigned step=0;loading && !gk.inflight;step++) {
            assert(step<8);
            vnow=desk_frame_time(&d,vnow)>vnow ? desk_frame_time(&d,vnow) : vnow+DESK_FRAME_NS;
            d.now_ns=vnow; desk_animation_tick(&d); (void)timed();
            assert(d.animation.hold.preparing);
        }
        if (loading) assert(gk.loads && gk.inflight && desk_arrange(&d,DESK_ARRANGE_CASCADE)>0);
        else desk_animation_finish(&d);
        assert(!d.animation.active && !d.animation.hold.active && !d.animation.hold.preparing);
        assert(!d.animation.sprite.img && !gk.open && !gk.pending_copy.w && gk.closes>closes);
        idle(300000000ull); check("explicit finish of GPU preparation"); teardown();
    }
    puts("PASS fx-u13anim explicit finish/arrange: pending and partially loaded GPU preparation drained synchronously");
}
/* Submission and scanout completion are deliberately separate. Exercise
 * the exact-image commit with a delayed fence, a failed/interrupted fence,
 * revocation before completion, and another motion replacing it. */
static void u13anim_fences(void)
{
    unsigned recovery_missed=0;
    const int errors[]={0,-EIO,-EINTR,-EACCES,0};
    uint32_t native=batch_native; t23hw_profile_begin(); offscreen_wc=1;
    u13_replay=1; smooth_boost=1; anim_close_removes=1;
    u13anim_finish_preparation();
    gpu_extra_delay_ns=500000ull;
    unsigned modes=getenv("U13_LATE_DAMAGE") ? 1u : 5u;
    for (unsigned mode=0;mode<modes;mode++) {
        desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
        setup(1); d.time_ns=smooth_clock; d.frame_boost=smooth_frame_boost;
        int win=window_new(10,20,1018,685,3,DESK_TOPBAR,1);
        anim_resizable(win);
        int active=desk_appearance_active; unsigned effects=desk_appearance.effects;
        desk_appearance_active=1; desk_appearance.effects|=AP_NO_WINDOW_ANIMATION;
        d.now_ns=vnow; desk_zoom(&d,win); assert(d.clients[win].zoomed);
        desk_appearance_active=active; desk_appearance.effects=effects;
        d.clients[win].animated=1; idle(3000000000ull);
        unsigned queued=u13_exact_queued, published=gk.published_exact, discarded=gk.discarded;
        u13_fence_error=errors[mode]; u13_interrupt=mode==4;
        u13_late_damage=!mode && getenv("U13_LATE_DAMAGE");
        struct anim_result r=animation_run(win,ANIM_OPEN,-1);
        assert(u13_exact_queued>queued && !gk.pending_copy.w);
        if (mode==3) assert(gk.discarded==discarded+1 && gk.published_exact==published);
        else if (!mode && getenv("U13_LATE_DAMAGE")) {
            assert(u13_exact_queued==queued+2 && gk.published_exact==published+2);
        }
        else assert(gk.published_exact==published+1);
        if (!mode) assert(r.completion_max_ms<=(double)DESK_FRAME_NS/1e6);
        else if (r.completion_max_ms>(double)DESK_FRAME_NS/1e6) recovery_missed++;
        if (mode==4) assert(!u13_interrupt);
        assert(!u13_late_damage);
        printf("FENCE mode=%u error=%d queued_exact=%u published_exact=%u discarded=%u completion_max_ms=%.3f hold=%d\n",
               mode,errors[mode],u13_exact_queued-queued,gk.published_exact-published,gk.discarded-discarded,
               r.completion_max_ms,d.animation.hold.active);
        u13_fence_error=0; teardown();
    }
    gpu_extra_delay_ns=0; u13_replay=0; anim_close_removes=0;
    desk_anim3d_reset(); desk_gpu_backend_override=NULL;
    offscreen_wc=0; t23hw_profile_end(native);
    printf("RECOVERY timing_misses=%u budget_us=%llu\n",recovery_missed,(unsigned long long)(DESK_FRAME_NS/1000u));
    if (getenv("U13_RECOVERY_GATE")) assert(!recovery_missed);
    puts("PASS fx-u13anim completion ordering: delayed, error, interrupted fence, ownership loss, replacement motion");
}

/* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 5): maximising a
 * window whose old frame covers the maximised frame's top-left corner: a
 * surface already the maximised content's size (1018x685: the frame does not
 * change; round 5 takes the CPU path for a motion that grows nothing), and
 * a smaller window placed at the work area's origin (900x600: it grows to
 * the right and down through the 3D engine). Round 4: the image's rounded
 * top corners were blended over the old screen, which already held the
 * window's own corner blend there, so the exact last frame left a darker
 * pixel at 1,24 (got 7c8b98, expected 9facb6). Every frame is checked
 * against the software scene (animation_run, check). 0: as the scene. */
/* fs_noanim (declared above anim3d_hw): the same maximise with window
 * animations off from the start. */
static int full_surface_case(int placed, int motion3d, unsigned w, unsigned h, const char *row)
{
    desk_anim3d_reset(); desk_gpu_backend_override=motion3d ? &fake_gpu : NULL;
    vram_rows=3791;
    int noanim=fs_noanim || getenv("FS_NOANIM")!=NULL, was_active=desk_appearance_active; unsigned was_effects=desk_appearance.effects;
    if (noanim) { desk_appearance_active=1; desk_appearance.effects|=AP_NO_WINDOW_ANIMATION; }
    setup(1);
    struct desk_box work=desk_work_area(&d);
    int win=window_new(10,20,w,h,placed ? work.x : 100,placed ? work.y : DESK_TOPBAR+20,1); anim_resizable(win);
    idle(3000000000ull); check("corner: before");
    if (noanim) {
        /* the maximise without a motion (window animations off from the start) */
        d.now_ns=vnow; desk_focus(&d,win); desk_zoom(&d,win);
        idle(1000000000ull); check("corner: maximised without a motion");
        int bad=!d.clients[win].zoomed;
        teardown(); vram_rows=2048; desk_gpu_backend_override=NULL; desk_anim3d_reset();
        desk_appearance_active=was_active; desk_appearance.effects=was_effects;
        return bad;
    }
    struct anim_result r=animation_run(win,ANIM_MAXIMISE,-1);
    idle(1000000000ull); check("corner: maximised");
    int bad=!d.clients[win].zoomed;
    if (row) {
        anim3d_row(row,&r);
        /* a window that grows: through the 3D engine; one that does not: the CPU path */
        int grows=w!=1018u || h!=685u;
        if (motion3d && (grows ? !strstr(anim_record," path=3d") : strstr(anim_record," path=3d")!=NULL)) bad=1;
    }
    teardown(); vram_rows=2048; desk_gpu_backend_override=NULL; desk_anim3d_reset();
    return bad;
}
/* ---- fx-picfreeze round 3: a refused engine never freezes the screen ----
 * upd12q (T23 boot 70, legacy/local/physical/upd12q): three stalls in a few
 * minutes while the owner opened Files and dragged windows, the third beside
 * a GL demo's 3D claim. Each logged `desktop: present failed (errno=9)` and
 * `display-watchdog error=9 display=0 output=0 action=reset` 3 s later, with
 * no `present-recover`: no present was refused. The frames failed in the
 * engine path, whose requests answer -errno and leave errno alone (9 was an
 * earlier call's); engine_failed's recovery frame took the same batch path
 * again, refused again, until the watchdog's reset (upd12o/upd12p, before
 * the watchdog: frozen for good). The kernel model refuses
 *   1. every batch with EINVAL (a validation refusal, a hard error),
 *   2. every request but QUERY and every batch with EBUSY (fbdev
 *      accel_inflight: another process's 3D claim holds the engine),
 * while a photographic window is dragged and a text window repaints; errno
 * holds EBADF before every frame. Checked: never two refused frames in a
 * row, a completed frame within two refreshes of a refusal (not 3 s),
 * every completed frame's scanout equals the software scene, the refused
 * frame's error is the refusal's (EINVAL/EBUSY, not 9), no engine request
 * inside the quiet window, and the engine serves again once it can.
 * PICFREEZE_BEFORE: built against the compositor before this round, the
 * same run reproduces the stall (every frame refused). */
#ifdef PICFREEZE_BEFORE
#define DESK_ENGINE_QUIET_MAX_NS 4000000000ull   /* the same idle time after the refusals */
#endif
struct refused_run { unsigned frames, failed, worst_run, completed; uint64_t first_ns, recovered_ns, quiet_calls; int error; };
static struct refused_run refused_drag(int win, int txt, uint32_t *tp, uint64_t ns, int drag)
{
    struct refused_run r={0}; unsigned run=0;
    uint64_t end=vnow+ns, next_input=vnow;
    int dx=8, dy=6; unsigned step=0;
    d.drag=drag ? win : -1;
    while (vnow<end) {
        d.now_ns=vnow;
        if (vnow>=next_input) {
            struct desk_box f=d.clients[win].frame;
            if (f.x+dx<0 || f.x+f.w+dx>(int)d.width) dx=-dx;
            if (f.y+dy<DESK_TOPBAR || f.y+f.h+dy>(int)d.height-DESK_TASKBAR_H) dy=-dy;
            if (drag) desk_move(&d,win,f.x+dx,f.y+dy);
            if (!(++step%3)) {   /* the other window repaints a word (batched MONO/WRITE records) */
                for (unsigned y=60;y<70;y++) for (unsigned x=10;x<40;x++) tp[y*180+x]=((x+y+step/3)%3) ? 0xffffffu : 0xc00000u;
                client_damage(txt,(struct desk_box){10,60,30,10});
                if (getenv("PICFREEZE_DEBUG")) fprintf(stderr,"step=%u damage=%u due=%d next=%llu now=%llu quiet=%d\n",step,d.damage.count,
                    desk_frame_due(&d,vnow),(unsigned long long)desk_frame_time(&d,vnow),(unsigned long long)vnow,d.restore_cpu_frame);
            }
            next_input+=10000000ull;
        }
        if (desk_frame_due(&d,vnow)) {
            uint64_t calls=refused_calls+bk.batches+k.engine_ops;
#ifndef PICFREEZE_BEFORE
            int quiet=d.engine_quiet_ns && vnow<d.engine_quiet_ns;
#else
            int quiet=0;
#endif
            errno=EBADF;   /* upd12q: the errno an earlier, unrelated call left */
            int e=desk_redraw(&d), error=errno;
            r.frames++;
            if (quiet) r.quiet_calls+=refused_calls+bk.batches+k.engine_ops-calls;
            if (e) {
                r.failed++; r.error=error;
                if (++run>r.worst_run) r.worst_run=run;
                if (!r.first_ns) r.first_ns=vnow;
            } else {
                run=0; r.completed++;
                if (r.first_ns && !r.recovered_ns) r.recovered_ns=vnow;
                check("refused engine frame");
            }
        }
        vnow+=1000000ull;
    }
    d.drag=-1;
    return r;
}
static void picfreeze_refused(void)
{
    /* 3: batches refused at admission (EBUSY) while only the text window
     * repaints: its box goes to the screen by the CPU in the same frame.
     * 4: every batch answers EAGAIN, as the executor does for a record the
     * driver refuses natively over the unmapped video target (batch.c
     * display_batch_execute): the first refusal resets the caches (upd13c). */
    /* 5 (fx-gldemo2 merge): the claim already held when each frame began
     * (probe): OFFSCREEN says so, every frame is a CPU frame from the start,
     * no drawing request is refused and no frame fails (no engine-recover).
     * Case 2 is the same claim taken after the frame's queries. */
    static const struct { int batches, engine, drag, failed, resets, probe; const char *name; } cases[]={
        {-EINVAL,0,1,1,1,0,"einval-batches"},{-EBUSY,-EBUSY,1,1,0,0,"ebusy-claim"},{-EBUSY,0,0,0,0,0,"ebusy-batches-repaint"},
        {-EAGAIN,0,1,-1,1,0,"eagain-batches"},{-EBUSY,-EBUSY,1,0,0,1,"ebusy-claim-held"}};
    for (unsigned c=0;c<sizeof(cases)/sizeof(cases[0]);c++) {
        batch_on=1; setup(1); desk_accel_flip_mode=1;
        int win=window_new(10,20,640,480,40,DESK_TOPBAR+10,1);
        int txt=window_new(11,21,180,200,826,DESK_TOPBAR+300,0);
        uint32_t *tp=(uint32_t *)d.clients[txt].pixels;
        idle(3000000000ull); check("refused setup");
        for (unsigned y=60;y<70;y++) for (unsigned x=10;x<40;x++) tp[y*180+x]=0xc00000u;
        client_damage(txt,(struct desk_box){10,60,30,10});
        idle(100000000ull); check("refused setup word");
        assert(bk.batches>0);   /* the batch path is in use */
        refuse_batches=cases[c].batches; refuse_engine=cases[c].engine; refuse_probe=cases[c].probe; refused_calls=0;
        uint64_t begin=vnow;
        struct refused_run r=refused_drag(win,txt,tp,1500000000ull,cases[c].drag);
        uint64_t refused=refused_calls;
        double recovered_ms=r.recovered_ns ? (double)(r.recovered_ns-r.first_ns)/1e6 : -1.0;
#ifndef PICFREEZE_BEFORE
        printf("TABLE picfreeze-refused %s frames=%u failed=%u completed=%u worst_run=%u first_refused_ms=%.1f recovered_ms=%.1f error=%d "
               "refused_calls=%llu quiet_calls=%llu recovered=%u resets=%u streak=%u\n",cases[c].name,r.frames,r.failed,r.completed,r.worst_run,
               r.first_ns ? (double)(r.first_ns-begin)/1e6 : -1.0,recovered_ms,r.error,(unsigned long long)refused,
               (unsigned long long)r.quiet_calls,d.engine_recovered,d.engine_resets,d.engine_streak);
        assert(!r.quiet_calls);   /* nothing asked of the engine inside the quiet window */
        if (cases[c].probe) {
            /* fx-gldemo2: seen before drawing: no request refused, no recovery,
             * the frames are CPU frames (engine_busy) and complete. */
            assert(!refused && !r.failed && !d.engine_recovered && d.engine_busy && r.completed==r.frames);
        } else assert(d.engine_recovered>=1 && refused);
        /* Never two refused frames in a row, the next frame completes; a
         * refused frame carries the refusal's own error, never errno 9. */
        assert(r.completed>r.frames/2 && r.worst_run<=1 && r.frames>=10);
        if (r.failed) assert(r.recovered_ns && r.recovered_ns-r.first_ns<=2u*REFRESH_NS+2000000ull && r.error==-cases[c].batches);
        if (cases[c].failed>=0) assert(cases[c].failed ? r.failed>=1 : !r.failed);   /* 3: the box went by the CPU in its own frame */
        /* EINVAL and EAGAIN (upd13c: at the first): the watchdog's reset, at once;
         * EBUSY: the engine is someone else's for now, nothing to reset. */
        assert(cases[c].resets ? d.engine_resets>=1 : !d.engine_resets);
#else
        printf("TABLE picfreeze-refused-before %s frames=%u failed=%u completed=%u worst_run=%u first_refused_ms=%.1f recovered_ms=%.1f error=%d refused_calls=%llu\n",
               cases[c].name,r.frames,r.failed,r.completed,r.worst_run,r.first_ns ? (double)(r.first_ns-begin)/1e6 : -1.0,recovered_ms,r.error,
               (unsigned long long)refused);
        if (cases[c].drag) assert(r.worst_run>=r.frames-2 && !r.recovered_ns);   /* the stall: every frame refused, none recovered */
        else assert(r.failed>=r.frames/2);   /* every repaint refused and retried */
#endif
        /* The engine serves again: after the quiet window it is used. */
        refuse_batches=refuse_engine=refuse_probe=0;
#ifdef PICFREEZE_BEFORE
        {   /* how long the code before needs once the engine serves again */
            unsigned failed=0, frames=0; uint64_t first_ok=0, from=vnow;
            for (uint64_t end=vnow+2000000000ull;vnow<end;vnow+=1000000ull) {
                d.now_ns=vnow;
                if (!desk_frame_due(&d,vnow)) continue;
                frames++;
                if (desk_redraw(&d)) failed++; else if (!first_ok) first_ok=vnow;
            }
            printf("TABLE picfreeze-refused-before %s served-again frames=%u failed=%u first_completed_ms=%.1f\n",cases[c].name,frames,failed,
                   first_ok ? (double)(first_ok-from)/1e6 : -1.0);
            teardown(); batch_on=0;
            continue;   /* the checks below assume a desktop that recovers */
        }
#endif
        idle(DESK_ENGINE_QUIET_MAX_NS+1000000000ull);
        uint64_t batches=bk.batches;
        for (unsigned y=60;y<70;y++) for (unsigned x=10;x<40;x++) tp[y*180+x]=0x0000c0u;
        client_damage(txt,(struct desk_box){10,60,30,10});
        idle(100000000ull);
        assert(bk.batches>batches);
#ifndef PICFREEZE_BEFORE
        assert(!d.engine_streak && !d.engine_quiet_ns);
#endif
        check("refused served again");
        teardown(); batch_on=0;
    }
#ifdef PICFREEZE_BEFORE
    puts("BEFORE fx-picfreeze refused engine: every frame refused while the engine refuses, reported as the stale errno 9; a refused repaint stays refused after the engine serves again");
    return;
#endif
    puts("PASS fx-picfreeze refused engine: batches refused with EINVAL or EAGAIN, or the engine held by a 3D claim (EBUSY), cost at most one frame (none for a refused repaint batch), the next is a CPU frame equal to the scene, the record names the refusal (not errno 9), EINVAL and EAGAIN reset the engine state at once, the engine is used again after the quiet window; a claim already held when the frame begins (fx-gldemo2) costs no frame and no refusal");
}
/* upd13c (owner 2026-12-02 10:53 "il trascinamento delle finestre non è più fluido"; trial machine boot 106):
 * after a 3D game the driver refused only the batches that copy from the cached rows (EAGAIN), every other
 * frame was served, so the run of refusals never reached three in a row (engine_streak back to 0 at each
 * served frame) and the caches were never learnt again: 25 refusals, every drag a CPU frame (1.2-1.7 MB of
 * LFB stores a frame, 17-30 fps). An EAGAIN batch is a stale cache (batch.c: epoch, generation or a replay
 * over the unmapped video target), never a moment's refusal: the caches are learnt again at the first one. */
static void cached_rows_refused(void)
{
    batch_on=1; setup(1); desk_accel_flip_mode=1;
    int win=window_new(10,20,640,480,40,DESK_TOPBAR+10,1);
    int txt=window_new(11,21,180,200,826,DESK_TOPBAR+300,0);
    uint32_t *tp=(uint32_t *)d.clients[txt].pixels;
    idle(3000000000ull); check("cached setup");
    refuse_cached=1; refuse_cached_resets=d.engine_resets; refused_calls=0;
    uint64_t engine_px=k.engine_px;
    struct refused_run r=refused_drag(win,txt,tp,1500000000ull,1);
    refuse_cached=0;
    printf("TABLE cached-rows-refused frames=%u failed=%u completed=%u worst_run=%u refused_calls=%llu recovered=%u resets=%u streak=%u engine_px=%llu\n",
           r.frames,r.failed,r.completed,r.worst_run,(unsigned long long)refused_calls,d.engine_recovered,d.engine_resets,d.engine_streak,
           (unsigned long long)(k.engine_px-engine_px));
#ifndef PICFREEZE_BEFORE
    /* The first refusal learns the caches again: one refusal, one reset, then the engine moves the window. */
    /* Here every frame of the drag writes the cached rows, so the code before reached three refusals in a row
     * (refused_calls=3); on the trial machine served frames came between them and it never did. */
    assert(refused_calls==1 && d.engine_resets==refuse_cached_resets+1);
    assert(r.completed>=r.frames-2 && k.engine_px>engine_px);
    check("cached rows served again");
    puts("PASS upd13c cached rows refused after a 3D game: the first EAGAIN batch learns the caches again (one reset), the drag goes on with the engine");
#else
    puts("BEFORE upd13c cached rows refused after a 3D game: EAGAIN batches interleaved with served frames never reset the caches");
#endif
    teardown(); batch_on=0;
}
/* AWL replay prices the captured operation counters with the SAME cost
 * function as the existing host model. Recorded waits stay a separate
 * observed input; they are not fitted into a predicted production fix. */
#ifndef ANIMHW2_PARENT
static void trace_arm_wait(void)
{
    assert(!desk_trace_prepare());   /* desktop start (desktop.c) */
    assert(!desk_trace_arm(&d,1));
    for (unsigned ready=0;!desk_trace_ready(&d);ready++) {
        assert(ready<5000); desk_trace_idle(&d);
        struct timespec nap={0,1000000}; nanosleep(&nap,NULL);
    }
}
static void trace_flush_wait(void)
{
    for (unsigned i=0;d.workload_trace;i++) {
        assert(i<5000);
        desk_trace_idle(&d);
        struct timespec nap={0,1000000}; nanosleep(&nap,NULL);
    }
}
static void trace_gpu_residency(void)
{
    uint32_t native=batch_native; t23hw_profile_begin(); offscreen_wc=1;
    for (unsigned warm=0;warm<2;warm++) {
        desk_anim3d_reset(); desk_gpu_backend_override=&fake_gpu;
        setup(1); d.time_ns=smooth_clock;
        int win=window_new(10,20,1018,685,3,DESK_TOPBAR,0); anim_resizable(win);
        snprintf(d.sh.profile.documents,sizeof(d.sh.profile.documents),"%s/%u",getenv("ANIMHW2_TRACE_DIR"),warm);
        idle(200000000ull);
        if (!warm) trace_arm_wait();
        int active=desk_appearance_active; unsigned effects=desk_appearance.effects;
        desk_appearance_active=1; desk_appearance.effects|=AP_NO_WINDOW_ANIMATION;
        d.now_ns=vnow; desk_zoom(&d,win);
        desk_appearance_active=active; desk_appearance.effects=effects;
        d.clients[win].animated=1;
        idle(3000000000ull);
        assert(gk.open && gk.strips && gk.loads);
        if (warm) trace_arm_wait();
        (void)animation_run(win,ANIM_CLOSE,-1);
        trace_flush_wait(); teardown();
    }
    desk_anim3d_reset(); desk_gpu_backend_override=NULL;
    offscreen_wc=0; t23hw_profile_end(native);
    puts("PASS GPU warm operations and pre-existing residency captured");
}
#endif
static void trace_workload_cost(void)
{
    uint32_t native=batch_native; t23hw_profile_begin();
    animhw2_replay=1; u13_sprite_extra_ps=animhw2_sprite_ps;
    unsigned long long v[16];
    for (;;) {
        int n=scanf("%llu",&v[0]);
        if (n==EOF) break;
        assert(n==1);
        for (unsigned i=1;i<16;i++) assert(scanf("%llu",&v[i])==1);
        memset(&k,0,sizeof(k)); memset(&t0,0,sizeof(t0)); memset(&f0,0,sizeof(f0));
        memset(&d.frame_stats,0,sizeof(d.frame_stats));
        struct desk_frame_stats *f=&d.frame_stats;
        f->scene_px=v[0]; f->lfb_bytes=v[1]; f->copy_bytes=v[2]; f->compare_px=v[3];
        k.replay_bytes=v[4]; d.animation.sprite.px=v[5]; u13_sprite_px0=0;
        reduced_outputs=v[6]; reduced_outputs0=0;
        k.entries=v[7]; k.engine_ops=v[8]; k.engine_px=v[9];
        k.write_px=v[10]; k.write_bands=v[11]; k.records=v[12];
        k.wc_px=v[14]; k.wc_bands=v[15];
        d.animation.sprite.slide=(int)v[13]; d.animation.sprite.alpha=256;
        printf("%.0f\n",frame_cost_ns());
    }
    t23hw_profile_end(native);
}
/* fx-animhw2 round 11 (F1, the eighth ship review's `scroll` probe): what an
 * ordinary frame teaches the completion rate when it carries most of its
 * damage instead of composing it. T23 price list (compose 43.2 ns, engine
 * 13 ns a pixel): window A (800x600) scrolls by 16 rows with the engine (a
 * hinted scroll: 12,800 px composed, 467,200 carried) `scrolls` times, then
 * window B (700x500), shown at once, closes: what it uncovers is owed
 * (client.c desk_animate_close) and paid in slices. Round 10 counted a
 * scroll frame's whole damage as composed, learnt 39 ns a pixel where
 * composition costs 70 and gave the debt's first share 242,556 px:
 * 17,053 us, over the refresh. The scroll frames teach nothing, and every
 * debt frame stays within the lane's budget (13/16 of the refresh)
 * whatever came before it. */
#ifndef ANIMHW2_PARENT   /* the frozen parent (test_animhw2.py) has no completion rate */
static void round11_scroll(void)
{
    static const struct { unsigned full, scrolls, rows; } cases[]={{0,0,16},{1,0,16},{0,10,16},{1,10,16},{0,1,16},{0,10,32}};
    uint32_t native=batch_native; unsigned failed=0;
    t23_profile_begin();
    for (unsigned q=0;q<sizeof(cases)/sizeof(cases[0]);q++) {
        setup(1);
        int a=window_new(10,20,800,600,100,DESK_TOPBAR+20,1);
        for (unsigned t=0;t<120;t++) { d.now_ns=vnow; if (d.damage.count || d.present_damage.count || d.animation.active || d.animation.hold.active || d.completion_slicing) (void)timed(); vnow+=REFRESH_NS; }
        int b=window_new(12,22,700,500,300,DESK_TOPBAR+150,1);
        client_damage(b,(struct desk_box){0,0,700,500});
        for (unsigned t=0;t<120;t++) { d.now_ns=vnow; if (d.damage.count || d.present_damage.count || d.animation.active || d.animation.hold.active || d.completion_slicing) (void)timed(); vnow+=REFRESH_NS; }
        desk_focus(&d,a);
        for (unsigned t=0;t<60;t++) { d.now_ns=vnow; if (d.damage.count || d.present_damage.count || d.animation.active || d.animation.hold.active || d.completion_slicing) (void)timed(); vnow+=REFRESH_NS; }
        uint32_t *p=(uint32_t *)d.clients[a].pixels;
        if (cases[q].full) {
            photo(p,800,600,777u); client_damage(a,(struct desk_box){0,0,800,600});
            d.now_ns=vnow; desk_animation_tick(&d); (void)timed(); vnow+=REFRESH_NS;
        }
        uint64_t hinted=d.stats.scroll_hinted, kept_ns=d.completion_ns, kept_px=d.completion_px;
        static uint32_t fresh[800*32];
        unsigned rows=cases[q].rows;
        for (unsigned f=0;f<cases[q].scrolls;f++) {
            memmove(p,p+rows*800,(size_t)(600-rows)*800*4);
            photo(fresh,800,rows,1000u+f); memcpy(p+(600-rows)*800,fresh,(size_t)800*rows*4);
            client_scroll(a,(struct desk_box){0,0,800,(int)(600-rows)},0,-(int)rows); client_damage(a,(struct desk_box){0,(int)(600-rows),800,(int)rows});
            d.now_ns=vnow; desk_animation_tick(&d); (void)timed(); vnow+=REFRESH_NS;
        }
        assert(d.stats.scroll_hinted-hinted==cases[q].scrolls);   /* every scroll went by the engine's copy */
        /* A frame that carried its damage taught nothing (compositor.c redraw_frame: completion_carried). */
        if (d.completion_ns!=kept_ns || d.completion_px!=kept_px) {
            failed++;
            fprintf(stderr,"round11 scroll (full repaint %u, %u scrolls of %u rows): the scroll frames moved the kept rate from %llu/%llu to %llu/%llu ns/px\n",cases[q].full,cases[q].scrolls,rows,
                (unsigned long long)kept_ns,(unsigned long long)kept_px,(unsigned long long)d.completion_ns,(unsigned long long)d.completion_px);
        }
        check("round11 scroll: before the debt");
        desk_animate_close(&d,b); desk_drop_client(&d,b);
        assert(d.completion_slicing && d.completion_owed.count);
        unsigned frames=0, over=0; double worst=0;
        while (d.damage.count || d.completion_slicing || d.animation.active || d.animation.hold.active) {
            d.now_ns=vnow; desk_animation_tick(&d);
            double c=timed(); vnow+=REFRESH_NS; frames++; assert(frames<600);
            if (c>worst) worst=c;
            if (c>=(double)REFRESH_NS*13.0/16.0) {
                over++;
                fprintf(stderr,"round11 scroll (full repaint %u, %u scrolls of %u rows): debt frame %u cost_us=%.0f scene_px=%llu\n",
                    cases[q].full,cases[q].scrolls,rows,frames,c/1000.0,(unsigned long long)d.frame_stats.scene_px);
            }
        }
        check("round11 scroll: after the debt");
        if (over || frames<2) failed++;
        else printf("PASS fx-animhw2 round 11 scroll: full repaint %u, %u engine scrolls of 800x600 by %u rows, then a 700x500 window shown at once closes: %u debt frames, worst %.0f us, every one within 13/16 of the refresh, the kept rate untouched by the scrolls\n",
            cases[q].full,cases[q].scrolls,rows,frames,worst/1000.0);
        teardown();
    }
    t23_profile_end(native);
    assert(!failed);
}
#endif
/* ---- fx-deskselect: desktop multi-selection on the T23 profile ----
 * The owner's report (T23 upd13s boot 156, 2026-12-08: "if I select several
 * items on the desktop it starts to lag"): 4,484 and 5,688 ms turns in the
 * pause stage, input pending throughout. The boot's layout: My Computer, My
 * Documents, Network Neighborhood, Recycle Bin and seven shortcuts in two
 * columns, 16 bpp, the Savage 2D engine owner (t23_profile_begin).
 *  1. Ctrl+click on each icon: the engine writes the changed icons' boxes
 *     again, never the whole background (768 rows per icon before), and no
 *     frame exceeds the refresh period on the modelled T23.
 *  2. A rubber band dragged for 4.5 s by a mouse reporting every 5 ms, each
 *     handled move costing 6 ms (more than the report interval: the boot's
 *     condition). desk_drain_input used to read until the queue was empty,
 *     which never happened while the hand moved: one turn for the whole
 *     drag. Now each drain returns within DESK_INPUT_DRAIN_NS plus one move
 *     and moves are coalesced: every turn (drain and frame) stays within two
 *     refresh periods, the band follows, the selection is the band's. */
static void ds_event(unsigned type,int code,int value,int value2)
{
    struct ciuki_input_event e={.type=type,.code=code,.value=value,.value2=value2,.monotonic_ns=vnow};
    d.now_ns=vnow; desk_input(&d,&e);
}
static void ds_point(int x,int y)   /* exact pixels (MouseKeys' source: no pointer ballistics) */
{
    struct ciuki_input_event e={.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,.value=x-d.mouse_x,.value2=y-d.mouse_y,.monotonic_ns=vnow};
    d.now_ns=vnow; desk_input(&d,&e);
}
#define DS_REPORT_NS 5000000ull     /* a 200 Hz pointing device (the T23's PS/2 rate is at most 200 reports/s) */
#define DS_MOVE_NS 6000000ull       /* the handled move's cost: more than the report interval */
#define DS_STREAM_NS 4500000000ull  /* the boot's first long turn */
static uint64_t ds_base, ds_handled0, ds_sent;
static int ds_dx, ds_dy;
static uint64_t ds_handled(void) { return d.drain.events-d.drain.coalesced-ds_handled0; }
static uint64_t ds_clock(void) { return ds_base+ds_handled()*DS_MOVE_NS; }
static int ds_read(int fd, struct ciuki_input_event *out, uint32_t capacity)
{
    (void)fd;
    uint64_t now=ds_clock(), due=now-ds_base>=DS_STREAM_NS ? DS_STREAM_NS/DS_REPORT_NS : (now-ds_base)/DS_REPORT_NS+1;
    uint32_t n=0;
    while (n<capacity && ds_sent<due) {
        out[n++]=(struct ciuki_input_event){.type=CIUKI_INPUT_MOTION,.source=DESK_ACCESS_SOURCE,
            .value=ds_dx,.value2=ds_sent&1 ? ds_dy : 0,.monotonic_ns=ds_base+ds_sent*DS_REPORT_NS};
        ds_sent++;
    }
    if (!n) { errno=EAGAIN; return -1; }
    return (int)n;
}
static void deskselect(void)
{
    uint32_t native=batch_native; t23_profile_begin(); setenv("DESKACCEL_BPP","16",1);
    setup(1);
    static const char *names[]={"Pictures","CiukiGram Messaging","Worms Armageddon","Half-Life","NetSurf","Quake III Arena","Shortcut to gta3.exe"};
    int base=d.sh.icon_count, extra=7;
    struct sh_icon *ic=realloc(d.sh.icons,(size_t)(base+extra)*sizeof(*ic)); assert(ic);
    memset(ic+d.sh.icon_capacity,0,(size_t)(base+extra-d.sh.icon_capacity)*sizeof(*ic));
    d.sh.icons=ic; d.sh.icon_capacity=base+extra;
    int cw=d.sh.icons[0].box.w, ch=d.sh.icons[0].box.h;
    for (int i=0;i<extra;i++) {
        struct sh_icon *c=&d.sh.icons[base+i];
        sh_icon_text(&c->label,names[i]); sh_icon_text(&c->argument,"x");
        snprintf(c->program,sizeof(c->program),"ciuknote"); c->icon="emblem-symbolic-link"; c->action=SH_ACT_LAUNCH;
        int slot=base+i;
        c->box=(struct desk_box){d.sh.icons[0].box.x+(slot/7)*cw,d.sh.icons[0].box.y+(slot%7)*ch,cw,ch};
    }
    d.sh.icon_count=base+extra; d.sh.background_valid=0;
    desk_damage_add(&d.damage,(struct desk_box){0,0,(int)d.width,(int)d.height},d.width,d.height);
    idle(3000000000ull); check("deskselect setup");
    assert(d.vram[0].kind==DESK_VRAM_BACKGROUND && d.vram[0].valid && !d.vram[0].stale_boxes);
    const uint64_t screen=(uint64_t)d.width*d.height;
    /* 1. Ctrl+click every icon, from nothing selected. */
    ds_point(700,700); ds_event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); ds_event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,0,0);
    idle(300000000ull);
    for (int i=0;i<d.sh.icon_count;i++) assert(!desk_shell_icon_marked(&d,i));
    ds_event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,1,0);
    double frame_max=0; uint64_t write_max=0, write_sum=0;
    for (int i=0;i<d.sh.icon_count;i++) {
        struct desk_box b=d.sh.icons[i].box;
        int focus=d.sh.icon_selected;
        ds_point(b.x+b.w/2,b.y+24); ds_event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0); ds_event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,0,0);
        assert(desk_shell_icon_marked(&d,i));
        uint64_t writes=k.write_px;
        for (uint64_t end=vnow+300000000ull;vnow<end;) {
            d.now_ns=vnow;
            if (desk_frame_due(&d,vnow)) { double cost=timed(); if (cost>frame_max) frame_max=cost; }
            else if (!d.damage.count && !d.move_damage.count && !d.present_damage.count) { (void)desk_accel_cache_step(&d,vnow); vnow+=1000000ull; }
            else vnow+=1000000ull;
        }
        /* The new icon's extent and the old focus's, written again: nothing else. */
        struct desk_box e=desk_shell_icon_extent(&d,i), o=focus>=0 ? desk_shell_icon_extent(&d,focus) : (struct desk_box){0};
        uint64_t written=k.write_px-writes, bound=(uint64_t)e.w*e.h+(uint64_t)o.w*o.h;
        printf("  ctrl-click %d (focus %d): written_px=%llu bound_px=%llu stale=%u valid=%d\n",i,focus,
               (unsigned long long)written,(unsigned long long)bound,d.vram[0].stale_boxes,d.vram[0].valid);
        assert(written<=bound && written<screen/8);
        assert(d.vram[0].kind==DESK_VRAM_BACKGROUND && d.vram[0].valid && !d.vram[0].stale_boxes && d.vram[0].serial==d.sh.background_serial);
        if (written>write_max) write_max=written;
        write_sum+=written;
    }
    ds_event(CIUKI_INPUT_KEY,DU_KEY_LCTRL,0,0);
    idle(500000000ull); check("deskselect ctrl-click");
    for (int i=0;i<d.sh.icon_count;i++) assert(desk_shell_icon_marked(&d,i));
    printf("deskselect ctrl-click icons=%d written_px_max=%llu written_px_sum=%llu screen_px=%llu frame_max_us=%.0f\n",
           d.sh.icon_count,(unsigned long long)write_max,(unsigned long long)write_sum,(unsigned long long)screen,frame_max/1000.0);
    assert(frame_max<=(double)DESK_FRAME_NS);
    /* 2. A rubber band from (1000,700) to (100,250) over the second column,
     * 4.5 s of 200 Hz moves costing 6 ms each. */
    ds_point(1000,700); ds_event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,1,0);   /* empty space: deselects, starts the band */
    assert(d.sh.band);
    ds_dx=-1; ds_dy=-1;
    uint64_t (*clock)(void)=d.time_ns;
    d.time_ns=ds_clock; memset(&d.drain,0,sizeof(d.drain)); ds_handled0=0; ds_sent=0; ds_base=vnow;
    uint64_t turns=0, frames=0, turn_max=0, drain_max=0, last_frame=vnow, frame_gap_max=0, band_frame_max=0;
    while (ds_sent<DS_STREAM_NS/DS_REPORT_NS || ds_clock()<ds_base+DS_STREAM_NS) {
        uint64_t start=ds_clock();
        int n=desk_drain_input(&d,ds_read);
        uint64_t drained=ds_clock()-start;
        if (drained>drain_max) drain_max=drained;
        vnow=ds_clock(); d.now_ns=vnow;
        uint64_t cost=0;
        if (desk_frame_due(&d,vnow)) {
            d.time_ns=clock; cost=(uint64_t)timed(); d.time_ns=ds_clock; frames++;
            if (cost>band_frame_max) band_frame_max=cost;
            if (vnow-cost-last_frame>frame_gap_max) frame_gap_max=vnow-cost-last_frame;
            last_frame=vnow;
        }
        ds_base+=cost;   /* the frame's time passes for the device too */
        if (drained+cost>turn_max) turn_max=drained+cost;
        turns++;
        if (n<=0 && !cost) ds_base+=1000000ull;   /* the poll's wait */
        assert(turns<100000);
    }
    d.time_ns=clock;
    printf("deskselect band reports=%llu handled=%llu coalesced=%llu cuts=%llu turns=%llu frames=%llu drain_max_us=%llu frame_max_us=%llu turn_max_us=%llu frame_gap_max_us=%llu\n",
           (unsigned long long)ds_sent,(unsigned long long)ds_handled(),(unsigned long long)d.drain.coalesced,(unsigned long long)d.drain.cut,
           (unsigned long long)turns,(unsigned long long)frames,(unsigned long long)(drain_max/1000),(unsigned long long)(band_frame_max/1000),
           (unsigned long long)(turn_max/1000),(unsigned long long)(frame_gap_max/1000));
    assert(drain_max<=DESK_INPUT_DRAIN_NS+DS_MOVE_NS);
    assert(band_frame_max<=DESK_FRAME_NS);
    assert(turn_max<=2*DESK_FRAME_NS);
    assert(frames>=DS_STREAM_NS/(2*DESK_FRAME_NS)/2);
    assert(d.drain.coalesced>0 && d.drain.cut>0);
    /* The pointer followed every report; the band and the selection follow the pointer. */
    assert(ds_sent==DS_STREAM_NS/DS_REPORT_NS && d.mouse_x==1000-(int)ds_sent && d.mouse_y==700-(int)ds_sent/2);
    assert(d.sh.band && d.sh.band_x1==d.mouse_x && d.sh.band_y1==d.mouse_y);
    ds_event(CIUKI_INPUT_BUTTON,CIUKI_BUTTON_LEFT,0,0);
    idle(500000000ull); check("deskselect band");
    int marked=0; for (int i=0;i<d.sh.icon_count;i++) marked+=desk_shell_icon_marked(&d,i);
    printf("deskselect band marked=%d of %d\n",marked,d.sh.icon_count);
    assert(marked>0);
    teardown(); t23_profile_end(native); unsetenv("DESKACCEL_BPP");
    puts("PASS fx-deskselect multi-selection");
}
int main(void)
{
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"trace-workload")) {
        trace_workload_cost(); return 0;
    }
    assert(!atexit(allocation_report));   /* also catches resets after the final teardown */
    setvbuf(stdout,NULL,_IONBF,0);
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"fullsurf")) {
        video=calloc((size_t)1024*4096,4); assert(video);
        model=(struct desk_accel_surface){video,1024,1024,4096,0,0,0,0};
        uint32_t native=batch_native; t23hw_profile_begin(); offscreen_wc=1; anim_close_removes=1;
        int bad=full_surface_case(atoi(getenv("FS_PLACED") ? getenv("FS_PLACED") : "0"),atoi(getenv("FS_3D") ? getenv("FS_3D") : "1"),
                                  getenv("FS_W") ? (unsigned)atoi(getenv("FS_W")) : 1018u,getenv("FS_H") ? (unsigned)atoi(getenv("FS_H")) : 685u,"corner-diagnosis");
        printf("fullsurf bad=%d\n",bad);
        t23hw_profile_end(native); free(video); return 0;
    }
    video=calloc((size_t)1024*4096,4); assert(video);
    model=(struct desk_accel_surface){video,1024,1024,4096,0,0,0,0};
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"unpublished-scroll")) {
        unpublished_scroll(); free(video); return 0;
    }
#ifndef ANIMHW2_PARENT
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"trace-residency")) {
        trace_gpu_residency(); free(video); return 0;
    }
#endif
#ifndef ANIMHW2_PARENT
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"round11-scroll")) { round11_scroll(); free(video); return 0; }   /* fx-animhw2 round 11 */
#endif
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"animhw2-check")) {
        animhw2_check(); free(video); return 0;
    }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"savage-recovery")) { fallback_quarantine(); free(video); return 0; }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"t23")) { t23_profile(); free(video); return 0; }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"deskselect")) { deskselect(); free(video); return 0; }   /* fx-deskselect */
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"picfreeze")) { picfreeze_refused(); free(video); return 0; }   /* fx-picfreeze round 3 */
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"cachedrows")) { cached_rows_refused(); free(video); return 0; }   /* upd13c */
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"animhw")) {   /* fx-animhw: the calibrated rows alone */
        /* fx-animfluid round 4: DESKACCEL_WC=0 models the kernel before it
         * (off-screen WRITE as engine host data); default the round's kernel. */
        offscreen_wc=!getenv("DESKACCEL_WC") || atoi(getenv("DESKACCEL_WC"));
        uint32_t native=batch_native; t23hw_profile_begin(); int missed=animations_hw("animhw",0); t23hw_profile_end(native);
        offscreen_wc=0;
        printf("animhw missed=%d\n",missed); free(video); return 0;
    }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"u13anim-fences")) {
        u13anim_fences(); free(video); return 0;
    }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"u13anim-preparation")) {
        u13_prep_only=1; assert(!setenv("U13_CASE","repainting-",1));
        assert(!u13anim()); free(video); return 0;
    }
    if (getenv("DESKACCEL_ONLY") && (!strcmp(getenv("DESKACCEL_ONLY"),"u13anim") ||
                                    !strcmp(getenv("DESKACCEL_ONLY"),"animhw2"))) {
        animhw2_replay=!strcmp(getenv("DESKACCEL_ONLY"),"animhw2");
        int missed=u13anim();
        printf("u13anim missed=%d overdue=%u gpu_oracles=%u\n",missed,animhw2_overdue,animhw2_gpu_oracles);
        assert(!animhw2_gpu_before && !animhw2_gpu_expected);
        assert(!missed);
        puts(animhw2_replay ? "PASS fx-animhw2 XRGB8888 hardware-calibrated animation replay" :
                             "PASS fx-u13anim RGB565 animation replay with preparation, poll rounding and task interference");
        free(video); return 0;
    }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"animsmooth")) {   /* fx-animsmooth: the logged cases alone */
        smooth_trial=getenv("SMOOTH_MS_CLOCK") && atoi(getenv("SMOOTH_MS_CLOCK"));
        smooth_turn_ns=(uint64_t)atoll(getenv("SMOOTH_TURN_NS") ? getenv("SMOOTH_TURN_NS") : "0");
        intf_period=(uint64_t)atoll(getenv("SMOOTH_INTF_PERIOD") ? getenv("SMOOTH_INTF_PERIOD") : "0");
        intf_burst=(uint64_t)atoll(getenv("SMOOTH_INTF_BURST") ? getenv("SMOOTH_INTF_BURST") : "0");
        peer_period=(uint64_t)atoll(getenv("SMOOTH_PEER_PERIOD") ? getenv("SMOOTH_PEER_PERIOD") : "0");
        peer_burst=(uint64_t)atoll(getenv("SMOOTH_PEER_BURST") ? getenv("SMOOTH_PEER_BURST") : "0");
        smooth_boost=getenv("SMOOTH_BOOST") && atoi(getenv("SMOOTH_BOOST"));
        if (getenv("SMOOTH_CALIBRATION")) {
            uint64_t first=0, later=0; char rec[768];
            calibration_under_load(&first,&later,rec,sizeof(rec));
            printf("TABLE animsmooth calibration-under-load %s first_rate_ps=%llu rate_ps_after_61s=%llu close: %s",
                   getenv("SMOOTH_TAG") ? getenv("SMOOTH_TAG") : "model",(unsigned long long)first,(unsigned long long)later,rec);
            if (getenv("SMOOTH_STRICT") && *getenv("SMOOTH_STRICT")) {
                /* Later samples replace the loaded rate. A prepared image
                 * may fit the combined budget; otherwise the ring carries
                 * it. Calibration and every image/timing gate are unchanged. */
                assert(first>later*3/2 && later<21000u &&
                       ((strstr(rec," path=blit") && strstr(rec," gpu=slow")) ||
                        (strstr(rec," path=3d") && strstr(rec," gpu=on") && record_field(rec,"gpu_frames"))) &&
                       record_field(rec,"image")==1 && record_field(rec,"frame_max_us")<=DESK_FRAME_NS/1000u && record_field(rec,"fps")>=55);
                puts("PASS fx-animsmooth calibration under load: the first sample (2.56 times slow) is replaced by the best of the later ones; the 32-bit close retains its image within the combined GPU/CPU budget");
            }
            free(video); return 0;
        }
        int strict=getenv("SMOOTH_STRICT") && *getenv("SMOOTH_STRICT");
        int missed=animsmooth(getenv("SMOOTH_TAG") ? getenv("SMOOTH_TAG") : "model",strict);
        printf("animsmooth missed=%d\n",missed);
        if (strict) {
            assert(!missed);
            puts("PASS fx-animsmooth logged cases: every open, close and sheet of trial upd12p within one refresh at the refresh rate under the trial conditions");
        }
        free(video); return 0;
    }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"gldemo")) {   /* fx-gldemo2: the held 3D claim alone */
        int bad=gldemo(!getenv("DESKACCEL_REPORT")); free(video); return bad ? 1 : 0;
    }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"anim-warm")) { anim_warm_gates(); free(video); return 0; }   /* fx-uiperf round 3 */
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"anim3d")) {   /* fx-anim3d: the 3D rows alone */
        int missed=anim3d_hw(!getenv("DESKACCEL_REPORT")); free(video); return missed ? 1 : 0;
    }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"reveal")) {   /* fx-animfluid round 5: the reveal row alone */
        uint32_t native=batch_native; t23hw_profile_begin(); int bad=reveal_hw("t23hw"); t23hw_profile_end(native);
        printf("reveal bad=%d\n",bad); free(video); return bad!=0;
    }
    if (getenv("DESKACCEL_ONLY") && !strcmp(getenv("DESKACCEL_ONLY"),"animations")) {   /* fx-deskopen: the animation rows alone */
        uint32_t native=batch_native; t23_profile_begin(); animations("deskopen"); t23_profile_end(native); free(video); return 0;
    }
    exa_model();
    offscreen_manager();
    cache_slots();
    fallback_software();
    fallback_quarantine();
    fallback_vblank();
    fallback_flip();
    picfreeze_refused();   /* fx-picfreeze round 3 */
    cached_rows_refused();   /* upd13c */
    flip_text(0,0); flip_text(1,0); flip_text(0,1);
    puts("PASS fx-deskaccel flip text: MONO records on page 1 and page 0, INVERT/KEYED on page 0, no text upload, no front-page write; page 1 without native FILL left to the plain path");
    static const struct { unsigned w, h; const char *name; } sizes[]={{800,600,"drag-image-800x600"},{1000,640,"drag-image-1000x640"}};
    for (unsigned i=0;i<2;i++) {
        struct result before=drag(sizes[i].w,sizes[i].h,0,0,i ? 0 : 25,0,-1);
        struct result after=drag(sizes[i].w,sizes[i].h,1,1,i ? 0 : 25,1,0);
        struct result unbanded=drag(sizes[i].w,sizes[i].h,1,1,0,0,-1);
        struct result novbl=drag(sizes[i].w,sizes[i].h,1,0,0,1,-1);
        /* Round 3: page flipping forced at the T23-model rate. */
        struct result flipped=drag(sizes[i].w,sizes[i].h,1,1,i ? 0 : 25,1,1);
        print(sizes[i].name,"before",&before); print(sizes[i].name,"after",&after);
        print(sizes[i].name,"after-round1-unbanded",&unbanded); print(sizes[i].name,"after-no-vblank",&novbl);
        print(sizes[i].name,"after-round3-flip",&flipped);
        assert(after.frame_ms<before.frame_ms && after.ram_bytes==0.0);
        /* Round 2: with vertical blank and banded downward moves no refresh
         * shows the dragged window half old, half new (the beam model).
         * Round 3: at 10 ns/pixel the engine outruns the beam: the
         * automatic mode flips only until the first timed move (the probe,
         * one flip frame, the return to page 0), then bands; forced flips
         * also tear nothing. */
        assert(!after.torn && after.bands>0 && after.flips<=4);
        assert(!flipped.torn && flipped.flips>0 && !flipped.front_writes);
        if (i==1) {
            for (unsigned s=0;s<2;s++) {
                engine_ns_px=s ? 20.0 : 5.0;
                struct result b2=drag(sizes[i].w,sizes[i].h,0,0,0,0,-1), a2=drag(sizes[i].w,sizes[i].h,1,1,s ? 25 : 0,1,0);
                struct result band2=drag(sizes[i].w,sizes[i].h,1,1,0,1,-1);
                char variant[64];
                snprintf(variant,sizeof(variant),"before-engine-%gns",engine_ns_px); print(sizes[i].name,variant,&b2);
                snprintf(variant,sizeof(variant),"after-bands-only-engine-%gns",engine_ns_px); print(sizes[i].name,variant,&band2);
                snprintf(variant,sizeof(variant),"after-engine-%gns",engine_ns_px); print(sizes[i].name,variant,&a2);
                /* Round 3: slower than the beam (20 ns/pixel x 1000 pixels
                 * against 20.7 us lines) the automatic mode flips pages and
                 * no refresh tears; faster, it keeps the bands. */
                if (s) assert(a2.flips>0 && !a2.torn && !a2.front_writes && band2.torn>0);
                else assert(a2.flips<=4 && !a2.torn);
            }
            engine_ns_px=10.0;
        }
    }
    puts("PASS fx-deskaccel drags: no RAM window copy per frame, scanout equals the oracle, stale rows settle when idle");
    {
        /* fx-deskmotion2: a kernel without markers (COPY_MARK and WAIT_MARKER
         * -EINVAL): the same drag, every 25th frame
         * checked against the software scene, no marked copy, no tearing. */
        markers_off=1;
        struct result plain=drag(800,600,1,1,25,1,0);
        markers_off=0;
        struct result marked=drag(800,600,1,1,25,1,0);
        print("drag-image-800x600","deskmotion2-kernel-without-markers",&plain);
        print("drag-image-800x600","deskmotion2-markers",&marked);
        assert(!plain.marked && marked.marked>0 && !plain.torn && !marked.torn && marked.frame_ms<plain.frame_ms);
        puts("PASS fx-deskmotion2 markers: the move copy overlaps the composition; a kernel without markers keeps the synchronous copy; both equal the oracle");
    }
    {
        /* Round 5: the About window at the engine rate the T23 measured (drag-0918
         * rate_ns_kpx=14398), with and without the retrace wait. */
        engine_ns_px=14.4; drag_about=1;
        struct result about=drag(0,0,1,1,25,1,0), about_soft=drag(0,0,0,0,25,0,-1);
        drag_about=0; engine_ns_px=10.0;
        const char *tag=getenv("DESKACCEL_ABOUT_BEFORE") ? "before-round5" : "round5";
        char variant[64];
        snprintf(variant,sizeof(variant),"%s-t23-engine-14.4ns",tag); print("drag-about-546x420",variant,&about);
        snprintf(variant,sizeof(variant),"%s-ram-copy-no-retrace",tag); print("drag-about-546x420",variant,&about_soft);
        printf("TABLE drag-about-546x420 %s lazy_moves=%llu\n",tag,(unsigned long long)about.lazy_moves);
        /* Round 5 item 2: the Savage's native set with MONO (XAA colour expansion):
         * the batched present path composes the drag's damage. */
        if (!getenv("DESKACCEL_ABOUT_BEFORE")) {
            uint32_t saved=batch_native; batch_native=(1u<<CIUKI_CMD_FILL)|(1u<<CIUKI_CMD_COPY)|(1u<<CIUKI_CMD_MONO);
            batch_on=1; engine_ns_px=14.4; drag_about=1;
            struct result mono=drag(0,0,1,1,25,1,0);
            drag_about=0; engine_ns_px=10.0; batch_on=0; batch_native=saved;
            print("drag-about-546x420","round5-t23-savage-mono-batch",&mono);
            assert(mono.lazy_moves>0 && !mono.torn && mono.fps>=55.0 && mono.frame_ms<about.frame_ms*1.5);
        }
        if (!getenv("DESKACCEL_ABOUT_BEFORE")) {
            /* Engine copy plus exposure from the cached wallpaper: the window is not recomposed
             * (before: 250,785 pixels and 975 KB uploaded per frame, lazy_moves=0); what is
             * composed and uploaded is the 6-pixel shadow ring and the 5 rounded caption rows
             * over what lies below, and the Up time cell once a second. The input bound is one
             * refresh, the frame and the retrace wait (round 1: 39-41 ms worst in this model). */
            assert(about.lazy_moves>0 && about.ram_bytes==0.0 && !about.torn && !about.flips);
            assert(about.lfb_bytes<100.0*1024.0 && about.scene_px<40000.0);
            assert(about.fps>=55.0 && about.input_max_ms<45.0);
            puts("PASS fx-deskaccel about drag: a built-in window moves by engine copy, exposure from the off-screen wallpaper, 60 fps");
        }
    }
    struct result eb=exposure(0), ea=exposure(1);
    printf("TABLE wallpaper-exposure-minimise-800x600 whole-rows frames=%llu cost_ms=%.2f lfb_bytes=%.0f scene_px=%.0f engine_px=%.0f cache_rows=%.0f\n",
           (unsigned long long)eb.frames,eb.frame_ms,eb.lfb_bytes,eb.scene_px,eb.engine_px,eb.input_max_ms);
    printf("TABLE wallpaper-exposure-minimise-800x600 spans frames=%llu cost_ms=%.2f lfb_bytes=%.0f scene_px=%.0f engine_px=%.0f cache_rows=%.0f\n",
           (unsigned long long)ea.frames,ea.frame_ms,ea.lfb_bytes,ea.scene_px,ea.engine_px,ea.input_max_ms);
    /* Round 2: the old minimise outline's thin rows were served by spans of
     * the off-screen wallpaper instead of being uploaded whole. fx-deskmotion:
     * the animation now moves caption bands, full-width rows that whole-row
     * matches already serve, so spans cost the same; they must never cost more.
     * fx-uiperf round 2 (lead decision D1): the minimise stages its scene in
     * its playback frames, so the two variants may differ by a frame (20 and
     * 21 frames: 3,897 and 3,901 rows served from the off-screen wallpaper);
     * the rows served are compared a frame. */
    assert(ea.input_max_ms/(double)ea.frames>=eb.input_max_ms/(double)eb.frames && ea.lfb_bytes<=eb.lfb_bytes*1.01 && ea.frame_ms<=eb.frame_ms*1.01);
    struct result th=thumbnails();
    printf("TABLE files-thumbnails-24x96x72 frames=%llu modeled_frame_ms=%.2f lfb_bytes_per_frame=%.0f scene_px_per_frame=%.0f engine_px_per_frame=%.0f\n",
           (unsigned long long)th.frames,th.frame_ms,th.lfb_bytes,th.scene_px,th.engine_px);
    struct result sc=scrolling(0,0), sd=scrolling(1,0), hc=scrolling(0,1), hd=scrolling(1,1);
    static const char *names[4]={"idle-before","right-after-drag","hinted-idle-before","hinted-right-after-drag"};
    const struct result *rs[4]={&sc,&sd,&hc,&hd};
    for (unsigned i=0;i<4;i++)
        printf("TABLE scroll-800x600-16rows %s frames=%llu modeled_frame_ms=%.2f lfb_bytes=%.0f scene_px=%.0f engine_px=%.0f compared_bytes=%.0f proof_px=%.0f engine_scroll_frames=%.0f\n",
               names[i],(unsigned long long)rs[i]->frames,rs[i]->frame_ms,rs[i]->lfb_bytes,rs[i]->scene_px,rs[i]->engine_px,
               rs[i]->compare_bytes,rs[i]->proof_px,rs[i]->vblank_ms);
    /* Round 2: the hint removes the translation search and the per-pixel proof. */
    assert(hc.frame_ms<sc.frame_ms*0.8 && hd.frame_ms<sd.frame_ms*0.8 && hc.proof_px<sc.proof_px/10);
    unpublished_scroll();
    scroll_hints();
    printf("oracle checks=%u\n",oracle_checks);
    {
        struct result plain=text_repaint(0), mono=text_repaint(1);
        printf("TABLE text-repaint-600x400-two-colour before-round5-plain modeled_frame_ms=%.2f cpu_bytes_per_frame=%.0f engine_px_per_frame=%.0f\n",
               plain.frame_ms,plain.lfb_bytes,plain.engine_px);
        printf("TABLE text-repaint-600x400-two-colour round5-savage-mono modeled_frame_ms=%.2f cpu_bytes_per_frame=%.0f engine_px_per_frame=%.0f swdib_replay_bytes_per_frame=%.0f\n",
               mono.frame_ms,mono.lfb_bytes,mono.engine_px,mono.compare_bytes);
        /* Every row of the text is two-coloured: colour expansion, no pixel uploaded. */
        assert(mono.lfb_bytes<plain.lfb_bytes/20.0);
        puts("PASS fx-deskaccel text repaint: two-colour rows drawn by Savage colour expansion (CIUKI_CMD_MONO), scanout equals the oracle");
    }
    t23_profile();
    {   /* fx-animhw: the trial machine's own figures (upd12j). HEAD 27dbd0c44
         * misses 4 of the 6 gated rows (close 28.8 ms, minimise 35.5 ms,
         * restore 18.3 ms, close 26.3 ms, fps 47-57). */
        uint32_t native=batch_native;
        t23hw_profile_begin(); int missed=animations_hw("animhw",1); t23hw_profile_end(native);
        assert(!missed);
        puts("PASS fx-animhw calibrated T23 profile: every animation frame of the self-test's windows within one refresh, at the refresh rate, the commit one frame");
        /* fx-animfluid round 4: the same rows on the kernel of this round
         * (write-combined off-screen WRITE): the 800x600 close and minimise
         * now move the window's image, every frame within a refresh. */
        offscreen_wc=1;
        t23hw_profile_begin(); missed=animations_hw("animhw-wc",1); t23hw_profile_end(native);
        offscreen_wc=0;
        assert(!missed);
        puts("PASS fx-animfluid round 4 T23 profile with write-combined off-screen writes: 800x600 close and minimise carry the window's image, every frame within one refresh");
        t23hw_profile_begin(); int bad=reveal_hw("t23hw"); t23hw_profile_end(native);
        assert(!bad);
        puts("PASS fx-animfluid round 5 T23 reveal: composed while concealed, then at least 12 strips each within one refresh, nothing composed after the activation but the pointer");
    }
    puts("PASS fx-deskaccel measurements: drags, wallpaper exposure, Files thumbnails, scrolling");
    free(video);
    return 0;
}
