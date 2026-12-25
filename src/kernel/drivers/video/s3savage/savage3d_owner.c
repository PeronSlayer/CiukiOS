/* Production glue for the existing Savage owner; no independent PCI claim.
 * Algorithms/register formats are independently implemented from the pinned
 * sources in f7-3d-acceleration-contract.md. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/abi.h>
#include <ciuki/cpu.h>
#include <ciuki/mm.h>
#include <ciuki/desktop.h>
#include <ciuki/display_driver.h>
#include <ciuki/task.h>
#include "../../../fs/fs_port.h"
#include <ciuki/selftest.h>
#include "savage3d.h"
#include "engine_ddx.h"
#include "savage_family.h"
#include <ciuki/kpages.h>
#include <ciuki/system_settings.h>
#include "../../../../shared/native_locations.h"
#include "../render3d_lease.h"
#include "../attempt_session.h"
/* fx-bootmap: the present card's 3D state (about 33 KB) and the per-phase
 * cost records (about 30 KB) are one NORMAL page run (<ciuki/kpages.h>)
 * taken by the first record hook of the bound Savage 2D owner
 * (savage3d_boot_diagnostic, the probe) and kept for the boot: functional
 * evidence survives scanout generations and a refused or lost device is
 * still consulted by stop/prepare/attach. Never image storage in the 16 MiB
 * boot map. */
static struct savage3d_device *device;
static struct vfs *marker_vfs;
static volatile uint8_t *linear, *aperture;
/* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1): the claimed
 * part of the heap, [heap_base, device->heap.first + device->heap.bytes):
 * the whole heap, or for the desktop's animation client the rows after the
 * ones the 2D cache keeps (heap_keep_rows, savage2d.h cache_keep_rows).
 * linear and heap_wc map exactly that part. */
static uint32_t heap_base, heap_keep_rows;
static uint32_t heap_end(void) { return device->heap.first+device->heap.bytes; }
static void *linear_window, *aperture_window;
static uint32_t linear_capacity;
static int claims[2]={-1,-1};
static gen_t generations[2];
static bool reported, marker_fresh, marker_retained, marker_unknown;
static bool functional_seen;
static bool fault_reported;
static bool fault_epoch_valid;
static uint32_t fault_epoch;
#pragma weak savage2d_recovery_epoch
static bool cache_borrowed, stopping, probe_active, revalidation_pending, cache_return_pending;
/* fx-glqual: the mode generation whose cached admission was refused for a
 * reason that will not pass by waiting (savage3d_owner_admission_pending). */
static uint32_t admission_refused_generation;
/* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 2): the
 * accelerator stop's own close of the consumer is running: it runs under the
 * fbdev presenter (a mode set's change_begin), where no file I/O may nest, so
 * a Mesa client's close owes its attempt marker clears (mesa_close) instead
 * of writing them. */
static bool presenter_close;
static uint32_t scheduled_generation;
static uint64_t runtime_triangles, runtime_copies, runtime_scanouts, runtime_window_copies;
static uint64_t runtime_downloads, runtime_download_pixels, runtime_uploads, runtime_upload_pixels, runtime_upload_skips, runtime_transfer_slices;
/* fx-glperf2 trial evidence: native ring batches and drains, deferred
 * presentation copies executed on demand, scanout read-backs. */
static uint64_t runtime_native_batches, runtime_native_drains, runtime_materialized, runtime_captures, runtime_deferred;
/* Raster evidence survives scanout generations, never a different device or
 * firmware VRAM layout. The layout key is deliberately stricter than PCI ID. */
static struct {
    bool valid;
    uint16_t vendor, id;
    uint8_t revision;
    uint32_t lfb, alias, vram, cursor, generation;
    uint32_t cob; /* fx-savagecob: the transport is qualified per COB layout */
} layout_key;
static struct target_result {
    uint32_t width, height;
    bool full, perspective, depth24, color565;
    uint32_t sample_delta, filter_bits;
} targets[3];
static bool same_layout(const struct savage2d *engine,const struct fb_device *fb,const struct pci_func *pci)
{
    return layout_key.valid && engine && fb && pci && layout_key.vendor==pci->vendor &&
        layout_key.id==pci->device && layout_key.revision==pci->revision && layout_key.lfb==fb->phys &&
        layout_key.alias==savage_family_aperture(engine->chip,pci->bar) && layout_key.vram==bootinfo_get()->display.vram_bytes &&
        layout_key.cursor==engine->cursor_offset && layout_key.cob==engine->cob_offset;
}
static void save_target(unsigned i)
{
    targets[i]=(struct target_result){device->mode_width,device->mode_height,
        device->fullsize_qualified,device->perspective_qualified,device->depth24_qualified,
        device->color565_qualified,device->sample_delta_q16,device->filter_fraction_bits};
}
/* fx-savage16: a tiled plane of this mode, rounded as Mesa 7.11.2 and
 * xf86-video-savage 2.3.9 round it (savage_accel.c SavageInitAccel: lDelta
 * to 128 bytes, height to 16-row tiles), in whole pages. */
static uint32_t target_plane(const struct fb_device *fb,unsigned bytes)
{
    uint32_t rows=(fb->height+15)&~15u;
    return ((((fb->width*bytes+127)&~127u)*rows)+4095)&~4095u;
}
static void select_target(const struct fb_device *fb)
{
    device->fullsize_qualified=device->perspective_qualified=device->depth24_qualified=device->color565_qualified=false;
    device->mode_width=fb->width; device->mode_height=fb->height;
    const struct target_result *t=0;
    struct target_result trusted;
    for (unsigned i=0;i<3 && !t;i++)
        if (targets[i].full && targets[i].width==fb->width && targets[i].height==fb->height) t=&targets[i];
    /* fx-savage16: under the owner's 2026-11-10 driver method (oracles off)
     * the minimum qualifies the engine, not three resolutions. The trial
     * machine's 512x384x16 Quake III mode matched none of the probe sizes
     * (640x480, 1024x768, 800x600), so Mesa answered -EOPNOTSUPP and every
     * other mode (320x240, 400x300, 960x720, ...) fell back to the old
     * encoder. Every mode the heap admits is trusted once the minimum has
     * trusted one target; with the precision gate on, only the measured
     * targets stay qualified. */
    if (!t && !savage3d_precision_gate)
        for (unsigned i=0;i<3 && !t;i++) if (targets[i].full) {
            trusted=targets[i]; trusted.width=fb->width; trusted.height=fb->height;
            trusted.full=trusted.perspective=trusted.depth24=trusted.color565=true;
            t=&trusted;
        }
    if (!t) return;
    device->fullsize_qualified=t->full; device->perspective_qualified=t->perspective;
    device->depth24_qualified=t->depth24; device->color565_qualified=t->color565;
    device->sample_delta_q16=t->sample_delta; device->filter_fraction_bits=t->filter_bits;
    /* Budgets use this mode's own pixel size (fx-savage16; they assumed
     * 32 bpp colour at every mode): two colour planes of fb->bpp, a D24/S8
     * (4 bytes) or D16 plane, the guards and the probe scratch. */
    uint32_t color=target_plane(fb,fb->bpp==16 ? 2u : 4u);
    uint32_t d24=2*color+target_plane(fb,4)+4*8192u+24576u;
    if ((uint64_t)d24+device->texture_bytes>device->heap.bytes) device->depth24_qualified=false;
    /* The texture pool is what this mode's largest admitted targets
     * leave (f7-1213 review P3-1): a refused D24/S8 returns its share. */
    uint32_t d16=2*color+target_plane(fb,2)+4*8192u+24576u;
    uint32_t targets_bytes=device->depth24_qualified ? d24 : d16;
    if (device->heap.bytes>targets_bytes+SAVAGE3D_TEXTURE_MIN) {
        uint32_t pool=(device->heap.bytes-targets_bytes)&~4095u;
        if (pool>device->texture_bytes) device->texture_bytes=pool;
    }
}
static struct savage2d *pending_engine;
/* fx-savagefam: the SuperSavage keeps its qualified heap rule; every other
 * DRI chip uses the upstream one (savage3d_family_heap). */
static int mode_heap(const struct savage2d *engine,const struct fb_device *fb,uint32_t vram,
                     struct render3d_extent *heap,uint32_t *required)
{
    return engine && engine->chip!=SAVAGE_SUPER ? savage3d_family_heap(engine,fb,vram,heap,required) :
        savage3d_mode_heap(engine,fb,vram,heap,required);
}
/* fx-t29: what a ge_pending hang's job borrowed, given back by the re-run. */
static struct { bool valid; uint32_t tile, power, dirty; } pending_regs;
static struct fb_device pending_fb;
/* The first heap byte of a client whose desktop keeps `rows` off-screen
 * rows for its 2D cache: the kept rows end at most at the heap's first byte
 * plus rows * pitch (the 2D off-screen rows start at or before it,
 * savage2d_offscreen_span), page aligned up. 0: no such layout (no rows
 * left after them for the 3D owner, or no pitch). */
static uint32_t keep_base(uint32_t rows)
{
    if (!rows) return device->heap.first;
    const struct fb_device *fb=device->engine && device->engine->fb ? device->engine->fb : &pending_fb;
    uint32_t pitch=fb->pitch;
    if (!pitch || rows>2048u) return 0;
    uint64_t at=((uint64_t)device->heap.first+(uint64_t)rows*pitch+4095u)&~4095ull;
    return at<heap_end() ? (uint32_t)at : 0;
}
static struct task *probe_task;
static bool probe_finished;
/* Admission may finish before the read-only serial dump. Worker lifetime
 * still protects the evidence from reuse by another mode's qualification. */
static bool probe_ready;
/* One allowance per pending attempt, shared by every format QUERY/OPEN.
 * The count also bounds repeated queries when the platform clock stalls. */
static bool client_wait_started, client_wait_timeout;
static uint64_t client_wait_start;
static unsigned client_wait_sleeps;
/* fx-accellost: one deferred retry of a contended background attempt.
 * fx-savprobe2 (trial machine, upd13e boot 120): the counter was never
 * reset, so one retry served the whole boot: the boot-time run deferred,
 * its retry 10 s later overran its phase while sshd, the log reader and the
 * desktop's link scan ran beside it at P_IDLE (639 ms, 370 ms of it in one
 * register step) and was final, marker kept, for every later mode too. A
 * contended overrun on a restored, idle engine is retried up to
 * SAVAGE3D_PROBE_RETRIES times per worker (one worker per mode). */
#define SAVAGE3D_PROBE_RETRY_MS 10000u
#define SAVAGE3D_PROBE_RETRIES 6u
static bool background_run, probe_deferred;
static unsigned probe_retries;
/* A read-only refusal is deterministic for the device: once per boot.
 * fx-savage3d2: so is a contained engine failure (3D refused, 2D kept). */
static bool state_unreadable, refused_boot;
static uint64_t probe_started, phase_started, phase_deadline=UINT64_MAX;
/* fx-t30 (T23 img30 BOOT.LOG 18893-18901): the cached minimum's 50 ms bound
 * was an absolute wall-clock deadline armed before the phase; its first
 * checkpoint yielded 86 ms to Quake III's loading threads, the engine was
 * never touched (engine_us=0) and the probe refused with budget_revalidate.
 * The bound is the "cached minimum engine check" (savage-modes-vram.md):
 * it charges the engine windows of the minimum (device->probe_cost[2], 802
 * us on the boot minimum), never scheduler latency, CPU transfers or the
 * marker I/O, which keep their own allowances (phase, BEGIN, CLEAR). */
static bool revalidating;
static uint64_t next_yield, phase_yield_us;
static unsigned phase_yields;
static uint64_t cpu_credit, cpu_started, slice_started;
static bool cpu_active, probe_cancelled;
static bool probe_promoted, retry_cancelled;
static void cancel_prepare(void)
{
    probe_cancelled=true;
    /* Full-screen cleanup must run despite continuously runnable normal
     * work. Ordinary qualification remains idle; task_set_class moves a
     * ready worker to the proper run queue and updates inherited priority. */
    if (background_run && probe_task && !probe_promoted) {
        probe_promoted=true;
        task_set_class(probe_task,P_NORMAL);
    }
}
static unsigned phase_slices[3];
static uint64_t phase_slice_max[3];
/* Three modes, each with 4 raster + 23 precision + 33 D24/S8 + 4 RGB565
 * phases and preparation, plus mandatory phases/retries. No UART waits
 * from these extra records are charged to qualification. */
struct probe_cost_record {
    const char *name;
    unsigned index, width, height, yields;
    uint64_t elapsed, work[6], yield_us;
    uint32_t reference[4];
    unsigned slices[3];
    uint64_t slice_max[3];
};
#define PROBE_COSTS 224u
static struct probe_cost_record *probe_costs;
static unsigned probe_cost_count;
struct savage3d_resident { struct savage3d_device device; struct probe_cost_record costs[PROBE_COSTS]; };
static bool resident_refused;
static bool resident_bind(void)
{
    if (device) return true;
    struct savage3d_resident *r=kpages_alloc(sizeof(*r));
    if (!r) {
        if (!resident_refused) klog("[3d] probe result=blocked reason=device_memory error=%d hardware=0 marker=clear elapsed_us=0",-ENOMEM);
        resident_refused=true; return false;
    }
    probe_costs=r->costs; device=&r->device; return true;
}
/* fx-selftest: the last qualification's outcome and phases, read-only. */
static struct render3d_qualification_report last_report;
static const char *budget_reason;
/* fx-t34 (T23 863c29ad, 1024x768 minimum: 659 ms, 633 ms of them in 26 yields
 * at P_IDLE during logon, 561 us of engine time): a mandatory phase overrun
 * spent mostly waiting for the CPU is boot contention, not an engine fault. */
static bool budget_contended;
/* f7-1213 review P2-1 (lead decision, amendment 1): every gate after the
 * qualified minimum is optional. It must finish SAVAGE3D_PROBE_MARKER_US
 * before the total so that the marker CLEAR keeps its own budget, and an
 * overrun there (or of the cached-revalidation deadline) is contained in
 * optional_reason: with a restored, proven-idle engine it refuses only that
 * gate and the marker is cleared normally. budget_reason stays reserved for
 * mandatory phases and non-idle outcomes (retained marker). */
static bool optional_gate, optional_stop, optional_phase;
static const char *optional_reason;
static unsigned checkpoint_count;
static uint64_t probe_now(void)
{ return pending_engine->io.now_us(pending_engine->io.ctx); }
/* fx-t34 (T23 img34, 640x480 fullsize_prepare: elapsed 556419 us, of
 * which 511255 us in 30 yields, error=-110 budget_phase): building the
 * scratch services and the gate textures is finite host work with no
 * engine access, like the reference and compare slices. At P_IDLE during
 * logon its scheduler latency, not the work, spent the 500 ms hardware
 * phase allowance and refused the 640x480 gates. */
static bool preparing;
static bool cpu_work(void)
{ return preparing || device->probe_work.kind==SAVAGE3D_PROBE_REFERENCE || device->probe_work.kind==SAVAGE3D_PROBE_COMPARE; }
static uint64_t probe_credit(uint64_t now)
{ return cpu_credit+(cpu_active ? now-cpu_started : 0); }
static int probe_check(void)
{
    /* A full-screen request wins at the next safe checkpoint. Do not
     * interrupt an entered engine window: restoration still owns its pin.
     * Cancellation is not a hardware timeout and must permit marker CLEAR. */
    if (!device->locked && fbdev_render3d_interrupted()) probe_cancelled=true;
    if (probe_cancelled) return -EINTR;
    if (!budget_reason && !optional_reason) {
        uint64_t now=probe_now();
        bool auxiliary=optional_gate || device->diagnosing;
        uint64_t total=auxiliary ? SAVAGE3D_PROBE_TOTAL_US-SAVAGE3D_PROBE_MARKER_US : SAVAGE3D_PROBE_TOTAL_US;
        const char *reason=0;
        bool phase=false;
        /* fx-t30: a slice that ended in a detected 3D hang (hang_gate) was
         * bounded by the stream's own watchdog and the CR66 reset; that
         * event, not a second budget failure, decides the gate. Otherwise a
         * mandatory-gate hang would retain the marker (budget_phase). */
        if (revalidating && device->probe_cost[2]>=SAVAGE3D_REVALIDATE_US) reason="budget_revalidate";
        else if (now-probe_started-probe_credit(now)>=total) reason="budget_total";
        else if (!cpu_active && now>=phase_deadline && !device->hang_gate) { reason="budget_phase"; phase=true; }
        if (reason && (auxiliary || revalidating)) { optional_reason=reason; optional_phase=phase; }
        else if (reason) {
            budget_reason=reason;
            /* fx-savprobe2: time the probe did not run (yields, and
             * preemption by any runnable task at P_IDLE, boot 120's 370 ms
             * register step) is not the device's; whether the overrun is
             * contention is decided at the end on the restored engine
             * (engine_restored(), no hang, not lost or refused). */
            budget_contended=phase;
        }
    }
    return budget_reason || optional_reason ? -ETIMEDOUT : 0;
}
/* After an optional gate or the cached revalidation: is an overrun contained
 * (restored, idle engine)? A phase overrun refuses only that gate; a total
 * overrun also stops the remaining optional gates. */
static bool engine_restored(void)
{
    return !device->lost && device->engine && device->engine->active && device->engine->cpu_safe &&
        !device->engine->event_pending && !device->engine->quarantined;
}
static bool optional_contained(const char *gate)
{
    if (probe_cancelled) { optional_stop=true; return false; }
    /* fx-t26: no further optional gate on an engine that hung this boot.
     * fx-t30: the hang's containment decided this gate; an allowance the
     * hang detection itself overran is not a second refusal. */
    if (device->optional_hang) { optional_stop=true; optional_reason=0; return false; }
    if (!optional_reason) return !budget_reason && !device->lost && !device->refused && !optional_stop;
    if (!engine_restored()) { budget_reason=optional_reason; optional_reason=0; return false; }
    bool phase=optional_phase;
    klog("[3d] probe phase=optional_refused gate=%s reason=%s width=%u height=%u restored=1 marker=clear_pending elapsed_us=%llu",
        gate,optional_reason,device->mode_width,device->mode_height,probe_now()-probe_started);
    optional_reason=0;
    if (!phase) optional_stop=true;
    return phase && !optional_stop;
}
static int probe_checkpoint(void *ctx)
{
    (void)ctx;
    if (!cpu_work() && ++checkpoint_count>1000000) { /* frozen-clock hardware-wait bound */
        if (device->diagnosing) { optional_reason="budget_work"; optional_phase=false; }
        else budget_reason="budget_work";
    }
    int e=probe_check(); if (e) return e;
    /* Check frequently, schedule once per CPU slice. Yielding every pixel
     * window from P_IDLE made unrelated runnable work exhaust the gate. */
    uint64_t now=probe_now();
    if (device->diagnosing || now>=next_yield) {
        task_yield();
        uint64_t resumed=probe_now();
        phase_yield_us+=resumed-now; phase_yields++;
        /* A paused CPU slice is finite work, not a hardware wait. Its
         * scheduler latency must not spend the next hardware deadline. */
        if (cpu_work() && !cpu_active) {
            cpu_credit+=resumed-now;
            phase_deadline=resumed+SAVAGE3D_PROBE_PHASE_US;
        } else if (phase_deadline!=UINT64_MAX) {
            /* fx-t34 (T23 528d22de, 1024x768 minimum: 553612 us elapsed, of
             * which 515461 us in 38 yields at P_IDLE during logon, -110
             * budget_phase, marker retained, 2D off at the next boot; its
             * engine time was 550 us): the time this checkpoint gave away
             * is scheduler latency, not engine time. A hung engine stalls
             * the probe's own register reads and waits, which still spend
             * the allowance; the 20 s total budget still stops a hang.
             * Only a gap below SAVAGE3D_PROBE_YIELD_CREDIT_US is ordinary
             * scheduler latency; a longer one (boot contention, owner variant
             * 28's deferral; a frozen system, variant 15) still spends the
             * allowance and keeps those outcomes. */
            uint64_t gap=resumed-now;
            if (gap<SAVAGE3D_PROBE_YIELD_CREDIT_US) phase_deadline+=gap;
        }
        next_yield=resumed+1000;
    }
    return probe_check();
}
static int probe_slice(void *ctx,enum savage3d_probe_work_kind kind,bool begin)
{
    (void)ctx;
    uint64_t now=probe_now();
    if (begin) {
        /* A stage transition cannot hide an overrun in upload/execute or
         * preparation. The previous hardware allowance is checked first. */
        int e=probe_check();
        slice_started=now;
        cpu_active=!e && kind!=SAVAGE3D_PROBE_READ;
        cpu_started=now;
        if (!e) phase_deadline=now+SAVAGE3D_PROBE_PHASE_US;
        return e;
    }
    unsigned at=(unsigned)kind-1;
    uint64_t elapsed=now-slice_started;
    phase_slices[at]++;
    if (elapsed>phase_slice_max[at]) phase_slice_max[at]=elapsed;
    /* Check the completed hardware window BEFORE renewing its allowance.
     * A CPU slice already has finite raster/witness work and a 1 ms target;
     * slow arithmetic or preemption cannot turn it into a GPU refusal. */
    int e=probe_check();
    if (cpu_active) cpu_credit+=now-cpu_started;
    cpu_active=false;
    phase_deadline=now+SAVAGE3D_PROBE_PHASE_US;
    return e;
}
static void probe_phase(void *ctx,const char *name,unsigned index,bool begin,int error)
{
    (void)ctx;
    if (begin) {
        phase_started=probe_now();
        next_yield=phase_started;
        phase_yield_us=0; phase_yields=0;
        memset(device->probe_cost,0,sizeof(device->probe_cost));
        memset(device->probe_reference,0,sizeof(device->probe_reference));
        memset(phase_slices,0,sizeof(phase_slices));
        memset(phase_slice_max,0,sizeof(phase_slice_max));
        uint64_t allowance=!strncmp(name,"marker_begin",13) ? SAVAGE3D_PROBE_BEGIN_US :
            !strncmp(name,"marker_clear",13) ? SAVAGE3D_PROBE_MARKER_US : SAVAGE3D_PROBE_PHASE_US;
        phase_deadline=phase_started+allowance;
    } else {
        phase_deadline=UINT64_MAX; /* cleanup/logging after a phase is not budget_phase (P3-4) */
        if (probe_cost_count<PROBE_COSTS) {
            struct probe_cost_record *r=&probe_costs[probe_cost_count++];
            *r=(struct probe_cost_record){.name=name,.index=index,
                .width=device->mode_width,.height=device->mode_height,.yields=phase_yields,
                .elapsed=probe_now()-phase_started,.yield_us=phase_yield_us};
            memcpy(r->work,device->probe_cost,sizeof(r->work));
            memcpy(r->reference,device->probe_reference,sizeof(r->reference));
            memcpy(r->slices,phase_slices,sizeof(r->slices));
            memcpy(r->slice_max,phase_slice_max,sizeof(r->slice_max));
        }
        if (last_report.phase_count<RENDER3D_QUALIFICATION_PHASES) {
            uint64_t us=probe_now()-phase_started;
            last_report.phases[last_report.phase_count].name=name;
            last_report.phases[last_report.phase_count].us=us>UINT32_MAX ? UINT32_MAX : (uint32_t)us;
            last_report.phases[last_report.phase_count++].error=error;
        }
    }
    klog("[3d] probe phase=%s index=%u state=%s elapsed_us=%llu total_us=%llu error=%d",
        name,index,begin ? "begin" : "end",probe_now()-phase_started,probe_now()-probe_started,error);
}
static void log_costs(void)
{
    for (unsigned i=0;i<probe_cost_count;i++) {
        const struct probe_cost_record *r=&probe_costs[i];
        /* klog retains 254 payload characters. Repeat the join key on
         * bounded records; even full-width counters must survive intact. */
        klog("[3d] probe cost=%s index=%u width=%u height=%u elapsed_us=%llu scalar_us=%llu upload_us=%llu",
            r->name,r->index,r->width,r->height,r->elapsed,r->work[0],r->work[1]);
        klog("[3d] probe cost_io=%s index=%u width=%u height=%u engine_us=%llu read_us=%llu compare_us=%llu enter_us=%llu",
            r->name,r->index,r->width,r->height,r->work[2],r->work[3],r->work[4],r->work[5]);
        klog("[3d] probe cost_work=%s index=%u width=%u height=%u yields=%u yield_us=%llu ref=%u:%u:%u:%u",
            r->name,r->index,r->width,r->height,r->yields,r->yield_us,
            r->reference[0],r->reference[1],r->reference[2],r->reference[3]);
        klog("[3d] probe cost_slices=%s index=%u width=%u height=%u slices=%u:%u:%u max_slice_us=%llu:%llu:%llu",
            r->name,r->index,r->width,r->height,
            r->slices[0],r->slices[1],r->slices[2],r->slice_max[0],r->slice_max[1],r->slice_max[2]);
    }
    klog("[3d] probe budget noncpu_us=%u cpu_us=%llu elapsed_us=%llu",SAVAGE3D_PROBE_TOTAL_US,
        cpu_credit,last_report.elapsed_us);
    /* fx-savprobe: completed CPU windows that reached 1 ms of wall time
     * (interrupt, SMI or bus work beside the reads); evidence only. */
    klog("[3d] probe windows late=%u max_us=%llu limit_us=1000 refused_at_us=%u",device->late_windows,
        (unsigned long long)device->late_window_us,SAVAGE3D_PROBE_PHASE_US);
}
/* The VFS request clock and deadline are microseconds; the block layer
 * converts the remainder to milliseconds itself (blkreq.c). */
static uint64_t marker_now(void *ctx) { (void)ctx; return probe_now(); }
static void marker_pause(void *ctx) { (void)ctx; task_sleep_ms(1); }
static int probe_marker(const struct pci_func *pci,bool clear,bool *previous,unsigned attempt)
{
    const char *name=clear ? "marker_clear" : "marker_begin";
    probe_phase(0,name,attempt,true,0);
    /* The first CLEAR keeps its reserve inside the total budget; a retry
     * runs after all hardware work and has only its own marker budget. */
    uint64_t until=attempt ? phase_deadline : probe_started+SAVAGE3D_PROBE_TOTAL_US+cpu_credit;
    if (!clear) until-=SAVAGE3D_PROBE_MARKER_US;
    if (until>phase_deadline) until=phase_deadline;
    struct vfs_request request={.deadline=until,.now=marker_now,.pause=marker_pause,
        .operation="3d-probe-marker",.site="native",.background=true};
    struct fs_request_scope scope;
    fs_request_enter(&scope,&request);
    int e=display_attempt_marker(marker_vfs,"3d-s3savage",pci->vendor,pci->device,0,clear,previous,0);
    fs_request_leave(&scope);
    probe_phase(0,name,attempt,false,e);
    return e;
}
/* fx-savage3d: a failed CLEAR is retried (T23 712f000a: -205 after 3.74 s
 * while the first boot provisioned accounts and grew the pager; 93d20d3f:
 * 974 ms of its 1 s budget). It is idempotent and the engine is restored
 * and idle; a read-only or absent volume is final. A marker left behind
 * after a clean outcome would refuse 3D on every later boot. */
static bool marker_retryable(int e)
{ return e && e!=-FS_EROFS && e!=-FS_ENOENT && e!=-EINVAL; }
/* Background worker only, after the display pin and claims are returned:
 * admission stays closed (marker_fresh) and a mode change is not held up. */
static int retry_clear(const struct pci_func *pci,int e)
{
    for (unsigned attempt=1;marker_retryable(e) && attempt<SAVAGE3D_MARKER_TRIES;attempt++) {
        klog("[3d] probe phase=marker_clear_retry attempt=%u error=%d sleep_ms=%u elapsed_us=%llu",
            attempt,e,SAVAGE3D_MARKER_RETRY_MS,probe_now()-probe_started);
        task_sleep_ms(SAVAGE3D_MARKER_RETRY_MS);
        e=probe_marker(pci,true,0,attempt);
    }
    return e;
}
void savage3d_bind_vfs(struct vfs *vfs) { marker_vfs=vfs; }
static uint32_t memory_read(void *ctx,bool alias,uint32_t offset,unsigned bytes)
{
    (void)ctx;
    savage2d_wait_point(); /* Includes UC guard scans during serialized retirement. */
    volatile uint8_t *p=alias ? aperture+offset : linear+offset-heap_base;
    if (bytes==2) return *(volatile uint16_t *)p;
    return *(volatile uint32_t *)p;
}
static void memory_write(void *ctx,bool alias,uint32_t offset,uint32_t value,unsigned bytes)
{
    (void)ctx;
    volatile uint8_t *p=alias ? aperture+offset : linear+offset-heap_base;
    if (bytes==2) *(volatile uint16_t *)p=(uint16_t)value;
    else *(volatile uint32_t *)p=value;
}
/* fx-anim3d round 2 (lead decision 2026-11-22 item 1): a kernel-only
 * write-combined alias of the claimed heap for Mesa's texture uploads.
 * Linux v6.1 savage_bci.c savage_driver_firstopen maps the frame buffer of
 * every Savage _DRM_FRAME_BUFFER with _DRM_WRITE_COMBINING (for the Savage4
 * family one arch_phys_wc_add over fb and aperture; for the SuperSavage
 * drm_legacy_addmap's own MTRR), and Mesa 7.11.2 savagetex.c
 * savageUploadTexLevel stores the tiled texels through that map. Here the
 * client never maps video memory: the kernel's transfer of the client's
 * texture bytes (savage3d_mesa_transfer) is one CPU copy through this alias
 * after mesa_drm_texture_ticket's last verified reader retires; unrelated
 * work may keep running. Drain the alias before the next reader. Reads,
 * planes and teardown retain the full barrier. The alias exists
 * only while the heap claim is held and the framebuffer's MTRR range covers
 * every byte of the heap (mtrr_framebuffer_extend); it is revoked before the
 * claim is quiesced. Weak like owner.c's: fixtures without them keep the
 * uncached word stores. */
extern bool mtrr_framebuffer_extend(uint32_t, uint32_t) __attribute__((weak));
extern void *vmm_alias_write_combined(void *, uint32_t, uint32_t, uint32_t) __attribute__((weak));
static volatile uint8_t *heap_wc;
static void *heap_wc_window;
static uint32_t heap_wc_capacity;
static int heap_wc_logged=-1;
static void heap_wc_unmap(void)
{
    if (!heap_wc) return;
    cpu_write_drain();
    vmm_revoke_mmio(heap_wc_window,heap_wc_capacity);
    heap_wc=0;
}
static void heap_wc_map(const struct fb_device *fb)
{
    heap_wc_unmap();
    bool wc=false;
    uint64_t extent=(uint64_t)device->heap.first+device->heap.bytes;
    uint32_t claimed=heap_base>=device->heap.first && heap_base<heap_end() ? heap_end()-heap_base : 0;
    if (mtrr_framebuffer_extend && vmm_alias_write_combined && fb && fb->phys && claimed &&
        !(heap_base&(PAGE_SIZE-1u)) && (uint64_t)fb->phys+extent<=UINT32_MAX) {
        wc=mtrr_framebuffer_extend(fb->phys,(uint32_t)extent);
        uint32_t need=PAGE_ALIGN_UP(claimed);
        if (wc && heap_wc_capacity<need) {
            /* Reserved again only to grow. fx-kmod K2 (KM10.5): the smaller window goes back first
             * (heap_wc_unmap revoked its alias above), so SAVAGE.CKM's exit returns the only one. */
            if (heap_wc_window) vmm_release_mmio(heap_wc_window,heap_wc_capacity);
            heap_wc_window=vmm_reserve_mmio(need);
            heap_wc_capacity=heap_wc_window ? need : 0;
        }
        if (wc && heap_wc_window)
            heap_wc=vmm_alias_write_combined(heap_wc_window,heap_wc_capacity,fb->phys+heap_base,claimed);
    }
    /* Once per change: the heap is claimed again for every client. */
    int state=heap_wc ? 1 : wc ? 2 : 0;
    if (state!=heap_wc_logged)
        klog("[3d] texture-wc heap_first=%u bytes=%u wc=%d mapped=%d",heap_base,claimed,
            wc ? 1 : 0,heap_wc ? 1 : 0);
    heap_wc_logged=state;
}
static int memory_write_block(void *ctx,uint32_t offset,const void *src,uint32_t bytes)
{
    (void)ctx;
    if (!heap_wc) return -EOPNOTSUPP;
    if (!src || !bytes || offset<heap_base || heap_base>=heap_end() || bytes>heap_end()-heap_base ||
        offset-heap_base>heap_end()-heap_base-bytes) return -EINVAL;
    memcpy((void *)(uintptr_t)(heap_wc+(offset-heap_base)),src,bytes);
    cpu_write_drain();
    return 0;
}
static int enter(void *ctx,uint32_t generation)
{ (void)ctx; return fbdev_render3d_enter(generation); }
/* fx-q3scanout: a Mesa client whose front buffer is the scanout queued a
 * swap, or wrote its front buffer with the CPU, in the claim that now parks
 * or ends (savage3d.h scanout_written, raised after drm_visible names the
 * batch, so no proven park can come between): the lease's software pointer
 * drops its saved pixels (render3d.h fbdev_render3d_scanout_written;
 * presenter held, the claim's). Weak for the fixtures without fbdev. */
extern void fbdev_render3d_scanout_written(void) __attribute__((weak));
static void scanout_written_tell(void)
{
    if (!device || !device->scanout_written) return;
    device->scanout_written=false;
    if (fbdev_render3d_scanout_written) fbdev_render3d_scanout_written();
}
static void leave(void *ctx) { (void)ctx; scanout_written_tell(); fbdev_render3d_leave(); }
static void job_yield(void *ctx) { (void)ctx; fbdev_render3d_yield(); }
/* fx-q3disp: GPU backpressure waits sleep a tick (savage2d.h stream_sleep). */
static int job_sleep(void *ctx) { (void)ctx; return fbdev_render3d_sleep(); }
/* fx-gq3: a hung engine's or late event's line, sent before the reset
 * (savage2d.h stream_notice). Weak for the fixtures without fbdev. */
extern void fbdev_render3d_notice(const char *,unsigned) __attribute__((weak));
static void job_notice(void *ctx,const char *line,unsigned flush_ms)
{ (void)ctx; if (fbdev_render3d_notice) fbdev_render3d_notice(line,flush_ms); }
/* fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 6): before the
 * claim parks, fbdev learns whether anything the client queued writes the
 * scanout (a presentation's copy not proven complete: drm_visible >
 * drm_done, savage2d.h); if nothing does, the desktop's CPU presents go
 * through the parked claim (fbdev.c present_begin_cpu). Weak for the
 * fixtures without fbdev. */
extern void fbdev_render3d_park_screen(bool) __attribute__((weak));
static void mesa_park(void *ctx)
{
    (void)ctx;
    scanout_written_tell();   /* fx-q3scanout */
    if (fbdev_render3d_park_screen)
        fbdev_render3d_park_screen(device && device->engine && !device->engine->quarantined && device->engine->drm_visible<=device->engine->drm_done);
    fbdev_render3d_park();
}
static int mesa_resume(void *ctx,uint32_t generation) { (void)ctx; return fbdev_render3d_resume(generation); }
static bool safe_extent(uint32_t first,uint32_t bytes)
{
    if (first<0x100000 || !bytes || bytes>UINT32_MAX-first) return false;
    for (unsigned i=0;i<bootinfo_get()->e820_count;i++) {
        const struct ciuki_e820 *m=&bootinfo_get()->e820[i];
        if (m->type==CBI_E820_RAM && first<m->base+m->length && (uint64_t)first+bytes>m->base) return false;
    }
    return !(first<bootinfo_get()->kernel_end && (uint64_t)first+bytes>bootinfo_get()->kernel_start);
}
static int available_heap(const struct fb_device *fb,struct render3d_extent *heap,
                           uint32_t *free_bytes,uint32_t *largest_bytes)
{
    struct registry_inventory_copy inventory;
    registry_inventory(&inventory);
    uint32_t run=0,largest_first=heap->first;
    *free_bytes=*largest_bytes=0;
    uint32_t end=heap->first+heap->bytes;
    for (uint32_t at=heap->first;at<end;at+=4096) {
        if (probe_active && !((at-heap->first)%65536)) { int e=probe_checkpoint(0); if (e) return e; }
        uint64_t physical=(uint64_t)fb->phys+at;
        bool used=inventory.truncated;
        for (unsigned i=0;i<inventory.resource_count;i++) {
            const struct resource *r=&inventory.resources[i];
            if (r->type==RES_MMIO && r->state!=RS_RELEASED && physical<r->end && physical+4096>r->start) used=true;
        }
        if (used) run=0;
        else {
            *free_bytes+=4096; run+=4096;
            if (run>*largest_bytes) { *largest_bytes=run; largest_first=at+4096-run; }
        }
    }
    *heap=(struct render3d_extent){largest_first,*largest_bytes};
    return 0;
}
static bool release_proof(int handle,gen_t generation)
{
    if (device->engine && (!device->engine->cpu_safe || device->engine->event_pending)) return false;
    if (handle==claims[1] && generation==generations[1] && aperture) {
        vmm_revoke_mmio((void *)aperture,SAVAGE3D_ALIAS_BYTES); aperture=0;
    }
    if (handle==claims[0] && generation==generations[0] && linear) {
        heap_wc_unmap();   /* fx-anim3d round 2: drained and revoked first */
        vmm_revoke_mmio((void *)linear,heap_end()-heap_base); linear=0;
    }
    return true;
}
static int release_claims(void)
{
    int error=0;
    for (int i=1;i>=0;i--) if (claims[i]>=0) {
        const struct resource *r=registry_get(claims[i]);
        int e=r && r->state==RS_CLAIMED ? 0 : registry_quiesce(claims[i],generations[i],release_proof);
        if (!e) e=registry_release(claims[i],generations[i]);
        if (e) {
            klog("[3d] release_failed index=%d error=%d handle=%d generation=%u lease_generation=%u lease_state=%d",
                i,e,claims[i],generations[i],r ? r->generation : 0,r ? (int)r->state : -1);
            registry_quarantine(claims[i],generations[i]); error=e;
        }
        else claims[i]=-1;
    }
    return error;
}
static void lost_notify(void *ctx)
{
    (void)ctx;
    if (!fault_epoch_valid && savage2d_recovery_epoch) {
        fault_epoch=savage2d_recovery_epoch(device->engine); fault_epoch_valid=true;
    }
    for (unsigned i=0;i<2;i++) if (claims[i]>=0) registry_quarantine(claims[i],generations[i]);
}
/* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): the takeover
 * proof of a lost device's quarantined claims (render3d_lease_retire).
 * Round 3 (lead decision 2026-11-23 12:14 item 1): the 2D owner's full idle
 * proof, CPU-safe with no event pending, as release_claims' release_proof.
 * The fx-t29 3D-only containment (vendor reset, hung job proven offscreen,
 * not yet CPU-safe) lets the lost stop go on but never releases a claim:
 * they stay quarantined until a later stop proves the engine idle. Then
 * release_proof's revocation of the CPU aliases. */
static bool lost_idle(const struct savage2d *e) { return e && e->cpu_safe && !e->event_pending; }
static bool lost_proof(int handle,gen_t generation)
{
    const struct savage2d *e=device->engine;
    if (!lost_idle(e)) return false;
    if (handle==claims[1] && generation==generations[1] && aperture) {
        vmm_revoke_mmio((void *)aperture,SAVAGE3D_ALIAS_BYTES); aperture=0;
    }
    if (handle==claims[0] && generation==generations[0] && linear) {
        heap_wc_unmap();
        vmm_revoke_mmio((void *)linear,heap_end()-heap_base); linear=0;
    }
    return true;
}
/* fx-anim3d round 5: keep, the off-screen rows a take leaves to the 2D
 * cache (savage2d.h cache_keep_rows; 0 for every caller but the desktop's
 * animation client's reservation). */
static int cache_transfer_keep(bool take,uint32_t keep)
{
    if (take && device->engine) device->engine->cache_keep_rows=keep;
    int e=fbdev_render3d_cache(device->generation,savage2d_cache_transfer,device->engine,take);
    if (device->engine) device->engine->cache_keep_rows=0;
    if (!e) heap_keep_rows=take ? keep : 0;
    if (!e) cache_borrowed=take;
    else if (!take && cache_borrowed && e==-EBUSY) cache_return_pending=true;
    return e;
}
static int cache_transfer(bool take) { return cache_transfer_keep(take,0); }
/* fx-anim3d round 5: base is the first claimed heap byte (heap_base). */
static int claim_heap(const struct fb_device *fb,uint32_t alias,uint32_t base)
{
    if (base<device->heap.first || base>=heap_end()) return -EINVAL;
    heap_base=base;
    uint32_t bases[]={fb->phys+base,alias},sizes[]={heap_end()-base,SAVAGE3D_ALIAS_BYTES};
    int e=0;
    for (unsigned i=0;!e && i<2;i++) {
        claims[i]=registry_claim(RES_MMIO,bases[i],bases[i]+sizes[i],"savage-3d",false);
        if (claims[i]<0) { e=claims[i]; break; }
        generations[i]=registry_get(claims[i])->generation;
        e=registry_activate(claims[i],generations[i]);
    }
    if (!e) {
        if (!linear_window) {
            linear_capacity=16u*1024*1024;
            linear_window=vmm_reserve_mmio(linear_capacity);
        }
        if (!aperture_window) aperture_window=vmm_reserve_mmio(SAVAGE3D_ALIAS_BYTES);
        linear=linear_window ? vmm_replace_mmio(linear_window,linear_capacity,bases[0],sizes[0]) : 0;
        aperture=aperture_window ? vmm_replace_mmio(aperture_window,SAVAGE3D_ALIAS_BYTES,alias,SAVAGE3D_ALIAS_BYTES) : 0;
        if (!linear || !aperture) e=-ENOMEM;
    }
    return e;
}
static void return_heap(void *ctx)
{
    (void)ctx;
    if (!cache_borrowed) { cache_return_pending=false; return; }
    if (stopping || probe_active || device->lost ||
        (device->consumer && device->consumer->quarantined)) return;
    if (device->consumer && device->consumer->drm) return;
    if (device->consumer) for (unsigned i=0;i<R3D_CONTEXTS;i++)
        if (device->consumer->contexts[i].live && device->consumer->contexts[i].hardware) return;
    /* No live hardware context or referenced job remains. Pin the display
     * across revocation and cache return; contention defers until next attach
     * or detach/stop instead of releasing an unproved reservation. */
    if (fbdev_render3d_prepare(device->generation)) { cache_return_pending=true; return; }
    cache_return_pending=false;
    int e=release_claims();
    if (!e) e=cache_transfer(false);
    if (e && (claims[0]>=0 || claims[1]>=0)) {
        device->lost=true; lost_notify(0);
    }
    fbdev_render3d_prepared();
    klog("[3d] runtime state=release generation=%u triangles=%llu copies=%llu scanouts=%llu window_copies=%llu downloads=%llu download_pixels=%llu uploads=%llu upload_pixels=%llu upload_skips=%llu transfer_slices=%llu error=%d",
        device->generation,device->triangles-runtime_triangles,device->copies-runtime_copies,device->scanouts-runtime_scanouts,
        device->window_copies-runtime_window_copies,
        device->downloads-runtime_downloads,device->download_pixels-runtime_download_pixels,device->uploads-runtime_uploads,
        device->upload_pixels-runtime_upload_pixels,device->upload_skips-runtime_upload_skips,
        device->transfer_slices-runtime_transfer_slices,e);
    uint64_t deferred=device->consumer ? device->consumer->deferred_copies : 0;
    if (deferred>=runtime_deferred) deferred-=runtime_deferred; /* else a new service */
    klog("[3d] runtime ring generation=%u present_overlap=%u native_batches=%llu native_drains=%llu deferred_copies=%llu materialized=%llu captures=%llu",
        device->generation,device->present_overlap ? 1u : 0u,device->native_batches-runtime_native_batches,
        device->native_drains-runtime_native_drains,deferred,
        device->materialized-runtime_materialized,device->captures-runtime_captures);
}
static int reserve_heap(void *ctx)
{
    (void)ctx;
    if (device->lost || !device->qualified) return -ENODEV;
    /* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1): the
     * desktop's animation client names the off-screen rows its 2D cache
     * keeps (drm.c: CIUKI_DRM_DESKTOP_TOKEN, abi.h); every other client
     * takes the whole heap, as before. */
    uint32_t keep=device->consumer ? device->consumer->keep_rows : 0;
    uint32_t base=keep_base(keep);
    if (!base) return -ENOMEM;
    cache_return_pending=false;
    if (cache_borrowed && linear && aperture && heap_keep_rows==keep) return 0;
    /* Borrowed with another split (a return the presenter deferred): give
     * it back first; still borrowed, the OPEN is refused for now. */
    if (cache_borrowed) { return_heap(0); if (cache_borrowed) return -EBUSY; }
    /* A passing desktop draw, batch or cursor write holds the drawing domain
     * for a moment: retry for at most 100 ms (1 ms sleeps, no lock held but
     * the preparation pin) instead of turning the GL OPEN into a permanent
     * software context (f7-15 review). The pin keeps the mode stable. */
    int e=-EBUSY;
    for (unsigned attempt=0;attempt<100 && e==-EBUSY;attempt++) {
        if (attempt) task_sleep_ms(1);
        e=fbdev_render3d_prepare(device->generation);
    }
    if (e) return e;
    e=-EBUSY;
    for (unsigned attempt=0;attempt<100 && e==-EBUSY;attempt++) {
        if (attempt) task_sleep_ms(1);
        e=cache_transfer_keep(true,keep);
    }
    struct render3d_extent heap={0}; uint32_t required=0,free_bytes=0,largest=0;
    /* With rows kept the 2D engine's rows end at the kept rows, so the mode
     * heap is not recomputed (the qualified device->heap stands); the free run
     * must be exactly the claimed part: the kept rows stay the 2D owner's
     * claim, the rest is free for this client. mesa_open sizes its planes and
     * texture heap in that part (ENOMEM when they do not fit). */
    if (!e && !keep) e=mode_heap(device->engine,&pending_fb,bootinfo_get()->display.vram_bytes,&heap,&required);
    if (!e && keep) heap=(struct render3d_extent){base,heap_end()-base};
    if (!e) e=available_heap(&pending_fb,&heap,&free_bytes,&largest);
    /* A service's allocation addresses cannot change behind its back. */
    if (!e && (heap.first!=base || heap.first+heap.bytes!=heap_end() || (!keep && largest<required))) e=-EAGAIN;
    if (!e) e=claim_heap(&pending_fb,layout_key.alias,base);
    /* fx-anim3d round 2: Mesa clients' texture uploads through a
     * write-combined alias of the heap (not for the boot's qualification,
     * which keeps its own uncached stores). */
    if (!e) heap_wc_map(&pending_fb);
    if (e) {
        int released=release_claims();
        if (released) { device->lost=true; lost_notify(0); }
        else if (cache_borrowed) (void)cache_transfer(false);
    }
    fbdev_render3d_prepared();
    if (!e) {
        runtime_triangles=device->triangles; runtime_copies=device->copies; runtime_scanouts=device->scanouts; runtime_window_copies=device->window_copies;
        runtime_downloads=device->downloads; runtime_download_pixels=device->download_pixels;
        runtime_uploads=device->uploads; runtime_upload_pixels=device->upload_pixels; runtime_upload_skips=device->upload_skips; runtime_transfer_slices=device->transfer_slices;
        runtime_native_batches=device->native_batches; runtime_native_drains=device->native_drains;
        runtime_materialized=device->materialized; runtime_captures=device->captures;
        runtime_deferred=device->consumer ? device->consumer->deferred_copies : 0;
        /* fx-glperf2: native jobs use the retained ring under the same
         * display3d.cfg switch as the Mesa presentation (default off). */
        device->present_overlap=system_present_overlap_switch(); device->engine->drm_overlap=device->present_overlap;
        klog("[3d] runtime state=reserve generation=%u width=%u height=%u heap_first=%u heap_bytes=%u texture_bytes=%u transfer_bound_us=%u revalidate_bound_us=%u mode_ready_bound_us=%u keep_rows=%u claimed_first=%u",
            device->generation,device->mode_width,device->mode_height,device->heap.first,device->heap.bytes,device->texture_bytes,
            SAVAGE3D_READBACK_US,SAVAGE3D_REVALIDATE_US,SAVAGE3D_MODE_READY_US,keep,base);
    }
    return e;
}
static void probe_exit_request(void);
static int savage3d_owner_stop_run(struct savage2d *engine);
static int mesa_terminal_retire(struct savage2d *engine);
static void fault_cleanup(struct savage2d *,const struct fb_device *);
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.7.1): a 3D
 * stop that settled (0, every path) asks the probe worker to leave its
 * deferred retry wait (probe_exit_request: a store and a wake, no wait; this
 * runs under the presenter). A refusal keeps the worker as it is. The task
 * is reaped by savage3d_probe_join from the module's exit. */
int savage3d_owner_stop(struct savage2d *engine)
{
    int e=savage3d_owner_stop_run(engine);
    if (!e) probe_exit_request();
    return e;
}
static int savage3d_owner_stop_run(struct savage2d *engine)
{
    if (!device || device->engine!=engine) return 0;
    /* Mode revokes all old resources/grants. Only raster evidence survives. */
    stopping=true;
    device->qualified=false; engine->render3d_qualified=false;
    /* fx-t29 (review item 6): a full-size hang kept pending the 2D recovery.
     * While the 2D owner's 3D-only containment holds, nothing of this owner
     * can reach a 2D or visible byte: its claims, cache and raster evidence
     * stay until the re-initialised engine proves idle (ge_cleanup). Once
     * the containment is gone it is a loss, as before. */
    if (device->ge_pending) {
        if (savage2d_render3d_contained(engine)) { stopping=false; return 0; }
        device->ge_pending=false; device->lost=true; layout_key.valid=false; lost_notify(0);
    }
    /* A lost device keeps its claims quarantined until full idle. VRAM
     * retirement and retained AGP cleanup are independent. The failed
     * service remains closed; fault_cleanup requires a new activation and
     * complete cleanup before nominating a fresh qualification. */
    if (device->lost) {
        stopping=false; layout_key.valid=false;
        /* fx-t29: after a 3D hang whose vendor reset left the graphics engine
         * idle with an empty FIFO (SavageGEReset's test) and whose job was
         * proven to target offscreen 3D memory only, nothing of this owner
         * can reach a 2D or visible byte: its claims stay quarantined in the
         * registry and the 2D stop proceeds to its own re-initialisation. */
        if ((!engine->cpu_safe && !savage2d_render3d_contained(engine)) || engine->event_pending) {
            klog("[3d] stop_failed reason=device-lost error=%d generation=%u cpu_safe=%u event_pending=%u lost=1 quarantined=%u",
                -EIO,device->generation,engine->cpu_safe,engine->event_pending,engine->quarantined);
            return -EIO;
        }
        /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 1): with
         * the 2D owner's idle proof the owner takes its own quarantined
         * claims back (registry_offer_takeover, exact range, fresh
         * generation) and ends them as a CLAIMED rollback
         * (render3d_lease_retire): a device lost by a 3D fault never keeps
         * the next mode's framebuffer (the heap starts at the current mode's
         * first off-screen byte). The failed service stays quarantined;
         * only a separately qualified fresh service can run again. Round 3 (lead decision 2026-11-23 12:14 item 1): only the
         * full idle proof (CPU-safe, no event pending: lost_idle) releases;
         * under the 3D-only containment alone no takeover is offered and the
         * claims stay quarantined, as before, until a later stop proves the
         * engine idle. */
        if (device->consumer) device->consumer->admission=false;   /* as every family's lost stop */
        bool held=claims[0]>=0 || claims[1]>=0, idle=lost_idle(engine);
        int agp=idle ? mesa_terminal_retire(engine) : 0;
        int retired=0;
        /* An AGP allocation does not own either VRAM lease. Each idle-proven
         * range must retire even when the independent GART free fails. */
        if (idle) for (int i=1;i>=0;i--) if (claims[i]>=0) {
            int e=render3d_lease_retire(&claims[i],&generations[i],"savage-3d",lost_proof);
            if (e) retired=e;
        }
        bool released=held && claims[0]<0 && claims[1]<0;
        if (released) cache_borrowed=cache_return_pending=false; /* 2D stop retires this cache. */
        klog("[3d] stop state=%s generation=%u consumer=%u claims=%d/%d quarantined=%u retire_error=%d agp_error=%d cpu_safe=%u event_pending=%u",
            released ? "lost-released" : "lost-retained",
            device->generation,device->consumer!=0,claims[0],claims[1],engine->quarantined,retired,agp,
            engine->cpu_safe,engine->event_pending);
        if (retired) return retired;
        /* A contained, not fully idle engine may keep its offscreen leases.
         * Full-idle success must never leave a conflicting range behind. */
        return idle && (claims[0]>=0 || claims[1]>=0) ? -EIO : 0;
    }
    if (device->consumer) {
        int retired=mesa_terminal_retire(engine);
        if (retired) { stopping=false; return retired; }
        presenter_close=true;   /* fx-q3exit round 2: marker clears owed, not written here */
        int e=render3d_close(device->consumer);
        presenter_close=false;
        /* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 3): the
         * quarantine came only from a close the driver refused earlier (the
         * reap's idle proof failed then), this close ended the client, the
         * 2D owner proves the engine idle and no hardware fault is recorded
         * (no 2D quarantine, no 3D hang, the device not lost): the service
         * is closed normally and the stop goes on as a clean one, so the
         * next mode qualifies 3D again. A real fault keeps the path below. */
        if (e && render3d_close_refused_only(device->consumer,e) && engine->cpu_safe && !engine->event_pending &&
            !engine->quarantined && !engine->render3d_hang && !mesa_terminal_retire(engine)) {
            int closed=render3d_close_requalified(device->consumer);
            klog("[3d] stop state=refused-close-requalified close_error=%d error=%d generation=%u cpu_safe=%u event_pending=%u",
                e,closed,device->generation,engine->cpu_safe,engine->event_pending);
            e=closed;
        }
        /* fx-q3exit (trial upd12o: Quake III's timedemo closed by Alt+F4,
         * the service quarantined by a second DRM closer, the stop abandoned
         * and the savage-3d heap claim, from 800x600x16's first off-screen
         * byte, left over the desktop's 1024x768x32 framebuffer: VESA's
         * commit conflicted, no display for the rest of the boot). A
         * quarantined service with nothing in flight cannot reach the engine
         * any more; with the 2D owner's idle proof (CPU-safe, no event
         * pending: release_proof) its claims are released here, the service
         * stays retained and 3D stays off for the boot (device lost), and
         * the mode set goes on with the framebuffer free. A busy service or
         * an unproven engine keeps the refusal and every claim. */
        if (e && render3d_close_retained(device->consumer,e) && engine->cpu_safe && !engine->event_pending) {
            device->consumer->admission=false;
            device->lost=true; layout_key.valid=false;
            int released=release_claims();
            if (!released) cache_borrowed=cache_return_pending=false; /* 2D stop retires this cache. */
            klog("[3d] stop state=quarantined-released reason=consumer-close close_error=%d error=%d generation=%u claims=%d/%d cpu_safe=%u event_pending=%u",
                e,released,device->generation,claims[0],claims[1],engine->cpu_safe,engine->event_pending);
            stopping=false; return released;
        }
        if (e) {
            klog("[3d] stop_failed reason=consumer-close error=%d generation=%u busy=%u quarantined=%u",
                e,device->generation,device->consumer->busy,device->consumer->quarantined);
            stopping=false; return e;
        }
        device->consumer=0;
    }
    stopping=false;
    /* A 2D quarantine with proven idle (release_proof) releases normally. */
    if (!engine->cpu_safe || engine->event_pending) {
        klog("[3d] stop_failed reason=engine-not-idle error=%d generation=%u cpu_safe=%u event_pending=%u lost=0 quarantined=%u",
            -EIO,device->generation,engine->cpu_safe,engine->event_pending,engine->quarantined);
        layout_key.valid=false; return -EIO;
    }
    /* fx-t26: a quarantine taken by the reset after an optional gate's hang
     * (idle proven, nothing left changed) keeps the raster evidence: the
     * re-initialised engine re-validates the minimum before any admission. */
    if (engine->quarantined && !(engine->render3d_hang && engine->render3d_reset && engine->cpu_safe))
        layout_key.valid=false;
    int e=release_claims();
    if (!e) cache_borrowed=cache_return_pending=false; /* 2D stop retires this cache. */
    else layout_key.valid=false;
    return e;
}
static void qualification(void);
static void reap_probe(void);
/* fx-savage3d trial evidence: the first minimum job's firmware registers,
 * each as BAR0 offset and value, the MM48C24 handling and the job time.
 * fx-savage3d2: restored= is the MM48C24 readback at the end of the job
 * (left=1: still in S3's configuration because the engine never proved
 * idle), then the documents the sequence follows and one record per step
 * with the 2D owner's MM48C60 status (FIFO = used entries) and MM48C64
 * event before and after it. */
static void log_registers(const struct pci_func *pci)
{
    const struct savage3d_evidence *v=&device->evidence;
    if (!v->valid) return;
    klog("[3d] probe phase=registers bar0=%08x mm48c24=%08x mm48c18=%08x mm48c60=%08x mm48c64=%08x mm48c40=%08x mm850c=%08x mm48584=%08x mm485d4=%08x",
        pci ? pci->bar[0]&~15u : 0,v->bci_power,v->bci_control,v->status,v->event,v->tile0,v->agd,
        v->local_ctrl,v->zbuf_ctrl);
    klog("[3d] probe phase=power firmware=%08x clock3d=%s action=%s wrote=%08x readback=%08x restored=%08x left=%u job_us=%llu job_done=%u refusal=%s",
        v->bci_power,(v->bci_power&1u) ? "auto" : (v->bci_power&SAVAGE3D_POWER_3D_OFF) ? "off" : "on",
        v->power_written ? "vendor" : "kept",v->power_written,v->power_readback,v->power_restored,v->power_left,
        v->job_us,v->job_done,device->refusal ? device->refusal : "none");
    klog("[3d] probe phase=sequence power=s3ssav.dll-6.13.10.1290:MM48C24=1F17 mm850c=none:xorg-2.3.9-SetGBD_PM tile=MM48C40>>6:xorg-2.3.9 state=mesa-7.7-savage4 stream=linux-6.1-savage_state wait=bci-event:MM48C64 steps=%u",
        v->step_count);
    uint32_t fifo=device->engine ? device->engine->fifo_mask : 0;
    for (unsigned i=0;i<v->step_count && i<SAVAGE3D_STEPS;i++) {
        const struct savage3d_step *t=&v->steps[i];
        klog("[3d] probe phase=step index=%u name=%s reg=%08x value=%08x status_before=%08x fifo_before=%u status_after=%08x fifo_after=%u event=%08x us=%u error=%d",
            i,t->name,t->reg,t->value,t->status_before,t->status_before&fifo,t->status_after,t->status_after&fifo,
            t->event_after,t->us,t->error);
    }
    if (v->sample_count) {
        klog("[3d] probe phase=targets color=%08x depth=%08x texture=%08x copy=%08x size=64x64 native_z=inverted_d16",
            v->bases[0],v->bases[1],v->bases[2],v->bases[3]);
        klog("[3d] probe phase=texture_uploaded xy=0:0,8:8,16:0,24:8 values=%08x,%08x,%08x,%08x layout=pro_8x8",
            v->texture[0],v->texture[1],v->texture[2],v->texture[3]);
    }
    /* Groups stay well below the 256-byte log line limit. These are the
     * successfully emitted BCI values, never reads of dead MM485xx state. */
    for (unsigned i=0;i<v->state_count;i+=4) {
        unsigned n=v->state_count-i; if (n>4) n=4;
        klog("[3d] probe phase=state_words first=%u count=%u values=%08x,%08x,%08x,%08x",
            i,n,v->state[i],n>1 ? v->state[i+1] : 0,n>2 ? v->state[i+2] : 0,n>3 ? v->state[i+3] : 0);
    }
    for (unsigned i=0;i<v->vertex_count;i+=4) {
        unsigned n=v->vertex_count-i; if (n>4) n=4;
        klog("[3d] probe phase=vertex_words first=%u count=%u values=%08x,%08x,%08x,%08x",
            i,n,v->vertex[i],n>1 ? v->vertex[i+1] : 0,n>2 ? v->vertex[i+2] : 0,n>3 ? v->vertex[i+3] : 0);
    }
    static const uint8_t xy[SAVAGE3D_PROBE_POINTS][2]={{16,16},{48,12},{12,48},{63,63}};
    for (unsigned i=0;i<v->sample_count;i++) {
        const struct savage3d_probe_sample *s=&v->samples[i];
        klog("[3d] probe phase=sample stage=%s valid=%x status=%08x fifo=%u event=%08x tile_color=%08x tile_depth=%08x us=%u error=%d",
            s->stage,s->valid,s->status,s->status&fifo,s->event,s->tile_color,s->tile_depth,s->us,s->error);
        for (unsigned j=0;j<SAVAGE3D_PROBE_POINTS;j++)
            klog("[3d] probe phase=pixel stage=%s xy=%u:%u color=%08x physical=%08x copy=%08x z_native=%04x",
                s->stage,xy[j][0],xy[j][1],s->color[j],s->physical_color[j],s->copy[j],s->depth[j]);
    }
    for (unsigned i=0;i<3;i++) {
        const struct savage3d_probe_result *s=&v->results[i];
        if (s->valid)
            klog("[3d] probe phase=minimum_result round=%u color=%08x copy=%08x z=%u edge=%08x outside=%08x outside_z=%u failures=%02x oracle=%s",
                i+1,s->color,s->copy,s->depth,s->edge,s->outside_color,s->outside_depth,s->failures,
                savage3d_precision_gate ? "host_gate" : "diagnostic");
    }
    if (v->minimum_read) {
        klog("[3d] probe phase=minimum_pixels color=%08x copy=%08x depth=%u second=%08x outside=%08x outside_depth=%u",
            v->minimum_color,v->minimum_copy,v->minimum_depth,v->minimum_second,v->minimum_outside,
            v->minimum_depth_outside);
        klog("[3d] probe phase=minimum_layout color_base=%08x depth_base=%08x texture_base=%08x copy_base=%08x texture_shadow0=%08x",
            v->minimum_base[0],v->minimum_base[1],v->minimum_base[2],v->minimum_base[3],v->minimum_texel);
    }
    if (v->minimum_state_valid) {
        const uint32_t *s=v->minimum_state;
        klog("[3d] probe phase=minimum_state local=%08x tex0=%08x tex1=%08x addr0=%08x addr1=%08x blend0=%08x blend1=%08x desc=%08x",
            s[0],s[1],s[2],s[3],s[4],s[5],s[6],s[7]);
        klog("[3d] probe phase=minimum_state fog=%08x stencil=%08x zctrl=%08x zbase=%08x dest=%08x draw0=%08x draw1=%08x zwater=%08x dwater=%08x",
            s[8],s[9],s[10],s[11],s[12],s[13],s[14],s[15],s[16]);
    }
    if (v->minimum_draw_valid) for (unsigned i=0;i<3;i++) {
        const uint32_t *p=v->minimum_draw+1+i*7;
        klog("[3d] probe phase=minimum_vertex index=%u command=%08x x=%08x y=%08x z=%08x w=%08x color=%08x u=%08x v=%08x",
            i,v->minimum_draw[0],p[0],p[1],p[2],p[3],p[4],p[5],p[6]);
    }
    for (unsigned i=0;i<v->diagnostic_count && i<2;i++)
        klog("[3d] probe phase=minimum_diagnostic texture=0 depth_test=%u error=%d color=%08x copy=%08x depth=%u admission=refused",
            i,v->diagnostic[i].error,v->diagnostic[i].color,v->diagnostic[i].copy,v->diagnostic[i].depth);
    if (v->copy_words[0]) {
        const uint32_t *p=v->copy_words;
        klog("[3d] probe phase=copy_words setup=%08x dest=%08x dest_bd=%08x source=%08x source_bd=%08x cmd=%08x src_xy=%08x dst_xy=%08x wh=%08x",
            p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7],p[8]);
    }
    if (v->sweep_ran) {
        klog("[3d] probe phase=sweep_summary cases=%u limit=%u working_mask=%08x error=%d admission=refused tile_selector=1 linear_3d=unsupported dest_bit7=trial_only base_2k=%08x base_qword=%08x",
            v->sweep_count,SAVAGE3D_SWEEP_CASES,v->sweep_working,v->sweep_error,
            (v->minimum_base[0]>>11)<<8,(v->minimum_base[0]>>3)&0x003fff00u);
        for (unsigned i=0;i<v->sweep_count && i<SAVAGE3D_SWEEP_CASES;i++) {
            const struct savage3d_sweep_result *s=&v->sweep[i];
            klog("[3d] probe phase=sweep index=%u name=%s bpp=%u mask=%08x valid=%x failures=%x error=%d working=%u status=%08x event=%08x us=%u reset=%x",
                i,s->name,s->format,s->mask,s->valid,s->failures,s->error,
                !!(v->sweep_working&(1u<<i)),s->status,s->event,s->us,s->reset);
            klog("[3d] probe phase=sweep_state index=%u local=%08x tex0=%08x blend0=%08x dest=%08x draw0=%08x draw1=%08x copy=4bcc0900",
                i,s->state[0],s->state[1],s->state[5],s->state[12],s->state[13],s->state[14]);
            for (unsigned p=0;p<4;p++)
                klog("[3d] probe phase=sweep_pixel index=%u point=%u before_copy=%08x after_copy=%08x copy=%08x z=%u linear_view=%08x",
                    i,p,s->before[p],s->after[p],s->copy[p],s->depth[p],s->linear[p]);
        }
    }
}
/* fx-q3native: a client (the GL OPEN/DRM_OPEN of a full-screen game, on its
 * own thread) that reaches a cached-functional revalidation while the
 * lease's 2D activation still holds the display (fbdev answers -EBUSY:
 * accel marker/initialization, a mode change, another preparation pin)
 * waits for that activation in the same bound as the mode_ready path below,
 * as a Windows ICD's context creation does not fail because the display
 * driver is completing a mode set. Only the client waits; the display
 * worker's attach keeps the immediate answer. A waiting client excludes
 * other callers from the admission branches for its duration. */
extern bool fbdev_render3d_mode_refused(uint32_t) __attribute__((weak));
static bool revalidation_waiting;
static int revalidation_pin(uint32_t generation)
{
    uint64_t started=probe_now();
    int e=-EBUSY;
    revalidation_waiting=true;
    for (unsigned tries=0;tries<SAVAGE3D_MODE_READY_US/1000 && e==-EBUSY;tries++) {
        const struct fb_device *fb=fbdev_get();
        if (probe_active || device->lost || !fb || fb->generation!=generation ||
            pending_fb.generation!=generation) { e=-ENODEV; break; }
        if (probe_now()-started>=SAVAGE3D_MODE_READY_US) { e=-ETIMEDOUT; break; }
        if (fbdev_render3d_mode_refused && fbdev_render3d_mode_refused(generation)) { e=-ENODEV; break; }
        task_sleep_ms(1);
        e=fbdev_render3d_prepare(generation);
    }
    if (e==-EBUSY) e=-ETIMEDOUT;
    revalidation_waiting=false;
    klog("[3d] probe phase=revalidate_wait generation=%u waited_us=%llu bound_us=%u result=%d",
        generation,probe_now()-started,SAVAGE3D_MODE_READY_US,e);
    return e;
}
static int owner_prepare(uint32_t generation,bool client);
int savage3d_owner_prepare(uint32_t generation)
{ return owner_prepare(generation,true); }
static int owner_prepare(uint32_t generation,bool client)
{
    if (!device) return -ENODEV; /* no bound Savage owner: nothing to admit */
    if (device->lost || device->ge_pending || refused_boot || state_unreadable) return -ENODEV;
    if (device->qualified && !device->lost && !probe_active && generation==device->generation &&
        device->engine->active && !device->engine->quarantined) return 0;
    /* Queries precede GL format selection. Wait on the client, outside the
     * display worker's wire deadline; never return a transient software cap
     * merely because the boot worker has not run yet. Frozen clocks are
     * bounded by the iteration count too. No presenter lock is held here. */
    if (!layout_key.valid && pending_engine && generation!=scheduled_generation) {
        const struct fb_device *fb=fbdev_get();
        if (fb && fb->generation==generation) savage3d_boot_diagnostic(pending_engine,fb);
    }
    if (probe_task && !(layout_key.valid && __atomic_load_n(&probe_ready,__ATOMIC_ACQUIRE)) &&
        ((!__atomic_load_n(&probe_finished,__ATOMIC_ACQUIRE) &&
        !(__atomic_load_n(&probe_ready,__ATOMIC_ACQUIRE) && generation==pending_fb.generation)) ||
        (!layout_key.valid && generation!=pending_fb.generation))) {
        /* A fault recovery is background work, never a game-start wait. */
        if (functional_seen) return -EAGAIN;
        uint64_t started=probe_now();
        unsigned tries=0;
        bool done=false;
        if (!client_wait_started) { client_wait_start=started; client_wait_started=true; }
        while (tries<SAVAGE3D_PROBE_CLIENT_US/1000 && probe_now()-started<SAVAGE3D_PROBE_CLIENT_US &&
            client_wait_sleeps<SAVAGE3D_PROBE_CLIENT_US/1000 &&
            probe_now()-client_wait_start<SAVAGE3D_PROBE_CLIENT_US) {
            bool finished=__atomic_load_n(&probe_finished,__ATOMIC_ACQUIRE);
            const struct fb_device *fb=fbdev_get();
            /* A client can switch modes before the boot worker first runs.
             * Retire that obsolete worker and nominate the current mode in
             * the same wait budget, even without another desktop frame. */
            bool obsolete=finished && !layout_key.valid && generation!=pending_fb.generation &&
                fb && fb->generation==generation;
            if (obsolete) {
                reap_probe();
                if (!probe_task) savage3d_boot_diagnostic(pending_engine,fb);
            }
            done=!probe_task ||
                (!obsolete && finished) ||
                (__atomic_load_n(&probe_ready,__ATOMIC_ACQUIRE) && generation==pending_fb.generation);
            if (done) break;
            if (probe_task==task_current()) return -EBUSY;
            tries++; client_wait_sleeps++;
            task_sleep_ms(1);
        }
        if (!done) done=!probe_task ||
            (__atomic_load_n(&probe_finished,__ATOMIC_ACQUIRE) &&
             (layout_key.valid || generation==pending_fb.generation)) ||
            (__atomic_load_n(&probe_ready,__ATOMIC_ACQUIRE) && generation==pending_fb.generation);
        if (done || !client_wait_timeout)
            klog("[3d] probe phase=client_wait generation=%u waited_us=%llu bound_us=%u result=%s",
                generation,probe_now()-started,SAVAGE3D_PROBE_CLIENT_US,done ? "finished" : "timeout");
        if (!done) client_wait_timeout=true;
        if (!done) return -ETIMEDOUT;
    }
    if (revalidation_waiting && !(device->qualified && generation==device->generation)) return client ? -EBUSY : -ENODEV;
    /* fx-q3native (img55 trial log): a revalidation request belongs to the
     * generation whose 2D activation reported it (pending_fb). The desktop
     * restored after a DOS full-screen session reported one that no 3D
     * client consumed; it suppressed this wait for the next lease's own
     * generation, so Quake III's DRM_OPEN during that lease's 2D activation
     * got -ENODEV, an open on a backend-less service (-EACCES) and the
     * legacy encoder for the whole session. The display worker's attach
     * keeps its earlier answer (no new wait on the worker). */
    bool blocking_request=client ? revalidation_pending && generation==pending_fb.generation : revalidation_pending;
    if (layout_key.valid && (generation!=device->generation || !device->qualified) && !blocking_request && !probe_active) {
        /* The full-screen lease can reach GL before the new mode's 2D
         * marker worker or first presentation. Wait without presenter for
         * that activation, then nominate the cached resource rebind ourselves. */
        uint64_t started=probe_now(),until=started+SAVAGE3D_MODE_READY_US;
        int ready=-EBUSY;
        for (unsigned tries=0;tries<SAVAGE3D_MODE_READY_US/1000 && ready==-EBUSY;tries++) {
            ready=fbdev_render3d_prepare(generation);
            if (!ready) fbdev_render3d_prepared();
            else if (ready==-EBUSY) {
                /* fx-q3lease3: 2D of this mode was refused; it cannot become
                 * ready in this bound. Answer at once (-ENODEV: software). */
                if (fbdev_render3d_mode_refused && fbdev_render3d_mode_refused(generation)) { ready=-ENODEV; break; }
                if (probe_now()>=until) { ready=-ETIMEDOUT; break; }
                task_sleep_ms(1);
            }
        }
        klog("[3d] probe phase=mode_ready generation=%u waited_us=%llu bound_us=%u result=%d",
            generation,probe_now()-started,SAVAGE3D_MODE_READY_US,ready);
        /* A client's bounded wait that expired is transient: the game's
         * OPEN reports ETIMEDOUT and retries instead of taking software. */
        if (ready) return client && (ready==-ETIMEDOUT || ready==-EBUSY) ? -ETIMEDOUT : -ENODEV;
        const struct fb_device *fb=fbdev_get();
        if (!fb || fb->generation!=generation) return -ENODEV;
        savage3d_boot_diagnostic(device->engine,fb);
    }
    if (revalidation_pending && generation==pending_fb.generation && !probe_active) {
        revalidation_pending=false;
        /* fx-3dgate: mode/lease generations revoke resources, not functional
         * evidence. Rebind the heap under the owner's pin; no raster probe,
         * readback, marker I/O or scratch allocation on a game start. Real
         * hangs invalidate admission in the backend's fault/reset path. */
        if (!pending_engine->active || pending_engine->quarantined ||
            !pending_engine->cpu_safe || pending_engine->event_pending ||
            device->lost || pending_regs.valid) { admission_refused_generation=generation; return -ENODEV; }
        int e=fbdev_render3d_prepare(generation);
        if (e==-EBUSY && client) e=revalidation_pin(generation);
        if (e) { revalidation_pending=true; return e; }
        device->generation=generation; device->engine=pending_engine;
        e=cache_transfer(true);
        struct render3d_extent heap={0}; uint32_t required=0,free_bytes=0,largest=0;
        if (!e) e=mode_heap(pending_engine,&pending_fb,bootinfo_get()->display.vram_bytes,&heap,&required);
        if (!e) e=available_heap(&pending_fb,&heap,&free_bytes,&largest);
        if (!e && largest<required) e=-ENOMEM;
        if (cache_borrowed) {
            int returned=cache_transfer(false);
            if (!e) e=returned;
        }
        if (!e) {
            device->heap=heap; device->texture_bytes=SAVAGE3D_TEXTURE_MIN;
            select_target(&pending_fb);
            device->qualified=pending_engine->render3d_qualified=true;
            last_report.qualified=true; last_report.error=0;
            last_report.result="qualified"; last_report.reason=device->upstream ? "upstream_dri" : "functional_cache";
            klog("[3d] admission source=%s generation=%u width=%u height=%u probe=skipped hardware=1",
                device->upstream ? "upstream_dri" : "functional_cache",generation,pending_fb.width,pending_fb.height);
        } else revalidation_pending=true;
        fbdev_render3d_prepared();
        /* fx-glqual: a definitive refusal of this generation's cached
         * admission (no heap for the mode, ...) ends its "pending" state
         * for the metadata QUERY; a later success clears it. */
        admission_refused_generation=e ? generation : 0;
        if (e) return e;
    }
    /* A qualification still finishing (marker clear, claim/cache return)
     * admits nothing yet; the native refresh attaches once it is done. */
    if (!device->qualified || probe_active || device->lost || generation!=device->generation) return -ENODEV;
    return 0;
}
/* fx-glqual (upd12p trial log, Quake III's second run, lines 3241-3282): the
 * GL provider's metadata QUERY at wglCreateContext reached the display
 * worker while the lease's 2D activation was still running. The worker's
 * attach (owner_prepare, client=false) found the revalidation request the
 * desktop's own mode restore had left after the first game (pending_fb: the
 * desktop's generation, no 3D client consumed it), skipped the mode_ready
 * wait (the worker never waits for a request, fx-q3native) and answered
 * -ENODEV: a backend-less service whose caps had no features, which
 * opengl32 recorded as "target_unqualified". The worker keeps its immediate
 * answer; this read-only predicate tells the QUERY that the answer is
 * transient: the cached functional admission of this generation is
 * nominated once its 2D activation reports (savage3d_boot_diagnostic from
 * the activation's record hook, then the worker's periodic refresh or a
 * client's prepare), or the boot qualification is still running. No pin,
 * no wait, no qualification start (wine9-direct3d-port.md, Private
 * capability query); a refused mode, a lost or refused device, a fault
 * recovery or a definitive admission refusal is no pending admission, and
 * neither is a mode with nothing in progress: no 2D activation or 3D pin
 * (fbdev_attempts_busy) and no request of its own (a mode without a 2D
 * activation answers unqualified at once instead of after the client's
 * bound).
 * fx-hlpanic: "no wait" is no qualification wait only. The last step reads
 * the 2D refusal under the fbdev presenter kmutex
 * (fbdev_render3d_mode_refused), so this may sleep: thread context with
 * interrupts enabled (render3d.h admission_pending). */
extern bool fbdev_attempts_busy(void) __attribute__((weak));
bool savage3d_owner_admission_pending(uint32_t generation)
{
    const struct fb_device *fb=fbdev_get();
    if (!device || device->lost || device->refused || device->ge_pending || refused_boot || state_unreadable ||
        !fb || !fb->present || !generation || fb->generation!=generation || admission_refused_generation==generation)
        return false;
    if (device->qualified && generation==device->generation && !probe_active) return false;   /* admitted */
    bool probing=probe_task && !__atomic_load_n(&probe_finished,__ATOMIC_ACQUIRE);
    /* A fault recovery's re-run is background work, never a game-start
     * wait (owner_prepare answers clients -EAGAIN): software meanwhile. */
    if (probing ? functional_seen && !layout_key.valid : !layout_key.valid) return false;
    bool own_request=revalidation_pending && pending_fb.generation==generation;
    bool activating=fbdev_attempts_busy && fbdev_attempts_busy();
    if (!probing && !own_request && !activating) return false;
    return !(fbdev_render3d_mode_refused && fbdev_render3d_mode_refused(generation));
}
int savage3d_owner_attach(struct render3d_service *s,const struct render3d_host *host,uint32_t generation)
{
    int e=owner_prepare(generation,false); if (e) return e;
    if (device->consumer) return -EBUSY;
    render3d_init(s,host,generation,savage3d_backend(),device,device->heap);
    device->consumer=s; return 0;
}
/* Qualification/revalidation is serialized by probe_active. Charge all
 * scratch services, shadows and staging together, including page rounding,
 * prefixes and retained quarantine, under the existing render3d RAM ceiling.
 * Physical ownership is accounted by desktop_buffer_alloc to MM_IO_REQUEST. */
static uint32_t probe_resident_bytes;
/* A failed qualification owns this service through host_alloc, whereas an
 * attached consumer belongs to the transport. Keep that ownership until its
 * CPU storage has also been collected after physical retirement. */
static struct render3d_service *retained_scratch;
static void *host_alloc(void *ctx,size_t bytes)
{
    (void)ctx;
    if (!bytes || bytes > R3D_RAM_LIMIT - 8) return 0;
    uint32_t extent=(uint32_t)bytes+8;
    uint32_t charge=(extent+PAGE_SIZE-1)&~(PAGE_SIZE-1);
    uint32_t backend=savage3d_backend()->resident_bytes;
    if (backend>R3D_RAM_LIMIT-probe_resident_bytes ||
        charge>R3D_RAM_LIMIT-probe_resident_bytes-backend) return 0;
    probe_resident_bytes+=charge;
    uint32_t *p=desktop_buffer_alloc(extent,MM_IO_REQUEST);
    if (!p) { probe_resident_bytes-=charge; return 0; }
    p[0]=extent; p[1]=charge; return p+2;
}
static void host_free(void *ctx,void *data)
{
    (void)ctx;
    if (data) {
        uint32_t *p=(uint32_t *)data-2, charge=p[1];
        desktop_buffer_free(p,p[0],MM_IO_REQUEST);
        probe_resident_bytes-=charge;
    }
}
static uint64_t host_now(void *ctx)
{ (void)ctx; return device->engine->io.now_us(device->engine->io.ctx); }
/* fx-t31 (T23 img31c BOOT.LOG 499: 800x600 full-size phase 2 refused at
 * 80:224, channel_error=4; 640x480 and 1024x768 passed at 3). The gate
 * textures were ramps 96+x*32/side that jump back by 32 levels from texel
 * side-1 to texel 0. Phase 2 samples them with REPEAT at 16 repeats, a
 * bilinear-mip and a trilinear unit, so the seam cell is filtered once per
 * repeat; at 800x600 a sampled row (224) falls inside it. There the
 * admitted sampling policy alone (1/16 texel, 1/16 octave,
 * savage-fullsize-admission.md round 2) moves the bilinear result by two
 * levels, and the chip's accepted three-level deviation adds to it, so a
 * flat three-level comparison cannot hold on a seam. RE046-B documents no
 * LOD or filter arithmetic and Mesa 7.7 savagetex.c 52-55 records the
 * family's LOD as only approximately GL's. The ramp is now a triangle wave
 * of the same range (0..32), continuous across the wrap; levels of four
 * texels or less are flat (no wave fits), as the small mips of fx-t24. */
static unsigned gate_ramp(unsigned x,unsigned side)
{
    if (side<8) return 16;
    unsigned t=x*64/side;
    return t<32 ? t : 64-t;
}
static int scratch_create(struct render3d_service **out,unsigned width,unsigned height,bool full,bool hardware)
{
    /* The existing inventory-derived pool must contain both mip chains and
     * their guards. This is preflight, never a larger VRAM claim or limit. */
    if (full && hardware && device->texture_bytes<480u*1024) return -ENOMEM;
    struct render3d_service *s=host_alloc(0,sizeof(*s)); if (!s) return -ENOMEM;
    const struct render3d_host host={0,host_alloc,host_free,host_now,0};
    render3d_init(s,&host,device->generation,0,0,(struct render3d_extent){0});
    s->allocation_checkpoint=probe_checkpoint;
    uint32_t context;
    int e=render3d_create_context(s,1,R3D_SOFTWARE,&context);
    const enum render3d_kind kinds[]={device->color565_testing ? R3D_COLOR565 : R3D_COLOR,
        device->depth24_testing ? R3D_D24S8 : R3D_D16,R3D_TEXTURE,
        device->color565_testing ? R3D_LINEAR565 : R3D_LINEAR_COLOR,R3D_TEXTURE};
    uint32_t at=device->heap.first,tex_at=device->heap.first+device->heap.bytes-device->texture_bytes;
    for (unsigned i=0;!e && i<(full ? 5u : 4u);i++) {
        e=probe_checkpoint(0); if (e) break;
        uint32_t resource;
        uint32_t *pixels=(void *)s->ring[2];
        if (full && kinds[i]==R3D_TEXTURE) {
            unsigned base=i==2 ? 256 : 128,levels=i==2 ? 9 : 8;
            /* The copied texture outlives this bounded staging allocation.
             * Never use a 64 KiB command-ring slot for a 256-square image. */
            pixels=host_alloc(0,base*base*4*2);
            if (!pixels) { e=-ENOMEM; break; }
            struct render3d_texture_desc desc={.format=R3D_ARGB8888,.width=base,.height=base,.levels=levels};
            unsigned offset=0;
            for (unsigned level=0,side=base;level<levels;level++,side=side>1 ? side/2 : 1) {
                for (unsigned y=0;y<side && !e;y++) {
                    e=probe_checkpoint(0); if (e) break;
                    for (unsigned x=0;x<side;x++)
                    pixels[offset+y*side+x]=0xff000000u|((96+gate_ramp(x,side)+level*4)<<16)|((112+gate_ramp(y,side)+level*4)<<8)|(128+level*4+i);
                }
                desc.image[level]=(struct render3d_texture_image){pixels+offset,side*side*4,side*4};
                offset+=side*side;
            }
            if (!e) e=render3d_create_texture(s,1,context,&desc,&resource);
            host_free(0,pixels);
        } else {
            if (i==2) for (unsigned j=0;j<32*16;j++) pixels[j]=(j%32)<16 ? 0xff4080c0u : 0xffc04080u;
            e=render3d_create_resource(s,1,context,kinds[i],i==2 ? 32 : width,i==2 ? 16 : height,
                i==2 ? pixels : 0,i==2 ? 32*16*4 : 0,&resource);
        }
        if (!e && hardware) {
            struct render3d_resource *r=&s->contexts[0].resources[i];
            r->hardware=true; r->offset=kinds[i]==R3D_TEXTURE ? tex_at : at;
            e=savage3d_backend()->layout(device,r);
            if (kinds[i]==R3D_TEXTURE) tex_at+=r->reserved; else at+=r->reserved;
            if (at>device->heap.first+device->heap.bytes-device->texture_bytes || tex_at>device->heap.first+device->heap.bytes) e=-ENOMEM;
        }
    }
    if (e) { (void)render3d_close(s); host_free(0,s); return e; }
    *out=s; return 0;
}
static int fullsize_diagnostic(struct render3d_service **scratch)
{
    /* Minimum probe has completed/restored. Scratch allocation and scalar
     * reference rendering never occur inside presenter/engine ownership. */
    if (*scratch) { (void)render3d_close(*scratch); host_free(0,*scratch); *scratch=0; }
    struct render3d_service *reference=0;
    probe_phase(0,"fullsize_prepare",0,true,0);
    device->fullsize_testing=true; preparing=true;
    int e=scratch_create(scratch,device->mode_width,device->mode_height,true,true);
    device->fullsize_testing=false;
    if (!e) e=scratch_create(&reference,device->mode_width,device->mode_height,true,false);
    preparing=false;
    probe_phase(0,"fullsize_prepare",0,false,e);
    if (!e) {
        device->consumer=*scratch;
        e=savage3d_fullsize_probe(device,reference);
        device->consumer=0;
    }
    if (reference) { (void)render3d_close(reference); host_free(0,reference); }
    /* fx-t30: x/y name the sampled pixel of a comparison refusal (img30:
     * 15:0, on the hypotenuse); expected/actual are its reference/hardware
     * words. -1 for any other outcome (review F4). */
    bool full_sample=e && device->failed_phase==9 && device->fail_valid;
    bool precision_sample=!e && !device->perspective_qualified && device->precision_error==-EILSEQ && device->fail_valid;
    klog("[3d] fullsize result=%s error=%d width=%u height=%u samples=%u reference=%08x hardware=%08x channel_error=%u depth_error=%u elapsed_us=%llu phase=%u guard=%u quarantined=%u x=%d y=%d",
        !e ? "qualified" : "refused",e,device->mode_width,device->mode_height,device->sample_count,
        device->reference_checksum,device->hardware_checksum,device->max_channel_error,device->max_depth_error,
        device->fullsize_us,device->failed_phase,device->guard_offset,device->lost,
        full_sample ? (int)device->fail_x : -1,full_sample ? (int)device->fail_y : -1);
    /* fx-t31: allowance= is the envelope's final channel allowance (one
     * level, savage-fullsize-admission.md round 2). */
    /* fx-t34: steps/max_steps are the oracle's work (6.0 us per step on
     * the T23, savage3d_precision.h); capped=1 names a refusal ended by a
     * step bound rather than an exhausted search. */
    klog("[3d] precision result=%s error=%d delta_q16=%u filter_bits=%u lod_delta_q8=16 allowance=%u phase=%u samples=%u levels0=%u levels1=%u expected=%08x actual=%08x x=%d y=%d steps=%u max_steps=%u capped=%u",
        !savage3d_precision_gate && !device->precision_error ? "not_gated" : device->perspective_qualified ? "qualified" : "refused",device->precision_error,
        device->sample_delta_q16,device->filter_fraction_bits,1u /* PRECISION_COLOR_ALLOWANCE, savage3d_precision.h */,device->precision_phase,device->precision_samples,
        device->measured_filter_levels[0],device->measured_filter_levels[1],device->expected,device->actual,
        precision_sample ? (int)device->fail_x : -1,precision_sample ? (int)device->fail_y : -1,
        device->precision_steps,device->precision_pixel_steps,(unsigned)device->precision_capped);
    /* fx-t31 review: the hardware sampling profile (savage3d.c
     * precision_profile): row 0 red at x= for the perspective ramp, the
     * affine ramp, the mip-level texture (red=16*LOD+8) and the texel-centre
     * pattern. Evidence for the next trial, never a decision input. */
    static const char *const kinds[SAVAGE3D_PROFILE_KINDS]={"perspective","affine","mip","centre","mip_persp","mip_nearest"};
    const struct savage3d_precision_profile *pf=&device->profile;
    for (unsigned kind=0;kind<SAVAGE3D_PROFILE_KINDS;kind++) {
        char xs[SAVAGE3D_PROFILE_POINTS*5],reds[SAVAGE3D_PROFILE_POINTS*4]; unsigned nx=0,nr=0;
        for (unsigned i=0;i<SAVAGE3D_PROFILE_POINTS;i++) {
            nx+=(unsigned)ksnprintf(xs+nx,sizeof(xs)-nx,"%s%u",i ? "," : "",pf->x[i]);
            nr+=(unsigned)ksnprintf(reds+nr,sizeof(reds)-nr,"%s%u",i ? "," : "",pf->valid[kind] ? pf->red[kind][i] : 0);
        }
        klog("[3d] precision_profile kind=%s width=%u height=%u row=0 valid=%u error=%d engine_us=%llu elapsed_us=%llu x=%s red=%s",
            kinds[kind],device->mode_width,device->mode_height,pf->valid[kind],
            pf->valid[kind] ? 0 : pf->error,(unsigned long long)pf->us,(unsigned long long)pf->elapsed_us,xs,reds);
    }
    return e;
}
static int attachment_diagnostic(struct render3d_service **scratch,bool depth24)
{
    device->fail_valid=false;
    /* Never started after a budget overrun or an integrity failure. */
    if (!device->fullsize_qualified || device->lost) return -ENODEV;
    if (budget_reason) return -ETIMEDOUT;
    const char *prepare=depth24 ? "d24s8_prepare" : "rgb565_prepare";
    if (*scratch) { (void)render3d_close(*scratch); host_free(0,*scratch); *scratch=0; }
    struct render3d_service *reference=0;
    probe_phase(0,prepare,0,true,0);
    device->depth24_testing=depth24; device->color565_testing=!depth24; device->fullsize_testing=true; preparing=true;
    int e=scratch_create(scratch,device->mode_width,device->mode_height,true,true);
    device->fullsize_testing=false;
    if (!e) e=scratch_create(&reference,device->mode_width,device->mode_height,true,false);
    preparing=false;
    probe_phase(0,prepare,0,false,e);
    if (!e) {
        device->consumer=*scratch;
        e=depth24 ? savage3d_depth24_probe(device,reference) : savage3d_color565_probe(device,reference);
        device->consumer=0;
    }
    device->depth24_testing=device->color565_testing=false;
    if (reference) { (void)render3d_close(reference); host_free(0,reference); }
    /* fx-t31: allowance= names the comparison rule of the format: D24S8
     * depth words truncated to SAVAGE3D_D24_SIGNIFICANT_BITS significant bits
     * (the largest step, 2^(24-16)); RGB565 one packed quantum (at most 9
     * expanded levels). channel_error/depth_error report the measured
     * maximum under that rule. */
    klog("[3d] attachment format=%s result=%s error=%d width=%u height=%u depth_error=%u channel_error=%u allowance=%u expected=%08x actual=%08x quarantined=%u budget=%s x=%d y=%d",
        depth24 ? "D24S8" : "RGB565",(depth24 ? device->depth24_qualified : device->color565_qualified) ? "qualified" : "refused",e,device->mode_width,device->mode_height,
        device->max_depth_error,device->max_channel_error,depth24 ? 1u<<(24-SAVAGE3D_D24_SIGNIFICANT_BITS) : 9u,device->expected,device->actual,device->lost,budget_reason ? budget_reason : "ok",
        e==-EILSEQ && device->fail_valid ? (int)device->fail_x : -1,e==-EILSEQ && device->fail_valid ? (int)device->fail_y : -1);
    return e;
}

static bool token(void)
{
    for (unsigned i=0;i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i];) {
        unsigned first=i;
        while (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i] && bootinfo_get()->options[i]!=' ' &&
               bootinfo_get()->options[i]!='\r' && bootinfo_get()->options[i]!='\n' && bootinfo_get()->options[i]!='\t') i++;
        if (i-first==8 && !memcmp(bootinfo_get()->options+first,"3d=probe",8)) return true;
        if (i<sizeof(bootinfo_get()->options) && bootinfo_get()->options[i]) i++;
    }
    /* fx-selftest: the T boot forces the background qualification. */
    return (bootinfo_get()->flags&CBI_F_SELF_TEST)!=0;
}
/* fx-selftest: the qualification fills last_report completely before it
 * publishes probe_finished (release), so a copy taken after observing it
 * (acquire) is stable; before that only the scheduled/active/finished flags
 * are meaningful to the reader. No interrupt producer writes these fields. */
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.7.1 "Convert"): the
 * display_driver.qualification_report operation of s3savage_driver. The
 * self-test reaches it through the bound provider under
 * display_driver_enter/leave; no built-in code names this symbol. Every
 * string of last_report is a literal of this module, so each is copied into
 * the caller's character arrays (display_report_text) and the reader keeps
 * no pointer into the module. */
void savage3d_qualification_report(struct display_3d_report *out)
{
    bool finished=__atomic_load_n(&probe_finished,__ATOMIC_ACQUIRE);
    const struct render3d_qualification_report *r=&last_report;
    *out=(struct display_3d_report){0};
    /* The qualified backend serves the SuperSavage/IX only (qualification). */
    const struct pci_func *pci=display_driver_owner();
    out->present=pci && pci->vendor==0x5333 && pci->device==0x8c2e;
    out->scheduled=reported || probe_task || r->finished;
    out->active=probe_active;
    out->finished=finished && r->finished;
    out->qualified=r->qualified; out->fullsize=r->fullsize; out->perspective=r->perspective;
    out->depth24=r->depth24; out->color565=r->color565; out->lost=r->lost;
    out->error=r->error;
    display_report_text(out->result,sizeof(out->result),r->result);
    display_report_text(out->reason,sizeof(out->reason),r->reason);
    display_report_text(out->marker,sizeof(out->marker),r->marker);
    out->elapsed_us=r->elapsed_us; out->packets=r->packets; out->triangles=r->triangles; out->copies=r->copies;
    out->heap_bytes=r->heap_bytes; out->texture_bytes=r->texture_bytes; out->required=r->required;
    out->free_vram=r->free_vram; out->largest_vram=r->largest_vram; out->failed_phase=r->failed_phase;
    out->expected=r->expected; out->actual=r->actual;
    out->phase_count=r->phase_count<DISPLAY_3D_REPORT_PHASES ? r->phase_count : DISPLAY_3D_REPORT_PHASES;
    for (unsigned i=0;i<out->phase_count && i<RENDER3D_QUALIFICATION_PHASES;i++) {
        display_report_text(out->phases[i].name,sizeof(out->phases[i].name),r->phases[i].name);
        out->phases[i].us=r->phases[i].us; out->phases[i].error=r->phases[i].error;
    }
}
/* fx-bciwc (owner decision 2026-12-06 11:25, directive fx-bciwc,
 * docs/validation/fx-bciwc.md; a deviation from upstream listed in
 * docs/validation/fx-mesasavage.md): the write-combining mapping of the BCI
 * command window is qualified here, as the last step of the 3D
 * qualification of either admission (the SuperSavage's raster probe, the
 * family's SavageScreenInit admission), while the claims and the linear
 * mapping of the 3D heap are still the probe's and no client exists. The
 * test and its rules are the 2D owner's (owner.c savage2d_bciwc_qualify,
 * bci_wc.h); this step gives it a row of the heap (the first page: 32-bit
 * linear, the descriptor of the heap's own fills) and the presenter's 3D
 * section, and keeps the result as the probe keeps its own:
 *   - for the boot in the engine (bciwc.state: later modes, cached
 *     admissions and every client use it without a new test);
 *   - across boots by a durable attempt, key "bciwc"
 *     (accel-bciwc-<vendor>-<device>.cfg in the SETTINGS folder, like the
 *     shadow page's): begun before the first word. A machine that froze in
 *     the test, whose engine did not complete a burst of the test (combined,
 *     control or the give-back: round 2, review F5) or that showed a wrong
 *     pixel keeps the marker: the next boots use the uncached path without
 *     testing (reason=previous_attempt) and keep 3D, so wrong words are
 *     sent to that engine once, not at every boot. A refusal before any
 *     write-combined word (no mapping, an unknown line, a control round
 *     that does not hold, work in flight) ends it.
 *   - round 2 (review F3): a pass keeps the attempt open while the
 *     write-combining path runs (record marker=open). A runtime hang or
 *     engine fault on that path (owner.c bciwc_contain) switches the boot
 *     to uncached and keeps it, annotated outside the presenter
 *     (bciwc_owed); a clean shutdown ends it, so the next boot tests again.
 *     A boot that ends otherwise leaves it plain: the registry's recovery
 *     (attempt.c, attempt_recovery.h) retries it only when the previous
 *     boot shows no display fault, else the next boots stay uncached.
 *   The boot option bciwc=1 tests again over a retained marker; bciwc=0
 *   forces the uncached path.
 * A burst that did not complete was contained by the stream's hang path;
 * the engine's fault is returned and the caller withdraws 3D for the boot,
 * as for any hang of the qualification. A step that could not start (the
 * presenter's section, work in flight) decides nothing: the record says
 * result=deferred and the boot stays uncached unless a later full
 * admission runs the step again (the cached admission of a later mode does
 * no hardware or marker I/O, by its own rule). */
extern int savage2d_bciwc_qualify(struct savage2d *,const struct savage_bciwc_target *) __attribute__((weak));
extern int savage2d_bciwc_switch(void) __attribute__((weak));
#define SAVAGE_BCIWC_MARKER_US 2000000u
#define SAVAGE_BCIWC_ROW_PIXELS 1024u
/* The engine's clock: the step runs in the boot worker, the round-2 END
 * and annotation in the display worker or the power task (bciwc_owed). */
static uint64_t bciwc_marker_now(void *ctx) { struct savage2d *e=ctx; return e->io.now_us(e->io.ctx); }
static int bciwc_marker(struct savage2d *engine,const struct pci_func *pci,bool clear,bool *previous,const char *note)
{
    if (!marker_vfs || !pci) return -ENODEV;
    struct vfs_request request={.arg=engine,.deadline=bciwc_marker_now(engine)+SAVAGE_BCIWC_MARKER_US,
        .now=bciwc_marker_now,.pause=marker_pause,.operation="bciwc-marker",.site="native",.background=true};
    struct fs_request_scope scope;
    fs_request_enter(&scope,&request);
    int e=display_attempt_marker(marker_vfs,"bciwc",pci->vendor,pci->device,0,clear,previous,note);
    fs_request_leave(&scope);
    return e;
}
/* Round 2 (review F3): the step's attempt is held open while the
 * write-combining path runs (a pass); bciwc_noted once its runtime fault is
 * written into it. */
static bool bciwc_open,bciwc_noted;
static uint32_t bciwc_read(void *ctx,uint32_t x) { return memory_read(0,false,*(const uint32_t *)ctx+x*4u,4); }
static const char *bciwc_method(const struct savage2d *engine)
{ return engine->bciwc.method==1 ? "pat" : engine->bciwc.method==2 ? "mtrr" : "none"; }
/* 0, or the engine's fault (3D is to be withdrawn). */
static int bciwc_step(struct savage2d *engine,const struct fb_device *fb,const struct pci_func *pci)
{
    struct savage_bciwc *b=&engine->bciwc;
    if (!savage2d_bciwc_qualify || !savage2d_bciwc_switch || b->state) return 0;
    /* No transport (a host model of the engine alone): nothing to decide, no record. */
    if (!b->map || !b->write) { b->state=-1; b->reason="no_transport"; return 0; }
    const int sw=savage2d_bciwc_switch();
    const char *marker="none";
    bool begun=false,previous=false;
    const char *undecided=0;   /* nothing decided this time (state stays 0): uncached until a later full admission */
    int e=0;
    if (sw<0) { b->state=-1; b->reason="switch_off"; }   /* no word, no attempt */
    else {
        int m=bciwc_marker(engine,pci,false,&previous,0);
        if (m) { b->state=-1; b->reason="marker_store"; marker="error"; }
        else if (previous && sw<=0) { b->state=-1; b->reason="previous_attempt"; marker="retained"; }
        else begun=true;
    }
    if (!b->state) {
        uint32_t base=device->heap.first;
        const struct savage_bciwc_target target={.base=base,.bd=0x10200000u|SAVAGE_BCIWC_ROW_PIXELS,
            .width=SAVAGE_BCIWC_ROW_PIXELS,.read=bciwc_read,.ctx=&base};
        e=enter(0,fb->generation);
        if (!e) { e=savage2d_bciwc_qualify(engine,&target); leave(0); }
        else undecided="enter";   /* the presenter's 3D section was not to be had: nothing sent */
        if (!b->state && !undecided) undecided=e==-EBUSY ? "busy" : "refused";
    }
    /* The attempt is kept for a wrong pixel and for every reason that
     * returns an engine error (round 2, review F5: a hung control round or
     * give-back no longer ends it, so such a machine keeps 3D on the next
     * boots), and held open while the path runs (round 2, review F3). */
    const bool keep=b->state<0 && b->reason && (!strncmp(b->reason,"word_order",11) || !strncmp(b->reason,"timeout",8) ||
        !strncmp(b->reason,"control_engine",15) || !strncmp(b->reason,"restore",8));
    if (begun && b->state>0) { bciwc_open=true; bciwc_noted=false; marker="open"; }
    else if (begun && !keep) {
        int m=bciwc_marker(engine,pci,true,0,0);
        marker=m ? "end_error" : "clear";
    } else if (begun) marker="retained";
    /* cpu: CPUID.1:EAX (family, model, stepping), which the mapping method
     * depends on (round 2, review F2: PAT is not used on the erratum parts). */
    /* fx-q3fps4: fence = the instruction that ended every line the
     * qualification streamed (bci_wc.h rule 4), the one production uses. */
    klog("[3d] bciwc result=%s reason=%s method=%s line=%u bursts=%u mismatches=%u control=%u words=%llu us=%llu switch=%s marker=%s cpu=%x error=%d fence=%s",
        b->state>0 ? "on" : b->state<0 ? "off" : "deferred",
        b->state ? (b->reason ? b->reason : "none") : undecided ? undecided : "none",
        bciwc_method(engine),b->line_words,b->bursts,b->mismatches,b->control_bursts,
        (unsigned long long)b->test_words,(unsigned long long)b->test_us,
        sw<0 ? "0" : sw>0 ? "1" : "auto",marker,b->cpu,e,b->sfence ? "sfence" : "lock");
    /* Only a burst that did not complete is the caller's to act on (the
     * stream's hang path ran): in a combined round, in the control round,
     * or the give-back of the shared 2D state after them. */
    const bool hung=e && b->state<0 && b->reason &&
        (!strncmp(b->reason,"timeout",8) || !strncmp(b->reason,"control_engine",15) || !strncmp(b->reason,"restore",8));
    return hung ? e : 0;
}
static void qualification(void)
{
    struct savage2d *engine=pending_engine;
    const struct fb_device *fb=&pending_fb;
    const struct fb_device *current=fbdev_get();
    if (!current || current->generation!=fb->generation) {
        klog("[3d] probe result=blocked reason=mode_changed error=%d hardware=0 marker=clear elapsed_us=0",-ENODEV);
        last_report=(struct render3d_qualification_report){.scheduled=true,.finished=true,.error=-ENODEV,
            .result="blocked",.reason="mode_changed",.marker="clear"};
        return;
    }
    probe_active=true; budget_reason=0; budget_contended=false; checkpoint_count=0; revalidating=false;
    device->hang_gate=0; device->optional_hang=false; /* fx-t26: this attempt's only */
    cpu_credit=0; cpu_active=false; probe_cancelled=false;
    probe_cost_count=0;
    device->late_windows=0; device->late_window_us=0; device->window_refused=false;   /* fx-savprobe, fx-savprobe3 */
    last_report=(struct render3d_qualification_report){.scheduled=true};
    optional_gate=optional_stop=false; optional_reason=0; phase_deadline=UINT64_MAX;
    probe_started=probe_now();
    probe_phase(0,"prepare",0,true,0);
    const struct pci_func *pci=display_driver_owner();
    klog("[3d] probe phase=identity pci=%04x:%04x revision=%u bar0=%08x bar1=%08x bar2=%08x active=%u quarantine=%u idle_mask=%08x idle_value=%08x elapsed_us=%llu",
        pci ? pci->vendor : 0,pci ? pci->device : 0,pci ? pci->revision : 0,
        pci ? pci->bar[0] : 0,pci ? pci->bar[1] : 0,pci ? pci->bar[2] : 0,
        engine->active,engine->quarantined,engine->idle_mask,engine->idle_value,probe_now()-probe_started);
    uint32_t required=0;
    struct render3d_extent heap={0};
    int e;
    /* 2D activation may still be retiring its marker CLEAR. Wait here,
     * never in .record, within the preparation budget. */
    do {
        e=probe_checkpoint(0); if (e) break;
        e=fbdev_render3d_prepare_cancel(fb->generation,cancel_prepare);
        if (e==-EBUSY) task_sleep_ms(1);
    } while (e==-EBUSY);
    bool pinned=!e;
    /* Borrow only the revocable cache. No 3D write is possible before the
     * durable marker; this transition merely synchronizes the existing 2D. */
    if (!e) {
        device->engine=engine; device->generation=fb->generation;
        do {
            e=cache_transfer(true);
            if (e==-EBUSY) e=probe_checkpoint(0) ? -ETIMEDOUT : -EBUSY;
        } while (e==-EBUSY);
    }
    if (!e) e=savage3d_mode_heap(engine,fb,bootinfo_get()->display.vram_bytes,&heap,&required);
    uint32_t free_bytes=0,largest_bytes=0;
    if (heap.bytes && fb) {
        int inventory=available_heap(fb,&heap,&free_bytes,&largest_bytes);
        if (!e) e=inventory;
        if (!e && largest_bytes<required) e=-ENOMEM;
    }
    last_report.heap_bytes=heap.bytes; last_report.required=required;
    last_report.free_vram=free_bytes; last_report.largest_vram=largest_bytes;
    const char *reason="mode_heap";
    uint32_t alias=pci ? pci->bar[2]&~15u : 0;
    if (!e && (!pci || pci->vendor!=0x5333 || pci->device!=0x8c2e || (pci->command&3)!=3 ||
        (pci->bar[2]&7) || !alias || (alias&0xffffffu) ||
        !safe_extent(alias,SAVAGE3D_ALIAS_BYTES) || !fb ||
        fb->phys!=(pci->bar[1]&~15u) || fb->phys>UINT32_MAX-heap.first || !safe_extent(fb->phys+heap.first,heap.bytes))) {
        e=-ENODEV; reason="identity_alias";
    }
    klog("[3d] probe phase=preflight vram=%u scanout=%u offscreen_end=%u cursor=%u free_vram=%u largest_vram=%u required=%u host_free_pages=%u host_reserved_pages=%u elapsed_us=%llu",
        bootinfo_get()->display.vram_bytes,fb ? fb->size : 0,fb ? engine->rows*fb->pitch : 0,
        engine->cursor_offset,free_bytes,largest_bytes,required,pmm_free_count(),pmm_total_usable()-pmm_free_count(),probe_now()-probe_started);
    if (!e && !marker_vfs) { e=-ENODEV; reason="marker_store"; }
    if (!e) {
        *device=(struct savage3d_device){.engine=engine,.generation=fb->generation,.heap=heap,
            .mode_width=fb->width,.mode_height=fb->height,
            .texture_bytes=SAVAGE3D_TEXTURE_MIN,
            .memory={0,memory_read,memory_write,enter,leave},.write_block=memory_write_block,.job_yield=job_yield,.job_sleep=job_sleep,.job_notice=job_notice,.lost_notify=lost_notify,
            .mesa_park=mesa_park,.mesa_resume=mesa_resume,
            .probe_checkpoint=probe_checkpoint,.probe_phase=probe_phase,.probe_slice=probe_slice,
            .reserve=reserve_heap,.unreserve=return_heap,.detach_owner=return_heap};
        /* Budget optional D24/S8 from this same claimed heap before fixing
         * the texture pool. Keep its existing minimum and the scratch/guards;
         * if it does not fit, preserve the D16 budget and decline D24. */
        uint32_t rows=768;
        uint32_t cp=4096*rows;
        uint32_t depth24_required=3*((cp+4095)&~4095u)+4*8192u+24576u;
        if (heap.bytes>=depth24_required+480u*1024)
            device->texture_bytes=(heap.bytes-depth24_required)&~4095u;
        else if (heap.bytes>=2*cp+2048*rows+4*8192u+24576u+480u*1024)
            device->texture_bytes=(heap.bytes-(2*cp+2048*rows+4*8192u+24576u))&~4095u;
        else if (heap.bytes>=required+224u*1024)
            device->texture_bytes=480u*1024;
        e=claim_heap(fb,alias,device->heap.first); reason="claim_mapping";
    }
    struct render3d_service *scratch=0;
    bool minimum_ran=false;
    if (!e) { e=scratch_create(&scratch,64,64,false,true); reason="scratch"; }
    if (!e) e=probe_checkpoint(0);
    probe_phase(0,"prepare",0,false,e);
    if (!e) {
        bool previous=false;
        e=probe_marker(pci,false,&previous,0);
        marker_retained=previous;
        marker_unknown=e && !previous; /* failed commit/close may have left BEGIN */
        marker_fresh=!e && !previous; reason=previous ? "retained_marker" : "marker_begin";
        /* An incomplete filesystem transaction is not a device fault. */
        if (e || previous) {
            klog("[3d] diagnostic reason=%s error=%d marker=%s admission=unchanged",
                reason,e,previous ? "retained" : "unknown");
            if (e!=-ECANCELED) e=0;
        }
    }
    if (!e) {
        e=probe_checkpoint(0);
    }
    if (!e) {
        klog("[3d] probe phase=armed heap_first=%u heap_bytes=%u bar2_mapped=%u marker=durable elapsed_us=%llu",
            heap.first,heap.bytes,SAVAGE3D_ALIAS_BYTES,probe_now()-probe_started);
        device->consumer=scratch;
        /* fx-t29: give back what a ge_pending hang's job borrowed, under the
         * durable marker, on the re-initialised (strictly idle) engine. */
        if (pending_regs.valid) {
            device->dirty=pending_regs.dirty; device->pending_tile=pending_regs.tile;
            device->pending_power=pending_regs.power; device->pending_valid=device->ge_pending=true;
            int r=savage3d_backend()->enter(device);
            if (!r) { r=savage3d_pending_restore(device); savage3d_backend()->leave(device); }
            klog("[3d] probe phase=pending_restore tile=%08x power=%08x dirty=%u error=%d",
                pending_regs.tile,pending_regs.power,device->dirty,r);
            pending_regs.valid=false; device->ge_pending=device->pending_valid=false;
            if (r) { e=-EIO; reason="pending_restore"; device->lost=true; }
        }
    }
    if (!e) {
        revalidating=layout_key.valid;
        probe_phase(0,"minimum",0,true,0);
        e=savage3d_probe(device);
        minimum_ran=true;
        reason=e==-ENXIO ? (device->refusal ? device->refusal : "state_unreadable") : "engine_probe";
        if (!e) e=probe_checkpoint(0);
        probe_phase(0,"minimum",0,false,e);
        device->consumer=0;
        revalidating=false;
        if (optional_reason) {
            if (e==-EIO && device->contained && device->evidence.diagnostic_count) {
                /* Auxiliary evidence expired with the engine restored. The
                 * mandatory pixel mismatch remains a contained refusal. */
                (void)optional_contained("minimum_diagnostic");
            } else {
                /* The cached revalidation's engine windows exceeded 50 ms. A
                 * restored, idle engine refuses this mode cleanly; the marker
                 * is cleared. */
                reason=optional_reason;
                if (engine_restored()) { optional_reason=0; e=-ETIMEDOUT; }
                else { budget_reason=optional_reason; optional_reason=0; }
            }
        }
        if (!e) {
            bool same=layout_key.valid && layout_key.vendor==pci->vendor && layout_key.id==pci->device &&
                layout_key.revision==pci->revision && layout_key.lfb==fb->phys && layout_key.alias==alias &&
                layout_key.vram==bootinfo_get()->display.vram_bytes && layout_key.cursor==engine->cursor_offset &&
                layout_key.cob==engine->cob_offset;
            if (!same) {
                memset(targets,0,sizeof(targets));
                layout_key.valid=false;
                /* Quake III's 640x480 first, then the desktop-mode lease size,
                 * D24/S8 (its default 24/8 request) before RGB565: an overrun
                 * that stops the optional gates keeps what the T23 plays. */
                const unsigned widths[]={640,1024,800},heights[]={480,768,600};
                optional_gate=true;
                for (unsigned i=0;i<3 && !budget_reason && !device->lost && !device->refused && !optional_stop;i++) {
                    device->mode_width=widths[i]; device->mode_height=heights[i];
                    device->sample_count=device->reference_checksum=device->hardware_checksum=0;
                    device->max_channel_error=device->max_depth_error=device->failed_phase=0;
                    device->expected=device->actual=device->guard_offset=0; device->fullsize_us=0;
                    device->fail_x=device->fail_y=0; device->fail_valid=false;
                    device->precision_error=0; device->precision_phase=device->precision_samples=0;
                    device->precision_steps=device->precision_pixel_steps=0; device->precision_capped=false;
                    device->fullsize_qualified=device->perspective_qualified=device->depth24_qualified=device->color565_qualified=false;
                    if (!savage3d_precision_gate) {
                        /* Owner decision 2026-11-10 (AGENTS.md "Driver method"):
                         * the full-size, D24/S8, RGB565 and precision
                         * comparisons are oracles of the software model, not
                         * functional tests. The minimum (draw, depth, copy,
                         * guards, restore) qualified this engine; real faults
                         * stay contained at run time (hang detection, reset,
                         * quarantine). T23 682255cd: under Quake III's load
                         * these comparisons ran past the 20 s total budget at
                         * its 640x480 mode change and refused 3D. */
                        device->fullsize_qualified=device->perspective_qualified=true;
                        device->depth24_qualified=device->color565_qualified=true;
                        device->sample_delta_q16=CIUKI_R3D_SAMPLE_DELTA_Q16;
                        device->filter_fraction_bits=CIUKI_R3D_FILTER_FRACTION_BITS;
                        klog("[3d] probe phase=target_trusted width=%u height=%u full=1 perspective=1 d24s8=1 rgb565=1 oracle=off",
                            device->mode_width,device->mode_height);
                        save_target(i);
                        continue;
                    }
                    (void)fullsize_diagnostic(&scratch);
                    bool more=optional_contained("fullsize");
                    for (unsigned depth24=2;more && depth24-->0;) {
                        (void)attachment_diagnostic(&scratch,depth24);
                        more=optional_contained(depth24 ? "d24s8" : "rgb565");
                    }
                    save_target(i);
                }
                optional_gate=false;
                if (!probe_cancelled && !budget_reason && !device->lost && !device->refused) {
                    layout_key.vendor=pci->vendor; layout_key.id=pci->device; layout_key.revision=pci->revision;
                    layout_key.lfb=fb->phys; layout_key.alias=alias; layout_key.vram=bootinfo_get()->display.vram_bytes;
                    layout_key.cursor=engine->cursor_offset; layout_key.cob=engine->cob_offset; layout_key.generation++;
                    layout_key.valid=true;
                }
            } else klog("[3d] probe phase=revalidate layout=%u generation=%u pitch=%u width=%u height=%u bound_us=%u engine_us=%llu elapsed_us=%llu",
                layout_key.generation,fb->generation,fb->pitch,fb->width,fb->height,SAVAGE3D_REVALIDATE_US,
                device->probe_cost[2],probe_now()-probe_started);
            select_target(fb);
            if (device->lost || device->refused) { layout_key.valid=false; e=-EIO; reason="engine_probe"; }
        }
    }
    if (!e) e=probe_check();
    /* fx-t26 (lead decision 2026-11-06): an optional gate hung and the
     * reset proved the engine idle with nothing left changed. The minimum
     * and the gates admitted before stay cached (layout_key); 3D is admitted
     * again only after the 2D recovery re-initialised the engine and the
     * cached short check re-validated the minimum on it. */
    bool requalify=!e && device->optional_hang && !device->lost && !device->refused;
    if (requalify) functional_seen=true;
    if (requalify) { e=-EAGAIN; reason=device->ge_pending ? "engine_hang_ge" : "engine_hang_reset"; }
    if (probe_cancelled) { e=-EINTR; reason="mode_change"; layout_key.valid=false; }
    if (budget_reason) { e=-ETIMEDOUT; reason=budget_reason; }
    if (e) device->qualified=device->fullsize_qualified=device->perspective_qualified=
        device->depth24_qualified=device->color565_qualified=false;
    revalidating=false;
    int clear_pending=0;
    /* fx-t26: a detected hang is not a machine freeze (this code runs):
     * whatever the reset achieved, 3D is off for this boot only and the next
     * boot qualifies again. An overrun outside the attachments (guard)
     * still keeps the durable marker. */
    bool hang_boot_only=device->hang_gate && !device->guard_offset;
    /* fx-t34: a contended overrun on a restored, idle engine clears the
     * marker (nothing went wrong in the hardware) and is retried by the
     * background worker, like a pre-marker overrun (fx-accellost).
     * fx-savprobe2: the marker is cleared whether or not a retry is left
     * (the code ran to here on an idle, restored engine: no freeze, no
     * hang), and a BEGIN kept by an earlier attempt is cleared by an
     * attempt that qualifies or is contended on a restored engine; a marker
     * left behind after a clean outcome would refuse 3D on every later boot
     * (marker_retryable). */
    /* fx-savprobe3: a CPU window refused at the phase allowance (cpu_window)
     * is preemption of the probe task, like a budget_phase overrun, not a
     * device timeout (driver rule 1: only the device's own faults refuse).
     * Trial upd13h boot 128: the second attempt's window was 749 ms late, the
     * attempt ended engine_probe -110 and 3D stayed off for the boot. */
    if (e==-ETIMEDOUT && device->window_refused && !budget_reason) { budget_reason="budget_window"; budget_contended=true; }
    bool contended=budget_contended && budget_reason && background_run &&
        !device->lost && !device->refused && !device->hang_gate && engine_restored();
    if (contended) klog("[3d] probe phase=contended reason=%s marker=clear retry=%u",budget_reason,
        probe_retries<SAVAGE3D_PROBE_RETRIES ? probe_retries+1 : 0u);
    bool retained_clean=marker_retained && !device->lost && (contended || (!e && device->qualified));
    if ((marker_fresh && (!device->lost || hang_boot_only) && (!budget_reason || contended)) || retained_clean) {
        /* Every hardware write is over here: the total budget was checked
         * above and is not charged for a slow CLEAR (fx-savage3d). */
        int clear=probe_marker(pci,true,0,0);
        if (!clear) marker_fresh=marker_retained=false;
        else if (background_run && marker_retryable(clear)) clear_pending=clear;
        else klog("[3d] diagnostic reason=marker_clear error=%d marker=retained admission=unchanged",clear);
        if (e) device->qualified=device->fullsize_qualified=device->perspective_qualified=
            device->depth24_qualified=device->color565_qualified=false;
    }
    if (scratch) {
        if (device->lost) {
            /* Retain shadows/metadata too: a possibly running writer is not
             * an excuse to recycle any referenced object. */
            device->consumer=retained_scratch=scratch; render3d_device_lost(scratch);
            scratch->contexts[0].hardware=true;
        } else { (void)render3d_close(scratch); host_free(0,scratch); }
    }
    engine->render3d_qualified=device->qualified && !e;
    /* fx-bciwc: the write-combining BCI path is qualified on the engine the
     * probe just admitted, before the claims go back. A burst that hung
     * withdraws 3D for the boot like any qualification hang. */
    if (engine->render3d_qualified && !device->lost && bciwc_step(engine,fb,pci)) {
        e=-EIO; reason="bciwc_hang"; layout_key.valid=false;
        device->qualified=device->fullsize_qualified=device->perspective_qualified=
            device->depth24_qualified=device->color565_qualified=false;
        engine->render3d_qualified=false;
        device->refused=false; savage3d_backend()->quarantine(device); device->lost=true;
    }
    /* fx-t29: a ge_pending hang keeps its claims and the borrowed cache
     * until the re-initialised engine proves idle (ge_cleanup). */
    if (!device->lost && device->engine && !device->ge_pending) {
        int released=release_claims();
        if (released) {
            /* fx-savage3d2: the claims stay quarantined in the registry
             * (release_claims). The 2D engine is charged only without an
             * idle proof, and then through its own fault path (cursor hide,
             * record, recovery), never by writing its flags here. */
            if (!engine->cpu_safe || engine->event_pending) { device->refused=false; savage3d_backend()->quarantine(device); }
            device->lost=true;
        }
        else if (cache_borrowed) {
            int returned=cache_transfer(false);
            if (returned) klog("[3d] probe phase=cache_return error=%d",returned);
        }
    }
    /* Once the pin drops the mode waiter can deactivate this engine.
     * Preserve our restoration proof while it still belongs to this mode. */
    bool cancelled_restored=probe_cancelled && engine_restored();
    if (pinned) fbdev_render3d_prepared();
    probe_active=false;
    device->probe_checkpoint=0; device->probe_phase=0; device->probe_slice=0;
    if (!e && engine->render3d_qualified) {
        functional_seen=true;
        __atomic_store_n(&probe_ready,true,__ATOMIC_RELEASE);
    }
    if (clear_pending) {
        int clear=retry_clear(pci,clear_pending);
        if (!clear) marker_fresh=marker_retained=false;
        else klog("[3d] diagnostic reason=marker_clear error=%d marker=retained admission=unchanged",clear);
        if (e) device->qualified=device->fullsize_qualified=device->perspective_qualified=
            device->depth24_qualified=device->color565_qualified=false;
        /* A mode stop during the retries already cleared device->qualified. */
        engine->render3d_qualified=device->qualified && !e && !device->lost;
    }
    if (probe_promoted) {
        task_set_class(probe_task,P_IDLE);
        probe_promoted=false;
    }
    retry_cancelled=cancelled_restored && e==-EINTR && !device->refused && !device->lost &&
        !marker_fresh && !marker_retained && !marker_unknown;
    /* fx-accellost: a budget overrun before any marker or hardware command
     * is boot contention (T23: 500 ms preflight), not a result. The
     * background worker retries it once (probe_main). */
    probe_deferred=background_run && probe_retries<SAVAGE3D_PROBE_RETRIES && e==-ETIMEDOUT && budget_reason && !device->lost &&
        ((!marker_fresh && !marker_retained && !marker_unknown && !device->packets) || (contended && !marker_fresh));
    /* fx-savage3d2: refused = a contained engine failure; the marker is
     * cleared like any clean refusal and the next boot probes again. */
    const char *result=requalify && e==-EAGAIN ? "requalify" :
        render3d_probe_result(e,device->lost,device->refused,probe_deferred ? "deferred" : "blocked");
    /* The re-initialised 2D engine's activation schedules the cached check
     * for this same mode generation (savage3d_boot_diagnostic). */
    if (requalify && e==-EAGAIN) reported=false;
    if (e==-ENXIO) state_unreadable=true;
    if (device->refused) refused_boot=true;
    {
        struct render3d_qualification_report *r=&last_report;
        r->qualified=!e && engine->render3d_qualified; r->lost=device->lost; r->error=e;
        r->result=result;
        r->reason=!e ? "command_completion_guards_restore" : reason;
        r->marker=marker_fresh || marker_retained ? "retained" : marker_unknown ? "unknown" : "clear";
        r->elapsed_us=probe_now()-probe_started; r->packets=device->packets; r->triangles=device->triangles;
        r->copies=device->copies; r->failed_phase=device->failed_phase; r->texture_bytes=device->texture_bytes;
        /* fx-selftest2: state_unreadable names the MMIO register and its value. */
        r->expected=device->expected; r->actual=device->actual;
        r->fullsize=device->fullsize_qualified; r->perspective=device->perspective_qualified;
        r->depth24=device->depth24_qualified; r->color565=device->color565_qualified;
        r->finished=true;
    }
    if (background_run && !probe_deferred) __atomic_store_n(&probe_ready,true,__ATOMIC_RELEASE);
    klog("[3d] probe result=%s reason=%s error=%d hardware=%u phase=%u expected=%08x actual=%08x guard=%u status=%08x packets=%llu triangles=%llu copies=%llu marker=%s contained=%u accel2d=%u elapsed_us=%llu",
        result,!e ? "command_completion_guards_restore" : reason,e,
        engine->render3d_qualified,device->failed_phase,device->expected,device->actual,device->guard_offset,
        engine->status,device->packets,device->triangles,device->copies,
        marker_fresh || marker_retained ? "retained" : marker_unknown ? "unknown" : "clear",
        device->contained,engine->active && !engine->quarantined,probe_now()-probe_started);
    if (device->hang_gate)
        klog("[3d] engine_hang gate=%s width=%u height=%u phase=%u status=%08x reset=%s reset_error=%d minimum=%s scope=boot marker=%s recovery=render3d_fault reset3d=%s",
            device->hang_gate,device->hang_width,device->hang_height,device->failed_phase,engine->hang_status,
            engine->render3d_reset ? "ok" : engine->ge_idle ? "ge" : "failed",engine->hang_reset_error,
            requalify ? "kept" : device->refused ? "refused" : "disabled",
            marker_fresh || marker_retained ? "retained" : marker_unknown ? "unknown" : "clear",
            !engine->reset3d_done ? "none" : engine->reset3d_error ? "failed" : "ok");
    /* Review: the 3D reset's own record (under the klog line length). */
    if (device->hang_gate)
        klog("[3d] engine_hang_reset3d step=%s error=%d cr66=%02x/%02x cpu_safe=%u event_pending=%u raw=%08x/%08x/%08x/%08x",
            engine->reset3d_step ? engine->reset3d_step : "none",engine->reset3d_error,
            engine->reset_cr66_before,engine->reset_cr66_after,engine->cpu_safe,engine->event_pending,
            engine->reset_raw[0],engine->reset_raw[1],engine->reset_raw[2],engine->reset_raw[3]);
    /* fx-t29 trial evidence: how the first multi-window, refused or hung
     * triangle stream of this attempt ended. words/total: submitted whole
     * commands; reads and max_gap_us separate an engine that stopped
     * draining (thousands of paced reads) from a CPU stall (a long gap);
     * raw: the last MM48C60 read; event: expected/observed MM48C64 tag. */
    if (device->stream_gate) {
        const struct savage_stream_record *t=&device->stream_evidence;
        klog("[3d] stream gate=%s width=%u height=%u stage=%s words=%u/%u commands=%u windows=%u closed=%u reads=%u max_gap_us=%llu us=%llu raw=%08x event=%04x/%08x error=%d yields=%u",
            device->stream_gate,device->stream_width,device->stream_height,t->stage ? t->stage : "none",t->words,t->total,
            t->commands,device->stream_noted_windows,t->closed,t->reads,t->max_gap_us,t->us,t->last_status,
            t->event_expected,t->event_actual,t->error,t->yields);
    }
    /* Probe2 P2: this buffered dump can wait for UART capacity. Finish all
     * deadline checks, marker decisions and cleanup first, including the
     * cached minimum's 50 ms gate. Output latency is not an engine failure. */
    if (minimum_ran) log_registers(pci);
    log_costs();
}
/* fx-savagefam (docs/design/savage-family-3d.md section 3): every chip the
 * X.Org DDX runs DRI on but the SuperSavage is admitted as SavageScreenInit
 * admits it (xf86-video-savage 2.3.9 savage_driver.c 3266-3300): DRI-listed
 * chip, acceleration on (the 2D owner active), the COB present ("Direct
 * Rendering requires the COB"), RAM for three tiled buffers of the mode
 * (SavageCheckAvailableRamFor3D; savage3d_family_heap) beside the free
 * off-screen run, and the chip's tiled aperture (savage_family_aperture)
 * claimable and mappable. No raster probe: the native encoder and its
 * qualification are the SuperSavage's; the Mesa/Linux path runs as upstream
 * runs it. The claims are proved and given back, as the qualification gives
 * them back; a client's OPEN reserves them (reserve_heap). Later mode
 * generations take the cached path of owner_prepare (layout_key). */
static void family_admission(void)
{
    struct savage2d *engine=pending_engine;
    const struct fb_device *fb=&pending_fb;
    const struct fb_device *current=fbdev_get();
    const struct pci_func *pci=display_driver_owner();
    probe_started=probe_now(); probe_cancelled=false;
    /* The shared checkpoint (available_heap) reads the probe's budget state:
     * this admission's own, with no raster phase in it. */
    budget_reason=optional_reason=0; budget_contended=false; phase_deadline=UINT64_MAX;
    cpu_credit=0; cpu_active=false; revalidating=optional_gate=false;
    last_report=(struct render3d_qualification_report){.scheduled=true};
    const char *reason="mode_changed";
    int e=!current || current->generation!=fb->generation ? -ENODEV : 0;
    probe_active=true;
    bool pinned=false;
    if (!e) {
        reason="prepare";
        uint64_t until=probe_now()+SAVAGE3D_MODE_READY_US;
        do {
            e=fbdev_render3d_prepare_cancel(fb->generation,cancel_prepare);
            if (e==-EBUSY) { if (probe_now()>=until) e=-ETIMEDOUT; else task_sleep_ms(1); }
        } while (e==-EBUSY);
        pinned=!e;
    }
    if (!e) {
        reason="cache";
        device->engine=engine; device->generation=fb->generation;
        uint64_t until=probe_now()+SAVAGE3D_MODE_READY_US;
        do {
            e=cache_transfer(true);
            if (e==-EBUSY) { if (probe_now()>=until) e=-ETIMEDOUT; else task_sleep_ms(1); }
        } while (e==-EBUSY);
    }
    struct render3d_extent heap={0}; uint32_t required=0,free_bytes=0,largest=0;
    if (!e) { reason="mode_heap"; e=savage3d_family_heap(engine,fb,bootinfo_get()->display.vram_bytes,&heap,&required); }
    if (!e) { e=available_heap(fb,&heap,&free_bytes,&largest); if (!e && largest<required) e=-ENOMEM; }
    uint32_t alias=pci ? savage_family_aperture(engine->chip,pci->bar) : 0;
    if (!e && (!pci || pci->vendor!=0x5333 || savage_family_pci_chip(pci->device)!=engine->chip || (pci->command&3)!=3 ||
        !alias || (alias&4095u) || !safe_extent(alias,SAVAGE3D_ALIAS_BYTES) ||
        fb->phys!=(pci->bar[savage_family_fb_bar(engine->chip)]&~15u) || fb->phys>UINT32_MAX-heap.first ||
        !safe_extent(fb->phys+heap.first,heap.bytes))) { e=-ENODEV; reason="identity_alias"; }
    if (!e && !engine->cob_entries) { e=-ENODEV; reason="no_cob"; }
    if (!e && (!engine->active || engine->quarantined || !engine->cpu_safe)) { e=-ENODEV; reason="accel_off"; }
    if (!e) {
        *device=(struct savage3d_device){.engine=engine,.generation=fb->generation,.heap=heap,
            .mode_width=fb->width,.mode_height=fb->height,.texture_bytes=SAVAGE3D_TEXTURE_MIN,.upstream=true,
            .memory={0,memory_read,memory_write,enter,leave},.write_block=memory_write_block,.job_yield=job_yield,.job_sleep=job_sleep,.job_notice=job_notice,.lost_notify=lost_notify,
            .mesa_park=mesa_park,.mesa_resume=mesa_resume,
            .reserve=reserve_heap,.unreserve=return_heap,.detach_owner=return_heap};
        reason="claim_mapping";
        e=claim_heap(fb,alias,device->heap.first);
    }
    if (!e && probe_cancelled) { e=-EINTR; reason="mode_change"; }
    if (!e) {
        device->qualified=engine->render3d_qualified=true;
        layout_key.vendor=pci->vendor; layout_key.id=pci->device; layout_key.revision=pci->revision;
        layout_key.lfb=fb->phys; layout_key.alias=alias; layout_key.vram=bootinfo_get()->display.vram_bytes;
        layout_key.cursor=engine->cursor_offset; layout_key.cob=engine->cob_offset; layout_key.generation++;
        layout_key.valid=true;
        /* fx-bciwc: as the SuperSavage's probe, before the claims go back. */
        if (bciwc_step(engine,fb,pci)) {
            e=-EIO; reason="bciwc_hang"; layout_key.valid=false;
            device->qualified=engine->render3d_qualified=false;
            savage3d_backend()->quarantine(device); device->lost=true;
        }
    } else device->qualified=engine->render3d_qualified=false;
    if (device->engine==engine && !device->lost) {
        int released=release_claims();
        if (released) {
            device->lost=true; device->qualified=engine->render3d_qualified=false;
            if (!e) { e=released; reason="release"; }
        } else if (cache_borrowed) {
            int returned=cache_transfer(false);
            if (returned) klog("[3d] admission phase=cache_return error=%d",returned);
        }
    }
    if (pinned) fbdev_render3d_prepared();
    probe_active=false;
    if (!e) { functional_seen=true; __atomic_store_n(&probe_ready,true,__ATOMIC_RELEASE); }
    struct render3d_qualification_report *r=&last_report;
    r->qualified=!e; r->lost=device->lost; r->error=e;
    r->result=!e ? "qualified" : device->lost ? "failed" : "blocked";
    r->reason=!e ? "upstream_dri" : reason; r->marker="clear";
    r->elapsed_us=probe_now()-probe_started; r->texture_bytes=device->texture_bytes;
    r->heap_bytes=heap.bytes; r->required=required; r->free_vram=free_bytes; r->largest_vram=largest;
    r->finished=true;
    klog("[3d] admission source=upstream_dri family=%s pci=%04x chipset=%u result=%s reason=%s error=%d gen=%u mode=%ux%ux%u heap=%u+%u required=%u largest=%u alias=%08x cob=%u probe=none us=%llu",
        savage_family_class(engine->chip),pci ? pci->device : 0,savage_family_chipset(engine->chip),r->result,r->reason,e,
        fb->generation,fb->width,fb->height,fb->bpp,heap.first,heap.bytes,required,largest,alias,engine->cob_entries,
        (unsigned long long)r->elapsed_us);
}
/* fx-kmod K2: the worker's exit request (savage3d_owner_stop sends it once
 * the stop settled; Linux kthread_stop sets KTHREAD_SHOULD_STOP, kernel/
 * kthread.c v6.12 kthread_stop). Only the deferred retry waits (one
 * task_sleep_ms of SAVAGE3D_PROBE_RETRY_MS, kept as it was: the kernel has
 * no interruptible sleep for it); every other step of the worker is bounded
 * by the probe budget. A request taken before the retry skips the sleep and
 * the retry; one taken during the sleep skips the retry. A desktop frame
 * reaches this owner only through its bound provider, so one after the stop
 * means the owner started again (mode change, recovery):
 * savage3d_desktop_presented withdraws the request, and a worker that has
 * not acted on it keeps its retry exactly as before. A flag only: the
 * request never sleeps or wakes (it runs under the presenter). */
static bool probe_exit;
static void probe_exit_request(void)
{
    if (!probe_task) return;
    __atomic_store_n(&probe_exit,true,__ATOMIC_RELEASE);
}
static void probe_main(void *ctx)
{
    (void)ctx;
    background_run=true;
    if (pending_engine && pending_engine->chip!=SAVAGE_SUPER) {
        family_admission();
        background_run=false;
        __atomic_store_n(&probe_finished,true,__ATOMIC_RELEASE);
        return;
    }
    probe_retries=0;   /* fx-savprobe2: per worker, one worker per mode */
    qualification();
    while (probe_deferred) {
        /* Past the start-up burst, up to SAVAGE3D_PROBE_RETRIES times; a new
         * mode gets its own probe after this worker is reaped. */
        probe_retries++; probe_deferred=false;
        klog("[3d] probe phase=deferred reason=%s retry_ms=%u generation=%u",
            last_report.reason,SAVAGE3D_PROBE_RETRY_MS,pending_fb.generation);
        /* fx-kmod K2 (KM10.4 step 4.3, KM10.7.1): a stop's exit request
         * already taken skips the retry sleep; one taken during it skips the
         * retry (above). */
        if (!__atomic_load_n(&probe_exit,__ATOMIC_ACQUIRE)) task_sleep_ms(SAVAGE3D_PROBE_RETRY_MS);
        const struct fb_device *fb=fbdev_get();
        if (__atomic_load_n(&probe_exit,__ATOMIC_ACQUIRE))
            klog("[3d] probe phase=deferred result=skipped reason=stopped generation=%u",pending_fb.generation);
        else if (fb && fb->generation==pending_fb.generation && pending_engine->active && !pending_engine->quarantined)
            qualification();
        else klog("[3d] probe phase=deferred result=skipped generation=%u current=%u active=%u",
            pending_fb.generation,fb ? fb->generation : 0,pending_engine->active);
    }
    background_run=false;
    __atomic_store_n(&probe_finished,true,__ATOMIC_RELEASE);
}
/* A task cannot reap itself: its return reaches task_exit and leaves a
 * zombie (stack and task allocations). A later display notification on
 * another task takes the pointer exactly once and reaps that zombie. */
static void reap_probe(void)
{
    if (!__atomic_load_n(&probe_finished,__ATOMIC_ACQUIRE)) return;
    struct task *t=__atomic_exchange_n(&probe_task,(struct task *)0,__ATOMIC_ACQ_REL);
    if (!t) return;
    if (t!=task_current() && t->state==T_ZOMBIE) { task_reap(t); return; }
    __atomic_store_n(&probe_task,t,__ATOMIC_RELEASE); /* still exiting */
}
void savage3d_desktop_presented(uint32_t generation)
{
    __atomic_store_n(&probe_exit,false,__ATOMIC_RELEASE);   /* fx-kmod K2: the owner runs again (above) */
    reap_probe();
    /* Activation can have skipped scheduling while the cancelled worker
     * was still dumping its buffered evidence. Retry after it is reaped. */
    if (retry_cancelled && !probe_task && pending_engine) {
        const struct fb_device *fb=fbdev_get();
        if (fb && fb->generation==generation && generation!=scheduled_generation)
            savage3d_boot_diagnostic(pending_engine,fb);
    }
}
/* fx-t29 (lead decision on review item 6): the 2D recovery re-initialised
 * the engine after a ge_pending full-size hang: strict idle and BCI
 * self-test passed (active, not quarantined, CPU-safe). Release the claims
 * and the borrowed cache (no hardware write), keep the registers the hung
 * job borrowed for the re-run qualification, which gives them back under
 * its durable marker before the cached minimum probe runs again (the
 * revalidation, as after fx-t26's requalify). Busy: retried at the next
 * record. A failure: 3D lost for the boot. */
static void ge_cleanup(struct savage2d *engine,const struct fb_device *fb)
{
    if (!device->ge_pending || engine!=device->engine || !fb || !engine->active || engine->quarantined ||
        !engine->cpu_safe || engine->event_pending) return;
    int e=fbdev_render3d_prepare(device->generation);
    if (e==-EBUSY) return;
    if (!e) {
        e=release_claims();
        if (!e && cache_borrowed) e=cache_transfer(false);
        fbdev_render3d_prepared();
    }
    pending_regs.valid=!e && device->dirty;
    pending_regs.tile=device->pending_tile; pending_regs.power=device->pending_power; pending_regs.dirty=device->dirty;
    klog("[3d] engine_hang_cleanup result=%d dirty=%u claims=%d/%d minimum=%s",
        e,device->dirty,claims[0],claims[1],e ? "disabled" : "revalidate");
    device->ge_pending=false;
    if (e) { device->lost=true; layout_key.valid=false; lost_notify(0); }
}
void savage3d_boot_diagnostic(struct savage2d *engine,const struct fb_device *fb)
{
    /* The bound card's record hook is the probe that allocates its 3D state. */
    if (!(engine ? resident_bind() : device != 0)) { reap_probe(); return; }
    /* Driver record callback, outside presenter: fault handling itself must
     * never wait for the serial log while holding the drawing domain. */
    if (engine && (device->lost || device->refused) && !fault_reported) {
        fault_reported=true;
        last_report.qualified=false; last_report.lost=device->lost;
        last_report.error=-EIO; last_report.result=device->lost ? "failed" : "refused";
        last_report.reason=engine->render3d_hang ? "engine_timeout" : "device_error";
        klog("[3d] quarantined reason=%s contained=%u status=%08x recovery=driver_reset hardware=0",
            engine->render3d_hang ? "engine_timeout" : device->guard_offset ? "memory_overrun" :
            device->dirty ? "state_restore_failed" : "device_error",device->contained,engine->status);
    }
    reap_probe();
    ge_cleanup(engine,fb);
    fault_cleanup(engine,fb);
    if (device->ge_pending) return;
    if (cache_return_pending) return_heap(0);
    const struct pci_func *pci=display_driver_owner();
    bool same=same_layout(engine,fb,pci);
    /* Hardware/claim cleanup is published before bookkeeping retries and
     * the buffered dump. Those read-only records must not delay a new lease
     * of the same device. Cached rebinds preserve the probe's evidence. */
    bool bookkeeping=probe_task && __atomic_load_n(&probe_ready,__ATOMIC_ACQUIRE) && same;
    /* fx-savagefam: the Savage2000 is outside X.Org's DRI list: 2D only. */
    if (engine && !savage_family_dri(engine->chip)) {
        static bool logged;
        if (!logged && token()) {
            logged=true;
            klog("[3d] admission source=none family=%s chipset=%u reason=not_dri_upstream hardware=0",
                savage_family_class(engine->chip),savage_family_chipset(engine->chip));
        }
        return;
    }
    if (!token() || !engine || !engine->active || !fb ||
        (reported && scheduled_generation==fb->generation &&
         (!layout_key.valid || device->qualified || revalidation_pending)) || (probe_task && !bookkeeping) ||
        device->lost || state_unreadable || refused_boot) return;
    reported=true; scheduled_generation=fb->generation;
    retry_cancelled=false;
    pending_engine=engine; pending_fb=*fb;
    if (same && !pending_regs.valid && !engine->render3d_hang) { revalidation_pending=true; return; }
    layout_key.valid=false;
    probe_finished=false;
    probe_ready=false;
    client_wait_started=client_wait_timeout=false; client_wait_sleeps=0;
    __atomic_store_n(&probe_exit,false,__ATOMIC_RELEASE);
    probe_task=task_create_kernel("savage-3d-probe",probe_main,0,P_IDLE);
    if (!probe_task) { klog("[3d] probe result=blocked reason=worker_memory error=%d",-ENOMEM); return; }
    klog("[3d] probe phase=queued elapsed_us=0 budget_us=%u after=display_active priority=idle",SAVAGE3D_PROBE_TOTAL_US);
    task_start(probe_task);
}

/* Complete Mesa driver device-control adapter. The framework supplies the
 * existing qualified owner and authenticates a live display lease per call. */
#include "mesa_drm.h"
#include "texture_stage.h"
#include "../xddx/include/dri1.h"
#include "../drm/drm.h"
#include "../drm/frame_perf.h"
#include <ciuki/agp.h>
#include <ciuki/system_settings.h>
struct savage_mesa_client {
    struct render3d_service *service;
    struct savage3d_device *device;
    struct mesa_drm_config config;
    struct mesa_drm *drm;
    struct xddx_dri1 dri1;
    bool async_ready;
    /* fx-q3mesa2 diagnostics (rate-limited records, no per-frame output). */
    uint64_t frames,control_errors,scanouts_at_open,idle_at_open,poll_at_open;
    uint64_t refusals_seen,refusals_logged;   /* fx-hlstep: mesa_drm refusal records seen and offered to the log */
    /* fx-anim3d round 2: the device's texture upload counters at OPEN. */
    uint64_t wc_at_open,uc_at_open;
    /* fx-anim3d round 2 (lead decision 2026-11-22 item 4): a client whose
     * card texture heap is zeroed lazily. Round 3 (lead decision 2026-11-22
     * 11:32 item 2: one rule for every client): every client's planes
     * (front, back, depth) and card texture heap are zeroed lazily, page by
     * page at their first use. One bit a 4 KiB page of the private heap
     * [config.heap_first, + heap_bytes), set while the page still holds
     * what an earlier owner left (the guard pages are written at OPEN and
     * never stale). The heap is at most 32 MiB (mesa_drm.c config_valid).
     * stale_pages counts the stale pages of the front, back, depth plane
     * and texture heap (the per-draw check returns at once for a clean
     * plane); lazy_zeroed counts the texture heap's bytes the kernel zeroed
     * on first use, plane_zeroed the planes'. */
    bool lazy;
    uint32_t stale[32u*1024u*1024u/4096u/32u];
    uint32_t stale_pages[4];
    uint64_t lazy_zeroed, plane_zeroed;
    int last_error; uint32_t last_command;
    /* Wall time, including presenter yields and engine waits. poll_us is
     * nested within these intervals, never an additional CPU-time charge. */
    uint64_t submit_us,transfer_us,present_us,submit_jobs;
    struct drm_frame_perf perf;
    uint64_t control_us,read_bytes,upload_bytes;
    /* Per-second ordered texture uploads, both card and AGP heaps. */
    uint64_t upload_waits,upload_tail_waits,upload_wait_us;
    uint64_t texture_upload_bytes,texture_uploads;
    /* fx-hllight (owner decision 2026-12-22, texture_stage.h): the client's
     * staging ring in card memory (after its card texture heap's guard
     * page; none for the CIUKI_DRM_DESKTOP_TOKEN client) and, per second,
     * the uploads it took as GPU-ordered copies (no wait), their bytes,
     * and the uploads with a reader in flight that waited as before: no
     * room (stage_full), no claim, a lost engine or stale pages
     * (stage_skip), a range the copy cannot take (stage_unaligned).
     * Part 2 (the fold): copies emitted in front of a control's words
     * (folded) and as their own batch (flushed); stage_emitted: this
     * control's first submission carried the pending prefix (aged at the
     * control's end); stream_open: the control's last submission was
     * unfenced. */
    struct savage_stage stage;
    uint64_t upload_staged,upload_staged_bytes,upload_stage_full;
    uint64_t upload_stage_skip,upload_stage_unaligned,upload_folded,upload_flushed;
    bool stage_emitted,stream_open;
    uint64_t submit_base,transfer_base,present_base,poll_base,fifo_base,stall_base;
    /* fx-savage16: control_us split (event waits inside controls, number of
     * controls) and the engine's GPU busy bases for the [3d] gpu record. */
    uint64_t event_wait_us,controls,control_submit_us,busy_base,pending_base;
    /* fx-q3disp: the engine's sleep counters at the window start. */
    uint64_t fifo_sleep_base,fence_sleep_base,idle_sleep_base,sleep_us_base;
    /* fx-savageagp: the engine's feed counters at the window start. */
    uint64_t feed_busy_base,feed_queued_base,feed_idle_base,fed_base,starved_base,starve_us_base,frozen_base;
    /* fx-q3cpu round 5: the engine's shadow/MMIO status read counters. */
    uint64_t shadow_reads_base,mmio_reads_base,shadow_waits_base;
    /* fx-agpport: the client's AGP texture heap (drm_agpsupport handle,
     * 0 = none) and why it has none. */
    uint32_t agp_handle;
    const char *agp_reason;
    uint64_t agp_upload_bytes;
    uint64_t agp_upload_base; /* fx-gtamenu: agp_upload_bytes at the window start */
    /* fx-savageagp: this client began the durable AGP attempt (cleared only
     * by its clean close), and the fetch gate's refusals. fx-q3cpu round 6:
     * the same for the shadow status page (savage_shadow_client). */
    bool agp_marker, shadow_marker, agp_fallback;
    uint64_t agp_refused;
    /* fx-savagefam: this client began the family session attempt. */
    bool family_marker;
    uint8_t *capture_data;
    uint32_t capture_used,capture_records,capture_frames,capture_target;
    /* fx-q3scanout (drm.h "exclusive full-screen front buffer"; owner
     * decision 2026-12-04). screen_lease: the common admission at OPEN.
     * scanout_front: SAVAGE_CMD_SWAP's destination is the scanout (entered
     * at a swap of the whole drawable, proven again at every swap), the
     * private front plane is unused and PRESENT copies nothing.
     * scanout_refused: the client's 3D engine rendered into its front
     * buffer (it keeps the private plane and both copies for the next
     * SAVAGE_SCANOUT_RETRY_SWAPS frames) or, scanout_changed, the proof
     * failed (until it closes). scanout_dirty: words that write the scanout
     * wait in the verifier's faked DMA for the next flush. scanout_bd: the
     * destination descriptor in use. */
    bool screen_lease,scanout_front,scanout_refused,scanout_dirty,scanout_changed;
    /* fx-q3submit: the storage of the engine's deferred queue for this
     * client (savage2d.h `defer`; NULL: every submission waits for its own
     * FIFO credit) and the queue's counters at the window start. */
    uint32_t *defer_storage;
    uint64_t defer_words_base,defer_returns_base,defer_drains_base,defer_drained_base;
    uint64_t defer_copied_base,defer_lent_base;   /* fx-q3net2 */
    uint64_t defer_back_base,defer_dry_base,defer_checks_base;
    /* scanout_clean: whole-drawable swaps since the client's 3D engine last
     * rendered into its front buffer; SAVAGE_SCANOUT_RETRY_SWAPS of them let
     * a client that left for such a draw (never one whose scanout changed)
     * enter again, so one front draw (a loading icon) does not cost the
     * second copy for the rest of the session, and a client that draws into
     * its front buffer regularly pays at most one capture per that many
     * frames. */
    uint32_t scanout_clean,scanout_enters;
    uint32_t scanout_bd;
    uint64_t scanout_swaps,scanout_frames,scanout_reads,scanout_writes;
    const char *scanout_reason;
};
/* Only one hardware client can own this device. File/verifier storage is
 * destroyed on a terminal close; these GPU obligations outlive the file. */
static struct {
    bool pending, agp, shadow, family, fault;
    uint32_t agp_handle;
    struct mesa_drm_config config;
} terminal_cleanup;
/* Transport counters share this driver window; weak for owner-only fixtures. */
extern void w32_render3d_drm_report(uint32_t) __attribute__((weak));
static uint64_t mesa_clock(const struct savage_mesa_client *m)
{ return m->device->engine->io.now_us(m->device->engine->io.ctx); }
/* fx-q3submit (docs/validation/fx-q3submit.md): an application client with
 * one frame in flight gets the deferred queue: kernel memory for the words
 * the FIFO has no room for, which stands for the command DMA pages the
 * SuperSavage cannot use (owner.c defer_drain). SAVAGE_DEFER_WORDS bounds
 * it: four times the engine's own 32 + 32768 entries, twice the words one
 * control may emit (mesa_drm.c CM_OUTPUT_WORDS); a full queue waits as
 * before. Charged to the service's ledger like every client allocation; a
 * refused allocation only leaves the old waits. The desktop's own client
 * (animation frames of a few hundred words) keeps them. owner.c is absent
 * from the backend-only fixtures (weak).
 * fx-q3net2: the same storage holds SAVAGE_DEFER_CHUNKS faked-DMA buffers
 * (MESA_DRM_DMA_WORDS each, half of it) the verifier emits into
 * (mesa_dma_buffer); a batch the FIFO has no room for is lent to the queue
 * in its buffer instead of copied into the ring (submitq.h). Words waiting
 * at most: the ring's 131072 (other sources, or no free buffer) plus 31
 * lent buffers. */
#define SAVAGE_DEFER_WORDS 262144u
#define SAVAGE_DEFER_CHUNKS 32u
_Static_assert(SAVAGE_DEFER_CHUNKS*MESA_DRM_DMA_WORDS*2u==SAVAGE_DEFER_WORDS,"half of the queue storage is lendable buffers");
extern int savage2d_drm_defer_attach(struct savage2d *,uint32_t *,uint32_t,uint32_t,unsigned) __attribute__((weak));
extern uint32_t *savage2d_drm_defer_buffer(struct savage2d *,const uint32_t *) __attribute__((weak));
static void mesa_defer_bases(struct savage_mesa_client *m)
{
    const struct savage2d *s=m->device->engine;
    m->defer_words_base=s->defer.accepted_words; m->defer_returns_base=s->defer_returns;
    m->defer_drains_base=s->defer_drains; m->defer_drained_base=s->defer_drained_words;
    m->defer_back_base=s->defer_backpressure; m->defer_dry_base=s->defer_dry; m->defer_checks_base=s->defer_checks;
    m->defer_copied_base=s->defer.copied_words; m->defer_lent_base=s->defer.lent_total;
}
static void mesa_defer_begin(struct savage_mesa_client *m,bool desktop)
{
    struct savage3d_device *d=m->device;
    m->defer_storage=0;
    if (!desktop && d->present_overlap && savage2d_drm_defer_attach) {
        m->defer_storage=m->service->host.alloc(m->service->host.ctx,SAVAGE_DEFER_WORDS*sizeof(uint32_t));
        if (m->defer_storage && savage2d_drm_defer_attach(d->engine,m->defer_storage,SAVAGE_DEFER_WORDS,MESA_DRM_DMA_WORDS,SAVAGE_DEFER_CHUNKS)) {
            m->service->host.free(m->service->host.ctx,m->defer_storage); m->defer_storage=0;
        }
    }
    mesa_defer_bases(m);
    klog("[3d] mesa defer state=open capacity_words=%u fences=%u overlap=%u desktop=%u buffers=%u",
        m->defer_storage ? SAVAGE_DEFER_WORDS : 0u,m->defer_storage ? DRM_SUBMITQ_BATCHES : 0u,
        d->present_overlap ? 1u : 0u,desktop ? 1u : 0u,m->defer_storage ? d->engine->defer.chunk_count : 0u);
}
/* The client's end (after its idle proof the queue is empty; on a lost
 * engine what waited is dropped with it). */
static void mesa_defer_end(struct savage_mesa_client *m)
{
    if (!m->defer_storage) return;
    const struct savage2d *s=m->device->engine;
    klog("[3d] mesa defer state=close words=%llu fences=%llu refused=%llu dropped_words=%u copied=%llu lent=%llu",
        s->defer.accepted_words,s->defer.accepted_fences,s->defer.refused,drm_submitq_words(&s->defer),
        s->defer.copied_words,s->defer.lent_total);
    if (savage2d_drm_defer_attach) (void)savage2d_drm_defer_attach(m->device->engine,0,0,0,0);
    m->service->host.free(m->service->host.ctx,m->defer_storage); m->defer_storage=0;
}
/* fx-q3net2 (mesa_drm.h mesa_drm_set_dma_buffer): this client's queue's emitter
 * buffer; NULL (the verifier's own buffer) without a queue of its own. Only
 * the client's control thread changes the emitter (a lend inside its
 * submission), so reading it here needs no claim. */
static uint32_t *mesa_dma_buffer(void *ctx)
{
    struct savage_mesa_client *m=ctx;
    return m->defer_storage && savage2d_drm_defer_buffer ? savage2d_drm_defer_buffer(m->device->engine,m->defer_storage) : 0;
}
/* fx-hllight Part 2 (review r1 section 6; Mesa 7.11.2 i915
 * intel_tex_subimage.c 66-176, intel_blit.c 140-207): the client's staged
 * copies (texture_stage.h) are a pending prefix until the engine gets them:
 * in front of the client's next control's first submission (the fold, as
 * intelEmitCopyBlit writes the blit first into the batch after
 * intel_flush), or as their own fenced batch when something needs them
 * before a control comes (mesa_stage_flush). Once emitted at `ticket`, the
 * pages they write age to it (mesa_drm_texture_written), as a verified
 * reader's do: a later CPU write of those pages waits for the copy or is
 * staged behind it, never stored under it. A failed transport leaves the
 * client refused (mesa_drm failed), so a refused age changes nothing. */
static void mesa_stage_emitted(struct savage_mesa_client *m,uint64_t ticket,bool folded)
{
    struct savage_stage *s=&m->stage;
    for(unsigned i=0;i<s->pending;i++)
        (void)mesa_drm_texture_written(m->drm,false,s->range[i].at,s->range[i].bytes,ticket);
    unsigned n=savage_stage_emit(s,ticket);
    if(folded) { s->folded+=n; m->upload_folded+=n; } else { s->flushed+=n; m->upload_flushed+=n; }
}
/* The pending copies as their own fenced batch (steps 6a-6f): their words
 * are the owner's (savage_stage_words: the ring and the client's own heap),
 * the leading BCI_CMD_WAIT|WAIT_2D|WAIT_3D orders them after every reader,
 * and the batch's fence after them. A lost or quarantined engine, or a
 * refused submission, drops them (step 6g): nothing executes them, and the
 * ring's memory stays the client's. */
static int mesa_stage_flush(struct savage_mesa_client *m)
{
    struct savage_stage *s=&m->stage;
    if(!s->pending) return 0;
    struct savage3d_device *d=m->device;
    if(d->lost || d->engine->quarantined || !m->async_ready) { savage_stage_drop(s); return -EIO; }
    uint64_t ticket=0;
    unsigned n=savage_stage_prefix(s,false);
    int e=n ? savage3d_mesa_queue_prefixed(d,&m->config,0,0,s->prefix,n,true,&ticket) : -EIO;
    if(e) { savage_stage_drop(s); return e; }
    mesa_stage_emitted(m,ticket,false);
    return 0;
}
/* Close (step 6f): on the retained claim the copies are sent (the close's
 * sync then proves them done); without one (given back at a sync or the
 * hold, or never taken) a new claim is not entered for a closing client:
 * they are dropped, as on a lost engine. Nothing reads the heap after the
 * client: its pages are zeroed before their next owner's first use. */
static void mesa_stage_close(struct savage_mesa_client *m)
{
    if(!m->stage.pending) return;
    if(m->device->mesa_active && m->async_ready) (void)mesa_stage_flush(m);
    else (void)savage_stage_drop(&m->stage);
}
/* The pending prefix for this control's first submission, if any (step 4):
 * fed in front of its words under the same claim; *pre stays 0 otherwise. */
static unsigned mesa_stage_prefix(struct savage_mesa_client *m,const uint32_t **pre)
{
    *pre=0;
    if(!m->async_ready || m->stage_emitted || !m->stage.pending) return 0;
    unsigned n=savage_stage_prefix(&m->stage,true);
    if(n) *pre=m->stage.prefix;
    return n;
}
/* After that submission: the prefix is on the ring (aged at the control's
 * end, mesa_control_run), or the submission failed and it never will be. */
static void mesa_stage_fed(struct savage_mesa_client *m,unsigned np,int e)
{
    if(!np) return;
    if(!e) m->stage_emitted=true;
    else (void)savage_stage_drop(&m->stage);
}
static int mesa_submit(void *ctx,const uint32_t *words,unsigned count)
{
    struct savage_mesa_client *m=ctx;
    uint64_t start=mesa_clock(m);
    m->submit_jobs++;
    /* fx-q3scanout: a flush that holds a swap to the scanout is the
     * engine's visible batch and the presentation's ticket. */
    bool visible=m->scanout_dirty && m->async_ready;
    const uint32_t *pre; unsigned np=mesa_stage_prefix(m,&pre);
    int e=visible ? savage3d_mesa_queue_scanout_prefixed(m->device,&m->config,pre,np,words,count,true) :
        m->async_ready ? savage3d_mesa_queue_prefixed(m->device,&m->config,pre,np,words,count,true,0) :
        savage3d_mesa_submit(m->device,&m->config,words,count);
    mesa_stage_fed(m,np,e);
    if(!e) m->stream_open=false;
    if(visible && !e) m->scanout_dirty=false;
    m->submit_us+=mesa_clock(m)-start;return e;
}
/* fx-q3cpu round 4: a faked-DMA flush that the control continues; the
 * synchronous adapter has no open stream, so it keeps one fenced window. */
static int mesa_submit_more(void *ctx,const uint32_t *words,unsigned count)
{
    struct savage_mesa_client *m=ctx;
    uint64_t start=mesa_clock(m);
    m->submit_jobs++;
    /* fx-q3scanout: unfenced words that write the scanout; the control's
     * fence (mesa_submit) covers them and takes the flag. */
    bool visible=m->scanout_dirty && m->async_ready;
    const uint32_t *pre; unsigned np=mesa_stage_prefix(m,&pre);
    int e=visible ? savage3d_mesa_queue_scanout_prefixed(m->device,&m->config,pre,np,words,count,false) :
        m->async_ready ? savage3d_mesa_queue_prefixed(m->device,&m->config,pre,np,words,count,false,0) :
        savage3d_mesa_submit(m->device,&m->config,words,count);
    mesa_stage_fed(m,np,e);
    if(!e && m->async_ready) m->stream_open=true;
    m->submit_us+=mesa_clock(m)-start;return e;
}
static uint64_t mesa_tail(void *ctx)
{ return ((struct savage_mesa_client *)ctx)->device->engine->drm_tail; }
static int mesa_wait(void *ctx,uint64_t ticket)
{
    struct savage_mesa_client *m=ctx;
    uint64_t start=mesa_clock(m);
    int e=savage3d_mesa_wait(m->device,ticket);
    m->event_wait_us+=mesa_clock(m)-start;return e;
}
static void mesa_perf_emit(struct savage_mesa_client *m)
{
    uint64_t now=mesa_clock(m);
    if (now-m->perf.start<1000000) return;
    struct savage2d *s=m->device->engine;
    uint32_t pid=drm_client_pid(m->service);
    klog_periodic("[3d] second pid=%u start_us=%llu end_us=%llu frames=%llu intervals=%llu avg_us=%llu max_us=%llu gap_us=%llu",
        pid,m->perf.start,now,m->perf.frames,m->perf.intervals,
        m->perf.intervals ? m->perf.sum_us/m->perf.intervals : 0,m->perf.max_us,
        m->perf.last ? now-m->perf.last : 0);
    /* fx-savage16: control_us is the wall time of the DRM controls. It
     * contains their PIO submission (control_submit_us, of which the FIFO
     * credit wait is GPU backpressure) and the Linux EVENT_WAITs Mesa makes
     * (event_wait_us: savageSwapBuffers limits the lag to one frame,
     * ordered texture writes instead wait in mesa_transfer for the last
     * verified card/AGP reader while unrelated work runs; reads, planes and
     * teardown keep full barriers); verify_us is the remainder, the
     * pinned Linux verifier and its re-emission of the command stream. */
    klog_periodic("[3d] driver pid=%u control_us=%llu submit_us=%llu transfer_us=%llu present_us=%llu fence_poll_us=%llu fifo_wait_us=%llu",
        pid,m->control_us,m->submit_us-m->submit_base,m->transfer_us-m->transfer_base,
        m->present_us-m->present_base,s->poll_us-m->poll_base,s->fifo_wait_us-m->fifo_base);
    /* A separate bounded continuation of [3d] driver (254-byte records). */
    klog_periodic("[3d] driver-upload pid=%u upload_waits=%llu upload_tail_waits=%llu upload_wait_us=%llu texture_upload_bytes=%llu texture_uploads=%llu",
        pid,m->upload_waits,m->upload_tail_waits,m->upload_wait_us,m->texture_upload_bytes,m->texture_uploads);
    /* fx-hllight: the GPU-ordered part of those uploads (a second bounded
     * continuation): staged copies stored without a wait, their bytes, and
     * (Part 2, the fold) the copies emitted in front of a control's words
     * and as their own fenced batch; the ring's size and live slots. */
    klog_periodic("[3d] driver-stage pid=%u staged=%llu staged_bytes=%llu folded=%llu flushed=%llu ring_bytes=%u ring_live=%u",
        pid,m->upload_staged,m->upload_staged_bytes,m->upload_folded,m->upload_flushed,m->stage.bytes,m->stage.count);
    /* Part 2 (review r1 finding 3): the uploads with a reader in flight (or
     * a pending copy) that waited instead, by cause (each counted in
     * upload_waits too when the reader had not finished): no ring room or
     * slot, no claim/lost engine/stale pages, a range the copy cannot take. */
    klog_periodic("[3d] driver-stage-wait pid=%u stage_full=%llu stage_skip=%llu stage_unaligned=%llu",
        pid,m->upload_stage_full,m->upload_stage_skip,m->upload_stage_unaligned);
    if(w32_render3d_drm_report) w32_render3d_drm_report(pid);
    uint64_t own=m->control_submit_us+m->event_wait_us;
    klog_periodic("[3d] control pid=%u controls=%llu control_us=%llu submit_us=%llu event_wait_us=%llu verify_us=%llu",
        pid,m->controls,m->control_us,m->control_submit_us,m->event_wait_us,m->control_us>own ? m->control_us-own : 0);
    /* fx-savagecob: cob_entries is the overflow buffer the PIO credit
     * includes (Linux cob_size; 0 = the 32 on-chip entries only).
     * fx-savageagp: transport=fake-dma names what it is, Linux
     * savage_bci.c savage_fake_dma_flush (the DMA pages written into the
     * BCI by the CPU); command and vertex DMA stay off on SuperSavage
     * (xf86-video-savage savage_driver.c 1598-1602, commit 4629f97: "both
     * command and vertex DMA on SuperSavages lock up the engine"; Mesa
     * savage_xmesa.c 506-507), so dma=0. */
    /* fx-gtamenu: agp_upload_bytes separates the window's writes into the
     * client's AGP heap. upload_bytes counts all successful writes, including
     * planes; driver-upload counts card+AGP texture bytes alone. */
    klog_periodic("[3d] queue pid=%u transport=fake-dma ring=%u ring_max=%u fifo_last=%u fifo_avg=%llu fifo_max=%u fifo_samples=%llu stalls=%llu dma=0 upload_bytes=%llu read_bytes=%llu cob_entries=%u agp_upload_bytes=%llu",
        pid,s->drm_count,s->drm_high_water,s->fifo_used_last,
        s->fifo_samples ? s->fifo_used_sum/s->fifo_samples : 0,s->fifo_used_max,
        s->fifo_samples,s->fifo_waits-m->stall_base,m->upload_bytes,m->read_bytes,s->cob_entries,
        m->agp_upload_bytes-m->agp_upload_base);
    /* fx-gtamenu (directive item 4): the texture units the GPU was told to
     * sample in the window, as the verifier saw them (mesa_drm.h struct
     * mesa_drm_textures), numbers only. Round 2 (review r1 L1, M2): a
     * record is at most 254 characters (klog_periodic's 256-byte line)
     * and the tester-log filter keeps only declared values, so the kinds
     * are not a composed text: [3d] tex counts them, and [3d] tex-kinds
     * prints all MESA_DRM_TEX_KINDS slots in one fixed numeric format
     * (at most 179 characters), slot = kind:validations, the kind packed
     * one hexadecimal digit per field: unit, format, log2 width, log2
     * height, highest level (levels-1), heap (0 card, 1 AGP); an empty
     * slot is 000000:0. */
    if (m->drm) {
        struct mesa_drm_textures tx;
        mesa_drm_take_textures(m->drm,&tx);
        uint32_t kind[MESA_DRM_TEX_KINDS],count[MESA_DRM_TEX_KINDS]; unsigned kinds=0;
        for (unsigned i=0;i<MESA_DRM_TEX_KINDS;i++) {
            const struct mesa_drm_tex_kind *k=&tx.kinds[i];
            kind[i]=count[i]=0;
            if (!k->count) continue;
            kind[i]=(uint32_t)(k->unit&15u)<<20|(uint32_t)(k->format&15u)<<16|(uint32_t)(k->wlog&15u)<<12|
                (uint32_t)(k->hlog&15u)<<8|(uint32_t)((k->levels ? k->levels-1u : 0u)&15u)<<4|(k->heap&15u);
            count[i]=k->count; kinds++;
        }
        klog_periodic("[3d] tex pid=%u checks=%u none=%u unit0=%u unit1=%u refused=%u other=%u kinds=%u",
            pid,tx.checks,tx.none,tx.unit[0],tx.unit[1],tx.refused,tx.other,kinds);
        _Static_assert(MESA_DRM_TEX_KINDS==8u,"the kinds record prints eight slots");
        if (kinds)
            klog_periodic("[3d] tex-kinds pid=%u slots=%06x:%u:%06x:%u:%06x:%u:%06x:%u:%06x:%u:%06x:%u:%06x:%u:%06x:%u",
                pid,kind[0],count[0],kind[1],count[1],kind[2],count[2],kind[3],count[3],
                kind[4],count[4],kind[5],count[5],kind[6],count[6],kind[7],count[7]);
    }
    /* fx-savage16: busy_us is time the engine provably held work (a lower
     * bound of GPU busy), pending_us adds the observation latency, which
     * depends on how often the worker polls (savage2d.h); wait_us is the
     * CPU time spent waiting for the GPU (completion polls and FIFO
     * credit). gpu: busy >= 80% of the window, the GPU limits the frame
     * rate; cpu: busy < 80% and the CPU waited < 20% of the window for the
     * GPU, so the GPU waits for the CPU; mixed otherwise. */
    savage2d_gpu_split(s,now);
    uint64_t window=now-m->perf.start;
    uint64_t busy=s->gpu_busy_us-m->busy_base,pending=s->gpu_pending_us-m->pending_base;
    uint64_t wait=(s->poll_us-m->poll_base)+(s->fifo_wait_us-m->fifo_base);
    /* fx-agpport Part B: frames= counts presentations queued in the window;
     * inflight= is 1 while the last one's copy is not yet proven complete
     * (at most one by construction: the next presentation waits for it). */
    klog_periodic("[3d] gpu busy_us=%llu pending_us=%llu window_us=%llu wait_us=%llu frames=%llu pid=%u bound=%s inflight=%u",
        busy,pending,window,wait,m->perf.frames,pid,
        busy*10>=window*8 ? "gpu" : wait*5<window ? "cpu" : "mixed",
        m->device->present_ticket>s->drm_done ? 1u : 0u);
    /* fx-q3disp: sleeps of the GPU-backpressure waits in this window and
     * their wall time; the display worker's CPU is the [3d] cpu record's
     * display_us, which these sleeps no longer contain. */
    klog_periodic("[3d] sleep pid=%u fifo_sleeps=%llu fence_sleeps=%llu idle_sleeps=%llu sleep_us=%llu",
        pid,s->fifo_sleeps-m->fifo_sleep_base,s->fence_sleeps-m->fence_sleep_base,
        s->idle_sleeps-m->idle_sleep_base,s->sleep_us-m->sleep_us_base);
    /* fx-savageagp: the GPU feed from the hardware status word, not from
     * "work pending" (owner.c feed_observe). busy/queued/idle: status
     * reads of the runtime waits with an engine busy, with entries queued
     * but every engine idle, idle and empty. fed/starved: sleeps the next
     * read proved fed, or found the engine idle and empty after;
     * starve_us bounds the idle time those sleeps caused. side: sleep when
     * the sleeps may have idled the engine for 5 % of the window or more;
     * stall when most reads saw queued work with every engine idle (the
     * engine stopped consuming); else gpu/cpu/mixed as the [3d] gpu bound.
     * fx-q3cpu round 5, appended: shadow=1 while the DRM waits read the
     * shadow status page (savage2d.h shadow_on); shadow_reads: page reads
     * of the DRM waits (FIFO credit, event tag, sleep floor); mmio_reads:
     * status/event register reads of the same waits and of the strict idle
     * proofs, which stay on MMIO; shadow_waits: FIFO credit waits the page
     * answered (the queue at or above bciThresholdHi). busy/queued/idle
     * classify MMIO reads only. */
    uint64_t f_busy=s->feed_busy-m->feed_busy_base,f_queued=s->feed_queued-m->feed_queued_base,
        f_idle=s->feed_idle-m->feed_idle_base,f_fed=s->fed_sleeps-m->fed_base,
        f_starved=s->starved_sleeps-m->starved_base,f_starve_us=s->starve_sleep_us-m->starve_us_base;
    uint64_t f_reads=f_busy+f_queued+f_idle;
    const char *side=f_starve_us*20>=window ? "sleep" : f_reads && f_queued*2>f_reads ? "stall" :
        busy*10>=window*8 ? "gpu" : wait*5<window ? "cpu" : "mixed";
    klog_periodic("[3d] feed pid=%u busy=%llu queued=%llu idle=%llu fed_sleeps=%llu starved_sleeps=%llu starve_us=%llu drain_wpms=%u tick_us=%u frozen=%llu side=%s shadow=%u shadow_reads=%llu mmio_reads=%llu shadow_waits=%llu",
        pid,f_busy,f_queued,f_idle,f_fed,f_starved,f_starve_us,
        s->drain_peak_wpms>s->drain_prev_wpms ? s->drain_peak_wpms : s->drain_prev_wpms,s->sleep_tick_us,
        s->frozen_stops-m->frozen_base,side,s->shadow_on ? 1u : 0u,s->shadow_reads-m->shadow_reads_base,
        s->mmio_reads-m->mmio_reads_base,s->shadow_waits-m->shadow_waits_base);
    /* fx-q3submit: the deferred queue's second (savage2d.h). words/fences:
     * accepted into the queue instead of a FIFO wait in the caller;
     * returns: submissions that returned with words left there; drains /
     * drained_words: hand-overs without a wait (a later control, a wait's
     * iterations, the display worker) and their words; backpressure: the
     * bounded waits kept (a full queue, a ticket still queued, a finish);
     * dry of checks: status reads at a hand-over that found the engine
     * idle and empty while words waited (the engine ran out of work);
     * queued/high: words waiting now and at most in this second.
     * fx-q3net2: copied / lent: of `words`, those copied into the ring and
     * those lent in the verifier's buffer (no copy). */
    if (m->defer_storage) {
        klog_periodic("[3d] defer pid=%u words=%llu returns=%llu drains=%llu drained_words=%llu backpressure=%llu dry=%llu checks=%llu queued=%u high=%u fences=%u capacity=%u copied=%llu lent=%llu",
            pid,s->defer.accepted_words-m->defer_words_base,s->defer_returns-m->defer_returns_base,
            s->defer_drains-m->defer_drains_base,s->defer_drained_words-m->defer_drained_base,
            s->defer_backpressure-m->defer_back_base,s->defer_dry-m->defer_dry_base,s->defer_checks-m->defer_checks_base,
            drm_submitq_words(&s->defer),s->defer.high_water,drm_submitq_fences(&s->defer),s->defer.capacity,
            s->defer.copied_words-m->defer_copied_base,s->defer.lent_total-m->defer_lent_base);
        mesa_defer_bases(m); s->defer.high_water=drm_submitq_words(&s->defer);
    }
    /* fx-q3cpu3: the BCI stores' cost where they were written (owner.c
     * store_sample; bursts of 256 words or more). direct: the feed in front
     * of an empty queue; queue: the deferred queue's hand-overs that do not
     * wait; wait: its hand-overs that wait (a ticket, a finish, a full
     * queue). words/us: the timed words and their time; slow: bursts at
     * 100 ns a word or more; stalled: at 400 ns or more (the chip holding
     * the bus, or the writer preempted at its safe point: compare the
     * classes). exact_reads: MM48C60 credit reads of the feed that does not
     * wait (part of [3d] feed mmio_reads); exact_blocked: those that found
     * no room for a burst. */
    {
        const struct savage_store_stats *d=&s->store[SAVAGE_STORE_DIRECT],*q=&s->store[SAVAGE_STORE_QUEUE],
            *w=&s->store[SAVAGE_STORE_QUEUE_WAIT];
        uint64_t max=d->max_us>q->max_us ? d->max_us : q->max_us; if (w->max_us>max) max=w->max_us;
        klog_periodic("[3d] store pid=%u direct_words=%llu direct_us=%llu direct_slow=%u direct_stalled=%u queue_words=%llu queue_us=%llu queue_slow=%u queue_stalled=%u wait_words=%llu wait_us=%llu wait_slow=%u wait_stalled=%u bursts=%u max_us=%llu exact_reads=%llu exact_blocked=%llu",
            pid,d->words,d->us,d->slow,d->stalled,q->words,q->us,q->slow,q->stalled,
            w->words,w->us,w->slow,w->stalled,d->bursts+q->bursts+w->bursts,max,s->exact_reads,s->exact_blocked);
        /* fx-bciwc: which path the words of [3d] store took, on a machine
         * that passed the qualification ([3d] bciwc result=on; every other
         * machine writes uncached and has no such record: the store record
         * is at its length limit). path=wc: the whole buffer lines of every
         * burst through the write-combining alias, the rest uncached;
         * path=uc: the alias is not mapped. wc_words / uc_words: every BCI
         * word of the feed this second by path, the short bursts too. */
        /* Round 2 (review F4): nmi_in_line = the boot's NMIs that landed
         * between the first store and the fence of a write-combined line
         * (owner.c hw_write_bci_wc); a machine contained after a runtime
         * fault (review F3) shows path=uc and keeps the record for the
         * boot. */
        if (s->bciwc.state>0 || s->bciwc.fault)
            klog_periodic("[3d] store-path pid=%u path=%s method=%s line=%u wc_words=%llu uc_words=%llu nmi_in_line=%u fence=%s",
                pid,s->bciwc.mapped ? "wc" : "uc",s->bciwc.method==1 ? "pat" : s->bciwc.method==2 ? "mtrr" : "none",
                s->bciwc.line_words,s->bciwc.wc_words,s->bciwc.uc_words,s->bciwc.nmi_in_line,
                s->bciwc.sfence ? "sfence" : "lock");   /* fx-q3fps4: bci_wc.h rule 4 */
    }
    for (unsigned i=0;i<3;i++) s->store[i]=(struct savage_store_stats){0};
    s->exact_reads=s->exact_blocked=0;
    s->bciwc.wc_words=s->bciwc.uc_words=0;
    m->shadow_reads_base=s->shadow_reads; m->mmio_reads_base=s->mmio_reads; m->shadow_waits_base=s->shadow_waits;
    m->feed_busy_base=s->feed_busy; m->feed_queued_base=s->feed_queued; m->feed_idle_base=s->feed_idle;
    m->fed_base=s->fed_sleeps; m->starved_base=s->starved_sleeps; m->starve_us_base=s->starve_sleep_us;
    m->frozen_base=s->frozen_stops;
    m->fifo_sleep_base=s->fifo_sleeps; m->fence_sleep_base=s->fence_sleeps;
    m->idle_sleep_base=s->idle_sleeps; m->sleep_us_base=s->sleep_us;
    m->busy_base=s->gpu_busy_us; m->pending_base=s->gpu_pending_us;
    drm_frame_perf_reset(&m->perf,now);
    m->control_us=m->upload_bytes=m->read_bytes=0;
    m->upload_waits=m->upload_tail_waits=m->upload_wait_us=0;
    m->texture_upload_bytes=m->texture_uploads=0;
    m->upload_staged=m->upload_staged_bytes=m->upload_stage_full=0;
    m->upload_stage_skip=m->upload_stage_unaligned=m->upload_folded=m->upload_flushed=0;
    m->agp_upload_base=m->agp_upload_bytes;
    m->controls=m->control_submit_us=m->event_wait_us=0;
    m->submit_base=m->submit_us; m->transfer_base=m->transfer_us; m->present_base=m->present_us;
    m->poll_base=s->poll_us; m->fifo_base=s->fifo_wait_us; m->stall_base=s->fifo_waits;
    s->drm_high_water=s->drm_count; s->fifo_samples=s->fifo_used_sum=0; s->fifo_used_max=0;
}
static int mesa_poll(void *ctx)
{
    struct savage_mesa_client *m=ctx;
    /* fx-hllight Part 2 (review r1 section 6 step 6e): at the claim's hold
     * expiry the pending staged copies go out first (their batch starts a
     * new hold), instead of the claim being given back with them unsent. */
    int e=savage3d_mesa_poll_held(m->device,m->stage.pending!=0);
    if(e==1) e=mesa_stage_flush(m);
    mesa_perf_emit(m); return e;
}
/* fx-q3submit: drm.h drm_driver drain. */
static int mesa_drain(void *ctx)
{
    struct savage_mesa_client *m=ctx;
    return m->defer_storage ? savage3d_mesa_drain(m->device) : 0;
}
static void *mesa_alloc(void *ctx,size_t bytes)
{
    struct savage_mesa_client *m=ctx;
    return m->service->host.alloc(m->service->host.ctx,bytes);
}
static void mesa_free(void *ctx,void *p)
{
    struct savage_mesa_client *m=ctx;
    m->service->host.free(m->service->host.ctx,p);
}
/* fx-anim3d round 2 (lead decision 2026-11-22 item 4): the lazily zeroed
 * card texture heap of a client (mesa_open). Linux TTM clears a buffer
 * object when it is allocated, not the whole VRAM pool at a client's open
 * (ttm_bo_init_reserved, the driver's clear on allocation); a DRI1 Savage
 * client sub-allocates its texture heap in user space (Mesa texmem.c), so
 * the kernel learns a page's first use when the client uploads into it or
 * a verified command buffer samples it, and zeroes it then: no byte an
 * earlier owner left ever reaches the engine or the client. The engine
 * never touches a stale page (every path to it zeroes it first), so the CPU
 * zeroes it without waiting for the engine, through the write-combined
 * alias when there is one, and drains before the words that read it are
 * fed. */
static int lazy_zero(struct savage_mesa_client *m,uint32_t at,uint32_t bytes)
{
    struct savage3d_device *d=m->device;
    /* fx-anim3d round 5: the claimed part only (heap_base). */
    uint32_t end=d->heap.first+d->heap.bytes;
    if(at<heap_base || heap_base>=end || bytes>end-heap_base || at-heap_base>end-heap_base-bytes) return -EINVAL;
    if(heap_wc) { memset((void *)(uintptr_t)(heap_wc+(at-heap_base)),0,bytes); cpu_write_drain(); }
    else if(linear) memset((void *)(uintptr_t)(linear+(at-heap_base)),0,bytes);
    else return -ENODEV;
    if(at>=m->config.texture) m->lazy_zeroed+=bytes; else m->plane_zeroed+=bytes;
    return 0;
}
/* fx-anim3d round 3: which of the client's regions (0 front, 1 back, 2
 * depth, 3 card texture heap) holds the heap address; 4: a guard page. */
static unsigned lazy_region(const struct mesa_drm_config *c,uint32_t at)
{
    uint32_t color=c->color_pitch*((c->height+15u)&~15u), depth=c->depth_pitch*((c->height+15u)&~15u);
    if(at>=c->front && at-c->front<color) return 0;
    if(at>=c->back && at-c->back<color) return 1;
    if(at>=c->depth && at-c->depth<depth) return 2;
    if(at>=c->texture && at-c->texture<c->texture_bytes) return 3;
    return 4;
}
/* [first, end) of the private heap is about to be used: [cfirst, cend) is
 * the part of it the caller writes completely itself (an upload, a
 * full-mask clear's whole tiles), whose bytes need no zeroing; every other
 * stale byte of the touched pages is zeroed now. The pages are clean
 * afterwards. The engine never touches a stale page (every path to it
 * comes here first), so the CPU zeroes it without waiting for the engine,
 * through the write-combined alias when there is one (lazy_zero). */
static int lazy_range(struct savage_mesa_client *m,uint32_t first,uint64_t end,uint32_t cfirst,uint64_t cend)
{
    if(!m->lazy || end<=first) return 0;
    const struct mesa_drm_config *c=&m->config;
    uint64_t heap_end=(uint64_t)c->heap_first+c->heap_bytes;
    if(first<c->heap_first || end>heap_end) return -EINVAL;
    for(uint32_t page=(first-c->heap_first)/4096u;(uint64_t)c->heap_first+(uint64_t)page*4096u<end;page++) {
        if(!(m->stale[page/32u]&(1u<<(page%32u)))) continue;
        uint32_t p0=c->heap_first+page*4096u;
        uint64_t p1=(uint64_t)p0+4096u;
        int e=0;
        uint64_t c0=cfirst>p0 ? cfirst : p0, c1=cend<p1 ? cend : p1;
        if(c0>=c1) e=lazy_zero(m,p0,4096u);
        else {
            if(c0>p0) e=lazy_zero(m,p0,(uint32_t)(c0-p0));
            if(!e && c1<p1) e=lazy_zero(m,(uint32_t)c1,(uint32_t)(p1-c1));
        }
        if(e) return e;
        m->stale[page/32u]&=~(1u<<(page%32u));
        unsigned r=lazy_region(c,p0);
        if(r<4 && m->stale_pages[r]) m->stale_pages[r]--;
    }
    return 0;
}
/* [at, at + bytes) of the card texture heap is about to be used (round 2):
 * `covered`, the caller writes all of it (an upload). */
static int lazy_use(struct savage_mesa_client *m,uint32_t at,uint32_t bytes,bool covered)
{
    if(!m->lazy || !bytes) return 0;
    const struct mesa_drm_config *c=&m->config;
    uint64_t end=(uint64_t)at+bytes, heap_end=(uint64_t)c->texture+c->texture_bytes;
    if(end<=c->texture || at>=heap_end) return 0;   /* not the card texture heap */
    if(at<c->texture || end>heap_end) return -EINVAL;
    if(!m->stale_pages[3]) return 0;
    return lazy_range(m,at,end,covered ? at : 0,covered ? end : 0);
}
/* fx-hllight: no page of [at, at + bytes) of the card texture heap waits
 * for its first use, so lazy_use would write nothing. A GPU-ordered upload
 * needs that: a stale page with a reader in flight (only after a failed
 * upload, lazy_stale) must be retired before the CPU zeroes it. */
static bool lazy_clean(const struct savage_mesa_client *m,uint32_t at,uint32_t bytes)
{
    const struct mesa_drm_config *c=&m->config;
    if(!m->lazy || !bytes || !m->stale_pages[3]) return true;
    if(at<c->texture || (uint64_t)at+bytes>(uint64_t)c->texture+c->texture_bytes) return false;
    for(uint32_t page=(at-c->heap_first)/4096u;(uint64_t)c->heap_first+(uint64_t)page*4096u<(uint64_t)at+bytes;page++)
        if(m->stale[page/32u]&(1u<<(page%32u))) return false;
    return true;
}
/* An upload that failed after lazy_use: its pages are stale again (the
 * covered part was never written); a later use zeroes them whole. */
static void lazy_stale(struct savage_mesa_client *m,uint32_t at,uint32_t bytes)
{
    const struct mesa_drm_config *c=&m->config;
    if(!m->lazy || !bytes || at<c->texture || (uint64_t)at+bytes>(uint64_t)c->texture+c->texture_bytes) return;
    for(uint32_t page=(at-c->heap_first)/4096u;(uint64_t)c->heap_first+(uint64_t)page*4096u<(uint64_t)at+bytes;page++)
        if(!(m->stale[page/32u]&(1u<<(page%32u)))) { m->stale[page/32u]|=1u<<(page%32u); m->stale_pages[3]++; }
}
/* mesa_drm.h host.use: a verified command buffer samples this footprint. */
static int mesa_use(void *ctx,uint32_t at,uint32_t bytes)
{ return lazy_use(ctx,at,bytes,false); }
/* fx-anim3d round 3 (lead decision 2026-11-22 11:32 item 2): the pixels
 * [x1,x2) x [y1,y2) of a plane are about to be used (mesa_drm.h host.plane,
 * a presentation, a transfer). The planes are tiled as the engine draws
 * them (mesa_drm.c targets_valid: 32 or 64 pixel wide tiles by colour depth,
 * 16 rows, 2 KiB each, row-major, pitch/128 a tile row: xf86-video-savage
 * 2.3.9 savage_driver.h TILE_SIZE_BYTE, TILEHEIGHT, TILEWIDTH_16BPP/32BPP),
 * so each tile row of the box is one byte run of the plane. covered: the
 * caller writes every byte of the tiles wholly inside the box. */
static int mesa_plane_use(void *ctx,unsigned plane,int32_t x1,int32_t y1,int32_t x2,int32_t y2,int covered)
{
    struct savage_mesa_client *m=ctx;
    const struct mesa_drm_config *c=&m->config;
    if(!m->lazy) return 0;
    /* fx-anim3d round 5: one colour plane (back names the front plane): its
     * BACK accesses are the front plane's pages. */
    if(plane==CIUKI_DRM_BACK && c->back==c->front) plane=CIUKI_DRM_FRONT;
    unsigned r=plane==CIUKI_DRM_FRONT ? 0 : plane==CIUKI_DRM_BACK ? 1 : plane==CIUKI_DRM_DEPTH ? 2 : 4;
    if(r>2) return -EINVAL;
    if(!m->stale_pages[r]) return 0;
    if(x1<0) x1=0;
    if(y1<0) y1=0;
    if(x2>(int32_t)c->width) x2=(int32_t)c->width;
    if(y2>(int32_t)c->height) y2=(int32_t)c->height;
    if(x1>=x2 || y1>=y2) return 0;
    uint32_t base=r==0 ? c->front : r==1 ? c->back : c->depth, pitch=r==2 ? c->depth_pitch : c->color_pitch;
    unsigned bpp=r==2 ? (c->depth_bits==16 ? 2u : 4u) : c->color_bits/8u;
    uint32_t tw=bpp==2 ? 64u : 32u, per_row=pitch/128u;
    uint32_t tx1=(uint32_t)x1/tw, tx2=((uint32_t)x2+tw-1u)/tw;              /* touched tile columns */
    uint32_t cx1=((uint32_t)x1+tw-1u)/tw, cx2=(uint32_t)x2/tw;              /* wholly inside */
    for(uint32_t ty=(uint32_t)y1/16u;ty*16u<(uint32_t)y2;ty++) {
        uint32_t row=base+ty*per_row*2048u;
        uint32_t cf=0, ce=0;
        if(covered && ty*16u>=(uint32_t)y1 && ty*16u+16u<=(uint32_t)y2 && cx1<cx2) { cf=row+cx1*2048u; ce=row+cx2*2048u; }
        int e=lazy_range(m,row+tx1*2048u,(uint64_t)row+(uint64_t)tx2*2048u,cf,ce);
        if(e) return e;
        if(!m->stale_pages[r]) break;
    }
    return 0;
}
/* fx-q3cpu2 (mesa_drm.h mesa_drm_set_plane_pending): mesa_plane_use returns 0
 * without an effect unless the client is lazy and the plane it names has a
 * stale page: the tests at its head, repeated here with its plane mapping.
 * Per plane: the private front plane of a client that draws to its back
 * plane and swaps to the scanout is never used and stays stale. */
static int mesa_plane_pending(void *ctx,unsigned plane)
{
    const struct savage_mesa_client *m=ctx;
    if(!m->lazy) return 0;
    if(plane==CIUKI_DRM_BACK && m->config.back==m->config.front) plane=CIUKI_DRM_FRONT;
    unsigned r=plane==CIUKI_DRM_FRONT ? 0 : plane==CIUKI_DRM_BACK ? 1 : plane==CIUKI_DRM_DEPTH ? 2 : 4;
    return r>2 || m->stale_pages[r]!=0;   /* (an unknown plane: let mesa_plane_use refuse it) */
}
/* fx-q3scanout (owner decision 2026-12-04; drm.h "exclusive full-screen
 * front buffer"; docs/validation/fx-q3scanout.md). The front buffer of the
 * client of an exclusive full-screen lease is the scanout, as upstream's
 * front buffer is the screen (xf86-video-savage 2.3.9 savage_accel.c 1322
 * frontOffset = pScrn->fbOffset; Linux v6.1.100 savage_state.c
 * savage_dispatch_swap copies the back buffer to BCI_CMD_DEST_GBD). Mesa is
 * unchanged: it queues SAVAGE_CMD_SWAP and calls the presentation.
 *
 * mesa_front2d (mesa_drm.h mesa_drm_front_hooks.front2d): a SWAP (kind 2: its box is the
 * whole drawable; 1: partial) or a front CLEAR (0) is about to be emitted.
 * - not yet on the scanout: a whole swap of an admitted client
 *   (screen_lease, never refused) whose scanout is proven
 *   (savage3d_mesa_scanout_front) enters: the swap overwrites every pixel
 *   of the scanout, so nothing has to be moved, and from this command on
 *   the verifier's front_offset/front_bd are the presentation copy's
 *   destination words.
 *   A client that left because its 3D engine drew into the front buffer
 *   enters again after SAVAGE_SCANOUT_RETRY_SWAPS whole swaps without such
 *   a draw.
 * - on the scanout: the proof again, with the same descriptor. A failed
 *   proof (the mode or generation changed under a client whose requests the
 *   common layer is about to refuse) names the private plane again without
 *   a capture (the scanout is no longer this client's to read); the pages
 *   of that plane are stale and zeroed at their first use.
 * The engine's scanout pointer is the lease's own: the 3D claim's enter
 * homes the scanout to row 0 (fbdev.c scanout_home_locked), the offset the
 * presentation copy writes. */
#define SAVAGE_SCANOUT_RETRY_SWAPS 120u
static void scanout_front_end(struct savage_mesa_client *m,const char *reason)
{
    mesa_drm_front_target(m->drm,0,0);
    /* (scanout_dirty stays: words that write the scanout may still wait for
     * their fence; the next fenced flush takes the flag) */
    m->scanout_front=false; m->scanout_refused=true; m->scanout_reason=reason; m->scanout_clean=0;
    /* (the first leaves and every 64th: a client that alternates is named, not logged every time) */
    if(m->scanout_enters<=4 || !(m->scanout_enters&63u))
        klog("[3d] mesa scanout-front state=leave reason=%s enters=%u frames=%llu swaps=%llu reads=%llu writes=%llu captures=%llu",
            reason,m->scanout_enters,m->scanout_frames,m->scanout_swaps,m->scanout_reads,m->scanout_writes,m->device->front_captures);
}
static void scanout_front_stale(struct savage_mesa_client *m)
{
    const struct mesa_drm_config *c=&m->config;
    if(!m->lazy) return;
    uint32_t color=c->color_pitch*((c->height+15u)&~15u);
    for(uint32_t at=c->front&~4095u;at<c->front+color;at+=4096u) {
        uint32_t page=(at-c->heap_first)/4096u;
        if(lazy_region(c,at)!=0 || (m->stale[page/32u]&(1u<<(page%32u)))) continue;
        m->stale[page/32u]|=1u<<(page%32u); m->stale_pages[0]++;
    }
}
static int mesa_front2d(void *ctx,int kind)
{
    struct savage_mesa_client *m=ctx;
    struct savage3d_device *d=m->device;
    const struct fb_device *fb=d->engine->fb;
    uint32_t offset=0,bd=0;
    /* (kind 3: a draw into the private front plane; the scanout is never
     * named while one is in hand, mesa_front_leave came first) */
    if(kind==3) { m->scanout_clean=0; return 0; }
    if(m->scanout_front) {
        if(savage3d_mesa_scanout_front(d,&m->config,fb,&offset,&bd) || bd!=m->scanout_bd) {
            scanout_front_stale(m);
            scanout_front_end(m,"scanout_changed");
            m->scanout_changed=true;
            return 0;
        }
    } else {
        if(kind!=2 || !m->screen_lease || m->scanout_changed || !m->async_ready || !m->drm) return 0;
        if(m->scanout_refused && ++m->scanout_clean<SAVAGE_SCANOUT_RETRY_SWAPS) return 0;
        if(savage3d_mesa_scanout_front(d,&m->config,fb,&offset,&bd)) return 0;
        mesa_drm_front_target(m->drm,offset,bd);
        m->scanout_front=true; m->scanout_refused=false; m->scanout_bd=bd; m->scanout_enters++;
        if(m->scanout_enters<=4 || !(m->scanout_enters&63u))
            klog("[3d] mesa scanout-front state=enter enters=%u width=%u height=%u color=%u offset=%08x bd=%08x back=%08x frame=%llu",
                m->scanout_enters,m->config.width,m->config.height,m->config.color_bits,offset,bd,m->config.back,m->frames+1);
    }
    m->scanout_dirty=true;
    if(kind) { m->scanout_swaps++; d->scanout_swaps++; d->copies++; d->scanouts++; }
    return 0;
}
/* mesa_drm.h mesa_drm_front_hooks.front_leave: a draw renders into the
 * front buffer with the 3D engine, whose destination is a tiled plane. The verifier has handed
 * over everything emitted before the draw (a swap to the scanout among it,
 * mesa_submit_more); the scanout's pixels are copied into the private front
 * plane behind it (savage3d_mesa_capture: every pixel of the plane, so the
 * tiles wholly inside need no zeroing) and the client keeps that plane. */
static int mesa_front_leave(void *ctx)
{
    struct savage_mesa_client *m=ctx;
    if(!m->scanout_front) return 0;
    const struct mesa_drm_config *c=&m->config;
    int e=mesa_plane_use(m,CIUKI_DRM_FRONT,0,0,(int32_t)c->width,(int32_t)c->height,1);
    if(!e) e=savage3d_mesa_capture(m->device,c,m->device->engine->fb);
    if(e==-EOPNOTSUPP) {
        /* The scanout is no longer this client's (mesa_front2d's failed
         * proof): nothing is read from it; the draw goes to the private
         * plane, whose pages are zeroed at their first use. */
        scanout_front_stale(m);
        scanout_front_end(m,"scanout_changed");
        m->scanout_changed=true;
        return 0;
    }
    if(e) return e;
    scanout_front_end(m,"front_draw");
    return 0;
}
/* X.Org DRI1 screen hooks are backed by the same verified Linux DRM
 * instance and authenticated display generation. No raw X client maps. */
static int dri_screen(void *ctx)
{
    struct savage_mesa_client *m=ctx;
    struct mesa_drm_host host={m,mesa_alloc,mesa_free,mesa_submit,mesa_tail,mesa_wait,mesa_submit_more,mesa_use,mesa_plane_use};
    m->drm=mesa_drm_create(&host,&m->config);
    /* fx-q3scanout: the front-plane hooks (mesa_front2d, mesa_front_leave). */
    const struct mesa_drm_front_hooks front={mesa_front2d,mesa_front_leave};
    if(m->drm) mesa_drm_set_front(m->drm,&front);
    if(m->drm) mesa_drm_set_plane_pending(m->drm,mesa_plane_pending);   /* fx-q3cpu2 */
    if(m->drm) mesa_drm_set_dma_buffer(m->drm,mesa_dma_buffer);         /* fx-q3net2 */
    return m->drm?0:-ENOMEM;
}
static int dri_finish(void *ctx)
{ return mesa_drm_start(((struct savage_mesa_client *)ctx)->drm); }
static int dri_resume(void *ctx)
{
    struct savage_mesa_client *m=ctx;
    if(m->device->lost || m->service->generation!=m->device->generation)return -EIO;
    /* The secure PIO owner saves/programs/restores tiled surfaces at every
     * job. Synchronization invalidates its cached GPU context exactly as
     * SAVAGEDRIResume invalidates ctxOwner after a VT transition. */
    return savage3d_mesa_sync(m->device);
}
static int dri_close(void *ctx)
{ struct savage_mesa_client *m=ctx;mesa_drm_destroy(m->drm);m->drm=NULL;return 0; }
static const struct xddx_dri1_ops dri_ops={dri_screen,dri_finish,dri_resume,dri_close};
/* fx-agpport: the AGP part of the X.Org DDX and Savage DRM, over the Linux
 * v6.1.100 agpgart port (include/ciuki/agp.h). Sources, xf86-video-savage
 * 2.3.9: savage_driver.c (psav->IsPCI from the AGP capability; AgpDMA on
 * AGP cards; "DMA is not supported on SuperSavages" clears command and
 * vertex DMA; agpMode SAVAGE_DEFAULT_AGP_MODE 1; agpSize 16 MiB),
 * savage_dri.c SAVAGESetAgpMode and SAVAGEDRIAgpInit (drmAgpAcquire,
 * mode = drmAgpGetMode & ~SAVAGE_AGP_MODE_MASK | SAVAGE_AGP_1X_MODE,
 * drmAgpEnable, drmAgpAlloc(agp.size, type 0), drmAgpBind(handle, 0);
 * without command DMA, vertex DMA or AGPforXv the texture map starts at
 * offset 0 and takes the whole allocation), Linux savage_bci.c
 * savage_driver_load (pci_set_master). The screen part runs once per boot
 * on the first client, as the DDX runs it once per server; each client gets
 * its own zeroed allocation and binding, freed after the idle proof of its
 * close, as the private VRAM heap. Any failure leaves the local heap only
 * ("[agp] AGP failed to initialize -- falling back to PCI mode"). */
#define SAVAGE_AGP_BYTES (16u<<20)
#define SAVAGE_AGP_1X_MODE 0x01u
#define SAVAGE_AGP_MODE_MASK 0x07u
/* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 6, from
 * fx-nlclass6): machine settings paths through the SETTINGS folder ID
 * (config/native-layout-folders.json id 50, compatibility /System/Settings;
 * src/shared/native_machine_locations.inc: /CiukiOS/System/Settings on a
 * native layout, /System/Settings otherwise). That is the folder
 * core/system_settings.c read_machine_setting reads display3d.cfg from,
 * and, since round 6, the folder attempt.c names display_attempt_marker's
 * files in (system_settings.h system_settings_path, shared). The records
 * name the real path. */
static int savage_settings_path(char *out,size_t size,bool drive,const char *leaf)
{ return system_settings_path(out,size,drive ? "C:" : "",leaf) ? 0 : -ENAMETOOLONG; }
/* The PCI function as the AGP seam takes it (include/ciuki/agp.h). */
static void savage_requester(const struct pci_func *pci,struct ciuki_agp_pci *r)
{
    *r=(struct ciuki_agp_pci){.bus=pci->bus,.dev=pci->dev,.fn=pci->fn,.header_type=pci->header_type,
        .vendor=pci->vendor,.device=pci->device,.sub_vendor=pci->sub_vendor,.sub_device=pci->sub_device,
        .class_code=pci->class_code,.subclass=pci->subclass,.prog_if=pci->prog_if,.revision=pci->revision};
    for (unsigned i=0;i<6;i++) r->bar[i]=pci->bar[i];
}
static struct { bool tried, up; const char *reason; } savage_agp;
static const char *savage_agp_screen(void)
{
    if (savage_agp.tried) return savage_agp.up ? NULL : savage_agp.reason;
    savage_agp.tried=true; savage_agp.reason="absent";
    /* display3d.cfg agp=1 (default 0). Off: no agpgart call, no bridge
     * access, the local heap only, exactly as before fx-agpport. */
    char settings[96]; (void)savage_settings_path(settings,sizeof(settings),true,SYSTEM_DISPLAY3D_FILE);
    klog("[agp] switch agp=%u (%s)",system_agp_switch() ? 1u : 0u,settings);
    if (!system_agp_switch()) return savage_agp.reason="switch_off";
    if (!ciuki_agp_bringup || !ciuki_agp_drm_acquire || !ciuki_agp_drm_info || !ciuki_agp_drm_enable ||
        !ciuki_agp_drm_alloc || !ciuki_agp_drm_bind || !ciuki_agp_drm_free || !ciuki_agp_write ||
        !ciuki_agp_ready) return savage_agp.reason;
    const struct pci_func *pci=display_driver_owner();
    if (!pci) return savage_agp.reason="no_device";
    struct ciuki_agp_pci requester;
    savage_requester(pci,&requester);
    struct ciuki_agp_status status={0};
    if (ciuki_agp_bringup(&requester,&status)) return savage_agp.reason=status.reason ? status.reason : "bringup";
    if (ciuki_agp_set_master) (void)ciuki_agp_set_master();
    if (ciuki_agp_drm_acquire()) return savage_agp.reason="acquire";
    struct ciuki_agp_info agp;
    if (ciuki_agp_drm_info(&agp)) return savage_agp.reason="info";
    uint32_t mode=(agp.mode&~SAVAGE_AGP_MODE_MASK)|SAVAGE_AGP_1X_MODE;
    if (ciuki_agp_drm_enable(mode)) {
        if (ciuki_agp_drm_release) (void)ciuki_agp_drm_release();
        return savage_agp.reason="enable";
    }
    klog("[3d] mesa agp screen mode=%08x aperture=%08x aperture_bytes=%u bridge=%04x:%04x",
        mode,agp.aperture_base,agp.aperture_bytes,agp.bridge_vendor,agp.bridge_device);
    savage_agp.up=true; savage_agp.reason="on";
    return NULL;
}
/* fx-savageagp: the agp=1 freeze of T23 image dc333585 (fx-gq3) stopped
 * the whole machine with no record, so it could not even switch AGP off
 * for the next boot. Windows 98 turns display hardware acceleration
 * features off "so that the computer can still be used if there is a
 * problem with the display adapter" (Resource Kit chapter 26, Setting
 * Graphics Compatibility Options), and CiukiOS already keeps durable
 * display attempts (attempt.c: the 2D and 3D markers), so every AGP client
 * now runs under a durable attempt, key "agp" and the display's PCI id
 * (accel-agp-<vendor>-<device>.cfg in the SETTINGS folder, the path
 * savage_settings_path gives and the record names): begun before the
 * first bridge or GART access of the client, cleared only by the client's
 * clean close (idle proof, heap freed). fx-q3fps: a marker backed by
 * fault evidence temporarily keeps this client on the card heap. The
 * setting stays user-owned; a healthy fallback close ends the marker and
 * permits retry. Reset attribution lives in attempt.c. Marker I/O runs
 * without a presenter held (VFS locks never nest under the presenter, fbdev.c),
 * bounded like the 3D probe's marker. A marker that cannot be written
 * keeps AGP off for that client (fail closed, as the 2D attempt). */
#define SAVAGE_AGP_MARKER_US 2000000u
/* fx-q3fps: containment lasts until a healthy fallback session closes;
 * user-selected acceleration is never rewritten by attempt history. */
static bool savage_agp_fallen, savage_shadow_fallen;
static uint64_t agp_marker_now(void *ctx) { struct savage2d *e=ctx; return e->io.now_us(e->io.ctx); }
static void agp_marker_pause(void *ctx) { (void)ctx; task_sleep_ms(1); }
static int savage_agp_marker(struct savage2d *engine,bool clear,bool *previous)
{
    const struct pci_func *pci=display_driver_owner();
    if (!marker_vfs || !pci) return -ENODEV;
    struct vfs_request request={.arg=engine,.deadline=agp_marker_now(engine)+SAVAGE_AGP_MARKER_US,
        .now=agp_marker_now,.pause=agp_marker_pause,.operation="agp-marker",.site="native",.background=true};
    struct fs_request_scope scope;
    fs_request_enter(&scope,&request);
    int e=display_attempt_marker(marker_vfs,"agp",pci->vendor,pci->device,0,clear,previous,0);
    fs_request_leave(&scope);
    if (!e && clear && savage_agp_fallen) {
        savage_agp_fallen=false;
        klog("[agp] recovery decision=retry reason=clean_session display3d=unchanged");
    }
    char leaf[32],path[96];
    ksnprintf(leaf,sizeof(leaf),"accel-agp-%04x-%04x.cfg",pci->vendor,pci->device);
    (void)savage_settings_path(path,sizeof(path),true,leaf);
    klog("[agp] attempt %s pci=%04x:%04x marker=%s previous=%u error=%d",
        clear ? "end" : "begin",pci->vendor,pci->device,path,previous && *previous ? 1u : 0u,e);
    return e;
}
/* fx-savagefam (docs/design/savage-family-3d.md section 3): the durable
 * session attempt of a chip admitted as upstream DRI without hardware
 * evidence in CiukiOS (every Savage but the SuperSavage), key
 * "3d-savagefam" and the display's PCI id, in the store and with the
 * bounds of the AGP attempt. Begun at the client's OPEN, ended by its clean
 * close; the shared ASD policy gives one software boot after the first
 * hang and holds after the second until the existing device retry. */
#define SAVAGE_FAMILY_MARKER_US 2000000u
static bool savage_family_fallen;
bool savage3d_family_blocked(void) { return __atomic_load_n(&savage_family_fallen,__ATOMIC_ACQUIRE); }
static int savage_family_marker(struct savage2d *engine,bool clear,bool *previous)
{
    const struct pci_func *pci=display_driver_owner();
    if (!marker_vfs || !pci) return -ENODEV;
    struct vfs_request request={.arg=engine,.deadline=agp_marker_now(engine)+SAVAGE_FAMILY_MARKER_US,
        .now=agp_marker_now,.pause=agp_marker_pause,.operation="3d-family-marker",.site="native",.background=true};
    struct fs_request_scope scope;
    fs_request_enter(&scope,&request);
    int e=display_attempt_session(marker_vfs,"3d-savagefam",pci,clear,previous);
    fs_request_leave(&scope);
    klog("[3d] family attempt %s pci=%04x:%04x family=%s previous=%u error=%d",clear ? "end" : "begin",
        pci->vendor,pci->device,savage_family_class(engine->chip),previous && *previous ? 1u : 0u,e);
    return e;
}
/* A contained session, with END still owed until its healthy close. */
static const char *savage_agp_fallback(struct savage_mesa_client *m)
{
    savage_agp_fallen=true;
    m->agp_marker=true; m->agp_fallback=true;
    klog("[agp] fallback agp=0 reason=previous_attempt display3d=unchanged marker=retained retry=clean_session");
    return "previous_attempt";
}
static void savage_agp_client(struct savage_mesa_client *m)
{
    struct mesa_drm_config *c=&m->config;
    /* agp=0: no marker I/O and no agpgart call (fx-agpport variant 73). */
    if (!system_agp_switch()) { m->agp_reason=savage_agp_screen(); return; }
    if (savage_agp_fallen) { m->agp_reason="previous_attempt"; m->agp_marker=m->agp_fallback=true; return; }
    bool previous=false;
    int marker=savage_agp_marker(m->device->engine,false,&previous);
    if (!marker && previous) { m->agp_reason=savage_agp_fallback(m); return; }
    if (marker) { m->agp_reason="marker_unavailable"; return; }
    m->agp_marker=true;
    m->agp_reason=savage_agp_screen();
    if (!m->agp_reason) {
        uint32_t handle=0,bus=0;
        if (ciuki_agp_drm_alloc(SAVAGE_AGP_BYTES,&handle)) m->agp_reason="alloc";
        else if (ciuki_agp_drm_bind(handle,0,&bus) || !bus) { (void)ciuki_agp_drm_free(handle); m->agp_reason="bind"; }
        else {
            m->agp_handle=handle; m->agp_reason="on";
            c->agp_texture=bus; c->agp_texture_bytes=SAVAGE_AGP_BYTES;
            m->device->engine->agp_heap=true;
            return;
        }
    }
    /* No heap after all (no bridge, refused bring-up, alloc/bind): this
     * client never fetches from AGP; its attempt ends now. */
    if (!savage_agp_marker(m->device->engine,true,0)) m->agp_marker=false;
}
static int savage_agp_release(struct savage_mesa_client *m)
{
    if (!m->agp_handle) return 0;
    int e=ciuki_agp_drm_free(m->agp_handle);   /* drm_legacy_agp_free unbinds first */
    if (!e) m->agp_handle=0;
    return e;
}
/* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 5): the DRI
 * screen's shadow status page, once per boot on the first client, after the
 * AGP screen part, as SAVAGEDRIScreenInit allocates it after
 * SAVAGEDRIAgpInit (xf86-video-savage 2.3.9 savage_dri.c 649-686: "Enable
 * ShadowStatus by default for direct rendering", drmAddMap of one 4096-byte
 * DRM_CONSISTENT page, ShadowPhysical = its handle). The page is RAM below
 * 4 GiB with a write-back mapping (Linux drm_pci_alloc /
 * dma_alloc_coherent: coherent through bus snooping on x86), claimed for
 * the boot and never freed, so no device write can land in a page given
 * back. The chip writes it by bus mastering.
 *
 * fx-q3cpu round 6 (lead decision 2026-11-22 01:58 items 1-2): upstream does
 * this on a PCI bus too. The X server's AGP setup falls back to PCI mode and
 * goes on (savage_dri.c 986-997: "[agp] AGP failed to initialize -- falling
 * back to PCI mode"), then SAVAGEDRIMapInit enables ShadowStatus with no bus
 * condition (savage_dri.c 1001 -> 649-686); the DRM enabled the card and its
 * upstream bridges and set bus mastering at load on any bus
 * (drm_legacy_get_pci_dev -> pci_enable_device -> pci_enable_bridge, then
 * savage_bci.c 561-577 savage_driver_load -> pci_set_master), and its waits
 * read the page whenever X passed one, whatever the DMA type (savage_bci.c
 * 720-728, 864-878). So the page no longer needs agp=1: when the AGP screen
 * did not come up (agp=0, or a refused bring-up), the driver load runs
 * through the AGP port's PCI core (ciuki_agp_pci_master: the bridge, then
 * the card), as ciuki_agp_set_master runs it for agp=1. display3d.cfg
 * shadow=auto|0|1 is X's Option "ShadowStatus" (savage_driver.c 302,
 * 1363-1371): auto and 1 give the DRI client the page, 0 keeps the
 * registers (ForceShadowStatus off, savage_dri.c 650). The CiukiOS checks
 * stay: both bus-master bits read back set, the owner's qualification
 * (savage2d_shadow_enable). The safety net of round 5 was the AGP attempt
 * marker; without AGP every client that uses the page now runs under a
 * durable attempt of its own, key "shadow" (accel-shadow-<vendor>-<device>.cfg
 * in the SETTINGS folder), with the AGP attempt's rules (savage_agp_client):
 * begun before the page is programmed (or before the client runs on a page
 * an earlier client programmed), cleared by the client's clean close; a
 * marker backed by fault evidence uses upstream's off program for one
 * contained session. Its healthy close permits retry; display3d.cfg is
 * unchanged. A marker that cannot be written keeps the page off. */
static struct {
    bool tried, platform_done, logged_off;
    const char *reason;
    volatile uint32_t *page;
    uint32_t phys;
    uint16_t device_command, bridge_command;
    int master_error;
} savage_shadow;
/* Linux's driver load when the AGP screen did not run it: the bridge and
 * the card enabled and bus-mastered (include/ciuki/agp.h). */
static const char *shadow_master(void)
{
    if (savage_agp.up) return NULL;   /* ciuki_agp_set_master ran (fx-savageagp fix 5) */
    const struct pci_func *pci=display_driver_owner();
    if (!pci) return "no_device";
    if (!ciuki_agp_pci_master) return "no_master";
    struct ciuki_agp_pci requester;
    savage_requester(pci,&requester);
    savage_shadow.master_error=ciuki_agp_pci_master(&requester);
    return savage_shadow.master_error ? "master" : NULL;
}
#if !__STDC_HOSTED__
#include <ciuki/cpu.h>
#include <ciuki/ledger.h>
static uint32_t shadow_cfg_read(const struct pci_func *p,uint8_t offset)
{
    uint32_t a=0x80000000u|(uint32_t)p->bus<<16|(uint32_t)p->dev<<11|(uint32_t)p->fn<<8|(offset&0xfcu);
    uint32_t f=irq_save(); outl(0xcf8,a); uint32_t v=inl(0xcfc); irq_restore(f);
    return v;
}
static const char *shadow_platform(void)
{
    const char *master=shadow_master();
    if (master) return master;
    const struct pci_func *pci=display_driver_owner();
    if (!pci) return "no_device";
    savage_shadow.device_command=(uint16_t)shadow_cfg_read(pci,4);
    if (savage_shadow.device_command==0xffffu || !(savage_shadow.device_command&4u)) return "device_master";
    if (pci->bus) {
        const struct pci_func *bridge=0;
        for (unsigned i=0;i<pci_count() && !bridge;i++) {
            const struct pci_func *b=pci_get(i);
            if (b && (b->header_type&0x7fu)==1u && ((shadow_cfg_read(b,0x18)>>8)&0xffu)==pci->bus) bridge=b;
        }
        if (!bridge) return "bridge_unknown";
        savage_shadow.bridge_command=(uint16_t)shadow_cfg_read(bridge,4);
        if (!(savage_shadow.bridge_command&4u)) return "bridge_master_off";
    }
    uint32_t phys=pmm_alloc_contig(1);
    if (!phys) return "no_page";
    if (!vmm_cache_alias_ok(phys,PAGE_SIZE,0)) { pmm_free(phys); return "page_cache"; }
    mm_claim(phys,1,MM_DMA);
    savage_shadow.page=P2V(phys); savage_shadow.phys=phys;
    return NULL;
}
#else
/* Host fixtures supply the page, its bus address and the two command
 * registers, or decline (no fixture, or a reason for the probe with every
 * pointer NULL): then the owner is "hosted", with no driver load and no
 * marker I/O, as before round 6. */
extern const char *savage3d_shadow_test_platform(volatile uint32_t **page,uint32_t *phys,
    uint16_t *device_command,uint16_t *bridge_command) __attribute__((weak));
static bool shadow_hosted(void)
{ return !savage3d_shadow_test_platform || savage3d_shadow_test_platform(0,0,0,0); }
static const char *shadow_platform(void)
{
    if (shadow_hosted()) return "hosted";
    const char *master=shadow_master();
    return master ? master : savage3d_shadow_test_platform(&savage_shadow.page,&savage_shadow.phys,
        &savage_shadow.device_command,&savage_shadow.bridge_command);
}
#endif
static int savage_shadow_marker(struct savage2d *engine,bool clear,bool *previous)
{
    const struct pci_func *pci=display_driver_owner();
    if (!marker_vfs || !pci) return -ENODEV;
    struct vfs_request request={.arg=engine,.deadline=agp_marker_now(engine)+SAVAGE_AGP_MARKER_US,
        .now=agp_marker_now,.pause=agp_marker_pause,.operation="shadow-marker",.site="native",.background=true};
    struct fs_request_scope scope;
    fs_request_enter(&scope,&request);
    int e=display_attempt_marker(marker_vfs,"shadow",pci->vendor,pci->device,0,clear,previous,0);
    fs_request_leave(&scope);
    if (!e && clear && savage_shadow_fallen) {
        /* Disabling a working page for containment uses shadow_off's
         * refusal latch. A healthy fallback close permits that page to be
         * qualified again; genuine qualification refusals keep their latch. */
        if (!engine->shadow_on && engine->shadow_reason &&
            !strncmp(engine->shadow_reason,"previous_attempt",sizeof("previous_attempt")))
            engine->shadow_refused=0;
        savage_shadow_fallen=false;
        klog("[3d] shadow recovery decision=retry reason=clean_session display3d=unchanged");
    }
    char leaf[32],path[96];
    ksnprintf(leaf,sizeof(leaf),"accel-shadow-%04x-%04x.cfg",pci->vendor,pci->device);
    (void)savage_settings_path(path,sizeof(path),true,leaf);
    klog("[3d] shadow attempt %s pci=%04x:%04x marker=%s previous=%u error=%d",
        clear ? "end" : "begin",pci->vendor,pci->device,path,previous && *previous ? 1u : 0u,e);
    return e;
}
/* fx-q3exit round 2 (lead decision 2026-11-23 11:16 item 2): the attempt
 * ends a Mesa client's clean close owed while it ran inside the accelerator
 * stop of a mode set (presenter_close): that close runs under the fbdev
 * presenter, where no file I/O may nest (display_driver.h attempt_retire,
 * the tdfx owner's runtime marker), and the trial's revoke wrote both
 * markers there (upd12o boot 62, the storage barriers of task desktop#50).
 * The close itself is unchanged (idle proof, DRI1 screen closed, AGP heap
 * freed); only the END write moves out, to the first of: the next game
 * client's open, before its own BEGIN (savage3d_mesa_open); the next 2D
 * activation's attempt_retire before its BEGIN (display marker worker, no
 * presenter); the power settle of a clean shutdown before its first flush
 * (savage2d_attempt_settle). Each END keeps its meaning: written only for a
 * clean close, before any later BEGIN of the same key. A crash or power loss
 * between the stop and the END leaves the marker on disk: the next boot's
 * first game client attributes it using the previous-boot evidence
 * (attempt.c); a contained fallback preserves the user switches and ends
 * only after its own healthy close
 * (docs/validation/fx-q3exit.md section 6). A failed END stays owed. */
static bool owed_agp_end, owed_shadow_end, owed_family_end;
static void attempt_end_owe(bool agp,bool shadow)
{
    if (agp) __atomic_store_n(&owed_agp_end,true,__ATOMIC_RELEASE);
    if (shadow) __atomic_store_n(&owed_shadow_end,true,__ATOMIC_RELEASE);
    klog("[3d] mesa attempt_end deferred agp=%u shadow=%u reason=accelerator_stop",agp ? 1u : 0u,shadow ? 1u : 0u);
}
/* fx-bciwc round 2 (review F3, F6): the write-combining path's open
 * attempt, outside the presenter. After a runtime containment (owner.c
 * bciwc_contain) the device MTRR pair goes back and the attempt is
 * annotated with the reason (a diagnostic payload is never retried by the
 * registry's recovery, attempt.c marker_resettable), once; it stays on
 * disk. Without a fault, a clean shutdown ends it (the next boot tests
 * again); an activation leaves it open. No device fault may end it. */
static int bciwc_owed(struct savage2d *engine,bool shutdown)
{
    if (!bciwc_open) return 0;
    struct savage_bciwc *b=&engine->bciwc;
    const struct pci_func *pci=display_driver_owner();
    if (b->fault) {
        if (b->release) b->release(engine->io.ctx);
        if (bciwc_noted) return 0;
        char note[48];
        ksnprintf(note,sizeof(note),"accel=attempt\nbciwc=%s\n",b->fault);
        int e=bciwc_marker(engine,pci,false,0,note);
        if (!e) bciwc_noted=true;
        klog("[3d] bciwc attempt fault reason=%s why=%s marker=retained annotated=%u error=%d",
            b->fault,shutdown ? "shutdown" : "activation",e ? 0u : 1u,e);
        return e==-EBUSY ? -EBUSY : 0;
    }
    if (!shutdown) return 0;
    if (engine->quarantined || (device && device->lost)) {
        bciwc_open=false;
        klog("[3d] bciwc attempt kept why=shutdown reason=%s marker=retained",engine->reason ? engine->reason : "engine_fault");
        return 0;
    }
    int e=bciwc_marker(engine,pci,true,0,0);
    if (!e) bciwc_open=false;
    klog("[3d] bciwc attempt end why=shutdown wc_words=%llu nmi_in_line=%u marker=%s error=%d",
        (unsigned long long)b->wc_total,b->nmi_in_line,e ? "end_error" : "clear",e);
    return e==-EBUSY ? -EBUSY : 0;
}
/* No presenter. 0, or -EBUSY when an END found the attempt store busy (it
 * stays owed; the power settle calls again within its bound). */
static int attempt_end_owed(struct savage2d *engine,const char *why)
{
    /* fx-bciwc round 2: the write-combining path's attempt first. */
    const int bciwc=bciwc_owed(engine,!strncmp(why,"shutdown",9));
    /* fx-savagefam: the family session's END, owed the same way. */
    if (__atomic_exchange_n(&owed_family_end,false,__ATOMIC_ACQ_REL)) {
        int family=savage_family_marker(engine,true,0);
        if (family) __atomic_store_n(&owed_family_end,true,__ATOMIC_RELEASE);
        klog("[3d] mesa attempt_end owed why=%s family=1 family_error=%d",why,family);
        if (family==-EBUSY) return -EBUSY;
    }
    bool agp=__atomic_exchange_n(&owed_agp_end,false,__ATOMIC_ACQ_REL);
    bool shadow=__atomic_exchange_n(&owed_shadow_end,false,__ATOMIC_ACQ_REL);
    if (!agp && !shadow) return bciwc;
    int agp_error=agp ? savage_agp_marker(engine,true,0) : 0;
    int shadow_error=shadow ? savage_shadow_marker(engine,true,0) : 0;
    if (agp_error) __atomic_store_n(&owed_agp_end,true,__ATOMIC_RELEASE);
    if (shadow_error) __atomic_store_n(&owed_shadow_end,true,__ATOMIC_RELEASE);
    klog("[3d] mesa attempt_end owed why=%s agp=%u agp_error=%d shadow=%u shadow_error=%d",
        why,agp ? 1u : 0u,agp_error,shadow ? 1u : 0u,shadow_error);
    return agp_error==-EBUSY || shadow_error==-EBUSY || bciwc==-EBUSY ? -EBUSY : 0;
}
/* owner.c savage2d_attempt_retire (shutdown=false) and savage2d_attempt_settle
 * (shutdown=true): display marker worker or power task, no presenter. */
int savage3d_attempt_owed(struct vfs *vfs,bool shutdown)
{
    (void)vfs;   /* the owner's bound marker volume (savage3d_bind_vfs) */
    if (!device || !device->engine) return 0;
    return attempt_end_owed(device->engine,shutdown ? "shutdown" : "activation");
}
/* The page off this boot (upstream's off program if an earlier client of
 * this boot programmed it); -EBUSY leaves it on until the next client. */
static int savage_shadow_drop(struct savage_mesa_client *m,const char *reason)
{
    struct savage2d *engine=m->device->engine;
    if (!engine->shadow_on && !engine->shadow_requested) return 0;
    int e=savage3d_mesa_shadow_off(m->device,reason);
    klog("[3d] shadow off reason=%s on=%u error=%d",reason,engine->shadow_on ? 1u : 0u,e);
    return e;
}
/* Keep the user's switch; the idle/close proof ends this fallback. */
static void savage_shadow_fallback(struct savage_mesa_client *m)
{
    savage_shadow_fallen=true;
    m->shadow_marker=true;
    int dropped=savage_shadow_drop(m,"previous_attempt");
    klog("[3d] shadow fallback shadow=0 reason=previous_attempt display3d=unchanged marker=retained page=%s retry=clean_session",
        dropped==-EBUSY ? "busy" : dropped ? "error" : "off");
}
/* The DRI screen part: the platform once per boot, then the owner's
 * program and qualification (a busy engine tries again on the next client). */
static void savage_shadow_screen(struct savage_mesa_client *m)
{
    struct savage2d *engine=m->device->engine;
    if (engine->shadow_on || engine->shadow_refused || (savage_shadow.tried && !savage_shadow.platform_done)) return;
    if (!savage_shadow.tried) {
        savage_shadow.tried=true;
        savage_shadow.reason=shadow_platform();
        savage_shadow.platform_done=!savage_shadow.reason;
        if (savage_shadow.reason) {
            klog("[3d] shadow screen on=0 reason=%s switch=%s agp=%s device_command=%04x bridge_command=%04x master_error=%d registers=mmio",
                savage_shadow.reason,system_shadow_name(system_shadow_switch()),savage_agp.up ? "up" : "off",
                savage_shadow.device_command,savage_shadow.bridge_command,savage_shadow.master_error);
            return;
        }
    }
    int e=savage3d_mesa_shadow(m->device,savage_shadow.page,savage_shadow.phys);
    klog("[3d] shadow screen on=%u reason=%s switch=%s agp=%s phys=%08x device_command=%04x bridge_command=%04x error=%d",
        engine->shadow_on ? 1u : 0u,engine->shadow_on ? "on" : e ? "busy" : engine->shadow_reason ? engine->shadow_reason : "refused",
        system_shadow_name(system_shadow_switch()),savage_agp.up ? "up" : "off",
        savage_shadow.phys,savage_shadow.device_command,savage_shadow.bridge_command,e);
}
/* Per client, after the AGP part (savage_agp_client's order and rules). */
static void savage_shadow_client(struct savage_mesa_client *m)
{
    struct savage2d *engine=m->device->engine;
    if (system_shadow_switch()==SYSTEM_SHADOW_OFF) {
        if (!savage_shadow.logged_off) {
            savage_shadow.logged_off=true;
            klog("[3d] shadow screen on=0 reason=switch_off switch=0 registers=mmio");
        }
        return;
    }
    /* After a fallback whose off program found the engine busy, each later
     * client tries it again. */
    if (savage_shadow_fallen) { if (engine->shadow_on) (void)savage_shadow_drop(m,"previous_attempt"); return; }
    if (engine->shadow_refused) return;
    /* Hosted fixtures without a page, and a platform that already failed
     * this boot: nothing to attempt, no marker I/O. */
    if (savage_shadow.tried && !savage_shadow.platform_done) return;
#if __STDC_HOSTED__
    if (shadow_hosted()) { savage_shadow_screen(m); return; }
#endif
    bool previous=false;
    int marker=savage_shadow_marker(m->device->engine,false,&previous);
    if (!marker && previous) { savage_shadow_fallback(m); return; }
    if (marker) { (void)savage_shadow_drop(m,"marker_unavailable"); return; }
    m->shadow_marker=true;
    savage_shadow_screen(m);
    /* No page after all (platform, qualification, busy engine): this
     * client runs on the registers; its attempt ends now. */
    if (!engine->shadow_on && !savage_shadow_marker(m->device->engine,true,0)) m->shadow_marker=false;
}
/* A refused close can requalify only after fresh full idle and guard proof.
 * Faulted clients keep their attempt records; unsafe GPU allocations stay pinned. */
static int mesa_terminal_retire(struct savage2d *engine)
{
    if (!terminal_cleanup.pending) return 0;
    if (!lost_idle(engine)) return -EIO;
    bool fault=terminal_cleanup.fault || device->lost || engine->quarantined || engine->render3d_hang ||
               (device->consumer && device->consumer->faulted);
    if (!fault) {
        int e=savage3d_mesa_retire(device,&terminal_cleanup.config);
        if (e) return e;
    }
    if (terminal_cleanup.agp_handle) {
        int e=ciuki_agp_drm_free(terminal_cleanup.agp_handle);
        if (e) return e;
        engine->agp_heap=false;
    }
    if (!fault) {
        attempt_end_owe(terminal_cleanup.agp,terminal_cleanup.shadow);
        if (terminal_cleanup.family) __atomic_store_n(&owed_family_end,true,__ATOMIC_RELEASE);
    }
    memset(&terminal_cleanup,0,sizeof(terminal_cleanup));
    return 0;
}
/* Record runs outside the presenter, after activation or a later terminal
 * close. Take a fresh pin/idle proof; never resurrect the failed service.
 * Transport CPU storage is collected after the retired publication; scratch
 * storage belongs to this owner and must be freed here through host_free.
 * Qualification below then builds a new device on the ordinary probe path. */
static void fault_cleanup(struct savage2d *engine,const struct fb_device *fb)
{
    if (!device->lost || engine!=device->engine || !fb ||
        !fault_epoch_valid || !savage2d_recovery_epoch || savage2d_recovery_epoch(engine)==fault_epoch ||
        !engine->active || engine->quarantined || !lost_idle(engine) || probe_task) return;
    struct render3d_service *s=device->consumer;
    if (s && !render3d_drm_exclude(s)) return;
    bool idle=!s || (!s->drm && !s->busy && !s->queued && !__atomic_load_n(&s->drm_users,__ATOMIC_SEQ_CST));
    int e=idle ? fbdev_render3d_prepare(fb->generation) : -EBUSY;
    if (!e) {
        e=mesa_terminal_retire(engine);
        int retired=0;
        for (int i=1;i>=0;i--) if (claims[i]>=0) {
            int r=render3d_lease_retire(&claims[i],&generations[i],"savage-3d",lost_proof);
            if (r) retired=r;
        }
        if (!e) e=retired;
        /* A completed mode transition already retired the old 2D cache.
         * Never return it through an obsolete generation or touch the new
         * mode's cache. The GPU leases above still use their original gens. */
        if (!e && fb->generation!=device->generation)
            cache_borrowed=cache_return_pending=false;
        if (!e && cache_borrowed) e=cache_transfer(false);
        if (!e) {
            if (s) {
                s->admission=false; s->backend=NULL; s->device=NULL;
                if (s==retained_scratch) {
                    /* Private readiness only: no transport can collect this
                     * allocation. close needs the retirement proof to collect
                     * quarantined hardware shadows and resource arrays. */
                    s->hardware_retired=true;
                    render3d_drm_unexclude(s);
                    e=render3d_close(s);
                    if (!e) {
                        host_free(0,s); retained_scratch=NULL;
                        device->consumer=NULL;
                    }
                    s=NULL; /* close released exclusion (or storage is freed) */
                } else __atomic_store_n(&s->hardware_retired,true,__ATOMIC_RELEASE);
            }
        }
        if (!e) {
            device->consumer=NULL;
            device->lost=false; device->qualified=false;
            layout_key.valid=false; reported=false; scheduled_generation=0;
            fault_reported=false; fault_epoch_valid=false; admission_refused_generation=0;
            klog("[3d] recovery state=retired generation=%u next=fresh_qualification markers=retained",fb->generation);
        }
        fbdev_render3d_prepared();
    }
    if (s) render3d_drm_unexclude(s);
}
#include "capture.h"
static int mesa_open(struct render3d_service *s,const struct ciuki_w32_render3d_args *a,
    struct ciuki_drm_info *info,void **out)
{
    struct savage3d_device *d=s->device;
    if(!d || !d->qualified || d->lost || a->width>d->mode_width || a->height>d->mode_height ||
        (a->format!=16 && a->format!=32) || (a->levels!=16 && a->levels!=24)) return -EOPNOTSUPP;
    bool upstream=d->upstream;
    if(upstream) {
        /* fx-savagefam: the X.Org DDX gives Mesa zpp = cpp (savage_dri.c
         * 1102-1103): 16 bpp with D16, 32 bpp with D24/S8, including
         * the desktop client. The shared two-failure ASD policy contains
         * unfinished sessions on every client (fx-savagefam round 3). */
        if((a->format==16)!=(a->levels==16) || savage3d_family_blocked())
            return -EOPNOTSUPP;
    } else if(!d->fullsize_qualified || !d->perspective_qualified ||
        (a->format==16 && (!d->color565_qualified || a->levels==24)) ||
        (a->levels==24 && !d->depth24_qualified)) return -EOPNOTSUPP;
    /* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1): the
     * desktop's animation client's heap starts after the off-screen rows its
     * 2D cache keeps (abi.h: resource on its OPEN and QUERY); reserve_heap
     * claimed exactly that part for an OPEN. Every other client: the whole
     * heap, resource ignored as before. */
    uint32_t first=s->heap_first;
    if (a->token==CIUKI_DRM_DESKTOP_TOKEN && a->resource) {
        first=keep_base(a->resource);
        if (!first || first<s->heap_first || first>=s->heap_end) return -ENOMEM;
    }
    if (a->kind==CIUKI_DRM_OPEN && first!=heap_base) return -EAGAIN;
    struct savage_mesa_client *m=s->host.alloc(s->host.ctx,sizeof(*m)); if(!m) return -ENOMEM;
    memset(m,0,sizeof(*m)); m->service=s; m->device=d;
    struct mesa_drm_config *c=&m->config;
    *c=(struct mesa_drm_config){.chipset=savage_family_chipset(d->engine->chip),.width=a->width,.height=a->height,.color_bits=a->format,
        .depth_bits=a->levels,.heap_first=first,.heap_bytes=s->heap_end-first};
    c->color_pitch=(c->width*(c->color_bits/8)+127u)&~127u;
    c->depth_pitch=(c->width*(c->depth_bits==16?2:4)+127u)&~127u;
    uint32_t color=(c->color_pitch*((c->height+15)&~15u)+4095u)&~4095u;
    uint32_t depth=(c->depth_pitch*((c->height+15)&~15u)+4095u)&~4095u;
    c->front=c->heap_first+4096; c->back=c->front+color+8192; c->depth=c->back+color+8192;
    /* fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1, the smaller
     * reservation): the desktop's animation client draws into its front plane
     * only, with a single-buffered visual (sdk/mesa/compositor.c; Mesa 7.11.2
     * savage_xmesa.c savageCreateBuffer creates no back renderbuffer for it,
     * savageFillInModes offers GLX_NONE back-buffer modes), and copies boxes
     * of it to the screen (PRESENT_BOXES): it gets no back plane. Its back
     * offset names the front plane (one colour plane: mesa_drm.c config_valid
     * accepts that alias, its BACK accesses are the front plane's), and its
     * depth plane follows the front plane, so the card texture heap after
     * them is a colour plane larger and the 2D cache can keep more rows. */
    if (a->token==CIUKI_DRM_DESKTOP_TOKEN) { c->back=c->front; c->depth=c->front+color+8192; }
    /* fx-savage16: the card texture heap is everything the client's own
     * planes leave, as xf86-video-savage 2.3.9 sizes it (savage_accel.c
     * SavageInitAccel: textureSize = videoRambytes - cursor - COB -
     * front - back - depth - pixmap cache; savage_dri.c SAVAGEDRIScreenInit
     * passes it to Mesa, whose driCreateTextureHeap applies its own region
     * granularity and LRU). The pool used to be the size budgeted for the
     * owner's own encoder (32 bpp colour plus D24/S8 at every mode), which
     * left a 16 bpp or D16 client's unused share idle. Only the guard pages
     * between planes are CiukiOS's; the DRM client owns the heap exclusively
     * (drm_dispatch refuses OPEN beside a hardware context and render3d
     * creates none beside a DRM client). */
    c->texture=c->depth+depth+8192;
    uint64_t end=(uint64_t)c->heap_first+c->heap_bytes;
    c->texture_bytes=end>(uint64_t)c->texture+4096u ? (uint32_t)((end-c->texture-4096u)&~4095ull) : 0;
    if(!c->texture_bytes || c->texture_bytes<SAVAGE3D_TEXTURE_MIN) {
        s->host.free(s->host.ctx,m); return -ENOMEM;
    }
    /* fx-hllight (owner decision 2026-12-22, texture_stage.h): an
     * application client's staging ring for GPU-ordered texture uploads is
     * the end of what its planes leave: [texture heap][guard page][ring]
     * [the heap's last page]. The ring is never in the client's heaps (the
     * verifier bounds every texture footprint and upload to [texture,
     * texture + texture_bytes)), so only the owner's copies read it. An
     * eighth of the card heap, at most 512 KiB, only while the heap keeps
     * SAVAGE3D_TEXTURE_MIN; the animation client (CIUKI_DRM_DESKTOP_TOKEN)
     * keeps its whole heap (it uploads only at window changes). */
    uint32_t stage_bytes=a->token==CIUKI_DRM_DESKTOP_TOKEN ? 0 : savage_stage_size(c->texture_bytes,SAVAGE3D_TEXTURE_MIN);
    if(stage_bytes) c->texture_bytes-=stage_bytes+4096u;
    savage_stage_init(&m->stage,c->texture+c->texture_bytes+4096u,stage_bytes);
    *info=(struct ciuki_drm_info){.version=CIUKI_DRM_VERSION,.driver=1,.chipset=c->chipset,.generation=s->generation,
        .width=c->width,.height=c->height,.color_bits=c->color_bits,.depth_bits=c->depth_bits,
        .heap_first=c->heap_first,.heap_bytes=c->heap_bytes,.front=c->front,.back=c->back,.depth=c->depth,
        .color_pitch=c->color_pitch,.depth_pitch=c->depth_pitch,.texture=c->texture,.texture_bytes=c->texture_bytes,
        .aperture_pitch=8192,
        /* fx-d3d89 round 3 (abi.h CIUKI_DRM_INFO_PRESENT_PLANE): mesa_present_plane serves PRESENT_PLANE. */
        .flags=CIUKI_DRM_INFO_PRESENT_PLANE};
    if(a->kind==CIUKI_DRM_QUERY) { *out=0; s->host.free(s->host.ctx,m); return 0; }
    if(upstream) {
        bool previous=false;
        int marker=savage_family_marker(d->engine,false,&previous);
        if(!marker && previous) {
            __atomic_store_n(&savage_family_fallen,true,__ATOMIC_RELEASE);
            klog("[3d] family session=previous_attempt fallback=software family=%s reason=attempt_retained",
                savage_family_class(d->engine->chip));
            s->host.free(s->host.ctx,m); return -EOPNOTSUPP;
        }
        if(marker) {
            /* Fail closed, as the AGP and 2D attempts: no durable record of
             * the session, no hardware session. */
            klog("[3d] family session=marker_unavailable fallback=software family=%s error=%d",
                savage_family_class(d->engine->chip),marker);
            s->host.free(s->host.ctx,m); return -EOPNOTSUPP;
        }
        m->family_marker=true;
    }
    /* fx-agpport: SAVAGEDRIScreenInit runs SAVAGEDRIAgpInit before the
     * kernel init that names the AGP texture map. fx-anim3d: the desktop's
     * animation client (CIUKI_DRM_DESKTOP_TOKEN) keeps its textures in the
     * card heap: no AGP heap, so no durable attempt marker (two file writes)
     * and no 16 MiB allocation and GART binding for each 200 ms animation,
     * and its per-frame texture reads stay off the AGP 1x bus. */
    if (a->token==CIUKI_DRM_DESKTOP_TOKEN) m->agp_reason="desktop";
    else {
        /* fx-q3exit round 2: an END an earlier client's close owed is
         * written before this client's BEGIN reads its marker. */
        (void)attempt_end_owed(d->engine,"open");
        savage_agp_client(m);
    }
    info->agp_texture=c->agp_texture; info->agp_texture_bytes=c->agp_texture_bytes;
    /* fx-anim3d round 2: nor the shadow status page's durable attempt (two
     * marker writes in the click's turn of a window animation; fx-q3cpu
     * round 6). A page a game turned on stays on for the boot (the DRI
     * screen's) and serves this client's waits as well. */
    if (a->token!=CIUKI_DRM_DESKTOP_TOKEN) savage_shadow_client(m);
    /* fx-agpport Part B switch (display3d.cfg present_overlap=1, default
     * 0): one frame in flight, or the synchronous presentation of before.
     * fx-anim3d round 4 (lead decision 2026-11-22 17:40 item 3): the
     * desktop's own client always uses the retained ring (its animation
     * frames one in flight, CIUKI_DRM_PRESENT_ASYNC), whatever the switch,
     * which stays the games' (Mesa 7.11.2 savageioctl.c 457-473: the swap
     * waits only for the previous frame's event, "don't sync, but limit the
     * lag to one frame"). */
    d->present_overlap=a->token==CIUKI_DRM_DESKTOP_TOKEN || system_present_overlap_switch();
    d->engine->drm_overlap=d->present_overlap;
    int e=xddx_dri1_screen_init(&m->dri1,m,&dri_ops,s->generation);
    if(!e)e=xddx_dri1_finish_screen_init(&m->dri1);
    /* Zero the whole private heap with explicit offscreen linear 2D fills.
     * No stale pixels or texture bytes from a previous process are exposed.
     * fx-anim3d round 2 (lead decision 2026-11-22 item 4): the desktop's
     * card texture heap was zeroed lazily, page by page at its first use.
     * Round 3 (lead decision 2026-11-22 11:32 item 2: one rule for every
     * client, as Linux TTM clears a buffer object when it is allocated, not
     * the pool when a client opens): every client's planes (front, back,
     * depth) and card texture heap are zeroed lazily, page by page at their
     * first use (lazy_range: a verified draw, CLEAR or SWAP through
     * host.plane, a texture footprint through host.use, an upload, a read,
     * a presentation). Nothing is filled here any more; the guard pages are
     * written by savage3d_mesa_guards below, so they are never stale. The
     * fill loop stays for a client with no lazy rule (none today). */
    m->lazy=true;
    /* fx-q3scanout: the common admission (drm.c drm_screen_lease), read
     * while the OPEN holds it. */
    m->screen_lease=s->screen_lease;
    uint32_t fill_end=m->lazy ? c->heap_first : c->heap_first+c->heap_bytes;
    if(m->lazy) {
        uint32_t pages=c->heap_bytes/4096u;
        memset(m->stale,0,sizeof(m->stale)); memset(m->stale_pages,0,sizeof(m->stale_pages));
        for(uint32_t page=0;page<pages && page<sizeof(m->stale)*8u;page++) {
            unsigned r=lazy_region(c,c->heap_first+page*4096u);
            if(r>3) continue;   /* a guard page (written at OPEN) */
            m->stale[page/32u]|=1u<<(page%32u); m->stale_pages[r]++;
        }
    }
    uint64_t fill_start=mesa_clock(m);
    for(uint32_t at=c->heap_first;!e && at<fill_end;) {
        unsigned rows=(fill_end-at)/4096u;
        if(rows>256) rows=256;
        if(!rows) break;
        uint32_t words[]={0x4bcc8c00u,at,0x10200400u,0,0,(rows<<16)|1024u};
        e=mesa_submit(m,words,6); at+=rows*4096u;
        if(!e) kpreempt_point();
    }
    uint64_t fill_us=mesa_clock(m)-fill_start;
    if(!e) e=savage3d_mesa_guards(d,c,true);
    if(e) {
        if(m->dri1.state)(void)xddx_dri1_close_screen(&m->dri1);
        /* No AGP fetch was ever queued: only the heap clear and guards ran. */
        if(savage_agp_release(m)) { klog("[3d] mesa agp release_failed handle=%u",m->agp_handle); }
        else {
            d->engine->agp_heap=false;
            if(m->agp_marker && !m->agp_fallback && !d->lost && !d->engine->quarantined &&
               !d->engine->render3d_hang && !s->quarantined)
                (void)savage_agp_marker(m->device->engine,true,0);
            else if(m->agp_marker)
                klog("[agp] fault reason=open_failed marker=retained next=agp_off");
        }
        /* fx-q3cpu round 6: an engine fault keeps the shadow attempt (as a
         * refused close); any other open failure ends it. */
        if(m->shadow_marker) {
            if(d->lost || d->engine->quarantined)
                klog("[3d] shadow fault reason=%s shadow=%u marker=retained next=shadow_off",
                    d->engine->reason ? d->engine->reason : "engine_fault",d->engine->shadow_on ? 1u : 0u);
            else (void)savage_shadow_marker(m->device->engine,true,0);
        }
        /* fx-savagefam: the same rule for the family session. */
        if(m->family_marker) {
            if(d->lost || d->engine->quarantined)
                klog("[3d] family fault reason=%s marker=retained next=software",
                    d->engine->reason ? d->engine->reason : "engine_fault");
            else (void)savage_family_marker(m->device->engine,true,0);
        }
        s->host.free(s->host.ctx,m); return e;
    }
    if (a->token!=CIUKI_DRM_DESKTOP_TOKEN) capture_begin(m);
    mesa_defer_begin(m,a->token==CIUKI_DRM_DESKTOP_TOKEN);   /* fx-q3submit */
    m->async_ready=true;
    m->scanouts_at_open=d->scanouts;
    m->wc_at_open=d->texture_wc_bytes; m->uc_at_open=d->texture_uc_bytes;
    m->idle_at_open=d->engine->idle_waits;m->poll_at_open=d->engine->poll_us;
    m->submit_us=m->submit_jobs=0; /* exclude private-heap initialization */
    m->perf.start=mesa_clock(m);
    m->poll_base=d->engine->poll_us; m->fifo_base=d->engine->fifo_wait_us;
    m->stall_base=d->engine->fifo_waits;
    savage2d_gpu_split(d->engine,m->perf.start);
    m->busy_base=d->engine->gpu_busy_us; m->pending_base=d->engine->gpu_pending_us;
    m->fifo_sleep_base=d->engine->fifo_sleeps; m->fence_sleep_base=d->engine->fence_sleeps;
    m->idle_sleep_base=d->engine->idle_sleeps; m->sleep_us_base=d->engine->sleep_us;
    m->feed_busy_base=d->engine->feed_busy; m->feed_queued_base=d->engine->feed_queued;
    m->feed_idle_base=d->engine->feed_idle; m->fed_base=d->engine->fed_sleeps;
    m->starved_base=d->engine->starved_sleeps; m->starve_us_base=d->engine->starve_sleep_us;
    m->frozen_base=d->engine->frozen_stops;
    m->shadow_reads_base=d->engine->shadow_reads; m->mmio_reads_base=d->engine->mmio_reads;
    m->shadow_waits_base=d->engine->shadow_waits;
    d->engine->drm_high_water=d->engine->drm_count;
    d->engine->fifo_samples=d->engine->fifo_used_sum=0; d->engine->fifo_used_max=0;
    /* fx-savage16: cpp/zpp are Mesa's savageScreen->cpp/zpp (bytes per
     * colour/depth pixel; upstream offers cpp=2 with zpp=2 only). */
    klog("[3d] mesa open width=%u height=%u color=%u depth=%u front=%08x back=%08x zbuf=%08x texture=%08x texture_bytes=%u pitch=%u cpp=%u zpp=%u heap_bytes=%u",
        c->width,c->height,c->color_bits,c->depth_bits,c->front,c->back,c->depth,c->texture,c->texture_bytes,c->color_pitch,
        c->color_bits/8,c->depth_bits==16 ? 2u : 4u,c->heap_bytes);
    /* fx-anim3d round 2: the fills at open (bytes, the engine's time for
     * them); lazy_texture=1 for a client whose card texture heap is zeroed
     * at its first use instead (the desktop's animation client). */
    klog("[3d] mesa zero bytes=%u us=%llu lazy_texture=%u texture_bytes=%u lazy_planes=%u",fill_end-c->heap_first,fill_us,
        m->lazy ? 1u : 0u,c->texture_bytes,m->lazy ? 1u : 0u);
    /* fx-agpport: the texture heaps Mesa gets at this mode (savage_xmesa.c
     * textureSize[SAVAGE_CARD_HEAP] and [SAVAGE_AGP_HEAP]). */
    klog("[3d] mesa heaps width=%u height=%u color=%u depth=%u card_bytes=%u agp_bytes=%u agp_texture=%08x agp=%s agp_switch=%u present_overlap=%u stage_bytes=%u",
        c->width,c->height,c->color_bits,c->depth_bits,c->texture_bytes,c->agp_texture_bytes,c->agp_texture,
        m->agp_reason ? m->agp_reason : "off",system_agp_switch() ? 1u : 0u,d->present_overlap ? 1u : 0u,m->stage.bytes);
    /* fx-q3scanout: whether this client's front buffer may be the scanout
     * (it becomes so at its first swap of the whole drawable). */
    klog("[3d] mesa scanout-front state=open admitted=%u route=%u width=%u height=%u color=%u",
        m->screen_lease ? 1u : 0u,
        m->screen_lease && !savage3d_mesa_scanout_front(d,c,d->engine->fb,0,0) ? 1u : 0u,c->width,c->height,c->color_bits);
    *out=m; return 0;
}
static void mesa_totals(const struct savage_mesa_client *m,const char *state,int error)
{
    struct mesa_drm_stats t={0};
    if(m->drm) mesa_drm_get_stats(m->drm,&t);
    /* fx-q3perf4: vertex_checks/target_checks of the CiukiOS checks.
     * fx-q3cpu round 4: flushes/fences (faked-DMA flushes, of which fenced:
     * one per control that emitted words) and partial (refused command
     * buffers whose prefix reached the engine, as Linux). */
    klog("[3d] mesa %s frames=%llu submissions=%llu words=%llu draws=%llu rejected=%llu control_errors=%llu last_command=%u last_error=%d scanouts=%llu error=%d vertex_checks=%llu target_checks=%llu flushes=%llu fences=%llu partial=%llu bounds=%llu bounds_skipped=%llu",
        state,m->frames,t.submissions,t.words,t.draws,t.rejected,m->control_errors,m->last_command,m->last_error,
        m->device->scanouts-m->scanouts_at_open,error,t.vertex_checks,t.target_checks,t.flushes,t.fences,t.partial,
        t.bounds,t.bounds_skipped);   /* fx-q3cpu2: draws with and without a pixel-bounds walk */
    /* fx-q3scanout: frames presented without a copy (the swap wrote the
     * scanout), swaps to the scanout, CPU front accesses served from it,
     * and why the client left that state (none: it never did). */
    klog("[3d] mesa scanout-front state=%s admitted=%u active=%u enters=%u frames=%llu swaps=%llu reads=%llu writes=%llu left=%s",
        state,m->screen_lease ? 1u : 0u,m->scanout_front ? 1u : 0u,m->scanout_enters,m->scanout_frames,m->scanout_swaps,
        m->scanout_reads,m->scanout_writes,m->scanout_reason ? m->scanout_reason : "none");
    klog("[3d] mesa cost transport=fake-dma submit_us=%llu transfer_us=%llu present_us=%llu idle_waits=%llu poll_us=%llu submit_jobs=%llu",
        m->submit_us,m->transfer_us,m->present_us,m->device->engine->idle_waits-m->idle_at_open,
        m->device->engine->poll_us-m->poll_at_open,m->submit_jobs);
    /* fx-anim3d round 2: the client's card-heap texture uploads through the
     * write-combined alias (wc_bytes) and word by word (uc_bytes: no MTRR
     * range over the heap); lazy_zeroed_bytes, the stale texture-heap bytes
     * zeroed at their first use (lazy_use). */
    /* fx-q3cpu2 round 2 (the close record has no room left): vertex_bytes,
     * the vertex data the command buffers named, and vertex_skipped, its
     * unnamed leading part that was not copied (mesa_drm.c stage_copy). */
    klog("[3d] mesa texture wc_bytes=%llu uc_bytes=%llu lazy_zeroed_bytes=%llu lazy=%u plane_zeroed_bytes=%llu vertex_bytes=%llu vertex_skipped=%llu",
        m->device->texture_wc_bytes-m->wc_at_open,m->device->texture_uc_bytes-m->uc_at_open,m->lazy_zeroed,m->lazy ? 1u : 0u,
        m->plane_zeroed,t.vertex_bytes,t.vertex_skipped);
    /* fx-hllight: the client's GPU-ordered uploads (texture_stage.h): copies
     * stored, their bytes, and the uploads that waited instead by cause (no
     * room, skipped, a range the copy cannot take; review r1 finding 3). */
    klog("[3d] mesa stage state=%s ring_bytes=%u staged=%llu staged_bytes=%llu full=%llu skip=%llu unaligned=%llu",
        state,m->stage.bytes,m->stage.staged,m->stage.staged_bytes,m->stage.full,m->stage.skip,m->stage.unaligned);
    /* Part 2 (the fold): copies emitted in front of a control's words,
     * as their own batch, never (dropped), and slots retired. */
    klog("[3d] mesa stage-fold state=%s folded=%llu flushed=%llu dropped=%llu retired=%llu",
        state,m->stage.folded,m->stage.flushed,m->stage.dropped,m->stage.retired);
}
static int mesa_close(void *ctx)
{
    if(!ctx) return 0;
    struct savage_mesa_client *m=ctx;
    if(m->service->busy || m->service->queued) return -EBUSY;
    if (m->capture_data) klog("[3d] capture result=incomplete frames=%u requested=%u",m->capture_frames,m->capture_target);
    capture_discard(m);
    /* fx-hllight Part 2 (review r1 section 6 step 6f): the pending staged
     * copies go out before the sync below proves the engine idle. */
    mesa_stage_close(m);
    /* A lost file closes once, independently of GPU health. Its verifier
     * and DRI1 screen are CPU objects, never command/DMA targets. The owner
     * keeps the lost device's VRAM claims, and any bound AGP heap stays
     * pinned; only its existing idle-proof teardown may return GPU memory.
     * Do not retry sync/retire on a permanently lost device at every reap. */
    int e=m->device->mesa_active ? savage3d_mesa_sync(m->device) :
        m->device->lost || m->device->engine->quarantined ? -EIO : savage3d_mesa_sync(m->device);
    if(!e && m->service->faulted) e=-EIO;
    if(!e) e=m->service->backend->idle(m->device);
    if(!e) e=savage3d_mesa_retire(m->device,&m->config);
    if(e) {
        bool lost=m->device->lost || m->device->engine->quarantined;
        if (e==-EBUSY || e==-EAGAIN || e==-EINTR) return e;
        /* Nontransient file-close failure is terminal even when only the
         * service has been quarantined. No repeated sync/retire on reaps. */
        m->service->quarantined=true; m->service->admission=false;
        m->service->close_refused=true;
        terminal_cleanup.pending=true;
        terminal_cleanup.fault=lost || m->service->faulted;
        terminal_cleanup.config=m->config;
        terminal_cleanup.agp_handle=m->agp_handle;
        terminal_cleanup.agp=m->agp_marker;
        terminal_cleanup.shadow=m->shadow_marker;
        terminal_cleanup.family=m->family_marker;
        if (lost || m->service->faulted) {
            /* Also closes admission when a 2D fault reached us before the
             * service's next poll. unreserve then keeps the lost heap. */
            if (!m->device->lost) m->service->backend->quarantine(m->device);
            render3d_device_lost(m->service);
            if (m->agp_handle && ciuki_agp_disable) ciuki_agp_disable("savage_fault");
            /* fx-q3cpu round 6: the same for the shadow page: the attempt stays,
             * so the next client or boot contains it until a healthy close. */
            if(m->shadow_marker && (m->device->lost || m->device->engine->quarantined))
                klog("[3d] shadow fault reason=%s shadow=%u marker=retained next=shadow_off",
                    m->device->engine->reason ? m->device->engine->reason : "engine_fault",m->device->engine->shadow_on ? 1u : 0u);
            /* fx-savagefam: the family session's attempt stays as well. */
            if(m->family_marker && (m->device->lost || m->device->engine->quarantined))
                klog("[3d] family fault reason=%s marker=retained next=software",
                    m->device->engine->reason ? m->device->engine->reason : "engine_fault");
        }
        klog("[3d] mesa close_quarantined frames=%llu error=%d cpu_safe=%u event_pending=%u agp_handle=%u markers=retained gpu_memory=retained",
            m->frames,e,m->device->engine->cpu_safe,m->device->engine->event_pending,m->agp_handle);
        (void)xddx_dri1_close_screen(&m->dri1);
        mesa_defer_end(m);
        m->service->host.free(m->service->host.ctx,m);
        return 0;
    }
    mesa_totals(m,"close",0);
    struct render3d_service *s=m->service;
    e=xddx_dri1_close_screen(&m->dri1);if(e)return e;
    /* fx-agpport: SAVAGEDRICloseScreen's drmAgpFree after the idle proof;
     * the unbound entries point at the scratch page again. */
    if(m->agp_handle) {
        uint32_t handle=m->agp_handle;
        int agp=savage_agp_release(m);
        /* A refused free (never expected after bringup) leaves the pages
         * bound behind the scratch-backed GART; the client still closes. */
        klog("[3d] mesa agp close handle=%u upload_bytes=%llu error=%d refused=%llu",handle,m->agp_upload_bytes,agp,m->agp_refused);
        if(!agp) m->device->engine->agp_heap=false;
    }
    /* fx-savageagp: a clean close (idle proof, heap freed) ends the attempt.
     * fx-q3cpu round 6: and the shadow page's (the idle proof above).
     * fx-q3exit round 2: inside the accelerator stop (fbdev presenter held)
     * both ENDs are owed instead, written outside it (attempt_end_owed). */
    bool agp_end=m->agp_marker && !m->agp_handle,shadow_end=m->shadow_marker;
    if(presenter_close && (agp_end || shadow_end)) attempt_end_owe(agp_end,shadow_end);
    else {
        bool agp_owed=agp_end && savage_agp_marker(m->device->engine,true,0);
        bool shadow_owed=shadow_end && savage_shadow_marker(m->device->engine,true,0);
        if (agp_owed || shadow_owed) attempt_end_owe(agp_owed,shadow_owed);
    }
    /* fx-savagefam: a clean close ends the family session (owed inside the
     * accelerator stop, as the AGP and shadow ENDs). */
    if(m->family_marker) {
        if(presenter_close) {
            __atomic_store_n(&owed_family_end,true,__ATOMIC_RELEASE);
            klog("[3d] mesa attempt_end deferred family=1 reason=accelerator_stop");
        } else (void)savage_family_marker(m->device->engine,true,0);
    }
    mesa_defer_end(m);
    s->host.free(s->host.ctx,m); return 0;
}
/* fx-q3cpu round 3: CONTROL_REF's reader, the transport's copy_from_user. */
static int mesa_user_read(void *ctx,void *dst,uintptr_t address,uint32_t bytes)
{
    const struct drm_user_copy *u=ctx;
    return address>UINT32_MAX ? -EFAULT : u->read(u->ctx,dst,(uint32_t)address,bytes);
}
/* CONTROL (the inline record, kept for one release) and CONTROL_REF (the
 * caller's own ranges, in the caller's thread) share the client's checks
 * and the [3d] control accounting. */
static int mesa_control_run(struct savage_mesa_client *m,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes,
                            const struct drm_control_ref *ref)
{
    uint64_t start=mesa_clock(m),submitted=m->submit_us;
    int e=0;
    if(a->resource==0 /* DRM_SAVAGE_BCI_INIT */)e=xddx_dri1_resume(&m->dri1,m->service->generation);
    /* fx-savageagp: no command buffer of a client with an AGP heap reaches
     * the engine unless that heap is bound, pinned and written back
     * (ciuki_agp_ready); a refusal ends the client with a record. */
    if(!e && m->agp_handle) {
        int ready=ciuki_agp_ready ? ciuki_agp_ready(m->agp_handle) : -ENODEV;
        if(ready) {
            if(!m->agp_refused++) klog("[agp] fetch refused handle=%u command=%u error=%d",m->agp_handle,a->resource,ready);
            e=-EIO;
        }
    }
    if(!e && ref) e=mesa_drm_wire_control_ref(m->drm,a->resource,a->format,a->bytes ? &ref->ref : NULL,
                                              mesa_user_read,(void *)ref->user,&a->sequence_lo);
    else if(!e) e=mesa_drm_wire_control(m->drm,a->resource,a->format,data,bytes,&a->sequence_lo);
    /* fx-hllight Part 2 (review r1 section 6 step 5): the staged copies this
     * control's first submission carried take its final ticket, the value
     * the verifier gives its readers' pages (mesa_drm.c, the ioctl's end).
     * A control whose stream stayed unfenced (a refused draw after an
     * unfenced flush, review r1 finding 5) is closed first by a fenced
     * BCI_CMD_WAIT|WAIT_2D|WAIT_3D, so the copy has a ticket of its own. */
    if(m->stage_emitted) {
        m->stage_emitted=false;
        static const uint32_t close_words[]={SAVAGE_STAGE_WAIT};
        uint64_t ticket=m->device->engine->drm_tail;
        int closed=m->stream_open ? savage3d_mesa_queue_prefixed(m->device,&m->config,0,0,close_words,1,true,&ticket) : 0;
        if(!closed) { m->stream_open=false; mesa_stage_emitted(m,ticket,true); }
        else {
            (void)savage_stage_drop(&m->stage);
            if(!e) e=closed;
        }
    }
    m->control_us+=mesa_clock(m)-start;
    m->control_submit_us+=m->submit_us-submitted; m->controls++;
    if(e) {
        /* The first refused control and every 1024th: Mesa treats a refused
         * command buffer as fatal, so this names what ended the client. */
        m->last_error=e; m->last_command=a->resource;
        if(!(m->control_errors++&1023u))
            klog("[3d] mesa control_error count=%llu command=%u flags=%u bytes=%u error=%d",
                m->control_errors,a->resource,a->format,bytes,e);
        /* fx-hlstep (diagnostic only): which check refused it, as Linux's
         * DRM_ERROR names it in the kernel log (mesa_drm.h mesa_drm_refusal):
         * the first four refused controls of a client and every 256th. The
         * header is the refused command's drm_savage_cmd_header_t (decoded
         * as a draw: cmd, prim, skip, count, start; a STATE reads global,
         * count, start in the same places). No record: the refusal came
         * before the verifier (the resume or the AGP check above). */
        struct mesa_drm_refusal r={0};
        if(m->drm) mesa_drm_get_refusal(m->drm,&r);
        if(r.count!=m->refusals_seen && (m->refusals_logged<4u || !(m->refusals_logged&255u))) {
            /* (two records: klog lines hold 254 characters) */
            klog("[3d] mesa refusal count=%llu command=%u error=%d site=%s line=%u words=%u text=\"%s\"",
                r.count,r.command,r.error,r.site ? r.site : "none",r.line,r.words,r.text);
            klog("[3d] mesa refusal-buffer count=%llu at=%d header=%08x:%08x cmd=%u prim=%u skip=%04x count=%u start=%u size=%u vb_size=%u vb_stride=%u nbox=%u prefix=%u",
                r.count,(int)r.at,r.header[0],r.header[1],
                r.header[0]&255u,(r.header[0]>>8)&255u,r.header[0]>>16,r.header[1]&65535u,r.header[1]>>16,
                r.size,r.vb_size,r.vb_stride,r.nbox,r.prefix);
        }
        if(r.count!=m->refusals_seen) { m->refusals_seen=r.count; m->refusals_logged++; }
    }
    return e;
}
static int mesa_control(void *ctx,struct ciuki_w32_render3d_args *a,void *data,uint32_t bytes)
{ return mesa_control_run(ctx,a,data,bytes,NULL); }
static int mesa_control_ref(void *ctx,struct ciuki_w32_render3d_args *a,const struct drm_control_ref *ref)
{ return mesa_control_run(ctx,a,NULL,a->bytes,ref); }
/* fx-hllight Part 2 (review r1 section 6 step 6c, finding 4): staging that
 * finds the prefix full, or no ring room or slot after its own poll, sends
 * the pending copies as their own batch and retries once (the retry polls
 * and retires again); still no room: -EAGAIN and stage_full, the caller
 * waits. Per-second skip/unaligned follow the ring's own counts. */
static int mesa_stage_upload(struct savage_mesa_client *m,uint32_t at,const void *data,uint32_t bytes)
{
    struct savage_stage *s=&m->stage;
    uint64_t skip=s->skip,unaligned=s->unaligned;
    int e=savage3d_mesa_stage_upload(m->device,&m->config,s,at,data,bytes);
    if(e==-ENOSPC && s->pending) {
        e=mesa_stage_flush(m);
        if(!e) e=savage3d_mesa_stage_upload(m->device,&m->config,s,at,data,bytes);
    }
    if(e==-ENOSPC) { s->full++; m->upload_stage_full++; e=-EAGAIN; }
    m->upload_stage_skip+=s->skip-skip; m->upload_stage_unaligned+=s->unaligned-unaligned;
    return e;
}
/* Snapshot dependency before the wait can advance done/tail. No status read
 * or extra barrier for accounting. Duration is wall time nested in transfer_us. */
static int mesa_upload_wait(struct savage_mesa_client *m,uint64_t ticket)
{
    struct savage2d *s=m->device->engine;
    bool pending=ticket>s->drm_done;
    if(pending) {
        m->upload_waits++;
        if(ticket==s->drm_tail) m->upload_tail_waits++;
    }
    uint64_t start=mesa_clock(m);
    int e=savage3d_mesa_wait(m->device,ticket);
    if(pending) m->upload_wait_us+=mesa_clock(m)-start;
    return e;
}
static int mesa_transfer(void *ctx,uint32_t plane,uint32_t at,void *data,uint32_t bytes,bool write)
{
    struct savage_mesa_client *m=ctx;
    uint64_t start=mesa_clock(m);
    int e;
    if(plane==CIUKI_DRM_AGP_TEXTURE) {
        /* fx-hlslow: the same verified reader ages as the card heap.
         * ciuki_agp_write still writes the bound pages' CPU caches back. */
        if(!m->agp_handle || !bytes || bytes>262144u) e=-EINVAL;
        else {
            uint64_t ticket=0;
            /* fx-hllight Part 2 (review r1 section 6 step 6b): the client's
             * pending staged copies go out first. */
            e=mesa_stage_flush(m);
            if(!e) e=write ? mesa_drm_texture_ticket(m->drm,true,at,bytes,&ticket) : 0;
            if(!e) e=write ? mesa_upload_wait(m,ticket) : savage3d_mesa_sync(m->device);
            if(!e) e=write ? ciuki_agp_write(m->agp_handle,at,data,bytes) : ciuki_agp_read(m->agp_handle,at,data,bytes);
        }
        if(!e && write) m->agp_upload_bytes+=bytes;
    } else {
        /* fx-anim3d round 2: a lazily zeroed texture heap: an upload zeroes
         * the rest of the stale pages it writes into, a read the stale pages
         * it reads, before the transfer (lazy_use). */
        bool texture=plane==CIUKI_DRM_TEXTURE;
        uint64_t ticket=0;
        e=texture && (at>m->config.texture_bytes || bytes>m->config.texture_bytes-at || ((at|bytes)&3u)) ? -EINVAL : 0;
        /* fx-hllight Part 2 (review r1 section 6 step 6b): every transfer but
         * a card texture upload (a read of any plane or of the texture heap,
         * a plane upload) sends the client's pending staged copies first. */
        if(!e && !(texture && write)) e=mesa_stage_flush(m);
        if(!e && texture && write) e=mesa_drm_texture_ticket(m->drm,false,at,bytes,&ticket);
        /* fx-hllight (owner decision 2026-12-22, texture_stage.h): a reader
         * of these pages is still in flight, or (Part 2, step 6a) a pending
         * staged copy writes them. Instead of waiting for the reader, the
         * bytes go to the staging ring and the 2D copy into the texture
         * joins the pending prefix, behind any earlier copy of the same
         * pages; the pages age to the ticket of the batch that carries it
         * (mesa_stage_emitted). Only pages already in use (none stale:
         * nothing for lazy_use to zero). Otherwise the reader-ticket wait
         * below, after the pending copies were sent if one writes these
         * pages (so the direct store follows it). */
        if(!e && texture && write && m->stage.bytes && m->async_ready) {
            bool overlap=savage_stage_overlaps(&m->stage,at,bytes);
            if(ticket>m->device->engine->drm_done || overlap) {
                int staged=-EAGAIN;
                if(!lazy_clean(m,m->config.texture+at,bytes)) { m->stage.skip++; m->upload_stage_skip++; }
                else staged=mesa_stage_upload(m,at,data,bytes);
                if(!staged) {
                    m->upload_staged++; m->upload_staged_bytes+=bytes;
                    m->upload_bytes+=bytes; m->texture_upload_bytes+=bytes; m->texture_uploads++;
                    m->transfer_us+=mesa_clock(m)-start; return 0;
                }
                if(staged!=-EAGAIN) { m->transfer_us+=mesa_clock(m)-start; return staged; }
                if(savage_stage_overlaps(&m->stage,at,bytes)) e=mesa_stage_flush(m);
                /* fx-hllight Part 3 (review r2 finding 1): a flush here or
                 * in mesa_stage_upload (6c, prefix cap or ring full) aged
                 * these pages to its batch: wait for that ticket, not the
                 * one read before staging, or the flushed copy overwrites
                 * the direct store below. */
                if(!e) e=mesa_drm_texture_ticket(m->drm,false,at,bytes,&ticket);
            }
        }
        /* Retire the whole touched page before lazy_use can zero its
         * unwritten bytes, including retry after a failed partial upload. */
        if(!e && texture && write) e=mesa_upload_wait(m,ticket);
        if(!e && texture) e=lazy_use(m,m->config.texture+at,bytes,write);
        /* fx-anim3d round 3: a plane's transfer (linear pixel rows through
         * the tiled aperture, savage3d_mesa_transfer) uses the whole rows it
         * touches; savage3d_mesa_transfer refuses a range outside the plane. */
        /* fx-q3scanout: the front buffer is the scanout: its linear rows. */
        if(!e && plane==CIUKI_DRM_FRONT && m->scanout_front) {
            e=savage3d_mesa_transfer_scanout(m->device,&m->config,m->device->engine->fb,at,data,bytes,write);
            if(!e) { if(write) { m->scanout_writes++; m->upload_bytes+=bytes; } else { m->scanout_reads++; m->read_bytes+=bytes; } }
            m->transfer_us+=mesa_clock(m)-start; return e;
        }
        if(!e && !texture && bytes && (plane==CIUKI_DRM_FRONT || plane==CIUKI_DRM_BACK || plane==CIUKI_DRM_DEPTH)) {
            const struct mesa_drm_config *c=&m->config;
            uint32_t bpp=plane==CIUKI_DRM_DEPTH ? (c->depth_bits==16 ? 2u : 4u) : c->color_bits/8u, row=c->width*bpp;
            if(row && at<=row*c->height && bytes<=row*c->height-at)
                e=mesa_plane_use(m,plane,0,(int32_t)(at/row),(int32_t)c->width,(int32_t)((at+bytes-1u)/row+1u),0);
        }
        if(!e) {
            if(texture && write) {
                e=savage3d_mesa_upload(m->device,&m->config,at,data,bytes,ticket);
            } else e=savage3d_mesa_transfer(m->device,&m->config,plane,at,data,bytes,write);
            if(e && texture && write) lazy_stale(m,m->config.texture+at,bytes);
        }
    }
    if (!e) {
        if (write) {
            m->upload_bytes+=bytes;
            if(plane==CIUKI_DRM_TEXTURE || plane==CIUKI_DRM_AGP_TEXTURE) {
                m->texture_upload_bytes+=bytes; m->texture_uploads++;
            }
        } else m->read_bytes+=bytes;
    }
    m->transfer_us+=mesa_clock(m)-start;return e;
}
struct convert_sink_context { const struct fb_device *fb; unsigned mode; };
static int convert_sink(void *ctx,const volatile void *line,uint32_t bytes,const uint32_t rect[6])
{
    const struct convert_sink_context *v=ctx;
    return drm_convert_copy(v->fb,line,bytes,bytes,(const uint32_t (*)[6])rect,1,v->mode);
}
/* `plane` is CIUKI_DRM_FRONT for the ordinary presentation (the private
 * front after Mesa's SWAP) or the plane named by CIUKI_DRM_PRESENT_PLANE;
 * accounting and the frame record are the same for both. */
static int mesa_present_source(void *ctx,const struct fb_device *fb,uint32_t plane,bool named,
                               const struct render3d_window *w)
{
    struct savage_mesa_client *m=ctx;
    /* fx-hllight Part 2 (review r1 section 6 step 6d): the client's pending
     * staged copies go out before the presentation (bounds their latency;
     * the presented planes never depend on them). */
    int flushed=mesa_stage_flush(m);
    if(flushed) return flushed;
    /* fx-anim3d round 3: the desktop's finish (no box, render3d.h
     * R3D_WINDOW_FINISH) is no frame. */
    if(w && !w->count) return savage3d_mesa_present_window(m->device,&m->config,fb,plane,w);
    uint64_t start=mesa_clock(m);
    /* fx-q3scanout: the front buffer is the scanout. The lease's
     * presentation of it copies nothing (savage3d_mesa_publish: the swap
     * wrote the screen); a window's copy of it first brings the pixels back
     * into the private plane, which the client then keeps. */
    if(m->scanout_front && w && plane==CIUKI_DRM_FRONT) {
        int left=mesa_front_leave(m);
        if(left) return left;
    }
    const bool direct=m->scanout_front && !w && plane==CIUKI_DRM_FRONT;
    /* fx-anim3d round 3: the presented boxes of the plane (all of it for a
     * lease's presentation) are read by the copy: their stale pages, if
     * any (a box nothing was drawn into), are zeroed first. */
    if(!direct) {
        int used=0;
        if(w) for(unsigned i=0;i<w->count && !used;i++)
            used=mesa_plane_use(m,plane,w->box[i].x1-w->x,w->box[i].y1-w->y,w->box[i].x2-w->x,w->box[i].y2-w->y,0);
        else used=mesa_plane_use(m,plane,0,0,(int32_t)m->config.width,(int32_t)m->config.height,0);
        if(used) return used;
    }
    /* fx-q3mesa2/3: sampled guards per frame (the complete pages are
     * checked at open and at close). fx-agpport Part B: the presentation
     * waits only for the previous frame's copy (Mesa savageSwapBuffers
     * lastSwap), samples every plane's guards at that proven moment and
     * queues this frame's copy behind its SWAP; present_us is that wait
     * plus the queueing, no longer the whole frame's GPU time. */
    /* fx-gpuhist round 26 (lead decision 2): a 16-bit frame on a desktop of the other 16-bit layout is read by the
     * CPU after the engine's barrier and converted onto the screen (drm.h drm_convert_copy) instead of copied by
     * the 2D engine, which cannot convert (savage3d.c mesa_present_cpu); the same rectangles, guards and ordering. */
    unsigned mode=m->config.color_bits==16 ? drm_frame_conversion(fb,false) : DRM_CONVERT_NONE;
    struct convert_sink_context convert={fb,mode};
    int e=direct ? savage3d_mesa_publish(m->device,&m->config,fb) :
          mode ? savage3d_mesa_present_cpu(m->device,&m->config,fb,plane,w,convert_sink,&convert) :
          w ? savage3d_mesa_present_window(m->device,&m->config,fb,plane,w) :
          named ? savage3d_mesa_present_plane(m->device,&m->config,fb,plane)
                : savage3d_mesa_present(m->device,&m->config,fb);
    /* fx-anim3d round 3: 1, the desktop's copy queued (R3D_WINDOW_ASYNC). */
    int queued=e>0;
    if(queued) e=0;
    m->present_us+=mesa_clock(m)-start;
    if (!e) drm_frame_perf_present(&m->perf,mesa_clock(m));
    uint64_t frame=++m->frames;
    if(direct && !e) m->scanout_frames++;
    if(e || frame<=2 || frame==60 || !(frame%600)) {
        uint32_t front=0,back=0,screen=0; int read=0;
        if(!e && direct) {
            /* fx-q3scanout: the front buffer is the screen: one sample of
             * the scanout's centre is both; the back plane as before. */
            int32_t cx=(int32_t)m->config.width/2, cy=(int32_t)m->config.height/2;
            unsigned bytes=fb->bpp/8;
            read=mesa_plane_use(m,CIUKI_DRM_BACK,cx,cy,cx+1,cy+1,0);
            if(!read) read=savage3d_mesa_pixel(m->device,&m->config,CIUKI_DRM_BACK,&back);
            if(fb->mapped && (bytes==2 || bytes==4))
                memcpy(&screen,fb->mapped+(size_t)cy*fb->pitch+(size_t)cx*bytes,bytes);
            front=screen;
        } else if(!e) {
            /* fx-anim3d round 3: the sampled centre pixels' pages are used
             * (a stale page is zeroed, never read into the record). */
            int32_t cx=(int32_t)m->config.width/2, cy=(int32_t)m->config.height/2;
            read=mesa_plane_use(m,CIUKI_DRM_FRONT,cx,cy,cx+1,cy+1,0);
            if(!read) read=mesa_plane_use(m,CIUKI_DRM_BACK,cx,cy,cx+1,cy+1,0);
            if(!read) read=savage3d_mesa_pixel(m->device,&m->config,CIUKI_DRM_FRONT,&front);
            if(!read) read=savage3d_mesa_pixel(m->device,&m->config,CIUKI_DRM_BACK,&back);
            unsigned bytes=fb->bpp/8,ox=(fb->width-m->config.width)/2,oy=(fb->height-m->config.height)/2;
            if(w) { ox=(unsigned)(w->x>0 ? w->x : 0); oy=(unsigned)(w->y>0 ? w->y : 0); }
            if(fb->mapped && (bytes==2 || bytes==4) && ox+m->config.width/2<fb->width && oy+m->config.height/2<fb->height)
                memcpy(&screen,fb->mapped+(oy+m->config.height/2)*fb->pitch+(ox+m->config.width/2)*bytes,bytes);
        }
        struct mesa_drm_stats t; mesa_drm_get_stats(m->drm,&t);
        /* The record keeps its fields; a plane presentation appends the
         * shown plane. */
        if(w) klog("[3d] mesa frame=%llu front=%08x back=%08x screen=%08x read=%d submissions=%llu words=%llu draws=%llu rejected=%llu control_errors=%llu error=%d window=%d,%d boxes=%u",
            frame,front,back,screen,read,t.submissions,t.words,t.draws,t.rejected,m->control_errors,e,w->x,w->y,w->count);
        else if(named) klog("[3d] mesa frame=%llu front=%08x back=%08x screen=%08x read=%d submissions=%llu words=%llu draws=%llu rejected=%llu control_errors=%llu error=%d plane=%s",
            frame,front,back,screen,read,t.submissions,t.words,t.draws,t.rejected,m->control_errors,e,plane==CIUKI_DRM_BACK ? "back" : "front");
        else if(direct) klog("[3d] mesa frame=%llu front=%08x back=%08x screen=%08x read=%d submissions=%llu words=%llu draws=%llu rejected=%llu control_errors=%llu error=%d front=scanout",
            frame,front,back,screen,read,t.submissions,t.words,t.draws,t.rejected,m->control_errors,e);
        else klog("[3d] mesa frame=%llu front=%08x back=%08x screen=%08x read=%d submissions=%llu words=%llu draws=%llu rejected=%llu control_errors=%llu error=%d",
            frame,front,back,screen,read,t.submissions,t.words,t.draws,t.rejected,m->control_errors,e);
    }
    return e ? e : queued;
}
static int mesa_present(void *ctx,const struct fb_device *fb)
{ return mesa_present_source(ctx,fb,CIUKI_DRM_FRONT,false,0); }
static int mesa_present_plane(void *ctx,const struct fb_device *fb,uint32_t plane)
{ return mesa_present_source(ctx,fb,plane,true,0); }
/* fx-glwindow: the windowed DRI1 swap of the plane into the window's boxes. */
static int mesa_present_window(void *ctx,const struct fb_device *fb,uint32_t plane,const struct render3d_window *w)
{ return w ? mesa_present_source(ctx,fb,plane,true,w) : -EINVAL; }
const struct drm_driver savage_mesa_drm_driver={.id=1,.open=mesa_open,.close=mesa_close,
    .control=mesa_control,.transfer=mesa_transfer,.present=mesa_present,
    .present_plane=mesa_present_plane,.poll=mesa_poll,.present_window=mesa_present_window,
    .control_ref=mesa_control_ref,.drain=mesa_drain};
/* fx-kmod K2 (KM10.5): SAVAGE.CKM's exit returns what the 3D owner kept for this load once its
 * claims are released: the kernel MMIO windows (heap alias, linear heap window, the Savage3D/MX
 * aperture window), the resident record (the device and the probe costs, resident_bind), and the
 * agpgart acquisition of savage_agp_screen, which upstream gives back when the DRI screen closes
 * (xf86-video-savage 2.3.9 savage_dri.c SAVAGEDRICloseScreen: drmAgpRelease); every client is
 * closed by then (the unload query refuses busy_3d). The shadow status page of shadow_platform is
 * kept: once programmed, MM48C0C keeps its address after the stop (upstream SavageLeaveVT does not
 * reset it, savage_driver.c 2239-2263), so the page is never returned while the chip may write it. */
void savage3d_module_release(void)
{
    if (linear || aperture || heap_wc || claims[0] >= 0 || claims[1] >= 0) return;
    if (heap_wc_window) vmm_release_mmio(heap_wc_window, heap_wc_capacity);
    if (linear_window) vmm_release_mmio(linear_window, linear_capacity);
    if (aperture_window) vmm_release_mmio(aperture_window, SAVAGE3D_ALIAS_BYTES);
    heap_wc_window = linear_window = aperture_window = 0;
    heap_wc_capacity = linear_capacity = 0;
    if (device) kpages_free((struct savage3d_resident *)device, sizeof(struct savage3d_resident));
    device = 0; probe_costs = 0; probe_cost_count = 0;
    if (savage_agp.up && ciuki_agp_drm_release) (void)ciuki_agp_drm_release();
    savage_agp.up = false;
}
/* fx-kmod K2 (docs/design/kernel-modules.md KM10.4 step 4.3, KM10.5 step 9):
 * the join of the probe worker for the family module's exit, which may
 * sleep (never under the presenter): the worker is asked to leave a wait,
 * awaited and reaped. 0, or -ETIMEDOUT with the task kept, which the
 * unload's task scan then finds. */
int savage3d_probe_join(void);
int savage3d_probe_join(void)
{
    probe_exit_request();
    for (unsigned waited=0;;waited++) {
        reap_probe();
        if (!probe_task) return 0;
        if (waited>=1000u) return -ETIMEDOUT;
        task_sleep_ms(1);
    }
}
