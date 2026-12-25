/* Resource ownership, quarantine, diagnostics and validated Mesa/DRM PIO
 * transport. Hardware programming is exclusively the upstream X.Org DDX.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/abi.h>
#include <ciuki/swdib.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/kpages.h>
#include <ciuki/registry.h>
#include <ciuki/vga_ports.h>
#include "savage2d.h"
#include "savage_family.h"
#include "engine_ddx.h"
#include "bci_wc.h"
#include <ciuki/display_driver.h>
#include <ciuki/task.h>
#include <ciuki/hw_delay.h>
#include <ciuki/timing.h>
#include <ciuki/tsc_scale.h>
#include <ciuki/registry_value.h>
#include <ciuki/bootlog.h>
#include <ciuki/blackbox.h>
#include "../../../fs/vfs.h"
#include <ciuki/system_settings.h>
#include <ciuki/hangdiag.h>
#pragma weak hangdiag_event
#pragma weak hangdiag_display_reporter
static int hang_report(char *out, size_t cap, bool live); /* fx-hangdiag, below */
#define RECT 0x48000000u
#define XP 0x01000000u
#define YP 0x02000000u
#define DEST_GBD 0x00000000u
#define SRC_GBD 0x00000020u
#define COLOR 0x00008000u
#define WAIT_US 20000u
#define POLL_US 5u
/* A frozen clock still needs a finite bound, but not a shorter deadline.
 * fx-t26: 256 polls ended a mode-size 3D clear after only 1275 us of
 * delays (T23: 1702 us including MMIO), quarantining a working minimum.
 * Include the first observation and the one at the 20-ms boundary. */
#define WAIT_POLLS (WAIT_US / POLL_US + 1u)
#define INITIAL_POLL_US 1000u
#define INITIAL_POLLS (WAIT_US / INITIAL_POLL_US + 1u)
#define STATUS_SAMPLES 8u
#define BCI_CONTROL 0x48c18u
#define BCI_SET_REGISTER 0x96000000u
#define BCI_REGISTER_COUNT_ONE 0x00010000u
#define BCI_GBD_LOW 0xe0u
#define BCI_GBD_HIGH 0xe1u
#define GBD_READ_MASK 0x13ff1ffdu
#define BCI_WAIT_2D 0xc0020000u
#define BCI_EVENT 0x98000000u
#define BCI_FIFO_WORDS 32u
/* f2-92 host-to-screen image write (X.Org savage_bci.h): BCI_CMD_CLIP_LR
 * selects the left/right clip word, BCI_CMD_SRC_COLOR host colour data. */
#define CLIP_LR 0x00004000u
#define SRC_COLOR 0x00000040u
/* Display-service waits: 1 ms polling slices, the lock released between
 * them; the same 20 ms deadline, the iteration bound scaled to it. */
#define SLICE_US 1000u
#define SLICED_POLLS WAIT_POLLS
/* X.Org WaitQueue4 (savage_driver.c:501-516) and savagefb
 * savage4_waitfifo (savagefb_driver.c:266-270): MM48C60 bits 20:0 count
 * used BCI entries. */
#define FIFO_USED_MASK 0x001fffffu
#define FIFO_CHUNK BCI_FIFO_WORDS
/* fx-savagecob: with the upstream COB, Linux v6.1 savage_bci.c
 * savage_bci_wait_fifo_s4/_s3d admit n words while used <= cob_size +
 * SAVAGE_BCI_FIFO_SIZE - n, and savage_fake_dma_flush feeds the BCI one
 * SAVAGE_DMA_PAGE_SIZE (1024-dword) page per BEGIN_BCI, each from the BCI
 * window start (savage_drv.h). */
#define DMA_PAGE_WORDS 1024u
/* X.Org caps the addressable video memory at 2048 lines
 * (savage_accel.c:271-272, cyMemory) and the scissor at 2047
 * (savage_xaa.c:319-320); offscreen rows stay below that. */
#define OFFSCREEN_ROWS_MAX 2048u

static bool initializing, probing;
static struct savage2d engine; /* the production instance (defined below) */
/* fx-animfluid round 4: the off-screen lease and its WC alias (defined below). */
static int offscreen_claim;
static uint32_t offscreen_first_row, offscreen_end_row;
static uint8_t *offscreen_alias;
static uint32_t offscreen_cpu_pitch;
static uint32_t offscreen_live_end(void);   /* fx-anim3d round 5 (defined below) */
extern void savage3d_boot_diagnostic(struct savage2d *, const struct fb_device *) __attribute__((weak));
extern void savage3d_bind_vfs(struct vfs *) __attribute__((weak));
extern int savage3d_owner_stop(struct savage2d *) __attribute__((weak));
/* fx-q3exit round 2: the attempt ENDs the 3D owner's Mesa close owed while it
 * ran inside the accelerator stop (savage3d_owner.c attempt_end_owed). */
extern int savage3d_attempt_owed(struct vfs *, bool shutdown) __attribute__((weak));
/* fx-modeset: platform.c (the same module), weak for the fixtures that link
 * the owner alone: whether the published native lease shown on `fb` will be
 * restored by the provider's own LeaveVT at its end. */
extern bool savage_display_lease_restores(const struct fb_device *) __attribute__((weak));
/* fx-modeset round 3 (N1): drivers/fbdev.c (<ciuki/fbdev.h>), weak for the
 * fixtures that link the owner without fbdev (no answer: no handover). */
#pragma weak fbdev_change_stopping
/* fx-modeset round 2 (F4): a handover stop left this engine to the
 * provider's LeaveVT (its SavageGEReset); until that LeaveVT is confirmed
 * (savage2d_lease_end), the next attach resets the engine first. */
static bool handover_reset_owed;
static bool recover_pending;
static unsigned recoveries;
/* fx-t29: the next activation re-initialises an engine whose 3D unit only
 * was left unproven by a 3D hang (ge_contained); consumed by that attempt. */

static bool display_reset_rearm;
static unsigned display_resets;
/* fx-selftest2: bounded stop resets this boot and the last one's result. */
static unsigned stop_resets;
static int stop_reset_error;
/* fx-accellost: this activation completed; only its runtime faults earn the
 * stop's bounded reset (an activation's unsafe guard keeps refusing). */
static bool activated;
#define SAVAGE_RECOVERIES 2u
static void init_record(const char *, uint32_t, unsigned, uint32_t, uint32_t);
static void init_failure_readback(struct savage2d *);
static void relinquish_access(void);
static void runtime_fault(struct savage2d *);
static void bciwc_contain(struct savage2d *, const char *);
static bool lockup_fallback(const struct savage2d *);
static bool raw_observed(const struct savage2d *);
static void note_used(void);
static int verify_write(void *);
static uint8_t port_cr_read(struct savage2d *s, uint8_t index)
{
    s->io.write_port(s->io.ctx, 0x3d4, index);
    return s->io.read_port(s->io.ctx, 0x3d5);
}

static uint32_t read_2d(struct savage2d *s, uint32_t reg)
{
    uint32_t lo = s->io.read16(s->io.ctx, reg);
    return lo | ((uint32_t)s->io.read16(s->io.ctx, reg + 2) << 16);
}

static bool idle_status(struct savage2d *s, uint32_t value) { return savage2d_status_idle(s, value); }
/* fx-t29: last/max_gap measure the CPU time between two consecutive status
 * reads of one stream window (diagnostic only, never a deadline). */
/* untimed (fx-t29, 3D stream commands and fence): only the read cap; each
 * wait keeps its own window and, once that has passed, still takes one
 * final observation, so a CPU stall (SMI, long interrupt) between two
 * reads cannot end a wait the engine has already satisfied.
 * fx-t30 (T23 img30 BOOT.LOG 357-360, 373-374): the 20 ms 2D deadline also
 * bounded every 3D stream wait. The two full-screen 1024x768 trilinear,
 * blended, two-texture triangles of the full-size gate need about 25 ms of
 * drawing (640x480 measured 9.6 ms, 2.56x the pixels), so the fence wait
 * ended at 20 ms with MM48C60=07800000 (3D unit busy, 2D idle), the CR66
 * pulse killed a working engine and the record said engine_hang. Upstream
 * bounds a 3D wait by seconds, never by the cost of one 2D fill: Linux
 * v6.1 savage_bci.c SAVAGE_DEFAULT_USEC_TIMEOUT 1000000 for every FIFO
 * wait (savage_bci_wait_fifo_s4) and SAVAGE_EVENT_USEC_TIMEOUT 5000000 for
 * the event wait (savage_bci_wait_event_reg); X.Org WaitIdleEmpty4 loops
 * MAXLOOP = 0xffffff reads (savage_regs.h:210). A 3D stream wait here is
 * bounded by RENDER3D_WAIT_US, the qualification's own hardware window
 * allowance (SAVAGE3D_PROBE_PHASE_US): twenty times the measured worst
 * case and still inside upstream's bound. fx-t30 review F2: the bound is
 * one deadline per stream window (deadline), shared by every command's
 * FIFO wait and the fence, never restarted per wait; and once a window's
 * wait has passed WAIT_US a runtime job yields the presenter in SLICE_US
 * slices (stream_yield, yield_after). A real hang is contained after the
 * deadline as before (render3d_hang). */
#define RENDER3D_WAIT_US 500000u
#define RENDER3D_POLLS (RENDER3D_WAIT_US / POLL_US + 1u)
struct bci_budget { uint64_t start, last, max_gap, deadline, yield_after; unsigned reads; bool untimed;
    /* fx-q3submit: nowait = a FIFO credit read without room returns at once
     * (blocked set, -EAGAIN, no wait counted) instead of waiting; wrote =
     * the words fifo_send_budget has written under this budget. */
    bool nowait, blocked; unsigned wrote; };
/* fx-kstall: runtime waits yield from the first SLICE_US, including when
 * sleeping is unavailable/refused. No 20 ms grace in a kernel CPU hold. */
static void stream_yield_slice(struct savage2d *s, const struct bci_budget *budget, uint64_t now, uint64_t *last)
{
    if (!budget || !budget->untimed || !s->stream_yield || now - *last < SLICE_US) return;
    s->stream.yields++;
    s->stream_yield(s->stream_yield_arg);
    *last = s->io.now_us(s->io.ctx);
}
/* fx-q3disp (T23 5d2ebc6c, Quake III on a GL lease: [3d] cpu display_us
 * 446-755 ms every second, [3d] tasks k:display-#108 0/486-674 ms, [3d]
 * driver fifo_wait_us 330-470 ms and fence_poll_us 100-610 ms a second,
 * [3d] queue fifo_avg=32776 of 32800 entries, stalls=43000-58000): with the
 * GPU the bottleneck, the display worker that runs the Mesa/DRM jobs polled
 * MM48C60 and the event tag every POLL_US for the whole backpressure, and
 * refilled the full COB a few entries at a time. Linux v6.1 savage_bci.c
 * waits the same way (savage_bci_wait_fifo_s4, savage_bci_wait_event_reg:
 * DRM_UDELAY(1) loops), but there the wait is the game's own ioctl in a
 * preemptible kernel; here it is a kernel task beside the game, desktop and
 * audio on one CPU. Linux's guidance for waits of milliseconds is to sleep
 * (Documentation/timers/delay_sleep_functions.rst; i915's wait_for() spins
 * a few microseconds, then sleeps with usleep_range). So a runtime job
 * (stream_sleep set) slept through backpressure (the two rules below were
 * replaced by fx-savageagp's feed rule, next comment):
 *   - FIFO credit: once the queue holds more than half of the 32 + COB
 *     entries (Linux savage_bci_wait_fifo_s4 admits n words at used <=
 *     cob_size + 32 - n), sleep until it has drained to half, then refill
 *     in one burst (the low-water mark is held at most FIFO_LOW_WATER_MAX_US,
 *     then any credit is taken). Half a COB is 16400 words, at least 13 ms
 *     of engine work at the fastest rate the trial machine showed (4.7 MB
 *     of vertices a second), so a 1 ms tick never starves the engine.
 *   - the ring event and the final idle: SLEEP_SPIN_US of polling (a frame
 *     about to finish is not delayed), then one sleep per tick.
 * Every bound is unchanged: the same deadlines, read caps, final
 * observation and render3d_hang. Qualification and 2D waits never sleep. */
/* fx-savageagp (owner 2026-11-21; docs/validation/fx-savageagp.md): the
 * fx-q3disp sleeps above were not proven harmless. The FIFO wait slept
 * until the queue had drained to half (a CiukiOS low-water mark, not an
 * upstream rule), and the event and idle waits slept a tick after 200 us
 * whatever the engine still held: a batch that completes 0.2 ms into a
 * 1 ms tick leaves the engine idle for the rest of it while the CPU sleeps
 * (Mesa's texture uploads wait for idle before every upload,
 * savagetex.c 1036-1048). Linux v6.1 savage_bci.c polls the status word
 * every microsecond (savage_bci_wait_fifo_s4, savage_bci_wait_event_reg)
 * and writes as soon as there is room. Now:
 *   - the FIFO wait returns as soon as the credit fits (no low-water mark);
 *   - a runtime job sleeps a tick only while the words still queued cover
 *     two ticks at the fastest drain rate measured (feed_covers_sleep), so
 *     the engine cannot run dry while the CPU sleeps; otherwise it polls
 *     every POLL_US as Linux does (with the stream_yield slices);
 *   - every status read of a runtime 3D wait is classified from the
 *     hardware status word (engines busy / queued with idle engines /
 *     idle and empty), and every sleep is audited by the read that follows
 *     it: words still queued prove the engine was fed for the whole sleep
 *     (only this CPU adds words, and it was asleep); an idle, empty engine
 *     after a sleep is a starved sleep, charged with the sleep's length
 *     (an upper bound). Records: [3d] feed (savage3d_owner.c). */
#define FEED_TICK_US 1000u        /* one scheduler tick until a sleep is measured */
/* fx-kstall supersedes the completion part of the feed rule above: after
 * 500 us a fence/final idle sleeps even without queued words or a measured
 * drain rate. FIFO-credit waits retain the feed rule and immediate credit.
 * The following status read still audits sleeps; completing during a sleep
 * is expected and can now increment starved_sleeps (at most one tick). */
#define FEED_RATE_WINDOW_US 1000000u
#define FEED_SAMPLE_US 500u       /* drain-rate samples span at least half a tick */
#define FEED_ENGINE_BITS(s) ((s)->idle_mask & ~0x0001ffffu)
static uint32_t feed_est;         /* entries queued by our accounting: last count read plus words written since */
static uint64_t feed_at;          /* time of that read (0: none in this job) */
static uint64_t feed_win_at;      /* start of the current drain-rate sample (0: none) */
static uint32_t feed_win_words;   /* words consumed in it */
static bool feed_slept;           /* a sleep since the last read */
static bool feed_dirty;           /* words written since the last read */
static uint64_t feed_slept_us;
static bool wait_may_sleep(const struct savage2d *s, const struct bci_budget *budget)
{ return s->stream_sleep && budget && budget->untimed && !initializing && !probing; }
/* The fastest drain rate (status-word entries per ms) seen in this or the
 * previous rate window; 0 until one has been measured. */
static uint32_t feed_rate(const struct savage2d *s)
{ return s->drain_peak_wpms > s->drain_prev_wpms ? s->drain_peak_wpms : s->drain_prev_wpms; }
/* True when `used` queued entries take at least two ticks at that rate. */
static bool feed_covers_sleep(const struct savage2d *s, uint32_t used)
{
    uint64_t rate = feed_rate(s);
    if (!rate || !used) return false;
    uint64_t tick = s->sleep_tick_us > FEED_TICK_US ? s->sleep_tick_us : FEED_TICK_US;
    return (uint64_t)used * 1000u >= 2u * rate * tick;
}
/* A new runtime submission or wait sequence: the next read starts fresh. */
static void feed_restart(void)
{ feed_at = 0; feed_win_at = 0; feed_win_words = 0; feed_slept = false; feed_slept_us = 0; feed_dirty = false; }
/* Words this CPU has just written into the BCI. */
static void feed_wrote(unsigned words) { if (feed_at) { feed_est += words; feed_dirty = true; } }
/* Every status-word read of a runtime 3D wait (fx-savageagp). */
static void feed_observe(struct savage2d *s, uint32_t raw, uint64_t now)
{
    /* A read outside a runtime job (2D, qualification) ends the accounting:
     * words may have been queued and drained unobserved. */
    if (!s->stream_sleep || raw == UINT32_MAX) { feed_restart(); return; }
    (void)savage2d_status_idle(s, raw);   /* sets idle_mask/idle_value for this chip */
    const uint32_t used = raw & s->fifo_mask, bits = FEED_ENGINE_BITS(s);
    const bool engines_idle = (raw & bits) == (s->idle_value & bits);
    if (!engines_idle) s->feed_busy++;
    else if (used) s->feed_queued++;
    else s->feed_idle++;
    if (raw != s->feed_raw) { s->feed_raw = raw; s->feed_raw_since = now; }
    if (feed_slept) {
        if (used || !engines_idle) s->fed_sleeps++;
        else { s->starved_sleeps++; s->starve_sleep_us += feed_slept_us; }
        feed_slept = false; feed_slept_us = 0;
    }
    if (feed_at && now > feed_at) {
        uint32_t consumed = feed_est > used ? feed_est - used : 0;
        if (consumed) s->last_consumed_us = now;
        /* Drain-rate samples only over pure drain: the queue seen non-empty
         * at both reads and no word written in between, so the rate is the
         * engine's own, never the CPU's write rate. */
        if (!used || feed_dirty) { feed_win_at = used ? now : 0; feed_win_words = 0; }
        else if (!feed_win_at) { feed_win_at = feed_at; feed_win_words = consumed; }
        else feed_win_words += consumed;
        if (feed_win_at && now - feed_win_at >= FEED_SAMPLE_US) {
            uint64_t wpms = (uint64_t)feed_win_words * 1000u / (now - feed_win_at);
            if (now - s->drain_window_start >= FEED_RATE_WINDOW_US) {
                s->drain_prev_wpms = s->drain_peak_wpms; s->drain_peak_wpms = 0; s->drain_window_start = now;
            }
            if (wpms > s->drain_peak_wpms) s->drain_peak_wpms = wpms > UINT32_MAX ? UINT32_MAX : (uint32_t)wpms;
            feed_win_at = now; feed_win_words = 0;
        }
    }
    feed_at = now; feed_est = used; feed_dirty = false;
}
/* One sleep. False when the hook refused or the clock did not move by a
 * poll interval (a clock only a delay advances): the caller then paces
 * with POLL_US exactly as before. */
static bool wait_sleep(struct savage2d *s, uint64_t *counter)
{
    uint64_t before = s->io.now_us(s->io.ctx);
    if (s->stream_sleep(s->stream_sleep_arg)) return false;
    uint64_t after = s->io.now_us(s->io.ctx);
    (*counter)++;
    s->sleep_us += after - before;
    /* fx-savageagp: the read that follows audits this sleep; the tick
     * length used by feed_covers_sleep follows the measured sleeps. */
    feed_slept = true; feed_slept_us += after - before;
    s->sleep_tick_us = s->sleep_tick_us ? (uint32_t)((3u * (uint64_t)s->sleep_tick_us + (after - before)) / 4u)
                                        : (uint32_t)(after - before);
    return after - before >= POLL_US;
}
static uint64_t deadline_left(const struct bci_budget *budget, uint64_t now)
{ return budget->deadline > now ? budget->deadline - now : 0; }
static bool final_observation(const struct bci_budget *budget)
{ return budget && budget->untimed; }
static uint32_t wait_bound_us(const struct bci_budget *budget)
{ return budget && budget->untimed ? RENDER3D_WAIT_US : WAIT_US; }
static unsigned wait_bound_polls(const struct bci_budget *budget)
{ return budget && budget->untimed ? RENDER3D_POLLS : SLICED_POLLS; }
static bool budget_expired(struct savage2d *s,const struct bci_budget *budget)
{
    if (budget && !budget->untimed && s->io.now_us(s->io.ctx)-budget->start>=WAIT_US) {
        s->reason="render3d_deadline"; return true;
    }
    return false;
}
static bool budget_read(struct savage2d *s,struct bci_budget *budget)
{
    if (budget_expired(s,budget)) return false;
    if (budget && budget->reads++>=wait_bound_polls(budget)) {
        s->reason="render3d_poll_limit"; return false;
    }
    if (budget) {
        /* Stream reads: gaps across commands and the fence count too. */
        uint64_t now=s->io.now_us(s->io.ctx);
        uint64_t *last=budget->untimed ? &s->stream.last_read_us : &budget->last;
        if (*last && now-*last>budget->max_gap) budget->max_gap=now-*last;
        *last=now;
    }
    return true;
}
/* X.Org xf86-video-savage 2.3.9 SavageGEReset (local copy savage_driver.c
 * 4393-4480; 4446-4449 for this chip family): the loop of up to nine CR66
 * bit-1 pulses ends when (ALT_STATUS_WORD0 & 0x0081ffff) == 0x00800000,
 * graphics engine idle (bit 23) and no FIFO entry (bits 16:0). X.Org calls
 * it only with from_timeout=0 (2694, 2889), after WaitIdleEmpty4 (4415,
 * 4435: 00e1ffff/00e00000), and its later waits (WaitIdleEmpty4 570,
 * WaitIdle4 619, Linux savagefb savage4_waitidle 291) still require bit 21.
 * So this test only proves that no 2D command or FIFO entry is pending.
 * Letting the CPU desktop draw meanwhile after an offscreen-only 3D hang is
 * a CiukiOS decision (fx-t29 lead decision), not upstream behaviour; the
 * strict idle stays required before any new BCI command. Savage3D/MX:
 * (STATUS_WORD0 & 0x0008ffff) == 0x00080000, the same as their full idle. */
static volatile uint8_t *registers; /* the production MMIO window (below) */
static bool ge_reset_idle(const struct savage2d *s, uint32_t raw)
{
    if (raw == UINT32_MAX) return false;
    if (s->chip == SAVAGE_3D || s->chip == SAVAGE_MX) return (raw & 0x0008ffffu) == 0x00080000u;
    return (raw & 0x0081ffffu) == 0x00800000u;
}
/* fx-savage16: GPU busy estimate (savage2d.h). Each helper takes the time
 * of a read the owner already made; none adds register access. */
static void gpu_proof_close(struct savage2d *s)
{
    if (s->gpu_proof_open && s->gpu_proof_seen>s->gpu_proof_since)
        s->gpu_busy_us+=s->gpu_proof_seen-s->gpu_proof_since;
    s->gpu_proof_open=false;
}
/* A queue-count read (MM48C60 bits 16:0). Words still queued prove the
 * engine busy since the previous proof: only this CPU adds words, and the
 * first read of every batch precedes its first word. An empty queue ends
 * the proof (the last command may still run, which is not proven). */
static void gpu_queue_read(struct savage2d *s,uint32_t used,uint64_t now)
{
    if (!s->gpu_proof_open) return;
    if (used) s->gpu_proof_seen=now;
    else gpu_proof_close(s);
}
/* The ring's oldest pending event read at `now`: still pending proves the
 * engine busy (its batch was fully queued before); complete ends both.
 * fx-hlperf: the oldest pending batch proves the engine busy from the
 * previous proof only if it was queued by then (the engine runs batches in
 * order, so it held that batch the whole time); a batch queued after it
 * proves only [its queueing, now]: the gap before it is unproven (the
 * earlier batches may have finished long before). */
static void gpu_ring_read(struct savage2d *s,uint64_t now)
{
    if (s->drm_count) {
        uint64_t queued=s->drm_ring[s->drm_head].queued_us;
        if (queued>now) queued=now;
        if (s->gpu_proof_open && queued>s->gpu_proof_seen) gpu_proof_close(s);
        if (!s->gpu_proof_open) { s->gpu_proof_open=true; s->gpu_proof_since=queued; }
        s->gpu_proof_seen=now;
        return;
    }
    gpu_proof_close(s);
    if (s->gpu_pending_open && now>s->gpu_pending_since) s->gpu_pending_us+=now-s->gpu_pending_since;
    s->gpu_pending_open=false;
}
/* fx-hlperf: a queued batch is the engine's work from now; it proves
 * nothing about the time since the last proof (an open proof is not
 * extended to now: gpu_ring_read decides with the batch's queue time). */
static void gpu_ring_queued(struct savage2d *s,uint64_t now)
{
    if (!s->gpu_pending_open) { s->gpu_pending_open=true; s->gpu_pending_since=now; }
    if (!s->gpu_proof_open) { s->gpu_proof_open=true; s->gpu_proof_since=now; s->gpu_proof_seen=now; }
}
static void gpu_ring_reset(struct savage2d *s)
{ gpu_proof_close(s); s->gpu_pending_open=false; }
void savage2d_gpu_split(struct savage2d *s,uint64_t now)
{
    if (!s) return;
    if (!s->active || s->quarantined) { gpu_ring_reset(s); return; }
    if (s->gpu_proof_open) {
        if (s->gpu_proof_seen>s->gpu_proof_since) s->gpu_busy_us+=s->gpu_proof_seen-s->gpu_proof_since;
        s->gpu_proof_since=s->gpu_proof_seen;
    }
    if (s->gpu_pending_open && now>s->gpu_pending_since) {
        s->gpu_pending_us+=now-s->gpu_pending_since; s->gpu_pending_since=now;
    }
}
static int wait_idle_budget(struct savage2d *s,struct bci_budget *budget)
{
    s->idle_waits++;
    bool first = !s->status_logged;
    struct { uint64_t us; uint32_t value; } samples[STATUS_SAMPLES];
    unsigned count = 0;
    uint32_t old_mask = s->idle_mask;
    /* f2-92: a display-service wait polls in 1 ms slices and releases the
     * presenter lock between them (never during setup or the self-test). */
    bool sliced = s->pause && !initializing && !probing;
    unsigned polls = first ? INITIAL_POLLS : final_observation(budget) ? RENDER3D_POLLS : sliced ? SLICED_POLLS : WAIT_POLLS;
    uint32_t interval = first ? INITIAL_POLL_US : POLL_US;
    const uint32_t bound = wait_bound_us(budget);
    /* Buffer status diagnostics until after the polling budget. At 38400
     * baud a single log can exceed the entire wait. */
    uint64_t start = s->io.now_us(s->io.ctx), slice = start, yielded = start;
    const bool untimed = final_observation(budget);
    const bool may_sleep = wait_may_sleep(s, budget);
    int result = -EIO;
    bool last_idle = false;
    uint64_t busy_read = 0, done_read = 0; /* fx-savage16 */
    for (unsigned i = 0; i < polls; i++) {
        bool final = false;
        /* No pacing before the first read of a new idle check. Reset has
         * already settled; only consecutive busy reads need the interval. */
        if (i) {
            uint64_t now = s->io.now_us(s->io.ctx), elapsed = now - start;
            /* A stream wait is bounded by its window's shared deadline. */
            bool over = untimed ? now >= budget->deadline : elapsed >= bound;
            /* fx-savprobe: a timed wait also ends on one last read taken
             * after its bound, never on the clock alone: time taken from
             * this loop between two reads (an interrupt, an SMI) is not
             * the engine's, and upstream decides a timeout on a status
             * read (Linux v6.1 savage_bci.c wait loops; X.Org WaitIdle). */
            final = over; /* paced, then one last read */
            if (sliced && now - slice >= SLICE_US) {
                /* The engine runs on; the next read follows the usual pacing. */
                s->pauses++;
                (void)s->pause(s->pause_arg);
                slice = s->io.now_us(s->io.ctx);
            }
            stream_yield_slice(s, budget, now, &yielded);
            uint32_t delay = interval;
            uint64_t left = untimed ? deadline_left(budget, now) : elapsed < bound ? bound - elapsed : 0;
            if (!final && delay > left) delay = (uint32_t)left;
            /* fx-kstall: completion waits give up the CPU after a short
             * spin even when the FIFO is empty (raster work can remain). */
            if (!final && may_sleep && elapsed >= SLICE_US / 2u &&
                wait_sleep(s, &s->idle_sleeps))
                yielded = s->io.now_us(s->io.ctx);
            else if (s->io.delay_us(s->io.ctx, delay)) { s->reason = "delay_failed"; break; }
        }
        if (!budget_read(s,budget)) break;
        uint32_t status = s->io.read32(s->io.ctx, s->status_reg);
        s->mmio_reads++;   /* fx-q3cpu round 5: the strict idle proof stays on MMIO */
        s->last_raw = status;
        uint64_t elapsed = s->io.now_us(s->io.ctx) - start;
        feed_observe(s, status, start + elapsed);
        if (first && count < STATUS_SAMPLES) {
            samples[count].us = elapsed; samples[count].value = status; count++;
        }
        /* Retain the original fault value if later idle proof permits CPU
         * fallback on an already quarantined engine. */
        if (!s->quarantined) s->status = status;
        s->status_logged = true;
        bool idle = idle_status(s, status);
        last_idle = idle;
        bool complete = !s->event_pending;
        if (s->event_pending && status != UINT32_MAX) {
            s->event_status = s->io.read32(s->io.ctx, savage_family_event_reg(s->chip));
            s->mmio_reads++;
            /* One owner, one outstanding event. BIOS zero, another tag and
             * dead MMIO are never proof that this packet has executed. */
            complete = s->event_status != UINT32_MAX &&
                (uint16_t)s->event_status == s->event_tag;
            if (s->event_status == UINT32_MAX) { s->reason = "dead_event_mmio"; break; }
        }
        if (idle && complete) {
            s->event_pending = false;
            s->drm_open = false;   /* fx-q3cpu round 7: strict idle covers unfenced 3D words */
            done_read = start + elapsed;
            result = 0; break;
        }
        if (status != UINT32_MAX) busy_read = start + elapsed;
        if (status == UINT32_MAX || (!untimed && elapsed >= bound) || final) break;
    }
    s->poll_us += s->io.now_us(s->io.ctx) - start;
    /* fx-savage16: a synchronous job, never beside an outstanding ring. */
    if (busy_read && !s->gpu_pending_open) {
        s->gpu_busy_us += busy_read - start;
        s->gpu_pending_us += (done_read ? done_read : busy_read) - start;
    }
    if (first && count) {
        klog("[accel] savage status reg=%05x raw=%08x", s->status_reg, samples[0].value);
        for (unsigned i = 0; i < count; i++)
            klog("[accel] savage status sample=%u us=%llu raw=%08x", i, samples[i].us, samples[i].value);
    }
    if (!old_mask && s->idle_mask)
        klog("[accel] savage idle mask=%08x value=%08x", s->idle_mask, s->idle_value);
    if (result && !s->reason)
        s->reason = s->event_pending && last_idle ? "event_timeout" : "idle_timeout";
    s->cpu_safe = !result;
    return result;
}
static int wait_idle(struct savage2d *s) { return wait_idle_budget(s,0); }
static int fault(struct savage2d *s)
{
    if (!s->quarantined) {
        /* Snapshot before cursor/MMIO teardown, only with proven idle.
         * This buffers reads: no serial output or yield inside a probe. */
        if (initializing) init_failure_readback(s);
        s->quarantined = true; s->active = false; s->timeouts++;
        bciwc_contain(s, s->render3d_hang ? "runtime_hang" : "runtime_fault");   /* fx-bciwc round 2 */
        /* Cursor is not an engine writer; hide it without touching scanout.
         * Never reset/re-enable or release an engine with unproven idle. */
        if (s->ddx) (void)savage_ddx_cursor_quiesce(s->ddx);
        /* fx-deskaccel round 3: the CPU fallback draws row 0; show it again
         * (a display start register write, no engine access). */
        if (s->scanout_row && s->ddx) { savage_ddx_scanout_home(s->ddx); s->scanout_row=0; }
        if (s->io.fault) s->io.fault(s->io.ctx);
        /* f2-92: a drawing request's failure flips the indicator; the
         * records are emitted after the presenter lock is released. */
        if (!initializing && !probing) runtime_fault(s);
        /* fx-hangdiag: the breadcrumb's event (a store and a port write,
         * no record or wait here); the containment above is unchanged. */
        if (!initializing && !probing && hangdiag_event) hangdiag_event(HD_EVENT_GPU, "savage", s->reason ? s->reason : "fault");
    }
    s->fallbacks++;
    return -EIO;
}
static int fail(struct savage2d *s, const char *reason)
{ s->reason = reason; return fault(s); }

/* The upstream DDX owns the only reset register program. */
static int reset_engine(struct savage2d *s)
{
    uint64_t start=s->io.now_us(s->io.ctx);
    int e=s->ddx ? savage_ddx_reset(s->ddx) : -ENODEV;
    s->reset_us+=s->io.now_us(s->io.ctx)-start;
    s->event_pending=false; /* the reset invalidated the old completion tag */
    feed_restart();          /* fx-savageagp: the queue was emptied by the reset */
    /* fx-q3cpu round 5: SavageGEReset does not reprogram MM48C0C and the
     * pulse may stop the status updates: the DRM waits read the registers
     * again until a restart re-qualifies the page (start_engine). */
    s->shadow_on=false;
    /* fx-q3cpu round 7: the same for the frame-buffer status area. */
    s->area_on=false; s->drm_open=false;
    if (e) {s->reason="upstream_reset";s->cpu_safe=false;}
    return e;
}

/* Reset and readiness register programs belong solely to the upstream DDX.
 * The owner still requires its own fresh CPU-access proof before release. */
static uint32_t status_raw(struct savage2d *s)
{
    uint32_t raw = s->io.read32(s->io.ctx, s->status_reg);
    (void)s->io.delay_us(s->io.ctx, POLL_US); /* keeps the next read paced */
    return raw;
}

/* fx-q3cpu round 7 (lead decision 2026-11-22 04:38 item 1): the DDX's 2D
 * waits on the status shadow with display3d.cfg shadow=1, X's Option
 * "ShadowStatus" "on". Without DRI, X hooks ShadowWaitQueue/ShadowWait at
 * ScreenInit and they read the frame-buffer status area
 * (xf86-video-savage 2.3.9 savage_driver.c 3192-3219, 455-475, 429-452);
 * with DRI they read the DRM's page (savage_dri.c 658-686, 3304-3307), the
 * X server and the DRM sharing one event counter through the page's word
 * 1023 under the DRI lock (savage_dri.c 270-320, Linux savage_bci.c
 * 179-201). Here the owner is that lock and that counter: around each
 * drawing entry it hands the DDX its last tag (SAVAGEWakeupHandler) and
 * takes the DDX's back (SAVAGEBlockHandler), so the owner's tags and the
 * DDX's form one sequence and no ShadowWait can match a stale word.
 * Only while no DRM work is outstanding (no ring entry, no event, no
 * unfenced 3D words): the ring reconciles tags by exact match and
 * ShadowWait's WAIT is for the 2D engine only, so with 3D work queued the
 * 2D waits read the registers (the round-5 rule).
 * fx-q3cpu round 8 (lead decision 2026-11-22 08:21 item 1): with auto too,
 * whenever the DRI page is on. Without the option (ConfigShadowStatus
 * FALSE) SAVAGEDRIScreenInit turns ShadowStatus on for direct rendering
 * (savage_dri.c 649-654) and SavageScreenInit then hooks the same waits:
 * "If shadow status was enabled for DRI, hook up the shadow waiting
 * functions now. else if (psav->ShadowStatus && !psav->ConfigShadowStatus)
 * { WaitQueue = ShadowWaitQueue; WaitIdle = ShadowWait; WaitIdleEmpty =
 * ShadowWait; }" (savage_driver.c 3302-3307). shadow=0 is Option
 * "ShadowStatus" "off" (ForceShadowStatus, savage_dri.c 650): no page, so
 * the registers; the frame-buffer area stays shadow=1's alone. */
#define DDX_SHADOW_US 500000u   /* xddx.h XDDX_ENGINE_BUDGET_US: X's MAXLOOP "0.5 secs" */
static volatile uint32_t *area_words(const struct savage2d *s)
{ return s->cursor ? (volatile uint32_t *)(s->cursor+SAVAGE_SHADOW_AREA_OFFSET) : 0; }
static volatile uint32_t *ddx_location(const struct savage2d *s)
{
    if (!s->ddx || s->event_pending || s->drm_count || s->drm_open) return 0;
    if (s->shadow_on) return s->shadow;
    return s->area_config && s->area_on ? area_words(s) : 0;
}
static void ddx_wake(struct savage2d *s)
{
    volatile uint32_t *at=ddx_location(s);
    s->ddx_status=0;
    if (!at) return;
    s->ddx_deadline=s->io.now_us(s->io.ctx)+DDX_SHADOW_US;
    s->ddx_status=at;
    if (savage_ddx_shadow_waits(s->ddx,true,s->event_tag)) { s->ddx_status=0; return; }
    s->ddx_shadow_ops++;
}
static void ddx_block(struct savage2d *s)
{
    if (!s->ddx_status) return;
    uint16_t counter=savage_ddx_shadow_counter(s->ddx);
    if (counter!=s->event_tag) { s->ddx_tags+=(uint16_t)(counter-s->event_tag); s->event_tag=counter; }
    (void)savage_ddx_shadow_waits(s->ddx,false,0);
    s->ddx_status=0;
}
const char *savage2d_area_eligible(const struct savage2d *s,enum savage_chip chip,uint32_t cob_offset,
                                   const uint8_t *cursor,uint32_t cursor_offset)
{
    (void)s;
    /* This optional framebuffer area retains its SuperSavage qualification;
     * the DRI page is enabled separately for every DRI class. The area needs the
     * COB for its threshold rule (bciThresholdHi, savage_driver.c 1926-1941). */
    if (chip!=SAVAGE_SUPER) return "chip";
    if (!cob_offset) return "no_cob";
    if (!cursor || !cursor_offset || (cursor_offset&4095u)) return "no_cursor";
    return 0;
}
static int sync_engine(void *ctx)
{
    struct savage2d *s = ctx;
    if (s->quarantined) {
        /* One final observation, then cache either result. Never poll the
         * quarantined engine at frame rate, even if it remains unsafe. */
        if (!s->final_idle_checked) {
            s->final_idle_checked = true;
            if (s->submitted && s->status_ready && !s->cpu_safe) {
                s->io.drain(s->io.ctx);
                /* fx-t29: a fresh look must still show the graphics engine
                 * idle and empty to keep the 3D-only containment. */
                if (wait_idle(s) && s->render3d_hang && !s->render3d_reset && s->ge_idle && raw_observed(s))
                    s->ge_idle = ge_reset_idle(s, s->last_raw);
            }
        }
        return s->cpu_safe || lockup_fallback(s) ? 0 : -EIO;
    }
    if (s->cpu_safe) return 0;
    if (!s->status_ready) return s->cpu_safe ? 0 : -EIO;
    s->io.drain(s->io.ctx);
    /* fx-q3cpu round 7: a marked copy's wait is EXA's exaWaitSync ->
     * WaitMarker = SavageEXASync -> WaitIdleEmpty, ShadowWait with
     * shadow=1 (savage_exa.c SavageEXASync; savage_driver.c 3211-3213) or,
     * since round 8, with the DRI page on (3302-3307). */
    if (s->mark_pending && ddx_location(s)) {
        ddx_wake(s);
        bool shadow=s->ddx_status!=0;
        int e=shadow ? savage_ddx_sync(s->ddx) : 0;
        ddx_block(s);
        if (shadow) {
            if (e) return fail(s,"upstream_sync");
            s->mark_pending=false; s->cpu_safe=true;
            return 0;
        }
    }
    if (wait_idle(s)) return fault(s);
    return 0;
}
/* fx-deskmotion2: a marked copy (copy_mark) still queued is waited for
 * before any entry that needs the engine idle (3D DRM queue and restore,
 * cache transfer), as EXA waits for its marker before anything that is not
 * another queued engine operation (xorg-server 1.7.7 exa.c exaWaitSync).
 * 0, or the sync's -EIO (fault(): quarantined). */
static int settle_marked(struct savage2d *s)
{
    if (!s->mark_pending) return 0;
    s->mark_pending=false;
    return s->cpu_safe || s->quarantined || s->event_pending ? 0 : sync_engine(s);
}
/* fx-t26 (lead decision 2026-11-06; T23 img26: a 640x480 3D clear timed
 * out with MM48C60=07400000 and the plain fault() quarantined 2D for the
 * whole boot, every later "recover ... refused reason=engine_fault").
 * A 3D command whose completion is not proven is reset at once, while the
 * 3D caller still holds the presenter and before fault() gives up the
 * leases: reset_engine()'s CR66 bit-1 pulse, 10 ms each way (X.Org
 * SavagePreInit / SavageInitialize2DEngine), then one fresh idle
 * observation; the event tag died with the reset. With idle proven,
 * fault() releases every lease cleanly. Either way the fault is the 3D
 * owner's: the bounded render3d recovery (savage2d_recoverable, two a
 * boot) re-initialises 2D with a full activation and self-test, and an
 * engine that still cannot prove idle leaves the desktop on the DIB path. */
/* fx-t26 lead decision (both resets failed): the job's whole target range
 * must be known and disjoint from the scanout and the cursor page. */
static bool span_disjoint(uint32_t first, uint32_t end, uint32_t base, uint32_t bytes)
{ return end <= base || first >= base + bytes; }
/* fx-t29 review: judged on the hung job's saved range (hang_first/end), so
 * a later mode (larger scanout) re-checks the same job. */
static bool hang_target_offscreen(const struct savage2d *s)
{
    if (!s->fb || s->hang_end <= s->hang_first || !s->fb->pitch) return false;
    uint32_t scanout = s->fb->pitch * s->fb->height;
    if (!span_disjoint(s->hang_first, s->hang_end, s->offset, scanout)) return false;
    return !s->cursor_offset || span_disjoint(s->hang_first, s->hang_end, s->cursor_offset, 4096u);
}
/* X.Org savage falls back to software drawing after an engine lockup. Here
 * only when no outstanding engine write can reach a visible pixel: the hung
 * command was a 3D job proven offscreen (submitted after a 2D completion
 * proof, so nothing 2D is queued) and no reset could prove idle. 2D
 * acceleration stays off for the boot (savage2d_recoverable). */
/* fx-t29 (directive item 3: a 3D fault must not switch 2D off while the 2D
 * engine passes its own checks). The vendor reset left the graphics engine
 * idle with an empty FIFO (X.Org SavageGEReset's success test) but the whole
 * engine was not proven idle: only the 3D unit is unproven, and the hung job
 * was proven to target offscreen 3D memory alone. Nothing queued can reach a
 * visible pixel, so the CPU desktop draws and the bounded 2D recovery may
 * re-initialise the engine; its activation still requires the strict idle
 * and the BCI self-test before 2D acceleration returns. */
static bool ge_contained(const struct savage2d *s) { return savage2d_render3d_contained(s); }
/* An all-ones read through an unmapped production window observed nothing:
 * never a reason to drop the containment (fx-t29 review). */
static bool raw_observed(const struct savage2d *s)
{ return s->last_raw != UINT32_MAX || s != &engine || registers; }
/* fx-t29 review: the fx-t26 lockup record, once. */
static void confirm_lockup(struct savage2d *s)
{
    if (s->lockup_confirmed || !s->render3d_hang || s->render3d_reset) return;
    s->lockup_confirmed = true; s->ge_idle = false;
    uint32_t scanout = s->fb ? s->fb->pitch * s->fb->height : 0;
    klog("[accel] savage lockup cpu=%s target=%08x-%08x scanout=%08x-%08x cursor=%08x status=%08x accel2d=off scope=boot",
        s->hang_offscreen ? "software" : "blocked", s->hang_first, s->hang_end,
        s->offset, s->offset + scanout, s->cursor_offset, s->hang_status);
}
static bool lockup_fallback(const struct savage2d *s)
{
    return (s->quarantined && s->render3d_hang && !s->render3d_reset && s->lockup_confirmed &&
        s->hang_offscreen && !s->cpu_safe) || ge_contained(s);
}
/* fx-t29 review: a lease proof accepts the 3D-only containment only inside
 * runtime_stop's own release, after its final observation; a fault keeps
 * the MMIO leases (and the register window) with this driver. */
static bool stop_releasing;
static bool lease_quiet(void)
{ return !(engine.submitted && !engine.cpu_safe) || (stop_releasing && ge_contained(&engine)); }
/* fx-gq3 (T23 dc333585, 2026-11-20, docs/validation/fx-gq3.md): Quake III's
 * first match frame (a 12 MB texture burst on the Mesa ring) and the whole
 * machine stopped; the network log simply ended, with no fault, panic or
 * watchdog record. Every wait on that path is bounded (TSC deadline and
 * poll count), and the one step that touches a hung chip without a bound
 * the CPU controls is the CR66 reset below (X.Org SavageGEReset with
 * from_timeout, the same pulses): it runs while the presenter's preemption
 * hold keeps every other task, netlog's included, off the CPU, and the
 * fault record waited for the presenter to be released. If the engine
 * held the bus, the reset or the idle check after it never returned and
 * nothing said why. A runtime job now names the late event and the hang
 * before the reset, and sleeps HANG_NOTICE_FLUSH_MS (presenter released,
 * the claim kept, as every backpressure sleep does) so the log writers
 * send the line first. Qualification and probes have no notice hook. */
#define HANG_NOTICE_FLUSH_MS 100u
#define EVENT_LATE_US (RENDER3D_WAIT_US / 2u)
static bool stream_notice(struct savage2d *s, unsigned flush_ms, const char *fmt, ...)
{
    if (!s->stream_notice || initializing || probing) return false;
    char line[256];
    va_list ap; va_start(ap, fmt); kvsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    s->stream_notice(s->stream_notice_arg, line, flush_ms);
    return true;
}
static int render3d_hang(struct savage2d *s)
{
    if (s->quarantined) return -EIO;
    bciwc_contain(s, "runtime_hang");   /* fx-bciwc round 2: before the reset and the state replay */
    /* fx-q3submit: words that never reached the engine are dropped with the
     * hung stream; like the ring's tickets after a reset, theirs never
     * complete (the 3D owner ends the client). */
    drm_submitq_discard(&s->defer); s->defer_blocked=false;
    s->render3d_hang = true; s->render3d_reset = false; s->ge_idle = false;
    s->hang_shadow=s->shadow_on;
    /* The failing wait's own last read, not the retained completed status. */
    s->hang_status = s->last_raw ? s->last_raw : s->status;
    s->hang_first = s->render3d_first; s->hang_end = s->render3d_end;
    /* fx-agpport Part B: a ring that still holds an unproven presentation
     * copy targets the scanout as well as the 3D heap. Widen the hung
     * job's range so the offscreen-only proof (and the CPU desktop it
     * allows) is never claimed for it. */
    if (s->drm_visible > s->drm_done && s->fb && s->fb->pitch) {
        uint32_t scanout_end = s->offset + s->fb->pitch * s->fb->height;
        if (s->hang_end <= s->hang_first) { s->hang_first = s->offset; s->hang_end = scanout_end; }
        if (s->offset < s->hang_first) s->hang_first = s->offset;
        if (scanout_end > s->hang_end) s->hang_end = scanout_end;
    }
    s->hang_offscreen = hang_target_offscreen(s);
    const char *why = s->reason ? s->reason : "idle_timeout";
    /* fx-savageagp: whether the engine stopped consuming (the status word
     * frozen with entries queued or an engine busy) and whether the AGP
     * texture heap was bound: the class of the freeze, said before the
     * reset like the 3d-hang line below. */
    if (s->stream_notice && s->feed_raw_since) {
        uint64_t now = s->io.now_us(s->io.ctx);
        uint32_t raw = s->feed_raw, bits = FEED_ENGINE_BITS(s);
        uint64_t unchanged = now - s->feed_raw_since;
        bool frozen = raw != UINT32_MAX && ((raw & s->fifo_mask) || (raw & bits) != (s->idle_value & bits)) &&
            unchanged >= RENDER3D_WAIT_US / 5u;
        if (frozen) s->frozen_stops++;
        if (stream_notice(s, 0,
                "[accel] savage feed-stop status=%08x queued=%u frozen=%u unchanged_us=%llu consumed_ago_us=%llu drain_wpms=%u agp=%u",
                raw, raw & s->fifo_mask, frozen ? 1u : 0u, (unsigned long long)unchanged,
                (unsigned long long)(s->last_consumed_us ? now - s->last_consumed_us : 0), feed_rate(s), s->agp_heap ? 1u : 0u))
            s->hang_notices++;
    }
    /* fx-gq3: the cause leaves before the chip is touched again. */
    if (stream_notice(s, HANG_NOTICE_FLUSH_MS,
            "[accel] savage 3d-hang reason=%s status=%08x event=%08x expected=%04x ring=%u done=%llu tail=%llu stage=%s target=%08x-%08x scanout_pending=%u reset=next",
            why, s->hang_status, s->event_status, s->event_tag, s->drm_count,
            (unsigned long long)s->drm_done, (unsigned long long)s->drm_tail,
            s->stream.stage ? s->stream.stage : "-", s->hang_first, s->hang_end,
            s->drm_visible > s->drm_done ? 1u : 0u))
        s->hang_notices++;
    int e = -ENODEV;
    s->reset3d_done=false; s->reset3d_error=-ENODEV; s->reset3d_step="ddx_unavailable";
    s->reset_cr66_before=s->reset_cr66_after=0;
    if (s->touched && s->io.read_port && s->io.write_port) {
        s->reason = 0;
        /* H2: the raw status at every step, for the next T23 log. */
        s->reset_raw[0] = s->hang_status; s->reset_raw[1] = s->reset_raw[2] = s->reset_raw[3] = 0;
        s->reset_cr66_before=port_cr_read(s,0x66);
        s->reset3d_step="upstream_ge_cr66";
        e = reset_engine(s);
        s->reset3d_done=!e;
        s->reset_cr66_after=port_cr_read(s,0x66);
        if (!e) s->reset_raw[1] = status_raw(s);
        /* Do not add a second independent 3D reset around the DDX. */
        int e3d=e;
        if (!e) s->reset_raw[2]=s->reset_raw[1];
        if (!e) {
            s->event_pending = false; e = wait_idle(s);
            s->reset_raw[3] = s->last_raw;
            /* fx-t29: the whole engine did not prove idle; X.Org's own reset
             * test may still show the graphics engine idle and empty. */
            if (e) s->ge_idle = !e3d && ge_reset_idle(s, s->last_raw);
        }
        else s->cpu_safe = false;
        if (!e && s->render3d_restore) (void)s->render3d_restore(s->render3d_restore_ctx);
    }
    s->hang_reset_error = e;
    s->reset3d_error=e;
    s->render3d_reset = !e;
    s->reason = why;
    s->render3d_fault = true;
    if (s == &engine) recover_pending = true;
    return fault(s);
}
static int send_bci_domain(struct savage2d *s, const uint32_t *words, unsigned n, uint32_t wait, bool render3d)
{
    /* A DRI status page must prove a fresh event on every supported class,
     * as upstream ShadowWait/emit_event do, never the initial zero tag. */
    bool event=s->supersavage || s->shadow_requested;
    if (n > BCI_FIFO_WORDS - (event ? 2u : 0u)) return -EINVAL;
    if (sync_engine(s)) return -EIO;
    feed_restart();   /* fx-savageagp: words outside the feed accounting */
    if (event) {
        s->event_before = s->io.read32(s->io.ctx, savage_family_event_reg(s->chip));
        if (s->event_before == UINT32_MAX) return fail(s, "dead_event_mmio");
        s->event_tag = (uint16_t)(s->event_before + 1u);
        if (!s->event_tag) s->event_tag = 1;
        s->event_pending = true;
    }
    s->io.drain(s->io.ctx);
    s->cpu_safe = false;
    s->submitted = true;
    for (unsigned i = 0; i < n; i++) s->io.write32(s->io.ctx, SAVAGE_BCI + i * 4, words[i]);
    if (event) {
        /* X.Org ShadowWait / DRM emit_event: wait for the selected engines before
         * publishing the parser tag. Poll the MMIO tag without shadow DMA.
         * Keep the burst consecutive and below the no-COB on-chip capacity. */
        s->io.write32(s->io.ctx, SAVAGE_BCI + n * 4, wait);
        s->io.write32(s->io.ctx, SAVAGE_BCI + (n + 1) * 4, BCI_EVENT | s->event_tag);
    }
    /* UC read flushes posted command writes before observing completion. */
    int err;
    if (render3d) {
        /* fx-savprobe: a 3D packet's completion is waited for like a 3D
         * stream's (the block comment at RENDER3D_WAIT_US: upstream bounds
         * a 3D wait by seconds, Linux v6.1 savage_bci.c
         * SAVAGE_DEFAULT_USEC_TIMEOUT 1 s and SAVAGE_EVENT_USEC_TIMEOUT
         * 5 s, never by the 20 ms of one 2D fill): one deadline of
         * RENDER3D_WAIT_US and a last read after it. An engine that is
         * still drawing after 20 ms (a clear right after a mode change, a
         * triangle while the 2D engine finishes the desktop's fill) is
         * working, not hung; one that never completes is contained by
         * render3d_hang as before. No yield or sleep: the caller holds
         * the presenter across this global-state transition. */
        uint64_t start = s->io.now_us(s->io.ctx), last = s->stream.last_read_us;
        void (*yield)(void *) = s->stream_yield;
        int (*sleep)(void *) = s->stream_sleep;
        s->stream_yield = 0; s->stream_sleep = 0; s->stream.last_read_us = 0;
        struct bci_budget budget = {.untimed = true, .deadline = start + RENDER3D_WAIT_US, .yield_after = start + WAIT_US};
        err = wait_idle_budget(s, &budget);
        s->stream_yield = yield; s->stream_sleep = sleep; s->stream.last_read_us = last;
    } else err = wait_idle(s);
    if (event && initializing)
        init_record("event", savage_family_event_reg(s->chip), 32, s->event_tag, s->event_status);
    if (err) return render3d ? render3d_hang(s) : fault(s);
    return 0;
}
int savage2d_render3d_packet(struct savage2d *s, const uint32_t *words, unsigned n)
{
    if (!s || !words || !n || n>30) return -EINVAL;
    if (!s->active || s->quarantined) return -EIO;
    if (!s->render3d_qualified || s->chip!=SAVAGE_SUPER) return -EOPNOTSUPP;
    /* No sliced wait may release presenter halfway through a global-state
     * transition. This <=32-word burst retains both-engine idle/event proof. */
    int (*pause)(void *)=s->pause; s->pause=0;
    /* A pending 2D completion is the 2D engine's own fault, never a 3D hang. */
    int e=sync_engine(s);
    if (!e) e=send_bci_domain(s,words,n,BCI_WAIT_2D|0x00010000u,true);
    s->pause=pause;
    return e;
}
/* Cleanup capability, not drawing admission: only the exact shared-state
 * give-back packet, after strict idle, while the retained presenter is held.
 * Lease/mode teardown may already have withdrawn 3D qualification. */
int savage2d_drm_restore(struct savage2d *s,uint32_t mask,const uint32_t bitmap[4])
{
    if (s && settle_marked(s)) return -EIO;   /* fx-deskmotion2 */
    if (!s || !bitmap || !s->active || s->quarantined || !s->cpu_safe || s->event_pending ||
        !savage_family_dri(s->chip)) return -EIO;
    const uint32_t words[]={0x960100d7u,mask,0x960400e2u,bitmap[0],bitmap[1],bitmap[2],bitmap[3]};
    int (*pause)(void *)=s->pause;s->pause=0;
    int e=send_bci_domain(s,words,ARRAY_SIZE(words),BCI_WAIT_2D|0x00010000u,true);
    s->pause=pause;return e;
}

/* Visible rows, or entirely within the engine-only offscreen lease. */
static bool valid_rect(struct savage2d *s, const struct fb_rect *r)
{
    if (!fbdev_rect_valid(r) || r->x < 0 || r->y < 0 || r->width <= 0 || r->height <= 0 ||
        (uint32_t)(r->x + r->width) > s->width) return false;
    uint32_t top = (uint32_t)r->y, bottom = top + (uint32_t)r->height;
    return bottom <= s->height ||
        (s->rows > s->height && top >= s->offscreen_first && bottom <= s->rows);
}
/* f2-92: wait until `need` more entries fit the 32-entry on-chip queue
 * plus the command overflow buffer, if any (fx-savagecob: Linux v6.1
 * savage_bci_wait_fifo_s4 maxUsed = cob_size + 32 - n; without a COB
 * X.Org sets bciThresholdHi = 32, savage_driver.c:1926). X.Org's
 * WaitQueue4 polls the same used count (savage_driver.c:501-516);
 * savagefb's savage4_waitfifo too. Same deadline, pacing and slices as the
 * completion wait. */
static bool fifo_busy; /* the last queue read showed used entries */
/* A credit wait: every read in it showed the queue above the threshold, so
 * the engine was busy throughout (fx-savage16; an outstanding ring already
 * counts that time). */
static void gpu_fifo_waited(struct savage2d *s,uint64_t us)
{
    s->fifo_wait_us+=us;
    if (!s->gpu_pending_open) { s->gpu_busy_us+=us; s->gpu_pending_us+=us; }
}
static unsigned fifo_free; /* entries known free since that read */
/* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 5): Linux v6.1.100
 * savage_bci_wait_fifo_shadow (savage_bci.c 53-79), selected by
 * savage_do_init_bci when the X server gave the DRM a status page
 * (858-878). The chip rewrites status word 0 of the page when the queue
 * crosses the MM48C10 thresholds that SavageInitialize2DEngine programs
 * from bciThresholdLo/Hi (savage_accel.c 166-170; savage_driver.c
 * 1937-1939: hi = COB/4 + 32 - 2560, lo = hi - 2560, "max command size:
 * 2560 entries"), so the page is not an exact count: a word-0 count below
 * bci_threshold_hi admits the COB's guaranteed room, cob_size +
 * SAVAGE_BCI_FIFO_SIZE - threshold_hi entries (the bound the DRM's own
 * SAVAGE_BCI_DEBUG check states at 61), never the exact free count an
 * MMIO read gives; and as the DRM waits once per BEGIN_BCI, at most one
 * faked-DMA page (SAVAGE_DMA_PAGE_SIZE, 1024 words) per read
 * (savage_fake_dma_flush, savage_bci.c 523-558), so a word-0 update that
 * lags the threshold crossing by less than two pages of PIO (about 0.9 ms
 * at 0.45 us per UC write) can never overrun the COB; the qualification
 * bounds that lag (SHADOW_LATENCY_US). X's ShadowWaitQueue applies the same rule to the 2D
 * queue (savage_driver.c 454-474). The read is RAM, not the chip over the
 * bus. Every CiukiOS bound is the MMIO wait's: the window deadline or
 * WAIT_US, the read cap, presenter slices, stream yields and the final
 * observation. A sleep needs the floor the page proves: a count at or
 * above threshold_hi is rewritten only when the queue falls below
 * threshold_lo, so threshold_lo entries are queued meanwhile, and the
 * sleep is taken only when those cover two ticks at the measured drain
 * rate (fx-savageagp's feed rule, feed_covers_sleep). Page reads are not
 * classified by feed_observe (word 0 is a threshold snapshot, not the
 * engine's present state); they are counted in shadow_reads/shadow_waits. */
static int fifo_space_shadow(struct savage2d *s, unsigned need, struct bci_budget *budget)
{
    const unsigned capacity = BCI_FIFO_WORDS + s->cob_entries;
    const unsigned credit = capacity > s->shadow_hi ? capacity - s->shadow_hi : 0;
    if (!credit || need > credit) { s->reason = "shadow_credit"; return -EIO; }
    uint64_t start = s->io.now_us(s->io.ctx), slice = start, yielded = start;
    bool sliced = s->pause && !initializing && !probing;
    const bool untimed = final_observation(budget);
    const uint32_t bound = wait_bound_us(budget);
    const unsigned polls = wait_bound_polls(budget);
    const bool may_sleep = wait_may_sleep(s, budget);
    bool waited = false;
    for (unsigned i = 0; i < polls; i++) {
        bool final = false;
        if (i) {
            uint64_t now = s->io.now_us(s->io.ctx);
            bool over = untimed ? now >= budget->deadline : now - start >= bound;
            if (over && !untimed) break;
            final = over;
            if (sliced && now - slice >= SLICE_US) {
                s->pauses++;
                (void)s->pause(s->pause_arg);
                slice = s->io.now_us(s->io.ctx);
            }
            stream_yield_slice(s, budget, now, &yielded);
            if (!final && may_sleep && feed_covers_sleep(s, s->shadow_lo) && wait_sleep(s, &s->fifo_sleeps))
                yielded = s->io.now_us(s->io.ctx);
            else if (s->io.delay_us(s->io.ctx, POLL_US)) { s->reason = "delay_failed"; goto failed; }
            feed_slept = false; feed_slept_us = 0; /* no MMIO read audits a sleep here */
        }
        if (!budget_read(s, budget)) goto failed;
        uint32_t used = s->shadow[0] & s->fifo_mask;
        s->shadow_reads++;
        fifo_busy = false;   /* RAM reads need no MMIO pacing */
        if (used < s->shadow_hi) {
            fifo_free = credit < DMA_PAGE_WORDS ? credit : DMA_PAGE_WORDS;
            if (waited) gpu_fifo_waited(s, s->io.now_us(s->io.ctx) - start);
            return 0;
        }
        fifo_free = 0;
        if (budget && budget->nowait) { budget->blocked = true; return -EAGAIN; }   /* fx-q3submit */
        s->fifo_waits++;                 /* a read without room, as the MMIO wait counts */
        if (!waited) s->shadow_waits++;  /* one credit wait answered from the page */
        waited = true;
        if (final) break;
    }
    s->reason = "fifo_timeout";
failed:
    if (waited) gpu_fifo_waited(s, s->io.now_us(s->io.ctx) - start);
    return -EIO;
}
/* fx-q3cpu3 (docs/validation/fx-q3cpu3.md): the credit of a feed that does
 * not wait (bci_budget.nowait: the deferred queue's hand-overs and the
 * direct feed in front of it).
 *
 * Upstream has two FIFO rules. savage_bci_wait_fifo_shadow (Linux v6.1.100
 * savage_bci.c 53-79) admits a faked-DMA page whenever status word 0 of the
 * page is below bci_threshold_hi; the chip rewrites that word only when the
 * queue crosses a threshold, so the rule never learns how much room there
 * is and writes its page on a word that may be a threshold crossing old.
 * savage_bci_wait_fifo_s4 (103-123) and X's WaitQueue4 (xf86-video-savage
 * 2.3.9 savage_driver.c 501-516) read MM48C60 and admit n words at
 * used <= cob_size + 32 - n. A waiting caller may use either: it has
 * nothing else to do. The feed that does not wait exists to hand the CPU
 * back to the game, and on the trial machine its words were the slow ones:
 * about 55 ns a word written in front of an empty queue, about 100 ns a
 * word handed over from the queue, rising with the engine's busy share
 * (upd13k, boot 131). The chip holds the bus when it cannot take a word
 * (X's pci_retry option relies on that: WaitQueue4 returns at once without
 * NoPCIRetry), so a word sent without room costs the engine's time for an
 * entry, not the bus's.
 *
 * So this feed writes only what the exact count proves, and the rest stays
 * queued:
 *   - one MM48C60 read gives the used entries; the room is counted down by
 *     the words written since (only this CPU adds words), so no word is
 *     written on an old observation and a new read is needed only when the
 *     counted room is gone;
 *   - with the status page on, the room ends at bci_threshold_hi, the
 *     bound of the page rule, so no word is written that either upstream
 *     rule would refuse (the 2560 entries above it stay free);
 *   - a burst is admitted whole (the faked-DMA page, or the rest of the
 *     batch when shorter), as BEGIN_BCI(n) admits n: a queue at its bound
 *     is not fed entry by entry at the engine's pace.
 * Waiting callers keep the page rule unchanged. */
static bool feed_nowait(const struct bci_budget *budget) { return budget && budget->nowait; }
static int fifo_space(struct savage2d *s, unsigned need,struct bci_budget *budget)
{
    if (fifo_free >= need) return 0;
    const bool nowait = feed_nowait(budget);
    if (s->shadow_on && !nowait) return fifo_space_shadow(s, need, budget);
    uint64_t start = s->io.now_us(s->io.ctx), slice = start, yielded = start;
    bool sliced = s->pause && !initializing && !probing;
    const bool untimed = final_observation(budget);
    const uint32_t bound = wait_bound_us(budget);
    const unsigned polls = wait_bound_polls(budget);
    const bool may_sleep = wait_may_sleep(s, budget);
    bool waited=false, sleeping=false;
    for (unsigned i = 0; i < polls; i++) {
        bool final = false;
        if (i) {
            uint64_t now = s->io.now_us(s->io.ctx);
            bool over = untimed ? now >= budget->deadline : now - start >= bound;
            if (over && !untimed) break;
            final = over;
            if (sliced && now - slice >= SLICE_US) {
                s->pauses++;
                (void)s->pause(s->pause_arg);
                slice = s->io.now_us(s->io.ctx);
            }
            stream_yield_slice(s, budget, now, &yielded);
        }
        /* Busy reads keep the completion wait's pacing; a queue that covers
         * two ticks of engine work sleeps (fx-q3disp, fx-savageagp). */
        if (i && sleeping && !final && wait_sleep(s, &s->fifo_sleeps)) yielded = s->io.now_us(s->io.ctx);
        /* fx-q3cpu3: the read of a feed that does not wait is paced by the
         * burst written before it, not by a delay in the caller. */
        else if ((i || fifo_busy) && !nowait && s->io.delay_us(s->io.ctx, POLL_US)) { s->reason = "delay_failed"; goto failed; }
        if (!budget_read(s,budget)) goto failed;
        uint32_t status = s->io.read32(s->io.ctx, s->status_reg);
        s->mmio_reads++;
        if (nowait) s->exact_reads++;
        s->last_raw = status;
        if (status == UINT32_MAX) { s->reason = "dead_mmio"; goto failed; }
        uint32_t used = status & s->fifo_mask;
        uint64_t read_at = s->io.now_us(s->io.ctx);
        feed_observe(s, status, read_at);
        if (s->gpu_proof_open) gpu_queue_read(s, used, read_at);
        s->fifo_used_last=used; s->fifo_used_sum+=used; s->fifo_samples++;
        if (used>s->fifo_used_max) s->fifo_used_max=used;
        fifo_busy = used != 0;
        const unsigned capacity = BCI_FIFO_WORDS + s->cob_entries;
        fifo_free = used < capacity ? capacity - used : 0;
        /* fx-q3cpu3: with the status page on, the non-waiting feed stops
         * at the page rule's bound. */
        if (nowait && s->shadow_on) fifo_free = used < s->shadow_hi ? s->shadow_hi - used : 0;
        /* fx-savageagp: Linux savage_bci_wait_fifo_s4 returns as soon as
         * the words fit (used <= cob_size + 32 - n); the fx-q3disp
         * low-water mark (refill only from half) is gone. */
        if (fifo_free >= need) {
            if (waited) gpu_fifo_waited(s, s->io.now_us(s->io.ctx)-start);
            return 0;
        }
        if (nowait) { s->exact_blocked++; budget->blocked = true; return -EAGAIN; }   /* fx-q3submit */
        s->fifo_waits++;
        waited=true;
        sleeping = may_sleep && feed_covers_sleep(s, used);
        if (final) break;
    }
    s->reason = "fifo_timeout";
failed:
    if (waited) gpu_fifo_waited(s, s->io.now_us(s->io.ctx)-start);
    return -EIO;
}
/* fx-q3cpu3: what a BCI store costs, measured where it is written. Bursts
 * of STORE_SAMPLE_WORDS or more are timed (two clock reads a burst) and
 * counted apart for the direct feed, for the deferred queue's hand-overs
 * that do not wait and for those that wait: a burst at 100 ns a word or
 * more is slow (about twice the cost of a word in front of an empty queue
 * on the trial machine), at 400 ns or more stalled (the engine's pace for
 * an entry, or the writer preempted at the loop's safe point: the classes
 * are preempted alike, so the difference between them is the bus).
 * Evidence for [3d] store (savage3d_owner.c); nothing is decided from it. */
#define STORE_SAMPLE_WORDS 256u
#define STORE_SLOW_NS 100u
#define STORE_STALLED_NS 400u
static unsigned store_class;   /* SAVAGE_STORE_*: where the burst comes from */
static void store_sample(struct savage2d *s, unsigned words, uint64_t us)
{
    struct savage_store_stats *t = &s->store[store_class];
    t->words += words; t->us += us; t->bursts++;
    if (us > t->max_us) t->max_us = us;
    if (us * 1000u >= (uint64_t)words * STORE_STALLED_NS) t->stalled++;
    else if (us * 1000u >= (uint64_t)words * STORE_SLOW_NS) t->slow++;
}
/* fx-bciwc: the feed's words take the write-combining path once this
 * machine qualified (state 1) or during the qualification's own WC bursts,
 * while the alias is mapped. */
static bool bciwc_use(const struct savage2d *s)
{ return (s->bciwc.state > 0 || s->bciwc.testing) && s->bciwc.mapped && s->bciwc.write; }
/* Chunked BCI writes, each chunk from the window start like every packet
 * here (X.Org rewinds with BCI_RESET, savage_bci.h:48; the queue does not
 * decode the offset). */
static int fifo_send_budget(struct savage2d *s, const uint32_t *words, unsigned n,
                            struct bci_budget *budget)
{
    while (n) {
        /* As many entries as the last read proved free, at least one.
         * fx-q3cpu3: a feed that does not wait asks for its whole burst
         * (fifo_space), a page or the rest of the words. */
        const unsigned page = s->cob_entries ? DMA_PAGE_WORDS : FIFO_CHUNK;
        const unsigned need = feed_nowait(budget) ? (n < page ? n : page) : 1u;
        if (budget_expired(s,budget) || fifo_space(s,need,budget)) return -EIO;
        unsigned chunk = n < fifo_free ? n : fifo_free;
        if (chunk > page) chunk = page;
        const bool timed = chunk >= STORE_SAMPLE_WORDS;
        const uint64_t before = timed ? s->io.now_us(s->io.ctx) : 0;
        /* fx-bciwc: on a machine that passed the word-order qualification
         * the whole buffer lines of the chunk go through the write-combining
         * alias (bci_wc.h); nothing is left in a WC buffer when the call
         * returns, so the credit read, the fence and every wait below and
         * in the callers see the engine with all these words. */
        unsigned combined = 0;
        if (bciwc_use(s)) combined = s->bciwc.write(s->io.ctx, words, chunk);
        else if (s->io.write_bci) s->io.write_bci(s->io.ctx, words, chunk);
        else for (unsigned i = 0; i < chunk; i++) s->io.write32(s->io.ctx, SAVAGE_BCI + i * 4, words[i]);
        s->bciwc.wc_words += combined; s->bciwc.uc_words += chunk - combined; s->bciwc.wc_total += combined;
        if (timed) store_sample(s, chunk, s->io.now_us(s->io.ctx) - before);
        fifo_free -= chunk; words += chunk; n -= chunk;
        if (budget) budget->wrote += chunk;
        feed_wrote(chunk);
    }
    return 0;
}
/* fx-t29 (T23 img29 BOOT.LOG 342-350, 459-466): the 256-triangle full-size
 * scene (7168 words) ran into the old single 20 ms stream budget, which was
 * checked between FIFO chunks: the stream stopped inside a triangle and was
 * never fenced. The CR66 reset then left MM48C60 at 07c00000 (bit 21 clear,
 * graphics engine idle, FIFO empty) and every later idle proof failed. Here
 * the window is checked only at command boundaries; a started command and
 * the closing WAIT+EVENT are always written completely, each with its own
 * bounded wait (Linux v6.1 savage_bci_wait_fifo_s4 bounds every FIFO wait,
 * never a whole stream; savage_bci_emit_event fences with WAIT then the
 * tag). A window that closes at a boundary is fenced and proven complete
 * like any other: the caller may continue the stream in a new window. */
static void stream_merge(struct savage2d *s,const struct bci_budget *b)
{
    s->stream.reads+=b->reads;
    if (b->max_gap>s->stream.max_gap_us) s->stream.max_gap_us=b->max_gap;
}
static bool window_closed(struct savage2d *s,const struct bci_budget *window)
{
    return s->io.now_us(s->io.ctx)-window->start>=WAIT_US || s->stream.reads>=SLICED_POLLS;
}
/* Lengths of the trusted, fully verified Linux DRM output. No client can
 * call this transport or supply raw BCI packets. Keep the ordinary render3d
 * stream's strict triangle-list contract unchanged. */
/* fx-savagefam: a DRAW_PRIM carries 8-dword vertices on the Savage3D series
 * (skip bits 5:0, SAVAGE_SKIP_ALL_S3D) and 10-dword vertices on the
 * Savage4 set (Linux v6.1.100 savage_state.c savage_dispatch_vb_prim
 * vtx_size); the verifier emits nothing else. */
static unsigned mesa_packet_words_chip(uint32_t h,bool s3d)
{
    if((h&0xff000000u)==0x96000000u) return 1+((h>>16)&255u);
    if((h&0xf8000000u)==0x80000000u) {
        if (s3d && (h&0xc0u)) return 0;
        unsigned stride=s3d ? 8 : 10;
        for(unsigned i=0;i<(s3d ? 6u : 8u);i++) stride-=(h>>i)&1u;
        unsigned n=(h>>16)&255u;
        return n ? 1+n*stride : 0;
    }
    if(h==0x4bcc8c00u) return 6; /* clear to explicit PBD */
    if((h&0xffff0000u)==0x98000000u || h==0x40000000u ||
       (h&0xfffcffffu)==0xc0000000u) return 1;
    return 0;
}
/* The Savage4-set framing (host fixtures decode their bus with it). */
static __attribute__((unused)) unsigned mesa_packet_words(uint32_t h) { return mesa_packet_words_chip(h,false); }
/* fx-q3swap: the swap is the X.Org EXA copy, one packet so a window close
 * or yield cannot separate its E2-E5 descriptors from the blit. */
static unsigned mesa_packet_size(const struct savage2d *s,const uint32_t *w,unsigned left)
{
    if(w[0]==0x960400e2u && left>=9 && w[5]==0x4bcc0900u) return 9;
    return mesa_packet_words_chip(w[0],s && savage_family_s3d(s->chip));
}
/* fx-bciwc: span = the validated packets handed to the FIFO as one span of
 * words (as the deferred queue hands over its spans) instead of packet by
 * packet, never cut by the window: the qualification's bursts. */
static int render3d_stream(struct savage2d *s,const uint32_t *words,unsigned n,unsigned *consumed,bool mesa,bool setup_mask,bool span)
{
    if (consumed) *consumed=0;
    /* Only validated triangle-list packets may enter this stream. Validate
     * every header/length before sync or the first MMIO write. */
    if (!s || !words || !n || n>(mesa ? 131072u : 256u*28u) || !consumed) return -EINVAL;
    unsigned triangles=0;
    for (unsigned at=0;at<n;) {
        unsigned size=mesa ? mesa_packet_size(s,words+at,n-at) : words[at]==0x800300c8u ? 22 : words[at]==0x80030008u ? 28 : 0;
        if (!size || size>n-at || (!mesa && ++triangles>256)) return -EINVAL;
        at+=size;
    }
    if (!s->active || s->quarantined) return -EIO;
    if (!s->render3d_qualified || (mesa ? !savage_family_dri(s->chip) : s->chip!=SAVAGE_SUPER)) return -EOPNOTSUPP;
    int (*pause)(void *)=s->pause; s->pause=0;
    int e=sync_engine(s);
    if (!e) {
        s->event_before=s->io.read32(s->io.ctx,savage_family_event_reg(s->chip));
        if (s->event_before==UINT32_MAX) e=fail(s,"dead_event_mmio");
    }
    if (!e) {
        s->event_tag=(uint16_t)(s->event_before+1u);
        if (!s->event_tag) s->event_tag=1;
        s->event_pending=true; s->cpu_safe=false; s->submitted=true;
        s->io.drain(s->io.ctx);
        fifo_busy=false; fifo_free=0;
        uint64_t start=s->io.now_us(s->io.ctx);
        s->stream=(struct savage_stream_record){.stage="feed",.total=n,.event_expected=s->event_tag};
        struct bci_budget window={.start=start};
        /* One 3D deadline for the whole window; yields past WAIT_US. */
        const uint64_t deadline=start+RENDER3D_WAIT_US,yield_after=start+WAIT_US;
        unsigned at=0;
        if (setup_mask) {
            /* Linux emits setup and drawing into one FIFO stream. This
             * owner resets the shared write mask on entry; it needs no
             * separate full-engine fence before the verified commands. */
            const uint32_t mask[]={0x960100d7u,UINT32_MAX};
            struct bci_budget setup={.start=start,.untimed=true,.deadline=deadline,.yield_after=yield_after};
            e=fifo_send_budget(s,mask,2,&setup);
            stream_merge(s,&setup);
        }
        while (!e && at<n) {
            /* The window is a submission limit checked between commands
             * only; the first command always goes (progress per window). */
            if (at && window_closed(s,&window)) { s->stream.closed=true; break; }
            unsigned size=span ? n : mesa ? mesa_packet_size(s,words+at,n-at) : words[at]==0x800300c8u ? 22 : 28;
            struct bci_budget command={.start=s->io.now_us(s->io.ctx),.untimed=true,.deadline=deadline,.yield_after=yield_after};
            e=fifo_send_budget(s,words+at,size,&command);
            stream_merge(s,&command);
            if (e) break;
            at+=size; s->stream.commands++;
        }
        s->stream.words=at;
        /* Always close the stream: WAIT both engines, then the tag. */
        struct bci_budget tail={.start=s->io.now_us(s->io.ctx),.untimed=true,.deadline=deadline,.yield_after=yield_after};
        if (!e) {
            s->stream.stage="fence";
            const uint32_t fence[]={BCI_WAIT_2D|0x00010000u,BCI_EVENT|s->event_tag};
            e=fifo_send_budget(s,fence,2,&tail);
        }
        if (!e && fifo_busy && s->io.delay_us(s->io.ctx,POLL_US)) { s->reason="delay_failed"; e=-EIO; }
        fifo_busy=false; fifo_free=0;
        if (!e) { s->stream.stage="complete"; e=wait_idle_budget(s,&tail); }
        stream_merge(s,&tail);
        s->stream.last_status=s->last_raw; s->stream.event_actual=s->event_status;
        s->stream.us=s->io.now_us(s->io.ctx)-start; s->stream.error=e;
        if (!e) { s->stream.stage="done"; *consumed=at; }
        /* Words were submitted: whatever stopped the stream, completion is
         * unproven and the fault is the 3D owner's (render3d_hang). */
        else e=render3d_hang(s);
    }
    s->pause=pause; return e;
}
int savage2d_render3d_stream(struct savage2d *s,const uint32_t *p,unsigned n,unsigned *done)
{ return render3d_stream(s,p,n,done,false,false,false); }
int savage2d_drm_stream(struct savage2d *s,const uint32_t *p,unsigned n,unsigned *done)
{ return render3d_stream(s,p,n,done,true,true,false); }
int savage2d_drm_continue(struct savage2d *s,const uint32_t *p,unsigned n,unsigned *done)
{ return render3d_stream(s,p,n,done,true,false,false); }
/* fx-bciwc (owner decision 2026-12-06 11:25; docs/validation/fx-bciwc.md;
 * a deviation from upstream, listed in docs/validation/fx-mesasavage.md):
 * the word-order qualification of the write-combining BCI path, run once a
 * boot by the 3D owner inside its qualification (savage3d_owner.c
 * bciwc_step) before any client's words can take that path.
 *
 * The test is functional (driver rule 1): bursts of Mesa's clear, the
 * rectangle fill to an explicit destination of Linux v6.1.100
 * savage_state.c savage_dispatch_clear (0x4bcc8c00, offset, descriptor,
 * colour, X_Y, W_H: six words), into one row the caller owns. Command i of
 * a burst of n fills the pixels [i, n) with colour i, so the row reads
 * colour(x) at every x only if every command ran, complete, after all the
 * commands before it: two commands exchanged leave the earlier colour on a
 * pixel, a command whose words arrived mixed draws something else or stops
 * the engine. Six-word commands in eight- or sixteen-word buffer lines put
 * the line boundaries at every position inside a command. Each burst goes
 * to the FIFO as one span through the production feed (fifo_send_budget,
 * the store of bci_wc.h), is fenced (WAIT, event tag) and proven complete
 * like any stream, then read back. Sizes: from three lines to more than a
 * faked-DMA page (two chunks, the second with an uncached tail).
 *
 * Round 0 sends the bursts through the uncached path: if the row is wrong
 * there, the test does not hold on this chip and the write-combining path
 * stays off without a word having been combined (reason=control). Then
 * BCIWC_ROUNDS rounds through the alias, smallest bursts first, stopped at
 * the first burst with a wrong pixel (reason=word_order) or at an engine
 * that did not complete (reason=timeout: render3d_hang contained it, the
 * error is returned and the caller withdraws 3D as for any hang). The
 * colours are 16-bit values (0x0000ssii): read as a size they have no rows,
 * read as a position they are in row 0.
 *
 * The test leaves the engine as it found it: the write mask and the PBD/SBD
 * descriptors are read before the first burst and given back after the
 * last with the packet every 3D job uses (savage2d_drm_restore).
 *
 * Returns 0 with bciwc.state decided (1 on, -1 off, reason), -EBUSY with
 * nothing decided (work in flight), or the engine's fault. */
#define BCIWC_ROUNDS 6u
#define BCIWC_MAX_COMMANDS 255u
static uint32_t bciwc_words[BCIWC_MAX_COMMANDS * 6u];
static uint32_t bciwc_colour(unsigned seed, unsigned i) { return ((seed & 255u) << 8) | ((i * 37u + seed) & 255u); }
static int bciwc_off(struct savage2d *s, const char *reason)
{
    if (s->bciwc.mapped && s->bciwc.map) (void)s->bciwc.map(s->io.ctx, false, 0);
    s->bciwc.mapped = false; s->bciwc.testing = false;
    s->bciwc.state = -1; s->bciwc.reason = reason;
    return 0;
}
/* Round 2 (review F6): a qualification that refuses the path also gives
 * back what the mapping took (the device MTRR pair of the MTRR method). */
static int bciwc_refuse(struct savage2d *s, const char *reason)
{
    (void)bciwc_off(s, reason);
    if (s->bciwc.release) s->bciwc.release(s->io.ctx);
    return 0;
}
/* Round 2 (review F3, driver rule 1: contain real faults): a hang or an
 * engine fault on a machine whose words went write-combined this boot
 * switches the feed to the uncached path for the rest of the boot, before
 * the reset and the replay of the shared state. The 3D owner keeps the
 * durable attempt it holds open while the path is on, so the next boots run
 * uncached (reason=previous_attempt) until bciwc=1; the record says so
 * (bciwc_fault_record, outside the presenter). Whether the write-combined
 * words caused it is not known: every such fault counts. The device MTRR
 * pair is given back later, outside the hang path (savage3d_owner.c). */
static void bciwc_contain(struct savage2d *s, const char *why)
{
    if (s->bciwc.state <= 0 || !s->bciwc.wc_total) return;
    (void)bciwc_off(s, why);
    s->bciwc.fault = why;
}
/* The boot switch: "bciwc=0" forces the uncached path (-1), "bciwc=1" asks
 * for the qualification again although an earlier attempt's marker is
 * retained (1); 0 without either. */
int savage2d_bciwc_switch(void)
{
    const char *o = bootinfo_get()->options;
    const unsigned size = sizeof(bootinfo_get()->options);
    for (unsigned i = 0; i < size && o[i];) {
        unsigned start = i;
        while (i < size && o[i] && o[i] != ' ' && o[i] != '\r' && o[i] != '\n') i++;
        if (i - start == 7 && !memcmp(o + start, "bciwc=", 6) && (o[start + 6] == '0' || o[start + 6] == '1'))
            return o[start + 6] == '0' ? -1 : 1;
        if (i < size && o[i]) i++;
    }
    return 0;
}
int savage2d_bciwc_qualify(struct savage2d *s, const struct savage_bciwc_target *t)
{
    if (!s || !t || !t->read || t->width < 16u || (t->bd & 0x00ff0000u) != 0x00200000u) return -EINVAL;
    struct savage_bciwc *b = &s->bciwc;
    if (b->state) return 0;   /* decided for the boot */
    b->method = BCI_WC_NONE; b->line_words = 0;
    b->bursts = b->mismatches = b->control_bursts = 0; b->test_us = b->test_words = 0;
    if (savage2d_bciwc_switch() < 0) return bciwc_refuse(s, "switch_off");
    if (!s->bciwc.map || !s->bciwc.write) return bciwc_refuse(s, "no_transport");
    if (!s->active || s->quarantined) return -EIO;
    if (!s->render3d_qualified || !savage_family_dri(s->chip)) return -EOPNOTSUPP;
    if (!s->cpu_safe || s->event_pending || s->drm_count || drm_submitq_pending(&s->defer)) return -EBUSY;
    unsigned line = 0;
    int method = s->bciwc.map(s->io.ctx, true, &line);
    b->line_words = line;
    /* Round 2 (review F6): the mapping refuses an unknown line itself. */
    if (method <= 0)
        return bciwc_refuse(s, method < 0 ? "map_failed" : line != 8u && line != 16u ? "wc_line" : "no_wc_mapping");
    b->mapped = true; b->method = method;
    if (line != 8u && line != 16u) return bciwc_refuse(s, "wc_line");
    static const uint16_t sizes[] = {4, 12, 20, 44, 84, 170, 171, BCIWC_MAX_COMMANDS};
    /* The bursts load the write mask and the PBD (their explicit
     * destination): the shared 2D state every 3D job reads first and gives
     * back (savage3d.c save_state, mesa_restore_state; halfword readback). */
    const uint32_t saved_mask = read_2d(s, 0x8128);
    uint32_t saved_bitmap[4];
    for (unsigned i = 0; i < 4; i++) saved_bitmap[i] = read_2d(s, 0x8170 + i * 4);
    const uint64_t start = s->io.now_us(s->io.ctx);
    const char *reason = 0;
    int e = 0;
    bool combined = false;
    for (unsigned round = 0; round <= BCIWC_ROUNDS && !e && !reason; round++) {
        unsigned last = 0;
        combined = round != 0;
        for (unsigned k = 0; k < ARRAY_SIZE(sizes) && !e && !reason; k++) {
            unsigned n = sizes[k] < t->width ? sizes[k] : t->width;
            if (n == last) break;   /* the row is narrower than the remaining sizes */
            last = n;
            const unsigned seed = round * ARRAY_SIZE(sizes) + k + 1u;
            for (unsigned i = 0; i < n; i++) {
                uint32_t *w = bciwc_words + i * 6u;
                w[0] = 0x4bcc8c00u; w[1] = t->base; w[2] = t->bd; w[3] = bciwc_colour(seed, i);
                w[4] = i; w[5] = (1u << 16) | (n - i);
            }
            unsigned done = 0;
            b->testing = round != 0;
            e = render3d_stream(s, bciwc_words, n * 6u, &done, true, true, true);
            b->testing = false;
            if (e) break;
            unsigned wrong = 0;
            for (unsigned x = 0; x < n; x++)
                if ((t->read(t->ctx, x) & 0x00ffffffu) != bciwc_colour(seed, x)) wrong++;
            if (!round) { b->control_bursts++; if (wrong) reason = "control"; }
            else { b->bursts++; b->test_words += n * 6u; b->mismatches += wrong; if (wrong) reason = "word_order"; }
        }
    }
    b->test_us = s->io.now_us(s->io.ctx) - start;
    if (e) {
        /* The engine did not complete a burst (render3d_hang ran). During
         * the control round the write-combining path is not the cause. */
        (void)bciwc_refuse(s, combined ? "timeout" : "control_engine");
        return e;
    }
    /* Give the shared state back with the jobs' own packet (uncached,
     * completion proven); an engine that does not take it has faulted. */
    e = sync_engine(s);
    if (!e) e = savage2d_drm_restore(s, saved_mask, saved_bitmap);
    if (e) { (void)bciwc_refuse(s, "restore"); return e; }
    if (reason) return bciwc_refuse(s, reason);
    b->state = 1; b->reason = "pass";
    return 0;
}
/* The register mapping went (a stop) or came back (an activation): the
 * alias goes and comes with it; a machine that qualified stays qualified. */
static void bciwc_registers(struct savage2d *s, bool live)
{
    if (!s->bciwc.map) return;
    if (!live) { if (s->bciwc.mapped) (void)s->bciwc.map(s->io.ctx, false, 0); s->bciwc.mapped = false; return; }
    if (s->bciwc.state <= 0 || s->bciwc.mapped) return;
    unsigned line = 0;
    int method = s->bciwc.map(s->io.ctx, true, &line);
    if (method == s->bciwc.method && line == s->bciwc.line_words) s->bciwc.mapped = true;
    else if (method > 0) (void)s->bciwc.map(s->io.ctx, false, 0);
}
/* The retained Mesa owner is the only writer of these tags. A tag proves
 * its ordered prefix (WAIT both engines precedes it), never later work.
 * Do not use Linux's BIOS-zero shortcut: a reset invalidates our tickets. */
/* fx-q3cpu round 5: the event word the DRM waits read. Linux v6.1.100
 * savage_bci_wait_event_shadow, savage_bci_event_wait and
 * savage_freelist_get read status_ptr[1] when the page exists
 * (savage_bci.c 134-155, 955-988, 263-266), SAVAGE_STATUS_WORD1 otherwise
 * (158-178); X's ShadowWait reads ShadowVirtual[eventStatusReg], 1 on the
 * Savage4 family and SuperSavage (savage_driver.c 3176-3179). Only the low
 * 16 bits are the tag. */
static uint32_t drm_event_word(struct savage2d *s)
{
    if (s->shadow_on) { s->shadow_reads++; return s->shadow[1]; }
    s->mmio_reads++;
    return s->io.read32(s->io.ctx,savage_family_event_reg(s->chip));
}
static int defer_drain(struct savage2d *,int,uint64_t,unsigned,const uint32_t *);
enum { DEFER_NOWAIT, DEFER_ALL, DEFER_TICKET, DEFER_ROOM };
/* fx-q3submit: the ticket's fence still waits in the deferred queue (the
 * queue's fences hold the newest tickets, drm_tail downwards). */
static bool drm_unwritten(const struct savage2d *s,uint64_t ticket)
{
    const unsigned fences=drm_submitq_fences(&s->defer);
    return fences && ticket>s->drm_tail-fences;
}
/* The ring alone: observed events retire tickets, the oldest batch's bound. */
static int drm_poll_ring(struct savage2d *s)
{
    if (!s || !s->active || s->quarantined) return -EIO;
    if (!s->drm_count) return 0;
    uint32_t raw=drm_event_word(s);
    s->event_status=raw;
    if (raw==UINT32_MAX) { s->reason="dead_event_mmio"; return render3d_hang(s); }
    uint16_t tag=(uint16_t)raw;
    /* Linux savage_bci_wait_event_{reg,shadow}: an observation older than
     * the requested event means keep waiting, including across ffff -> 1.
     * A stale status read must not reset a busy, working engine. The ring
     * spans at most 64 tags; an exact issued tag still proves retirement.
     * Zero is not a BIOS idle proof while this owner has work in flight. */
    uint16_t oldest=s->drm_ring[s->drm_head].tag;
    bool older=tag && (uint16_t)(tag-oldest)>0x7fffu;
    if (tag!=s->drm_observed && older) s->drm_stale_events++;
    if (tag!=s->drm_observed && !older) {
        unsigned i;
        for (i=0;i<s->drm_count;i++)
            if (s->drm_ring[(s->drm_head+i)%SAVAGE_DRM_RING].tag==tag) break;
        if (!tag || i==s->drm_count) { s->reason="unexpected_event"; return render3d_hang(s); }
        unsigned at=(s->drm_head+i)%SAVAGE_DRM_RING;
        s->drm_done=s->drm_ring[at].ticket; s->drm_observed=tag;
        s->drm_head=(at+1)%SAVAGE_DRM_RING; s->drm_count-=i+1;
        /* fx-agpport Part B: with one frame in flight the ring is no longer
         * drained at every presentation, so a batch can wait behind earlier
         * ones for longer than its own bound without any fault. The engine
         * has just proven progress: the new oldest batch could not start
         * before this observation and gets the full completion bound from
         * it. A poll that observes no progress never moves a deadline
         * (Linux v6.1.100 savage_bci.c:158 savage_bci_wait_event_reg bounds
         * each event wait from its own start, SAVAGE_EVENT_USEC_TIMEOUT). */
        if (s->drm_overlap && s->drm_count) {
            uint64_t bound=s->io.now_us(s->io.ctx)+RENDER3D_WAIT_US;
            if (s->drm_ring[s->drm_head].deadline<bound) s->drm_ring[s->drm_head].deadline=bound;
        }
    }
    s->event_pending=s->drm_count!=0 || drm_submitq_pending(&s->defer);
    if (s->gpu_pending_open) gpu_ring_read(s,s->io.now_us(s->io.ctx));
    /* Even an empty ring needs strict idle before CPU access/restoration. */
    if (s->drm_count && s->io.now_us(s->io.ctx)>=s->drm_ring[s->drm_head].deadline) {
        s->reason="event_timeout"; return render3d_hang(s);
    }
    return 0;
}
/* fx-q3submit: every poll also hands the engine the deferred words that fit
 * now (the display worker's poll, a wait's iterations: the engine stays fed
 * while the caller waits for an older ticket). Never waits. */
int savage2d_drm_poll(struct savage2d *s)
{
    int e=drm_poll_ring(s);
    if (!e && drm_submitq_pending(&s->defer)) e=defer_drain(s,DEFER_NOWAIT,0,0,0);
    return e;
}
/* The wait for a ticket whose fence the engine holds (!drm_unwritten). */
static int drm_wait_written(struct savage2d *s,uint64_t ticket)
{
    if (!s || !s->active || s->quarantined || ticket>s->drm_tail) return -EIO;
    if (ticket<=s->drm_done) return 0;
    uint64_t start=s->io.now_us(s->io.ctx),yielded=start;
    uint64_t deadline=s->drm_ring[s->drm_head].deadline;
    struct bci_budget budget={.untimed=true,.deadline=deadline,.yield_after=start+WAIT_US};
    const bool may_sleep=wait_may_sleep(s,&budget);
    int e=0;
    bool late=false;
    for (unsigned i=0;i<RENDER3D_POLLS;i++) {
        e=savage2d_drm_poll(s);
        if (e || s->drm_done>=ticket) break;
        uint64_t now=s->io.now_us(s->io.ctx);
        /* fx-gq3: half the bound without the ticket: said once per wait,
         * while the log writers can still run (no flush sleep: the wait's
         * own sleeps follow). */
        if (!late && now-start>=EVENT_LATE_US) {
            late=true;
            if (stream_notice(s,0,"[accel] savage event-late ticket=%llu done=%llu tail=%llu ring=%u observed=%04x event=%08x status=%08x waited_us=%llu bound_us=%u",
                    (unsigned long long)ticket,(unsigned long long)s->drm_done,(unsigned long long)s->drm_tail,
                    s->drm_count,s->drm_observed,s->event_status,s->last_raw,
                    (unsigned long long)(now-start),RENDER3D_WAIT_US))
                s->late_notices++;
            now=s->io.now_us(s->io.ctx);
        }
        /* Keep the status/feed audit, but completion is independent of
         * queue occupancy: an empty FIFO can still have a busy rasterizer.
         * After 500 us sleep a tick, regardless of drain-rate estimates. */
        if (may_sleep && s->shadow_on) {
            /* drm_poll already read the exact event tag from the page.
             * No queue-count read/estimate is needed to let the CPU go. */
            if (now-start>=SLICE_US/2u && wait_sleep(s,&s->fence_sleeps)) {
                feed_slept=false; feed_slept_us=0;
                yielded=s->io.now_us(s->io.ctx); continue;
            }
        } else if (may_sleep) {
            uint32_t raw=s->io.read32(s->io.ctx,s->status_reg);
            s->mmio_reads++;
            if (raw!=UINT32_MAX) {
                s->last_raw=raw; now=s->io.now_us(s->io.ctx);
                feed_observe(s,raw,now);
                if (now-start>=SLICE_US/2u && wait_sleep(s,&s->fence_sleeps)) {
                    yielded=s->io.now_us(s->io.ctx); continue;
                }
            }
        }
        stream_yield_slice(s,&budget,now,&yielded);
        if (s->io.delay_us(s->io.ctx,POLL_US)) { s->reason="delay_failed"; e=render3d_hang(s); break; }
    }
    s->poll_us+=s->io.now_us(s->io.ctx)-start;
    if (!e && s->drm_done<ticket) { s->reason="render3d_poll_limit"; e=render3d_hang(s); }
    return e;
}
/* fx-q3submit: the deferred queue (savage2d.h `defer`, ../drm/submitq.h).
 *
 * Upstream: Linux v6.1.100 savage_bci.c. With command DMA the ioctl copies
 * its words into DMA pages (savage_dma_alloc 381-436), savage_dma_flush
 * (438-520) tells the engine to fetch them and returns, and the caller
 * waits only for a page the engine still owes (savage_dma_wait 353-378).
 * On the SuperSavage command DMA is off (xf86-video-savage 2.3.9
 * savage_driver.c 1598-1603: "DMA is not supported on SuperSavages"; Mesa
 * 7.11.2 savage_xmesa.c 506-507), the pages are the faked buffer and
 * savage_fake_dma_flush (523-558) writes them into the BCI in the caller,
 * each behind BEGIN_BCI's savage_bci_wait_fifo_shadow (53-79). That wait is
 * the caller's: on the trial machine about 5 ms of every Quake III frame at
 * 1024x768 (boot 124, [3d] sleep), in which the game cannot prepare the
 * next frame although the engine, not the CPU, is at work.
 *
 * Here the words the FIFO has no room for go into kernel memory, which
 * stands for the DMA pages, and the submission returns as savage_dma_flush
 * does. They reach the BCI later through the same fifo_send_budget (the
 * same credit rule, page size and status source) in exactly the order
 * upstream's flush would have written them, with the fence each batch was
 * promised (its ticket and tag issued at acceptance, so every wait that
 * names a ticket still means "this and everything before it"). Nothing
 * else writes the BCI meanwhile: the retained Mesa claim is the only
 * writer while it is active, and every path that needs the engine idle or
 * the CPU in its memory goes through savage2d_drm_wait/_finish, which hand
 * the queue over first with the old bounded waits.
 *
 * mode: DEFER_NOWAIT writes what fits and returns (a blocked FIFO for
 * RENDER3D_WAIT_US across such calls without one word accepted is the
 * FIFO wait's timeout: fifo_timeout, render3d_hang); DEFER_ALL until the
 * queue is empty, DEFER_TICKET until `ticket`'s fence is written,
 * DEFER_ROOM until `room` more words fit the queue (fx-q3net2: the words at
 * `room_words`, which a free chunk may take as they are): these wait as the
 * direct submission did (sleeps counted in fifo_sleeps, each slice with its
 * own RENDER3D_WAIT_US bound, the ring's oldest ticket when all
 * SAVAGE_DRM_RING slots are owed). 0, or the hang's error. */
#define DEFER_SLICE_WORDS 4096u   /* one faked-DMA buffer (SAVAGE_FAKE_DMA_SIZE dwords) per bounded wait */
#define DEFER_CHECK_US 1000u      /* the dry check's status read, at most one a tick */
static bool defer_active(const struct savage2d *s)
{ return drm_submitq_ready(&s->defer) && s->drm_overlap && s->stream_sleep && !initializing && !probing; }
static uint16_t drm_next_tag(const struct savage2d *s)
{ uint16_t tag=(uint16_t)(s->event_tag+1u); return tag ? tag : 1; }
static uint64_t defer_checked_us;
static int defer_drain(struct savage2d *s,int mode,uint64_t ticket,unsigned room,const uint32_t *room_words)
{
    struct drm_submitq *q=&s->defer;
    static bool draining;   /* a wait inside the hand-over polls: no nested hand-over */
    if (draining || !drm_submitq_pending(q)) return 0;
    draining=true;
    const bool wait=mode!=DEFER_NOWAIT;
    uint64_t now=s->io.now_us(s->io.ctx);
    /* Evidence for the records: words waited here while the engine had
     * nothing left (idle engines, empty queue). One MM48C60 read, the
     * register X's WaitQueue4 reads, at most once a tick. */
    if (!wait && (!defer_checked_us || now-defer_checked_us>=DEFER_CHECK_US)) {
        defer_checked_us=now;
        uint32_t raw=s->io.read32(s->io.ctx,s->status_reg);
        s->mmio_reads++; s->defer_checks++;
        if (raw!=UINT32_MAX && !(raw&s->fifo_mask) && savage2d_status_idle(s,raw)) s->defer_dry++;
    }
    s->io.drain(s->io.ctx); fifo_free=0; fifo_busy=false;
    int e=0; bool blocked=false; uint64_t words=0;
    while (!e && drm_submitq_pending(q)) {
        if (mode==DEFER_TICKET && !drm_unwritten(s,ticket)) break;
        if (mode==DEFER_ROOM && drm_submitq_room_for(q,room_words,room)) break;
        const struct drm_submitq_batch *b=drm_submitq_front(q);
        now=s->io.now_us(s->io.ctx);
        const uint64_t deadline=now+RENDER3D_WAIT_US;
        struct bci_budget budget={.untimed=true,.deadline=deadline,.yield_after=now+WAIT_US,.nowait=!wait};
        uint32_t n=0; const uint32_t *span=drm_submitq_span(q,&n);
        if (n) {
            if (n>DEFER_SLICE_WORDS) n=DEFER_SLICE_WORDS;
            store_class=wait ? SAVAGE_STORE_QUEUE_WAIT : SAVAGE_STORE_QUEUE;
            int sent=fifo_send_budget(s,span,n,&budget);
            store_class=SAVAGE_STORE_DIRECT;
            if (budget.wrote) {
                drm_submitq_consume(q,budget.wrote); words+=budget.wrote;
                s->drm_open=true; s->defer_blocked=false;
            }
            if (sent && budget.blocked) { blocked=true; break; }
            if (sent) e=render3d_hang(s);
            continue;
        }
        if (b->fence) {
            if (s->drm_count==SAVAGE_DRM_RING) {
                if (wait) e=drm_wait_written(s,s->drm_ring[s->drm_head].ticket);
                else {
                    e=drm_poll_ring(s);
                    if (!e && s->drm_count==SAVAGE_DRM_RING) break;   /* the ring's own deadline bounds this */
                }
                fifo_free=0; fifo_busy=false;
                continue;
            }
            /* The fence goes whole: WAIT both engines, then the tag. */
            int space=fifo_space(s,2,&budget);
            if (space && budget.blocked) { blocked=true; break; }
            const uint32_t fence[]={BCI_WAIT_2D|0x00010000u,BCI_EVENT|b->tag};
            if (space || fifo_send_budget(s,fence,2,&budget)) { e=render3d_hang(s); continue; }
            unsigned slot=(s->drm_head+s->drm_count)%SAVAGE_DRM_RING;
            s->drm_open=false; s->defer_blocked=false;
            s->drm_ring[slot].tag=b->tag; s->drm_ring[slot].ticket=b->ticket;
            s->drm_ring[slot].deadline=deadline; s->drm_count++;
            if (s->drm_count>s->drm_high_water) s->drm_high_water=s->drm_count;
            s->drm_ring[slot].queued_us=s->io.now_us(s->io.ctx);
            gpu_ring_queued(s,s->drm_ring[slot].queued_us);
        } else gpu_ring_queued(s,now);   /* the unfenced run has caught up */
        (void)drm_submitq_pop(q);
    }
    if (!e) {
        fifo_free=0; fifo_busy=false;
        if (words) { s->defer_drained_words+=words; if (!wait) s->defer_drains++; }
        if (blocked) {
            now=s->io.now_us(s->io.ctx);
            if (!s->defer_blocked) { s->defer_blocked=true; s->defer_blocked_since=now; }
            else if (now-s->defer_blocked_since>=RENDER3D_WAIT_US) { s->reason="fifo_timeout"; e=render3d_hang(s); }
        }
    }
    draining=false;
    return e;
}
int savage2d_drm_defer_attach(struct savage2d *s,uint32_t *storage,uint32_t words,uint32_t chunk_words,unsigned chunks)
{
    if (!s || (storage && !words)) return -EINVAL;
    /* fx-q3net2: the last chunks*chunk_words words are the emitter's lendable
     * chunks (submitq.h drm_submitq_chunks); the ring keeps at least as many. */
    const uint64_t lent=(uint64_t)chunk_words*chunks;
    if (storage && chunks && (chunks<2 || chunks>DRM_SUBMITQ_CHUNKS || !chunk_words || lent*2u>words)) return -EINVAL;
    if (storage && drm_submitq_pending(&s->defer)) return -EBUSY;
    /* Detaching drops what still waits (a client that ends on a lost
     * engine; after a clean close's idle proof the queue is empty). */
    drm_submitq_init(&s->defer,storage,storage ? words-(uint32_t)lent : 0);
    if (storage && chunks) (void)drm_submitq_chunks(&s->defer,storage+(words-(uint32_t)lent),chunk_words,chunks);
    s->defer_blocked=false;
    return 0;
}
/* fx-q3net2: the emitter's chunk of the attached queue (NULL without one):
 * the buffer the verifier writes its next faked-DMA words into. */
uint32_t *savage2d_drm_defer_buffer(struct savage2d *s,const uint32_t *storage)
{ return s && storage && s->defer.capacity && s->defer.words==storage ? drm_submitq_buffer(&s->defer) : 0; }
/* A batch accepted behind words that still wait: `fence` closes it with the
 * next ticket and tag. The caller checked the room. */
static int defer_accept(struct savage2d *s,const uint32_t *p,unsigned n,bool fence)
{
    const uint16_t tag=fence ? drm_next_tag(s) : 0;
    if (!drm_submitq_accept(&s->defer,p,n,fence,s->drm_tail+1u,tag)) return -ENOSPC;   /* fx-q3net2: lent or copied */
    if (fence) { s->drm_tail++; s->event_tag=tag; }
    else s->drm_unfenced+=n;
    s->event_pending=true; s->cpu_safe=false; s->submitted=true;
    s->defer_returns++;
    return 0;
}
/* Before a submission's own words: the older ones first. With the queue
 * active they go without a wait and a batch that finds words still waiting
 * joins them (*queued); a full queue is the back-pressure (the old bounded
 * waits until the batch fits). */
static int defer_before(struct savage2d *s,const uint32_t *p,unsigned n,bool fence,bool *queued)
{
    *queued=false;
    if (!drm_submitq_pending(&s->defer)) return 0;
    int e=defer_drain(s,defer_active(s) ? DEFER_NOWAIT : DEFER_ALL,0,0,0);
    if (e || !drm_submitq_pending(&s->defer)) return e;
    if (!drm_submitq_room_for(&s->defer,p,n)) {
        s->defer_backpressure++;
        e=defer_drain(s,DEFER_ROOM,0,n,p);
        if (e || !drm_submitq_pending(&s->defer)) return e;
    }
    e=defer_accept(s,p,n,fence);
    if (!e) *queued=true;
    return e;
}
int savage2d_drm_wait(struct savage2d *s,uint64_t ticket)
{
    if (!s || !s->active || s->quarantined || ticket>s->drm_tail) return -EIO;
    if (ticket<=s->drm_done) return 0;
    /* fx-q3submit: a ticket whose fence still waits in the queue. */
    if (drm_unwritten(s,ticket)) {
        s->defer_backpressure++;
        int e=defer_drain(s,DEFER_TICKET,ticket,0,0);
        if (e) return e;
        if (drm_unwritten(s,ticket)) return -EIO;
    }
    return drm_wait_written(s,ticket);
}
int savage2d_drm_finish(struct savage2d *s)
{
    if (!s || !s->active || s->quarantined) return -EIO;
    /* fx-q3submit: unfenced words too, which no ticket names. */
    if (drm_submitq_pending(&s->defer)) {
        s->defer_backpressure++;
        int drained=defer_drain(s,DEFER_ALL,0,0,0);
        if (drained) return drained;
    }
    int e=savage2d_drm_wait(s,s->drm_tail);
    if (e) return e;
    uint64_t start=s->io.now_us(s->io.ctx);
    struct bci_budget budget={.untimed=true,.deadline=start+RENDER3D_WAIT_US,.yield_after=start+WAIT_US};
    e=wait_idle_budget(s,&budget);
    return e ? render3d_hang(s) : 0;
}
static int drm_validate(const struct savage2d *s,const uint32_t *p,unsigned n)
{
    if (!p || !n || n>131072u) return -EINVAL;
    for (unsigned at=0;at<n;) {
        unsigned size=mesa_packet_size(s,p+at,n-at);
        /* Upstream logical tags must never enter this physical namespace. */
        if (!size || size>n-at || (p[at]&0xffff0000u)==BCI_EVENT) return -EINVAL;
        at+=size;
    }
    return 0;
}
/* The Savage4-set framing; savage2d_drm_validate_chip frames the words with
 * the owner's register set (fx-savagefam). */
int savage2d_drm_validate(const uint32_t *p,unsigned n) { return drm_validate(0,p,n); }
int savage2d_drm_validate_chip(const struct savage2d *s,const uint32_t *p,unsigned n)
{ return s ? drm_validate(s,p,n) : -EINVAL; }
/* fx-savagefam: the Mesa/DRM transport serves every chip the X.Org DDX runs
 * DRI on (savage_family_dri); the owner's native encoder
 * (savage2d_render3d_packet, render3d_stream without mesa) stays the
 * SuperSavage's. */
static bool drm_chip(const struct savage2d *s) { return savage_family_dri(s->chip); }
int savage2d_drm_queue(struct savage2d *s,const uint32_t *p,unsigned n,unsigned *done,bool setup)
{
    if (done) *done=0;
    if (!s || !done) return -EINVAL;
    int valid=savage2d_drm_validate_chip(s,p,n); if (valid) return valid;
    if (!s->active || s->quarantined) return -EIO;
    if (!s->render3d_qualified || !drm_chip(s)) return -EOPNOTSUPP;
    if (s->drm_tail==UINT64_MAX) return -ENOSPC;
    if (settle_marked(s)) return -EIO;   /* fx-deskmotion2: the queued copy first */
    /* fx-q3submit: older deferred words first; behind words that still wait
     * this batch is accepted whole, with its ticket and tag. */
    bool queued=false;
    int before=defer_before(s,p,n,true,&queued);
    if (before) return before;
    if (queued) {
        s->stream=(struct savage_stream_record){.stage="deferred",.total=n,.event_expected=s->event_tag};
        *done=n; return 0;
    }
    const bool defer=defer_active(s);
    if (s->drm_count==SAVAGE_DRM_RING) {
        int e=savage2d_drm_wait(s,s->drm_ring[s->drm_head].ticket);
        if (e) return e;
    }
    if (s->cpu_safe) {
        /* fx-q3cpu round 5: the rebase after an idle proof stays on the
         * register (the engine's own tag, not a wait); counted. */
        uint32_t raw=s->io.read32(s->io.ctx,savage_family_event_reg(s->chip)); s->mmio_reads++;
        if (raw==UINT32_MAX) return fail(s,"dead_event_mmio");
        s->drm_observed=(uint16_t)raw; s->event_tag=(uint16_t)raw;
    }
    uint16_t tag=(uint16_t)(s->event_tag+1u); if (!tag) tag=1;
    /* fx-agpport Part B: this batch's own bound. It used to inherit the
     * oldest pending batch's deadline, which chained every batch of a ring
     * that never empties (one frame in flight) to the first one's: a false
     * timeout 500 ms into any GPU-bound run. The oldest batch keeps its own
     * deadline, checked by every poll (savage2d_drm_poll). */
    uint64_t start=s->io.now_us(s->io.ctx),deadline=start+RENDER3D_WAIT_US;
    /* Switch off (no frame in flight): the pre-Part B chaining, unchanged. */
    if (!s->drm_overlap && s->drm_count && s->drm_ring[s->drm_head].deadline<deadline)
        deadline=s->drm_ring[s->drm_head].deadline;
    struct bci_budget budget={.untimed=true,.deadline=deadline,.yield_after=start+WAIT_US};
    s->stream=(struct savage_stream_record){.stage="feed",.total=n,.event_expected=tag};
    struct bci_budget window={.start=start};
    s->event_tag=tag; s->event_pending=true; s->cpu_safe=false; s->submitted=true;
    s->io.drain(s->io.ctx); fifo_free=0; fifo_busy=false;
    int e=0; unsigned at=0;
    if (setup) {
        const uint32_t mask[]={0x960100d7u,UINT32_MAX};
        e=fifo_send_budget(s,mask,2,&budget);
    }
    /* fx-q3submit: from here a FIFO without room ends the direct feed: the
     * rest of the batch (from the very word, the BCI is one stream) and its
     * fence wait in the queue and the caller returns. Only a rest larger
     * than the whole queue is still fed with the old waits. */
    bool deferred=false;
    unsigned accepted=0;   /* words of this call the queue took */
    budget.nowait=defer;
    while (!e && at<n) {
        if (at && (window_closed(s,&window) || budget.reads>=SLICED_POLLS)) { s->stream.closed=true; break; }
        unsigned size=mesa_packet_size(s,p+at,n-at);
        budget.wrote=0;
        e=fifo_send_budget(s,p+at,size,&budget);
        if (!e) { at+=size; s->stream.commands++; continue; }
        if (!budget.blocked) break;
        const unsigned part=budget.wrote;
        budget.blocked=false; e=0;
        if (drm_submitq_accept(&s->defer,p+at+part,n-at-part,true,s->drm_tail+1u,tag)) {   /* fx-q3net2 */
            at+=part; accepted=n-at; deferred=true; break;
        }
        budget.nowait=false;
        e=fifo_send_budget(s,p+at+part,size-part,&budget);
        if (!e) { at+=size; s->stream.commands++; }
    }
    const uint32_t fence[]={BCI_WAIT_2D|0x00010000u,BCI_EVENT|tag};
    if (!e && !deferred && budget.nowait && fifo_space(s,2,&budget)) {
        /* The fence alone waits (never half of it). */
        if (!budget.blocked) e=-EIO;
        else if (drm_submitq_push(&s->defer,0,0,true,s->drm_tail+1u,tag)) deferred=true;
        else budget.nowait=false;
        budget.blocked=false;
    }
    if (!e && !deferred) e=fifo_send_budget(s,fence,2,&budget);
    fifo_free=0; fifo_busy=false;
    stream_merge(s,&budget); s->stream.words=at; s->stream.error=e;
    s->stream.us=s->io.now_us(s->io.ctx)-start;
    if (e) return render3d_hang(s);
    if (deferred) {
        /* The ticket is issued now; the ring slot when the fence is written
         * (defer_drain). Words already in the engine are unfenced until then. */
        s->drm_tail++; s->drm_open=true; s->defer_returns++;
        s->defer_blocked=true; s->defer_blocked_since=s->io.now_us(s->io.ctx);
        /* A window that closed before the end leaves the rest to the
         * caller's next call, as before; only its fence waits here. */
        s->stream.stage="deferred"; *done=at+accepted; return 0;
    }
    unsigned slot=(s->drm_head+s->drm_count)%SAVAGE_DRM_RING;
    s->drm_open=false;   /* fx-q3cpu round 7: this fence covers the unfenced words before it */
    s->drm_ring[slot].tag=tag; s->drm_ring[slot].ticket=++s->drm_tail;
    s->drm_ring[slot].deadline=deadline; s->drm_count++;
    if (s->drm_count>s->drm_high_water) s->drm_high_water=s->drm_count;
    s->drm_ring[slot].queued_us=s->io.now_us(s->io.ctx);   /* fx-hlperf */
    gpu_ring_queued(s,s->drm_ring[slot].queued_us);
    s->stream.stage="queued"; *done=at; return 0;
}
/* fx-q3cpu round 4 (lead decision 2026-11-21 20:59 item 3): the words of a
 * Mesa command buffer that continue in a later call of the same control,
 * without a fence. Linux v6.1.100 savage_bci.c: faked DMA pages do not age
 * (savage_dma_wait returns at once for &dev_priv->fake_dma) and
 * savage_fake_dma_flush writes each page into the BCI behind BEGIN_BCI's
 * FIFO credit only, with no event or WAIT; savage_dma_alloc flushes the
 * faked buffer when it is full and goes on filling it. So a command buffer
 * larger than the faked buffer reaches the BCI as one stream: only the
 * control's last flush is fenced (savage2d_drm_queue). Same checks, FIFO
 * budget, window and setup words as savage2d_drm_queue; no ring slot, no
 * tag, so the hardware event namespace is unchanged; the fence of the next
 * savage2d_drm_queue (or savage2d_drm_finish's idle wait) covers these
 * words. */
int savage2d_drm_queue_more(struct savage2d *s,const uint32_t *p,unsigned n,unsigned *done,bool setup)
{
    if (done) *done=0;
    if (!s || !done) return -EINVAL;
    int valid=savage2d_drm_validate_chip(s,p,n); if (valid) return valid;
    if (!s->active || s->quarantined) return -EIO;
    if (!s->render3d_qualified || !drm_chip(s)) return -EOPNOTSUPP;
    if (settle_marked(s)) return -EIO;
    /* fx-q3submit: as savage2d_drm_queue, without a fence. */
    bool queued=false;
    int before=defer_before(s,p,n,false,&queued);
    if (before) return before;
    if (queued) {
        s->stream=(struct savage_stream_record){.stage="deferred",.total=n};
        *done=n; return 0;
    }
    const bool defer=defer_active(s);
    if (s->cpu_safe) {
        /* fx-q3cpu round 5: the rebase after an idle proof stays on the
         * register (the engine's own tag, not a wait); counted. */
        uint32_t raw=s->io.read32(s->io.ctx,savage_family_event_reg(s->chip)); s->mmio_reads++;
        if (raw==UINT32_MAX) return fail(s,"dead_event_mmio");
        s->drm_observed=(uint16_t)raw; s->event_tag=(uint16_t)raw;
    }
    uint64_t start=s->io.now_us(s->io.ctx),deadline=start+RENDER3D_WAIT_US;
    if (!s->drm_overlap && s->drm_count && s->drm_ring[s->drm_head].deadline<deadline)
        deadline=s->drm_ring[s->drm_head].deadline;
    struct bci_budget budget={.untimed=true,.deadline=deadline,.yield_after=start+WAIT_US};
    s->stream=(struct savage_stream_record){.stage="feed",.total=n};
    struct bci_budget window={.start=start};
    s->cpu_safe=false; s->submitted=true;
    s->io.drain(s->io.ctx); fifo_free=0; fifo_busy=false;
    int e=0; unsigned at=0;
    if (setup) {
        const uint32_t mask[]={0x960100d7u,UINT32_MAX};
        e=fifo_send_budget(s,mask,2,&budget);
    }
    bool deferred=false;
    budget.nowait=defer;   /* fx-q3submit */
    while (!e && at<n) {
        if (at && (window_closed(s,&window) || budget.reads>=SLICED_POLLS)) { s->stream.closed=true; break; }
        unsigned size=mesa_packet_size(s,p+at,n-at);
        budget.wrote=0;
        e=fifo_send_budget(s,p+at,size,&budget);
        if (!e) { at+=size; s->stream.commands++; continue; }
        if (!budget.blocked) break;
        const unsigned part=budget.wrote;
        budget.blocked=false; e=0;
        if (drm_submitq_accept(&s->defer,p+at+part,n-at-part,false,0,0)) { at+=part; deferred=true; break; }   /* fx-q3net2 */
        budget.nowait=false;
        e=fifo_send_budget(s,p+at+part,size-part,&budget);
        if (!e) { at+=size; s->stream.commands++; }
    }
    fifo_free=0; fifo_busy=false;
    stream_merge(s,&budget); s->stream.words=at; s->stream.error=e;
    s->stream.us=s->io.now_us(s->io.ctx)-start;
    if (e) return render3d_hang(s);
    if (deferred) {
        s->drm_unfenced+=n; s->drm_open=true; s->defer_returns++;
        s->defer_blocked=true; s->defer_blocked_since=s->io.now_us(s->io.ctx);
        s->stream.stage="deferred"; *done=n; return 0;
    }
    s->drm_unfenced+=at;
    s->drm_open=true;    /* fx-q3cpu round 7: until a fence or an idle proof */
    gpu_ring_queued(s,s->io.now_us(s->io.ctx));
    s->stream.stage="queued"; *done=at; return 0;
}
/* One window for the whole list: a list that does not fit is refused with
 * the engine proven idle (-ETIMEDOUT, contained), never left half-written. */
int savage2d_render3d_batch(struct savage2d *s,const uint32_t *words,unsigned n)
{
    unsigned consumed=0;
    int e=savage2d_render3d_stream(s,words,n,&consumed);
    /* No s->reason: the engine is proven idle and stays active; a stale
     * token would mislabel a later, unrelated fault. */
    if (!e && consumed<n) e=-ETIMEDOUT;
    return e;
}
/* f2-92 host-to-screen image write: X.Org EXA SavageUploadToScreen
 * (savage_exa.c:433-561): RECT | XP | YP | CLIP_LR | SRC_COLOR, ROP CC,
 * CLIP_LR(x, x+w-1), XY, WH, then each row's bytes padded to a dword; the
 * destination is the global descriptor as in savagefb_imageblit
 * (savagefb_accel.c:115-134, DEST_GBD, no inline descriptor words) and as
 * this driver's fill and copy. Only the clipped pixels are sent: rows
 * outside the clip are skipped, its columns become CLIP_LR. */
static int write_rect(void *ctx,const struct fb_rect *dst,const struct fb_rect *clip,const void *rows,uint32_t stride)
{
    struct savage2d *s=ctx;
    if (!s->active || s->quarantined || !dst || !clip || !rows || !stride) return -EINVAL;
    struct fb_rect r=*dst;
    int32_t x=r.x>clip->x?r.x:clip->x,y=r.y>clip->y?r.y:clip->y;
    int64_t right=(int64_t)r.x+r.width,bottom=(int64_t)r.y+r.height;
    if (right>(int64_t)clip->x+clip->width) right=(int64_t)clip->x+clip->width;
    if (bottom>(int64_t)clip->y+clip->height) bottom=(int64_t)clip->y+clip->height;
    if (right<=x || bottom<=y) return 0;
    r=(struct fb_rect){x,y,(int32_t)(right-x),(int32_t)(bottom-y)};
    if (!valid_rect(s,&r) || dst->width<=0 || stride<(unsigned)dst->width*(s->fb->bpp/8)) return -EINVAL;
    size_t offset=(size_t)(y-dst->y)*stride+(size_t)(x-dst->x)*(s->fb->bpp/8);
    size_t bytes=(size_t)(r.height-1)*stride+(size_t)r.width*(s->fb->bpp/8);
    ddx_wake(s);
    int e=savage_ddx_upload(s->ddx,r.x,r.y,r.width,r.height,(const uint8_t *)rows+offset,bytes,stride);
    if (!e) e=savage_ddx_sync(s->ddx);
    ddx_block(s);
    if (e) return fail(s,"upstream_upload");
    s->submitted=true;s->cpu_safe=true;s->operations++;s->writes++;s->write_words+=(bytes+3)/4;
    return 0;
}
/* f2-92: offscreen rows after the scanout lease (`size` bytes) and below
 * the cursor page (or the end of VRAM) and X.Org's 2048-line limit. */
bool savage2d_offscreen_span(const struct fb_device *d, uint32_t vram, uint32_t cursor_offset,
                             uint32_t *first, uint32_t *end)
{
    if (!d || !d->pitch || !vram || !first || !end) return false;
    uint32_t start = (uint32_t)(((uint64_t)d->size + d->pitch - 1) / d->pitch);
    uint32_t limit = (cursor_offset ? cursor_offset : vram) / d->pitch;
    if (limit > OFFSCREEN_ROWS_MAX) limit = OFFSCREEN_ROWS_MAX;
    if (start < d->height || limit <= start ||
        (uint64_t)d->phys + (uint64_t)limit * d->pitch > UINT32_MAX) return false;
    *first = start; *end = limit;
    return true;
}
static uint32_t offscreen_rows(void *ctx, uint32_t *first)
{
    struct savage2d *s = ctx;
    if (!s->active || s->quarantined || s->rows <= s->height || s->write_state <= 0 || !s->offscreen_ok) return 0;
    if (first) *first = s->offscreen_first;
    return s->rows;
}
/* fx-animfluid round 4: accel_ops.offscreen_cpu, the WC alias of row
 * *first (see offscreen_map) while the off-screen rows are this engine's and
 * proven (offscreen_rows), or NULL. */
static uint8_t *offscreen_cpu(void *ctx, uint32_t *first, uint32_t *end, uint32_t *pitch)
{
    struct savage2d *s = ctx;
    uint32_t f = 0, e = offscreen_rows(ctx, &f);
    if (s != &engine || !offscreen_alias || offscreen_claim < 0 || !e || f != offscreen_first_row ||
        e != offscreen_live_end() || !s->fb || s->fb->pitch != offscreen_cpu_pitch || !first || !end || !pitch) return 0;
    *first = f; *end = e; *pitch = offscreen_cpu_pitch;
    return offscreen_alias;
}
static void set_pause(void *ctx, int (*pause)(void *), void *arg)
{
    struct savage2d *s = ctx;
    s->pause = pause; s->pause_arg = arg;
}
static int copy_rect(void *ctx,const struct fb_rect *r,int32_t dx,int32_t dy)
{
    struct savage2d *s=ctx;
    struct fb_rect dst={dx,dy,r?r->width:0,r?r->height:0};
    if (!s->active || s->quarantined || !valid_rect(s,r) || !valid_rect(s,&dst)) return -EINVAL;
    ddx_wake(s);
    int e=savage_ddx_copy(s->ddx,r->x,r->y,dx,dy,r->width,r->height,-1);
    if (!e) e=savage_ddx_sync(s->ddx);
    ddx_block(s);
    if (e) return fail(s,"upstream_copy");
    s->submitted=true;s->cpu_safe=true;s->operations++;note_used();return 0;
}
/* fx-deskmotion2: accel_ops.copy_mark. The copy goes through the same EXA
 * Prepare/Copy/Done hooks, then returns without SavageEXASync: EXA marks the
 * screen as needing a sync (xorg-server 1.7.7 exa.c exaMarkSync, as
 * savage_exa.c SavageUploadToScreen does after its BCI host-data blit) and
 * waits only before CPU access (exaWaitSync -> WaitMarker = SavageEXASync).
 * Here that wait is sync_engine: the owner's bounded idle poll with its
 * fault and quarantine path, unchanged. cpu_safe stays false until then, so
 * every CPU path of fbdev syncs first or refuses. */
static int copy_mark(void *ctx,const struct fb_rect *r,int32_t dx,int32_t dy)
{
    struct savage2d *s=ctx;
    struct fb_rect dst={dx,dy,r?r->width:0,r?r->height:0};
    if (!s->active || s->quarantined || !valid_rect(s,r) || !valid_rect(s,&dst)) return -EINVAL;
    /* A 3D batch in flight keeps its own event wait: the synchronous copy. */
    if (s->event_pending) return copy_rect(ctx,r,dx,dy);
    ddx_wake(s);   /* fx-q3cpu round 7: before the marker (a 2D-only queue) */
    s->cpu_safe=false; s->submitted=true; s->mark_pending=true;
    int e=savage_ddx_copy(s->ddx,r->x,r->y,dx,dy,r->width,r->height,-1);
    ddx_block(s);
    if (e) return fail(s,"upstream_copy");
    s->operations++; s->marked++; note_used(); return 0;
}
static int fill_rect(void *ctx,const struct fb_rect *r,uint32_t colour)
{
    struct savage2d *s=ctx;
    if (!s->active || s->quarantined || !valid_rect(s,r)) return -EINVAL;
    ddx_wake(s);
    int e=savage_ddx_fill(s->ddx,r->x,r->y,r->width,r->height,colour,false);
    if (!e) e=savage_ddx_sync(s->ddx);
    ddx_block(s);
    if (e) return fail(s,"upstream_fill");
    s->submitted=true;s->cpu_safe=true;s->operations++;note_used();return 0;
}
/* fx-deskaccel: accel_ops.wait_vblank, the DDX's retrace wait. A transport
 * fault quarantines as any engine request; an expired poll continues, as
 * upstream does after its own spin limit. */
static int wait_vblank(void *ctx)
{
    struct savage2d *s=ctx;
    if (!s->active || s->quarantined || !s->ddx) return -EOPNOTSUPP;
    int e=savage_ddx_wait_vblank(s->ddx);
    if (e) return fail(s,"upstream_vblank");
    return 0;
}
/* fx-deskaccel round 3: accel_ops.flip, the DDX's AdjustFrame (ddx.c
 * savage_ddx_flip). Row 0 or a page wholly inside the engine-only rows. */
static int display_flip(void *ctx, uint32_t row, bool wait)   /* fx-hlplay round 5: not fbdev's `flip` */
{
    struct savage2d *s=ctx;
    if (!s->active || s->quarantined || !s->ddx) return -EOPNOTSUPP;
    if (row && (row<s->offscreen_first || row<s->height || (uint64_t)row+s->height>s->rows || !s->offscreen_ok))
        return -EINVAL;
    ddx_wake(s);
    int e=savage_ddx_flip(s->ddx,row,wait);
    /* fx-hlblack: one record per shown page and mode set, so a trial log
     * tells a display start the chip holds from a page nobody wrote. */
    uint32_t stream[2]={0,0};
    bool report=!e && row && s->flip_reported!=row;
    int read=report ? savage_ddx_scanout_read(s->ddx,stream) : 0;
    ddx_block(s);
    if (report) {
        s->flip_reported=row;
        klog("[accel] savage flip row=%u pitch=%u start=%08x mm81c0=%08x mm81c4=%08x read=%d source=xorg-2.3.9-SavageDoAdjustFrame",
             row,savage_ddx_pitch(s->ddx),row*savage_ddx_pitch(s->ddx),stream[0],stream[1],read);
    }
    if (e==-22) return -EINVAL;
    /* fx-hlplay round 5: the display start may already hold the new row
     * (an error after the AdjustFrame stores): the quarantine homes it. */
    if (e) { if (row) s->scanout_row=row; return fail(s,"upstream_flip"); }
    s->scanout_row=row;
    return 0;
}
/* fx-hlplay round 5: accel_ops.panic_home. Interrupts off, no lock, no
 * engine wait: only the display start register program, whatever state the
 * engine (or a request interrupted by the panic) is in. */
static void panic_home(void *ctx)
{
    struct savage2d *s=ctx;
    if (s->ddx) savage_ddx_scanout_home(s->ddx);
    s->scanout_row=0;
}
/* fx-deskaccel round 6: accel_ops.crtc_lines. The vertical timing as the
 * DDX programs it: VGA CR06 (total - 2), CR12 (display end - 1) and CR10
 * (sync start) with their overflow bits 8/9 in CR07 (xorg-server 1.7.7
 * vgaHW.c vgaHWInit, CRTC[6]/[7]/[16]/[18]) and bit 10 in the Savage's CR5E
 * (xf86-video-savage 2.3.9 SavageModeInit: bit 0 total, bit 1 display end,
 * bit 4 sync start). Read only; port reads as the rest of this file. */
static int crtc_lines(void *ctx, uint32_t *total, uint32_t *sync_start, uint32_t *display)
{
    struct savage2d *s=ctx;
    if (!s->active || s->quarantined || !total || !sync_start || !display) return -ENODEV;
    uint32_t cr06=port_cr_read(s,0x06), cr07=port_cr_read(s,0x07), cr10=port_cr_read(s,0x10),
             cr12=port_cr_read(s,0x12), cr5e=port_cr_read(s,0x5e);
    *total=(cr06|(cr07&0x01u)<<8|(cr07&0x20u)<<4|(cr5e&0x01u)<<10)+2u;
    *display=(cr12|(cr07&0x02u)<<7|(cr07&0x40u)<<3|(cr5e&0x02u)<<9)+1u;
    *sync_start=cr10|(cr07&0x04u)<<6|(cr07&0x80u)<<2|(cr5e&0x10u)<<6;
    return 0;
}
static int pattern_rect(void *ctx,const struct fb_rect *r,const uint8_t pattern[8],uint32_t fg,uint32_t bg)
{
    struct savage2d *s=ctx;uint32_t low=0,high=0;
    if (!s->active || s->quarantined || !valid_rect(s,r) || !pattern) return -EINVAL;
    for (unsigned i=0;i<4;i++) { low|=(uint32_t)pattern[i]<<(i*8);high|=(uint32_t)pattern[i+4]<<(i*8); }
    ddx_wake(s);
    int e=savage_ddx_pattern(s->ddx,r->x,r->y,r->width,r->height,low,high,fg,(int)bg);
    if (!e) e=savage_ddx_sync(s->ddx);
    ddx_block(s);
    if (e) return fail(s,"upstream_pattern");
    s->submitted=true;s->cpu_safe=true;s->operations++;note_used();return 0;
}
static uint32_t command_bits(void *ctx)
{
    struct savage2d *s=ctx;
    /* fx-deskaccel round 5: MONO is the DDX's XAA scanline colour expansion
     * (ddx.c savage_ddx_color_expand), so text rows are drawn by the engine. */
    return s->active && !s->quarantined ? (1u<<CIUKI_CMD_FILL)|(1u<<CIUKI_CMD_COPY)|(1u<<CIUKI_CMD_MONO) : 0;
}
/* The batch resolver retains exactly this scanout or its offscreen lease.
 * Do not accept arbitrary system surfaces, aliases, formats or descriptors. */
static bool command_target(struct savage2d *s, const struct swdib_target *t, uint32_t *row)
{
    const struct fb_device *f=s->fb;
    if (!t || !f || (t->kind!=CIUKI_TARGET_SCANOUT && t->kind!=CIUKI_TARGET_VIDEO) ||
        !f->pitch || t->offset%f->pitch || t->offset/f->pitch>INT32_MAX ||
        (uint64_t)f->phys+t->offset!=t->device.phys || t->device.pitch!=f->pitch ||
        t->device.width!=f->width || t->device.bpp!=f->bpp ||
        t->device.red_size!=f->red_size || t->device.red_pos!=f->red_pos ||
        t->device.green_size!=f->green_size || t->device.green_pos!=f->green_pos ||
        t->device.blue_size!=f->blue_size || t->device.blue_pos!=f->blue_pos ||
        t->device.generation!=f->generation) return false;
    *row=(uint32_t)(t->offset/f->pitch);
    if (t->kind==CIUKI_TARGET_SCANOUT) return !*row && t->device.height==s->height;
    return s->offscreen_ok && s->write_state>0 && *row>=s->offscreen_first &&
        (uint64_t)*row+t->device.height<=s->rows;
}
/* fx-deskaccel round 5: one validated CIUKI_CMD_MONO record (swdib_validate:
 * data_bytes == (sh-1)*stride + (sw+7)/8, flags TRANSPARENT_BG only) whose
 * destination lies wholly over its source bits (swdib writes nothing for
 * pixels outside sw x sh: such a record stays with the software executor). */
static int mono_rect(struct savage2d *s,const struct fb_rect *dst,const struct ciuki_batch_record *r,const uint8_t *data)
{
    if (!data || r->sx<0 || r->sy<0 || (uint64_t)(uint32_t)r->sx+r->dw>r->sw ||
        (uint64_t)(uint32_t)r->sy+r->dh>r->sh || !r->stride) return -EOPNOTSUPP;
    size_t skip=(size_t)(uint32_t)r->sy*r->stride;
    if (skip>=r->data_bytes) return -EOPNOTSUPP;
    int bg=r->flags&CIUKI_CMD_TRANSPARENT_BG ? -1 : (int)swdib_pack(s->fb,r->background);
    ddx_wake(s);
    int e=savage_ddx_color_expand(s->ddx,dst->x,dst->y,dst->width,dst->height,data+skip,r->data_bytes-skip,
                                  r->stride,(unsigned)r->sx,swdib_pack(s->fb,r->foreground),bg);
    if (e==-22) { ddx_block(s); return -EOPNOTSUPP; }
    if (!e) e=savage_ddx_sync(s->ddx);
    ddx_block(s);
    if (e) return fail(s,"upstream_mono");
    s->submitted=true;s->cpu_safe=true;s->operations++;note_used();return 0;
}
static int command(void *ctx, const struct swdib_command *c)
{
    struct savage2d *s=ctx;
    const struct ciuki_batch_record *r=c->record;
    uint32_t dst_row,src_row=0;
    if (r && r->opcode==CIUKI_CMD_MONO) {
        if (r->clip_count || !command_target(s,c->dst,&dst_row) || r->dx<0 || r->dy<0 || !r->dw || !r->dh ||
            (uint64_t)(uint32_t)r->dx+r->dw>c->dst->device.width ||
            (uint64_t)(uint32_t)r->dy+r->dh>c->dst->device.height) return -EOPNOTSUPP;
        struct fb_rect dst={r->dx,r->dy+(int32_t)dst_row,(int32_t)r->dw,(int32_t)r->dh};
        if (!s->active || s->quarantined || !valid_rect(s,&dst)) return -EOPNOTSUPP;
        return mono_rect(s,&dst,r,c->data);
    }
    if (!r || (r->opcode!=CIUKI_CMD_FILL && r->opcode!=CIUKI_CMD_COPY) ||
        r->clip_count || !command_target(s,c->dst,&dst_row) ||
        (r->opcode==CIUKI_CMD_COPY && !command_target(s,c->src,&src_row))) return -EOPNOTSUPP;
    /* The generic executor handles clipping. Refuse before every write if
     * the whole rectangle cannot use the engine's global descriptor. */
    if (r->dx<0 || r->dy<0 || !r->dw || !r->dh ||
        (uint64_t)(uint32_t)r->dx+r->dw>c->dst->device.width ||
        (uint64_t)(uint32_t)r->dy+r->dh>c->dst->device.height ||
        (r->opcode==CIUKI_CMD_COPY && (r->sx<0 || r->sy<0 ||
         (uint64_t)(uint32_t)r->sx+r->dw>c->src->device.width ||
         (uint64_t)(uint32_t)r->sy+r->dh>c->src->device.height))) return -EOPNOTSUPP;
    struct fb_rect dst={r->dx,r->dy+(int32_t)dst_row,(int32_t)r->dw,(int32_t)r->dh};
    struct fb_rect src={r->sx,r->sy+(int32_t)src_row,(int32_t)r->dw,(int32_t)r->dh};
    if (!valid_rect(s,&dst) || (r->opcode==CIUKI_CMD_COPY && !valid_rect(s,&src))) return -EOPNOTSUPP;
    int e=r->opcode==CIUKI_CMD_FILL ? fill_rect(s,&dst,swdib_pack(s->fb,r->foreground)) :
        copy_rect(s,&src,dst.x,dst.y);
    return e;
}
static int cursor_show(void *ctx,bool show)
{
    struct savage2d *s=ctx;
    if (!s->active || s->quarantined || !s->cursor || (show && !s->cursor_loaded)) return -ENODEV;
    int e=savage_ddx_cursor_show(s->ddx,show);
    return e ? fail(s,"upstream_cursor") : 0;
}
static uint32_t cursor_rgb(const struct fb_device *d, uint32_t pixel)
{
    /* accel_ops receives native framebuffer pixels. The streams cursor
     * colour stack takes RGB888, independently of the scanout packing. */
    const unsigned sizes[]={d->blue_size,d->green_size,d->red_size};
    const unsigned positions[]={d->blue_pos,d->green_pos,d->red_pos};
    uint32_t rgb=0;
    for (unsigned i=0;i<3;i++) {
        if (!sizes[i] || sizes[i]>8 || positions[i]>24) return 0;
        uint32_t mask=(1u<<sizes[i])-1;
        rgb|=((((pixel>>positions[i])&mask)*255u+mask/2u)/mask)<<(i*8);
    }
    return rgb;
}
static int cursor_set(void *ctx,const struct accel_cursor *c)
{
    struct savage2d *s=ctx;
    if (!c || !s->cursor || !s->active || s->quarantined) return -ENODEV;
    uint8_t image[1024];savage_ddx_cursor_convert(c->mask,c->image,image);
    /* fx-gamecursor2: the streams cursor's colour stack (CR4A/CR4B) takes
     * RGB888 whatever the scanout depth, independently of the DAC palette
     * (xf86-video-savage 2.3.9 savage_cursor.c SavageSetCursorColors; the X
     * server passes RGB under HARDWARE_CURSOR_TRUECOLOR_AT_8BPP). The exact
     * colours go there; re-expanding the packed pixel gave an 8-bpp lease's
     * palette index as a 3:3:2 colour. The Savage4 at 8 bpp takes the
     * index (the X server passes the colormap pixel without that flag). */
    uint32_t fg=cursor_rgb(s->fb,c->foreground), bg=cursor_rgb(s->fb,c->background);
    if (c->exact_rgb && savage_ddx_cursor_truecolor(s->ddx)) { fg=c->foreground_rgb; bg=c->background_rgb; }
    else if (s->fb->bpp==8) { fg=c->foreground&0xffu; bg=c->background&0xffu; }
    int e=savage_ddx_cursor_image(s->ddx,image,fg,bg);
    if (e) return fail(s,"upstream_cursor_image");
    s->cursor_loaded=true;return 0;
}
static int cursor_move(void *ctx,int32_t x,int32_t y)
{
    struct savage2d *s=ctx;
    if (!s->active || s->quarantined || !s->cursor) return -ENODEV;
    int e=savage_ddx_cursor_move(s->ddx,x,y);
    return e ? fail(s,"upstream_cursor_move") : 0;
}
/* fx-modeset: the engine DDX on a native lease scanout whose provider
 * restores the desktop with its own LeaveVT (platform.c
 * savage_display_lease_restores). That LeaveVT rewrites every register this
 * DDX's LeaveVT would (the same SavageWriteMode register branch, from the
 * provider's ScreenInit snapshot) and resets the engine (SavageGEReset), so
 * the engine DDX ends as X ends a screen that does not own the VT: idle
 * proven (sync_engine above), the hardware cursor hidden (what its LeaveVT's
 * CR45 restore gave: the lease mode starts with the cursor off,
 * SavageWriteMode's BIOS branch "Disable HW cursor"), then SavageUnmapMem
 * (SavageDisableMMIO and the unmaps, savage_ddx_commit). This saves one
 * SavageGEReset (40.1 ms) and two VerticalRetraceWait per return. Any other
 * state (no such lease, a faulted DDX, the display reset's stop) keeps the
 * LeaveVT.
 * fx-modeset round 2: only the stop of a clean runtime engine (F1: not
 * quarantined, no owed fault, no render3d fault or hang: those stops are
 * recoveries whose reset is this DDX's own LeaveVT), and only while the
 * provider has a return transaction open (platform.c return_window: never
 * a fault recovery, power stop or diagnostic) and only in the stop of that
 * return's own admission (round 3, N1: stop_engine). A failed cursor hide or
 * unmap falls back to the DDX's own LeaveVT (F3) and has its own record
 * (F6); a handover owes the next attach a reset until the provider's
 * LeaveVT is confirmed (F4, savage2d_lease_end). */
static const char *stop_leave_vt="none"; /* fx-modeset: for runtime_stop's cost record */
static bool lease_handover(const struct savage2d *s, bool allowed)
{
    return allowed && s->ddx && s->fb && savage_display_lease_restores &&
        !s->quarantined && !s->fault_owed && !s->render3d_fault && !s->render3d_hang &&
        savage_ddx_state(s->ddx)==SAVAGE_DDX_ACTIVE && savage_display_lease_restores(s->fb);
}
static int stop_engine_as(struct savage2d *s, bool handover_allowed)
{
    if (!s->touched) return s->cpu_safe ? 0 : sync_engine(s);
    /* fx-deskaccel round 3; fx-hlplay round 5: before the idle proof, so a
     * stop that fails it (-EIO, the engine kept) still shows row 0, which
     * the CPU fallback draws. A display start write is no engine access. */
    if (s->scanout_row && s->ddx) { savage_ddx_scanout_home(s->ddx); s->scanout_row=0; }
    if (sync_engine(s)) return -EIO;
    int e=0;
    if (lease_handover(s,handover_allowed)) {
        const char *step="quiesce";
        e=savage_ddx_cursor_quiesce(s->ddx);
        if (!e) { step="unmap"; e=savage_ddx_commit(s->ddx); }
        if (!e) {
            stop_leave_vt="provider"; handover_reset_owed=true;
            klog("[accel] savage stop leave_vt=provider mode=%ux%ux%u error=%d",
                 s->fb->width,s->fb->height,s->fb->bpp,e);
        } else {
            /* F3: a refused hide/unmap (a DDX error held while ACTIVE)
             * leaves the DDX's own LeaveVT, which accepts it, as before
             * this lane. A partial unmap (the DDX away, its registers gone)
             * cannot restore: the provider's LeaveVT still runs and the
             * next attach owes the reset. */
            enum savage_ddx_state was=savage_ddx_state(s->ddx);
            bool leave=was==SAVAGE_DDX_ACTIVE; /* not away: close runs LeaveVT */
            int own=was==SAVAGE_DDX_CLOSED ? 0 : savage_ddx_close(s->ddx); /* the unmap completed */
            bool restored=leave && !own;
            if (!restored) handover_reset_owed=true;
            stop_leave_vt=restored ? "own" : "provider";
            klog("[accel] savage stop handover=failed step=%s mode=%ux%ux%u error=%d fallback=%s result=%d",
                 step,s->fb->width,s->fb->height,s->fb->bpp,e,leave ? "leave_vt" : "unmap",own);
            if (own) return fail(s,leave ? "upstream_leave_vt" : "upstream_unmap"); /* round 3 (N3) */
            e=0;
        }
    } else if (s->ddx) { e=savage_ddx_close(s->ddx); stop_leave_vt="own"; }
    if (e) return fail(s,"upstream_leave_vt");
    s->active=false;s->touched=false;s->cursor_loaded=false;s->mmio_saved=false;s->ddx=NULL;
    return 0;
}
/* fx-modeset round 2 (F4): platform.c's end, once its LeaveVT ran (0) or
 * failed (its error). A handover's engine is reset by that LeaveVT; when it
 * failed, the next attach resets it (upstream EnterVT's SavageGEReset). */
void savage2d_lease_end(int leave_vt_error)
{
    if (!handover_reset_owed) return;
    if (!leave_vt_error) { handover_reset_owed=false; return; }
    klog("[accel] savage handover reset=owed reason=provider_leave_vt error=%d",leave_vt_error);
}
/* fx-modeset round 3 (N1): accel_ops.stop. The handover is allowed only
 * for the stop inside a mode change's own admission (fbdev change_admit,
 * on its task): the return window opens before fbdev_change_begin, whose
 * waits can sleep up to 5 s, and a restart's fbdev_power_stop meanwhile
 * keeps the DDX's own LeaveVT (its SavageGEReset before the video POST). */
static int stop_engine(void *ctx)
{
    bool (*const stopping)(void)=fbdev_change_stopping;
    return stop_engine_as(ctx,stopping && stopping());
}
/* fx-accellost: a 3D quarantine taken without the presenter left the cursor
 * enabled and the leases held (savage2d_render3d_fault). Presenter held:
 * what fault() would have done, after the one final idle observation. */
static void owed_fault(struct savage2d *s)
{
    if (!s->fault_owed) return;
    s->fault_owed = false;
    if (s->ddx) (void)savage_ddx_cursor_quiesce(s->ddx);
    /* fx-hlplay round 5: as fault() does, row 0 shown again for the CPU. */
    if (s->scanout_row && s->ddx) { savage_ddx_scanout_home(s->ddx); s->scanout_row=0; }
    (void)sync_engine(s);

    if (s->io.fault) s->io.fault(s->io.ctx);
}
static int cursor_off(void *ctx)
{
    struct savage2d *s = ctx;
    owed_fault(s);
    return s->active && !s->quarantined && s->cursor ? cursor_show(s, false) : 0;
}
static unsigned capabilities(void *ctx)
{
    struct savage2d *s = ctx;
    return s->active && !s->quarantined ? 1u | (s->cursor ? 2u : 0u) : 0u;
}
static bool cpu_ready(void *ctx)
{ const struct savage2d *s = ctx; return s->cpu_safe || lockup_fallback(s); }
enum savage_chip savage2d_chip(uint16_t device)
{
    switch (device) {
#define SAVAGE_DEVICE(id, chip) case id: return chip;
#include "savage_ids.h"
#undef SAVAGE_DEVICE
    default: return SAVAGE_UNKNOWN;
    }
}
static bool early_chip(enum savage_chip chip)
{ return chip == SAVAGE_3D || chip == SAVAGE_MX; }
unsigned savage2d_framebuffer_bar(const struct pci_func *p)
{ return p && early_chip(savage2d_chip(p->device)) ? 0u : 1u; }

bool savage2d_supported(const struct pci_func *p)
{
    return p && p->class_code == 3 && p->vendor == 0x5333 &&
        savage2d_chip(p->device) != SAVAGE_UNKNOWN;
}
/* The upstream layout owns COB placement; the platform checks its extent. */
bool savage2d_cob_span(const struct fb_device *d,uint32_t vram,uint32_t *offset)
{
    struct savage_ddx_layout layout;
    if(!d || !offset || savage_ddx_layout(0x8a20,vram,false,&layout) || !layout.cob_bytes ||
        layout.cursor<d->size || d->phys>UINT32_MAX-vram)return false;
    *offset=layout.cob;return true;
}
static bool mode_supported(const struct fb_device *d)
{
    return d && d->present && (d->bpp==8 || d->bpp==16 || d->bpp==32) && d->width && d->height &&
        d->width<=2048 && d->height<=2048 && !(d->pitch%(16*(d->bpp/8))) &&
        d->pitch/(d->bpp/8)<=4095 && d->pitch>=d->width*(d->bpp/8) &&
        (uint64_t)d->pitch*d->height<=d->size;
}

/* fx-q3cpu round 5: the CiukiOS qualification of the shadow status page,
 * after every program that enables it (the DRI screen's enable, a later
 * restart's SavageInitialize2DEngine). Upstream trusts the page; this one
 * image also runs on machines whose bridge or chipset may not deliver the
 * chip's bus-master writes, so the page is used only after it has shown
 * one event tag: the owner's WAIT for both engines and the tag (as X's
 * ShadowWait and the DRM's savage_bci_emit_event emit it), its completion
 * proven by the MMIO event register as before, then the same tag in word 1
 * of the page within SHADOW_LATENCY_US of that proof (a bus-master write
 * of one word lands in microseconds; the FIFO rule above tolerates a lag
 * of about two PIO pages, 0.9 ms, so the bound keeps a 9x margin) and a
 * word-0 count below threshold_hi (the queue is empty). A page that shows
 * the tag later, but within SHADOW_QUALIFY_US, is refused as slow. Otherwise the setting is turned off
 * the way X turns it off when DRI initialization fails
 * (savage_driver.c 3483-3486: ShadowStatus reset, SavageInitialize2DEngine
 * again), for the rest of the boot, and the DRM waits keep the registers. */
#define SHADOW_QUALIFY_US WAIT_US
#define SHADOW_LATENCY_US 100u
/* The page off for the rest of the boot, the way X turns the setting off
 * (savage_driver.c 3483-3486: ShadowStatus reset, SavageInitialize2DEngine
 * again: MM48C0C = 0 and MM48C18 without the status update, savage_accel.c
 * 173-193), then an idle proof; the DRM waits read the registers again. */
static int area_qualify(struct savage2d *s);
static int shadow_off(struct savage2d *s,const char *reason)
{
    s->shadow_on=false; s->shadow_reason=reason; s->shadow_refused++; s->shadow_requested=false;
    int e=savage_ddx_shadow_status(s->ddx,false,0);
    if (e) return fail(s,"upstream_shadow_off");
    s->cpu_safe=false; s->submitted=true;
    if (wait_idle(s)) return fault(s);
    s->cpu_safe=true;
    /* fx-q3cpu round 7: with shadow=1 the off sequence programmed X's
     * frame-buffer area again (ddx.c, savage_driver.c 3483-3486). */
    return area_qualify(s);
}
/* The CiukiOS proof of a status shadow (the DRI page or the frame-buffer
 * area): NULL when it showed the owner's tag within SHADOW_LATENCY_US with
 * word 0 below threshold_hi, else the refusal; *error when the engine
 * itself faulted (fault() recorded it). */
static const char *status_probe(struct savage2d *s,volatile uint32_t *words,uint32_t *word0,uint32_t *word1,
                                uint64_t *lag,int *error)
{
    const char *refusal=!savage_family_dri(s->chip) ? "chip" : !s->cob_entries ? "no_cob" :
        s->shadow_hi>=BCI_FIFO_WORDS+s->cob_entries ? "thresholds" : 0;
    bool seen=false;
    *word0=*word1=0; *lag=0; *error=0;
    if (refusal) return refusal;
    words[0]=0; words[1]=0;   /* no earlier tag can pass */
    s->io.drain(s->io.ctx);
    int e=send_bci_domain(s,NULL,0,BCI_WAIT_2D|0x00010000u,false);
    if (e) { *error=e; return "engine"; }
    uint64_t start=s->io.now_us(s->io.ctx);
    for (;;) {
        *word1=words[1]; *word0=words[0];
        *lag=s->io.now_us(s->io.ctx)-start;
        if ((uint16_t)*word1==s->event_tag) { seen=true; break; }
        if (*lag>=SHADOW_QUALIFY_US) break;
        if (s->io.delay_us(s->io.ctx,POLL_US)) break;
    }
    return !seen ? "no_update" : *lag>SHADOW_LATENCY_US ? "slow_update" :
        (*word0&s->fifo_mask)>=s->shadow_hi ? "status_word" : 0;
}
static int shadow_qualify(struct savage2d *s)
{
    s->shadow_on=false;
    if (!s->shadow || !s->shadow_requested) return 0;
    uint32_t word0,word1; uint64_t lag; int error;
    const char *refusal=status_probe(s,s->shadow,&word0,&word1,&lag,&error);
    if (error) return error;
    if (!refusal) {
        s->shadow_on=true; s->shadow_reason="on"; s->shadow_qualified++;
        klog("[accel] savage shadow on phys=%08x tag=%04x word0=%08x lag_us=%llu hi=%u lo=%u credit=%u",
            s->shadow_phys,s->event_tag,word0,(unsigned long long)lag,s->shadow_hi,s->shadow_lo,
            BCI_FIFO_WORDS+s->cob_entries-s->shadow_hi);
        return 0;
    }
    klog("[accel] savage shadow refused reason=%s phys=%08x tag=%04x word0=%08x word1=%08x lag_us=%llu registers=mmio scope=boot",
        refusal,s->shadow_phys,s->event_tag,word0,word1,(unsigned long long)lag);
    return shadow_off(s,refusal);
}
/* fx-q3cpu round 7: X's frame-buffer status area (shadow=1 without the
 * DRI page), proven as the page is after every program that enables it
 * (the attach, a restart, the page going away). The chip writes its own
 * memory here, so no bus-master condition applies; the area is read
 * through the cursor page's uncached alias. Refused: X's off program for
 * the setting (ConfigShadowStatus off, SavageInitShadowStatus and
 * SavageInitialize2DEngine, savage_driver.c 3483-3486), for the boot; the
 * 2D waits keep the registers. */
/* fx-q3cpu round 8: the area step programs and proves the area with the
 * presenter held (fbdev_accel_exclusive), where no serial record may be
 * written; area_qualify's records are kept and written after it. */
static bool area_defer;
static char area_deferred[2][200];
static unsigned area_deferred_count;
static void area_log(const char *fmt,...) __attribute__((format(__printf__,1,2)));
static void area_log(const char *fmt,...)
{
    char line[256];
    va_list ap; va_start(ap,fmt);
    if (area_defer) { if (area_deferred_count<2) kvsnprintf(area_deferred[area_deferred_count++],sizeof(area_deferred[0]),fmt,ap); }
    else { kvsnprintf(line,sizeof(line),fmt,ap); klog("%s",line); }
    va_end(ap);
}
static int area_qualify(struct savage2d *s)
{
    s->area_on=false;
    if (!s->area_config || s->area_refused || !area_words(s) || !savage_ddx_shadow_area(s->ddx,&s->area_phys)) return 0;
    uint32_t word0,word1; uint64_t lag; int error;
    const char *refusal=status_probe(s,area_words(s),&word0,&word1,&lag,&error);
    if (error) return error;
    if (!refusal) {
        s->area_on=true; s->area_reason="on"; s->area_qualified++;
        area_log("[accel] savage shadow area on phys=%08x tag=%04x word0=%08x lag_us=%llu hi=%u lo=%u waits=shadow",
            s->area_phys,s->event_tag,word0,(unsigned long long)lag,s->shadow_hi,s->shadow_lo);
        return 0;
    }
    area_log("[accel] savage shadow area refused reason=%s phys=%08x tag=%04x word0=%08x word1=%08x lag_us=%llu waits=mmio scope=boot",
        refusal,s->area_phys,s->event_tag,word0,word1,(unsigned long long)lag);
    s->area_refused=true; s->area_reason=refusal;
    if (savage_ddx_shadow_config(s->ddx,false)) return fail(s,"upstream_shadow_off");
    s->cpu_safe=false; s->submitted=true;
    if (wait_idle(s)) return fault(s);
    s->cpu_safe=true;
    return 0;
}
int savage2d_shadow_enable(struct savage2d *s,volatile uint32_t *page,uint32_t phys)
{
    if (!s || !page || !phys || (phys&4095u) || ((uintptr_t)page&4095u)) return -EINVAL;
    if (!s->active || s->quarantined || !s->ddx) return -EIO;
    if (!s->cpu_safe || s->event_pending || s->drm_count) return -EBUSY;
    if (s->shadow_on && s->shadow==page && s->shadow_phys==phys) return 0;
    if (s->shadow_refused) { s->shadow_reason=s->shadow_reason ? s->shadow_reason : "refused"; return 0; }
    s->shadow=page; s->shadow_phys=phys; s->shadow_requested=true;
    s->area_on=false;   /* fx-q3cpu round 7: MM48C0C moves to the page (savage_dri.c 658-686) */
    for (unsigned i=0;i<1024u;i++) page[i]=0;
    /* SAVAGEDRIScreenInit then SavageInitialize2DEngine/SavageSetGBD with
     * ShadowStatus and ShadowPhysical (ddx.c savage_ddx_shadow_status). */
    int (*pause)(void *)=s->pause; s->pause=0;
    s->cpu_safe=false; s->submitted=true;
    int e=savage_ddx_shadow_status(s->ddx,true,phys);
    if (e) { s->pause=pause; return fail(s,"upstream_shadow"); }
    if (wait_idle(s)) { s->pause=pause; return fault(s); }
    s->cpu_safe=true;
    e=shadow_qualify(s);
    s->pause=pause;
    return e;
}
/* fx-q3cpu round 6: the page off for the rest of the boot on the 3D
 * owner's request (a durable shadow attempt an earlier client left, or one
 * that cannot be written while the page is on), after the queued 2D work
 * has drained (sync_engine). Nothing to do when no page is programmed. */
int savage2d_shadow_disable(struct savage2d *s,const char *reason)
{
    if (!s || !reason) return -EINVAL;
    if (!s->shadow_requested && !s->shadow_on) return 0;
    if (!s->active || s->quarantined || !s->ddx) return -EIO;
    if (s->event_pending || s->drm_count) return -EBUSY;
    int (*pause)(void *)=s->pause; s->pause=0;
    int e=sync_engine(s);
    if (!e) {
        klog("[accel] savage shadow off reason=%s phys=%08x registers=mmio scope=boot",reason,s->shadow_phys);
        e=shadow_off(s,reason);
    }
    s->pause=pause;
    return e;
}
static int start_engine(struct savage2d *s,const struct savage_io *io,const struct fb_device *d,
    enum savage_chip chip,uint8_t *cursor,uint32_t cursor_offset,uint32_t cob_offset)
{
    if (s->quarantined || !io || !io->read32 || !io->write32 || !io->read16 || !io->write16 ||
        !io->read_port || !io->write_port || !io->now_us || !io->delay_us || !io->drain ||
        !mode_supported(d) || chip==SAVAGE_UNKNOWN) return -EINVAL;
    s->io=*io;s->fb=d;s->width=d->width;s->height=d->height;s->rows=d->height;
    /* fx-hlmenu4 round 2 (T23 upd13r boot 151): the write proof belongs to
     * the frame buffer layout it ran on. A proof taken while the 3D owner
     * held the off-screen rows (the GL game's lease: "savage write_test
     * result=ok ... offscreen=0 rows=768-768") stayed write_state=1 with
     * offscreen_ok=false into the next activation, so verify_write never
     * ran again and offscreen_rows answered 0 for the whole Half-Life menu
     * lease after it ("savage offscreen first=480 end=2048 claim=1", then
     * "present2d primary ... row=0 first=480 end=0": the menu composed in
     * view, its windows refused "resident-refused kind=window ... error=12").
     * Each activation proves its own layout, as savage2d_cache_transfer
     * does when the rows come back; a failed gate is never retried. */
    if (s->write_state>0) s->write_state=0;
    s->offscreen_ok=false;
    s->cursor=cursor;s->cursor_offset=cursor_offset;s->chip=chip;s->supersavage=chip==SAVAGE_SUPER;
    s->cob_offset=cob_offset;s->status_reg=early_chip(chip)?SAVAGE_EARLY_STATUS:SAVAGE_STATUS;
    s->cob_entries=cob_offset && chip!=SAVAGE_2000 ? SAVAGE_COB_BYTES/4u : 0;
    s->fifo_mask=early_chip(chip)?0xffff:FIFO_USED_MASK;
    /* fx-q3cpu round 5: bciThresholdHi/Lo as upstream PreInit computes
     * them (savage_driver.c 1926-1939) for the shadow status rule. */
    s->shadow_on=false;
    s->shadow_hi=s->cob_entries ? s->cob_entries+BCI_FIFO_WORDS-2560u : BCI_FIFO_WORDS;
    s->shadow_lo=s->cob_entries ? s->shadow_hi-2560u : 0;
    s->ops=(struct accel_ops){s,sync_engine,copy_rect,fill_rect,pattern_rect,
        cursor_set,cursor_move,cursor_show,stop_engine,capabilities,cpu_ready,
        write_rect,offscreen_rows,set_pause,.verify_write=verify_write,.cursor_off=cursor_off,
        .command_bits=command_bits,.command=command,.queued_commands=false,.wait_vblank=wait_vblank,.flip=display_flip,.panic_home=panic_home,
        .crtc_lines=crtc_lines,.copy_mark=copy_mark,.offscreen_cpu=offscreen_cpu};
    s->drm_head=s->drm_count=0;s->drm_observed=0;gpu_ring_reset(s);
    drm_submitq_discard(&s->defer); s->defer_blocked=false;   /* fx-q3submit */
    s->area_on=false; s->drm_open=false; s->ddx_status=0;   /* fx-q3cpu round 7 */
    s->scanout_row=0;   /* fx-deskaccel round 3: the mode set showed row 0 */
    s->flip_reported=0;
    s->event_pending=s->fault_owed=false;
    s->render3d_fault=s->render3d_hang=s->render3d_reset=false;
    s->hang_offscreen=s->lockup_confirmed=s->ge_idle=false;
    s->cpu_safe=false;s->touched=true;s->status_ready=true;s->submitted=false;
    /* fx-modeset round 2 (F4): the last handover's restore (the provider's
     * LeaveVT) did not complete: this attach resets the engine first, as
     * upstream EnterVT does (SavageWriteMode Entering: SavageGEReset). */
    s->attach_reset=handover_reset_owed;
    uint64_t attach_start=s->attach_reset ? s->io.now_us(s->io.ctx) : 0;
    int e=savage_engine_ddx_start(s);
    if (s->attach_reset) {
        /* attach_us: the whole attach (map, save, reset, 2D set-up); the
         * activation's reset_us keeps the owner's own reset_engine time. */
        uint64_t took=s->io.now_us(s->io.ctx)-attach_start;
        if (!e) handover_reset_owed=false;
        klog("[accel] savage attach-reset reason=handover error=%d attach_us=%llu",e,(unsigned long long)took);
        s->attach_reset=false;
    }
    s->mmio_saved=s->ddx!=NULL;
    if (e) {if(!s->submitted)s->cpu_safe=true;return fail(s,"upstream_screen_init");}
    s->descriptor=savage_ddx_descriptor(s->ddx);
    s->active=true;
    if (savage_ddx_sync(s->ddx)) return fail(s,"upstream_idle");
    if(wait_idle(s))return fail(s,"upstream_owner_idle");
    s->cpu_safe=true;
    bciwc_registers(s,true);   /* fx-bciwc: a qualified machine gets its alias back */
    /* fx-q3cpu round 5: the attach reprogrammed the page; prove it again.
     * fx-q3cpu round 7: or, with shadow=1 and no page, X's frame-buffer
     * area (SavageInitShadowStatus before SavageInitialize2DEngine). */
    return s->shadow_requested ? shadow_qualify(s) : area_qualify(s);
}
/* Host and diagnostic admission uses the same upstream provider. */

int savage2d_start_chip(struct savage2d *s, const struct savage_io *io, const struct fb_device *d,
    enum savage_chip chip, uint8_t *cursor, uint32_t cursor_offset, uint32_t cob_offset)
{
    return start_engine(s,io,d,chip,cursor,cursor_offset,cob_offset);
}
int savage2d_start(struct savage2d *s, const struct savage_io *io, const struct fb_device *d,
                   bool supersavage, uint8_t *cursor, uint32_t cursor_offset)
{ return start_engine(s,io,d,supersavage?SAVAGE_SUPER:SAVAGE_4,cursor,cursor_offset,0); }

static volatile uint8_t *registers;
static int reg_claim = -1, cursor_claim = -1, port_claim = -1;
static gen_t reg_generation, cursor_generation, port_generation;
/* f2-92: engine-only rows below the scanout, an exclusive lease. Reached by
 * BCI writes/copies and, since fx-animfluid round 4, by the kernel's own
 * write-combined alias below (offscreen_cpu), never by a user mapping. */
static int offscreen_claim = -1;
static gen_t offscreen_generation;
static int cob_claim = -1;
static gen_t cob_generation;
static uint32_t offscreen_first_row, offscreen_end_row;
/* fx-anim3d round 5: while the 3D owner holds only part of the off-screen
 * rows (savage2d_cache_transfer with cache_keep_rows), the end of the rows
 * the 2D claim keeps; 0 while the claim covers [offscreen_first_row,
 * offscreen_end_row) or nothing. */
static uint32_t offscreen_kept_end;
static uint32_t offscreen_live_end(void) { return offscreen_kept_end ? offscreen_kept_end : offscreen_end_row; }
/* fx-animfluid round 4: a kernel-only write-combined alias of the leased
 * off-screen rows [offscreen_first_row, offscreen_end_row), so the display
 * service's CIUKI_ACCEL_WRITE into them is a CPU copy after the engine is
 * idle (xorg-server EXA: exaCopyDirty's fallback exaMemcpyBox into the
 * linear aperture after ExaDoPrepareAccess -> exaWaitSync; the Savage X
 * driver sets EXA's memoryBase to its write-combined frame buffer mapping,
 * savage_exa.c SavageEXAInit, savage_driver.c SavageMapFB) instead of BCI
 * host data, one uncached MMIO store a pixel (189 ns a pixel on the T23
 * against about 25 for a WC copy, docs/design/window-animations.md 13.2).
 * It exists only while the off-screen claim is held and the framebuffer's
 * MTRR range covers every page of it (mtrr_framebuffer_extend); it is
 * revoked before the claim is quiesced, released or given to the 3D owner. */
/* Kernel entry points (core/mtrr.c, core/vmm.c), referenced weakly like the
 * other optional cross-module hooks (fbdev.c pointer_track_position): a
 * build without them keeps the engine's host-data path. */
extern bool mtrr_framebuffer_extend(uint32_t, uint32_t) __attribute__((weak));
extern void *vmm_alias_write_combined(void *, uint32_t, uint32_t, uint32_t) __attribute__((weak));
static void *offscreen_window;
static uint32_t offscreen_capacity;
static uint8_t *offscreen_alias;
static uint32_t offscreen_cpu_pitch;
static void offscreen_unmap(void)
{
    if (!offscreen_alias) return;
    framebuffer_write_drain();
    vmm_revoke_mmio(offscreen_window, offscreen_capacity);
    offscreen_alias = 0; offscreen_cpu_pitch = 0;
}
static void offscreen_map(const struct fb_device *d)
{
    offscreen_unmap();
    uint32_t live_end = offscreen_live_end();   /* fx-anim3d round 5: the kept rows only */
    if (offscreen_claim < 0 || live_end <= offscreen_first_row || !d || !d->pitch || !d->phys ||
        !mtrr_framebuffer_extend || !vmm_alias_write_combined) return;
    uint64_t phys = (uint64_t)d->phys + (uint64_t)offscreen_first_row * d->pitch;
    uint64_t bytes = (uint64_t)(live_end - offscreen_first_row) * d->pitch;
    uint64_t extent = (uint64_t)live_end * d->pitch;
    if (phys + bytes > UINT32_MAX || extent > UINT32_MAX) return;
    bool wc = mtrr_framebuffer_extend(d->phys, (uint32_t)extent);
    uint32_t need = PAGE_ALIGN_UP((uint32_t)bytes + ((uint32_t)phys & (PAGE_SIZE - 1u)));
    if (wc && offscreen_capacity < need) {
        /* Reserved again only to grow. fx-kmod K2 (KM10.5): the smaller window goes back first
         * (offscreen_unmap revoked its alias above), so SAVAGE.CKM's exit returns the only one. */
        if (offscreen_window) vmm_release_mmio(offscreen_window, offscreen_capacity);
        offscreen_window = vmm_reserve_mmio(need);
        offscreen_capacity = offscreen_window ? need : 0;
    }
    if (wc && offscreen_window)
        offscreen_alias = vmm_alias_write_combined(offscreen_window, offscreen_capacity, (uint32_t)phys, (uint32_t)bytes);
    if (offscreen_alias) offscreen_cpu_pitch = d->pitch;
    klog("[accel] savage offscreen-cpu first=%u end=%u bytes=%u wc=%d mapped=%d", offscreen_first_row,
        live_end, (uint32_t)bytes, wc ? 1 : 0, offscreen_alias ? 1 : 0);
}
static uint32_t cursor_phys;
static uint8_t *cursor_mapping;
static void *register_window, *cursor_window, *mmio_window, *scratch_window;
static uint64_t last_log, recorded_ops;
/* Bounded diagnostics, emitted once per activation without a verbosity gate. */
#define INIT_RECORDS 40u
static struct {
    const char *bank;
    uint32_t reg, wrote, read, failed_read;
    unsigned width;
    bool failed_valid;
} init_records[INIT_RECORDS];
static unsigned init_count;
static bool init_failure_fresh;
/* fx-q3dm17: the owner's microsecond clock by multiply and shift
 * (ciuki/tsc_scale.h, Linux cycles_2_ns), computed once from the boot
 * calibration. It read the calibration three times and divided by it three
 * times per call (two __udivdi3, one __umoddi3); the submission path reads
 * this clock per job, chunk and credit wait (about 0.57 ms of udivmod64 a
 * frame on the T23 q3dm17 segment of boot 147). The scale is written once
 * (the calibration never changes after boot): a second writer stores the
 * same values, and per_ms goes last, so a reader that sees it sees mult
 * and shift. A machine without a scale (TSC under 1 MHz) keeps the exact
 * division. */
static struct tsc_scale hw_scale;
static uint64_t hw_now(void *ctx)
{
    (void)ctx;
    const uint64_t per_ms = cpu_tsc_available() ? ktime_tsc_per_ms() : 0;
    if (!per_ms) return ktime_ticks() * 1000;
    const uint64_t cycles = ktime_cycles();
    if (hw_scale.per_ms != per_ms) {
        struct tsc_scale s;
        if (!tsc_scale_init(&s, per_ms))
            return cycles / per_ms * 1000 + cycles % per_ms * 1000 / per_ms;
        hw_scale.mult = s.mult; hw_scale.shift = s.shift;
        __asm__ volatile("" ::: "memory");
        hw_scale.per_ms = per_ms;
        return tsc_scale_us(&s, cycles);
    }
    return tsc_scale_us(&hw_scale, cycles);
}
static uint64_t (*activation_now)(void *) = hw_now;
static void *activation_ctx;
static uint64_t activation_start, trace_us;
static bool attempt_in_progress, attempt_persisted;
static uint64_t activation_elapsed(void)
{ return activation_now(activation_ctx) - activation_start; }
static void init_record(const char *bank, uint32_t reg, unsigned width, uint32_t wrote, uint32_t read)
{
    if (init_count < INIT_RECORDS) {
        init_records[init_count].bank = bank;
        init_records[init_count].reg = reg;
        init_records[init_count].width = width;
        init_records[init_count].wrote = wrote;
        init_records[init_count].failed_valid = false;
        init_records[init_count++].read = read;
    }
    if (initializing && !probing) task_yield();
}
static void init_failure_readback(struct savage2d *s)
{
    if (!s->touched || !s->cpu_safe || !s->mmio_saved) return;
    init_failure_fresh = true;
    for (unsigned i = 0; i < init_count; i++) {
        /* Only the latest write to an indexed register is the expected
         * value at failure. Keep earlier writes in the initial trace. */
        bool latest = true;
        for (unsigned j = i + 1; j < init_count; j++)
            if (init_records[i].reg == init_records[j].reg &&
                !strncmp(init_records[i].bank, init_records[j].bank, 8)) latest = false;
        if (!latest) continue;
        uint32_t reg = init_records[i].reg, value;
        switch (init_records[i].bank[0]) {
        case 'c': value = port_cr_read(s, (uint8_t)reg); break;
        case 's':
            s->io.write_port(s->io.ctx, 0x3c4, (uint8_t)reg);
            value = s->io.read_port(s->io.ctx, 0x3c5); break;
        case 'p': value = s->io.read_port(s->io.ctx, reg == 0x3c2 ? 0x3cc : (uint16_t)reg); break;
        case 'b': value = read_2d(s, reg == BCI_GBD_LOW ? 0x8168 : 0x816c); break;
        default:
            value = init_records[i].width == 16 ? s->io.read16(s->io.ctx, reg) :
                reg >= 0x8100 && reg < 0x8180 ? read_2d(s, reg) : s->io.read32(s->io.ctx, reg);
            break;
        }
        init_records[i].failed_read = value;
        init_records[i].failed_valid = true;
    }
}
static void init_report(struct savage2d *s)
{
    uint64_t start = activation_now(activation_ctx);
    if (s->touched) {
        klog("[accel] savage depth source=upstream_ddx bpp=%u descriptor=%08x",
            (s->descriptor >> 16) & 255u, s->descriptor);
        task_yield();
    }
    if (s->supersavage && s->event_tag) {
        klog("[accel] savage completion reg=48c64 before=%08x requested=%04x observed=%08x pending=%u status=%08x idle_bits=%x fifo_used=%u",
            s->event_before, s->event_tag, s->event_status, s->event_pending,
            s->status, (s->status >> 21) & 7u, s->status & 0x1fffffu);
        task_yield();
    }
    for (unsigned i = 0; i < init_count; i++) {
        klog("[accel] savage init reg=%05x wrote=%08x read=%08x bank=%s width=%u",
            init_records[i].reg, init_records[i].wrote, init_records[i].read,
            init_records[i].bank, init_records[i].width);
        task_yield();
    }
    if (s->quarantined) {
        klog("[accel] savage readback source=%s status=%08x status_valid=%u",
            init_failure_fresh ? "idle_snapshot" : "cached_init", s->status, s->status_logged);
        task_yield();
        for (unsigned i = 0; i < init_count; i++) {
            if (!init_records[i].failed_valid) continue;
            klog("[accel] savage readback reg=%05x wrote=%08x read=%08x bank=%s width=%u",
                init_records[i].reg, init_records[i].wrote, init_records[i].failed_read,
                init_records[i].bank, init_records[i].width);
            task_yield();
        }
    }
    trace_us += activation_now(activation_ctx) - start;
}
static struct hw_poll_budget owner_poll_budget;
/* fx-gtad3d round 3 (item 3): what a stop waited for. runtime_stop's cost
 * record gives the hardware delays the stop asked for (the upstream usleep()
 * of SavageGEReset and the mode restore, xf86-video-savage 2.3.9
 * savage_driver.c 4369-4415) and the time its safe points gave to other
 * tasks, so a long stop shows whether the engine or the CPU kept it. */
static bool stop_metering;
static uint64_t stop_delays, stop_delay_us, stop_wait_us;
static void owner_wait_point(void)
{
    if (!stop_metering) { hw_poll_point(&owner_poll_budget); return; }
    uint64_t before=hw_now(0);
    hw_poll_point(&owner_poll_budget);
    stop_wait_us+=hw_now(0)-before;
}
/* Shadow, MMIO, ports and bulk emission share one elapsed/access budget. */
void savage2d_wait_point(void) { owner_wait_point(); }
static uint32_t hw_read(void *ctx, uint32_t offset)
{
    (void)ctx;
    owner_wait_point();
    uint32_t value = registers ? *(volatile uint32_t *)(registers + offset) : UINT32_MAX;
    return value;
}
static uint8_t hw_read8(void *ctx, uint32_t offset)
{
    (void)ctx;
    owner_wait_point();
    uint8_t value = registers ? registers[offset] : 0xff;
    return value;
}
static void hw_write8(void *ctx, uint32_t offset, uint8_t value)
{
    (void)ctx;
    owner_wait_point();
    if (registers) registers[offset] = value;
}
static void hw_write(void *ctx, uint32_t offset, uint32_t value)
{
    (void)ctx;
    owner_wait_point();
    if (registers) *(volatile uint32_t *)(registers + offset) = value;
}
static void hw_write_bci(void *ctx, const uint32_t *words, unsigned count)
{
    (void)ctx;
    if (!registers) return;
    volatile uint32_t *bci = (volatile uint32_t *)(registers + SAVAGE_BCI);
    /* Linux savage_fake_dma_flush: one ascending MMIO store per word.
     * No status read, WC alias or SIMD; the caller owns proven FIFO credit.
     * fx-q3cpu2: upstream's loop has nothing between the stores; the safe
     * point is offered once per HW_POLL_BULK_WORDS of them (hw_delay.h). */
    for (unsigned i = 0; i < count; i++) {
        if (!(i & (HW_POLL_BULK_WORDS - 1u)))
            hw_poll_bulk_point(&owner_poll_budget, count - i < HW_POLL_BULK_WORDS ? count - i : HW_POLL_BULK_WORDS);
        bci[i] = words[i];
    }
}
/* fx-bciwc: the write-combining alias of the BCI window (BAR0 + 0x10000,
 * 64 KiB) beside the uncached register mapping, and the store through it.
 * See bci_wc.h for the rules and docs/validation/fx-bciwc.md for the
 * sources; a deviation from upstream by the owner's decision of 2026-12-06.
 * bciwc_alias is NULL whenever the alias is not mapped: the store then is
 * the uncached loop above. */
extern void *vmm_alias_device_wc(void *, uint32_t, uint32_t, uint32_t, int *) __attribute__((weak));
#pragma weak mtrr_device_release
#pragma weak hangdiag_nmi_counter
static void *bciwc_window;
static volatile uint32_t *bciwc_alias;
static unsigned bciwc_line;
static bool bciwc_sfence;
static uint32_t register_base;   /* bus address of `registers` */
static void hw_bciwc_unmap(void)
{
    volatile uint32_t *alias = bciwc_alias;
    bciwc_alias = 0;
    __asm__ volatile("" ::: "memory");
    if (alias) vmm_revoke_mmio((void *)alias, BCI_WC_WINDOW_BYTES);
}
/* fx-bciwc round 2 (review F6): the one device MTRR pair the MTRR method
 * took (mtrr_device_write_combining) goes back once the path is refused for
 * the boot or the device goes away, so a Voodoo board can still have it.
 * The alias is revoked first; the register mapping is PCD|PWT, UC under
 * either MTRR type (Intel SDM Vol. 3A Tables 12-6, 12-7). */
static uint32_t bciwc_pair_phys;   /* nonzero while this driver holds the pair */
static void hw_bciwc_release(void *ctx)
{
    (void)ctx;
    hw_bciwc_unmap();
    const uint32_t phys = bciwc_pair_phys;
    bciwc_pair_phys = 0;
    if (phys && mtrr_device_release) mtrr_device_release(phys, BCI_WC_WINDOW_BYTES);
}
static int hw_bciwc_map(void *ctx, bool on, unsigned *line_words)
{
    (void)ctx;
    if (!on) { hw_bciwc_unmap(); return 0; }
    if (line_words) *line_words = bciwc_line;
    if (bciwc_alias) return engine.bciwc.method;
    if (!registers || !register_base || !vmm_alias_device_wc) return BCI_WC_NONE;
    /* The line of this CPU's WC buffers and its fence (bci_wc.h). */
    uint32_t a, b, c, d, vendor[3] = {0};
    cpuid(0, &a, &vendor[0], &vendor[2], &vendor[1]);
    if (a < 1) return BCI_WC_NONE;
    const bool intel = !memcmp(vendor, "GenuineIntel", 12), amd = !memcmp(vendor, "AuthenticAMD", 12);
    cpuid(1, &a, &b, &c, &d);
    engine.bciwc.cpu = a;   /* round 2: the record names the CPU (the PAT erratum, review F2) */
    const unsigned family = ((a >> 8) & 15u) + (((a >> 8) & 15u) == 15u ? (a >> 20) & 255u : 0u);
    bciwc_line = bci_wc_line_words(intel, amd, family, (d >> 19) & 1u, ((b >> 8) & 255u) * 8u);
    /* The fence of Linux's 32-bit wmb() (bci_wc.h rule 4): SFENCE with SSE,
     * a locked add otherwise. fx-q3fps4: SSE, not SSE2, as Linux from
     * 2.6.24 to 2016 and its 2026 fix d824ed130768; the Pentium III takes
     * SFENCE. The qualification (savage2d_bciwc_qualify) streams through
     * this same store, so the boot test exercises the fence production
     * uses. */
    bciwc_sfence = bci_wc_use_sfence(d);
    engine.bciwc.sfence = bciwc_sfence;   /* the records' fence= */
    if (line_words) *line_words = bciwc_line;
    /* Round 2 (review F6): an unknown line never takes a mapping, nor the
     * device MTRR pair of the MTRR method (the caller says wc_line). */
    if (bciwc_line != 8u && bciwc_line != 16u) return BCI_WC_NONE;
    if (!bciwc_window) bciwc_window = vmm_reserve_mmio(BCI_WC_WINDOW_BYTES);
    if (!bciwc_window) return -ENOMEM;
    int method = VMM_DEVICE_WC_NONE;
    volatile uint32_t *alias = vmm_alias_device_wc(bciwc_window, BCI_WC_WINDOW_BYTES, register_base + SAVAGE_BCI,
                                                   BCI_WC_WINDOW_BYTES, &method);
    if (!alias) return BCI_WC_NONE;
    bciwc_alias = alias;
    if (method == VMM_DEVICE_WC_MTRR) bciwc_pair_phys = register_base + SAVAGE_BCI;
    return method == VMM_DEVICE_WC_PAT ? BCI_WC_PAT : BCI_WC_MTRR;
}
static unsigned hw_write_bci_wc(void *ctx, const uint32_t *words, unsigned count)
{
    volatile uint32_t *wc = bciwc_alias;
    if (!registers || !wc || !bciwc_line || count > BCI_WC_WINDOW_BYTES / 4u) { hw_write_bci(ctx, words, count); return 0; }
    volatile uint32_t *uc = (volatile uint32_t *)(registers + SAVAGE_BCI);
    /* Round 2 (review F4): the kernel's NMI count, read around every line. */
    const volatile uint32_t *nmi = hangdiag_nmi_counter ? hangdiag_nmi_counter() : 0;
    unsigned done = 0;
    /* Whole buffer lines: write-combined, each drained by its fence before
     * the next store (bci_wc.h). The safe point of hw_write_bci, between
     * lines only, once per HW_POLL_BULK_WC_WORDS stores (fx-q3dm17,
     * hw_delay.h: the lined stores are about ten times faster than the
     * uncached ones the 32-word interval was set for). */
    while (count - done >= bciwc_line) {
        unsigned part = count - done < HW_POLL_BULK_WC_WORDS ? count - done : HW_POLL_BULK_WC_WORDS;
        hw_poll_bulk_point(&owner_poll_budget, part);
        done += bci_wc_lines(wc + done, words + done, part, bciwc_line, bciwc_sfence, nmi, &engine.bciwc.nmi_in_line);
    }
    /* The rest of the burst (less than a line): uncached, as upstream. */
    if (done < count) hw_poll_bulk_point(&owner_poll_budget, count - done);
    for (unsigned i = done; i < count; i++) BCI_UC_STORE(uc, i, words[i]);
    return done;
}
static uint16_t hw_read16(void *ctx, uint32_t offset)
{
    (void)ctx;
    owner_wait_point();
    uint16_t value = registers ? *(volatile uint16_t *)(registers + offset) : UINT16_MAX;
    return value;
}
static void hw_write16(void *ctx, uint32_t offset, uint16_t value)
{
    (void)ctx;
    owner_wait_point();
    if (registers) *(volatile uint16_t *)(registers + offset) = value;
}
static uint8_t hw_port_read(void *ctx, uint16_t port)
{
    (void)ctx;
    owner_wait_point();
    uint8_t value = ciuki_vga_color_port(port) ? inb(port) : 0xff;
    return value;
}
static void hw_port_write(void *ctx, uint16_t port, uint8_t value)
{
    (void)ctx;
    owner_wait_point();
    if (ciuki_vga_color_port(port)) outb(port, value);
}
static int hw_delay(void *ctx, uint32_t us)
{
    (void)ctx;
    if (stop_metering && us) stop_delays++;
    while (us) {
        uint32_t part = us > 500 ? 500 : us;
        int err = udelay(part);
        if (err) return err;
        us -= part;
        if (stop_metering) stop_delay_us += part;
        /* fx-q3audio: a kernel safe point between 500 us steps (f0-42 R1):
         * the engine waits of a 3D job or a GE reset no longer hold the CPU
         * from the audio refill. The mutex stays held during probe waits. */
        if (initializing && !probing) task_yield();
        else owner_wait_point();
    }
    return 0;
}
static void hw_drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static void record(void)
{
    if (probing || !(bootinfo_get()->flags & CBI_F_DIAG_VERBOSE)) return;
    uint64_t elapsed = ktime_ticks() - last_log;
    uint64_t delta = engine.operations >= recorded_ops ? engine.operations - recorded_ops : 0;
    uint64_t rate = elapsed ? delta * 1000 / elapsed : 0;
    /* fx-q3cpu round 7, appended: area=1 while X's frame-buffer status area
     * is programmed and proven (shadow=1); ddx_shadow: drawing entries whose
     * 2D waits read the status shadow (area or page), ddx_shadow_reads their
     * shadow word reads, ddx_tags the ShadowWait event tags, ddx_status_reads
     * the DDX's MM48C60 reads (its register waits); cumulative. */
    klog("[accel] driver=savage ops=%llu ops_per_s=%llu window_ms=%llu idle_waits=%llu fallbacks=%llu quarantined=%u status=%08x status_valid=%u marked=%llu area=%u ddx_shadow=%llu ddx_shadow_reads=%llu ddx_tags=%llu ddx_status_reads=%llu",
        engine.operations, rate, elapsed, engine.idle_waits, engine.fallbacks, engine.quarantined, engine.status, engine.status_logged,
        engine.marked,   /* fx-deskmotion2: copies queued with a marker (copy_mark) */
        engine.area_on ? 1u : 0u, engine.ddx_shadow_ops, engine.ddx_shadow_reads, engine.ddx_tags, engine.ddx_status_reads);
    last_log = ktime_ticks(); recorded_ops = engine.operations;
}
const struct accel_ops *savage2d_fallback_ops(void)
{
    if (!engine.quarantined || !engine.submitted) return 0;
    (void)sync_engine(&engine);
    relinquish_access();
    return engine.cpu_safe ? 0 : &engine.ops;
}
/* f1-95 self-test: an 8x2 block in the bottom-right corner. The right
 * 4x2 half receives the marker fill (it contains the historical probe
 * pixel), the left half receives a screen-to-screen copy of it. Every
 * pixel is saved first and restored after proven idle. */
#define PROBE_W 4u
#define PROBE_H 2u
#define PROBE_PIXELS (2u * PROBE_W * PROBE_H)
#define PROBE_PRIME 0u
struct bci_probe {
    struct savage2d *s;
    const struct fb_device *d;
    uint32_t before, marker, read, saved[PROBE_PIXELS];
    unsigned mismatch;  /* first failing block index, PROBE_PIXELS if none */
    const char *phase;  /* last phase attempted: prime, fill, copy, done */
    const char *mismatch_phase;
    bool valid, restored;
};
static volatile uint8_t *probe_pixel(const struct fb_device *d, unsigned i)
{
    unsigned x = d->width - 2u * PROBE_W + i % (2u * PROBE_W);
    unsigned y = d->height - PROBE_H + i / (2u * PROBE_W);
    return d->mapped + y * d->pitch + x * (d->bpp / 8u);
}
static uint32_t probe_read(const struct fb_device *d, unsigned i)
{
    volatile uint8_t *pixel = probe_pixel(d, i);
    uint32_t value = 0;
    for (unsigned b = 0; b < d->bpp / 8u; b++) value |= (uint32_t)pixel[b] << (8 * b);
    return value;
}
/* Compare every block pixel; the half written last is checked first so
 * the reported value is the one the failing command produced. */
static bool probe_check(struct bci_probe *p, uint32_t left, uint32_t right, bool right_first)
{
    for (unsigned pass = 0; pass < 2; pass++) {
        bool right_half = right_first ? !pass : pass;
        for (unsigned i = 0; i < PROBE_PIXELS; i++) {
            if ((i % (2u * PROBE_W) >= PROBE_W) != right_half) continue;
            uint32_t value = probe_read(p->d, i);
            if (value != (right_half ? right : left)) {
                if (p->mismatch==PROBE_PIXELS) {
                    p->read=value; p->mismatch=i; p->mismatch_phase=p->phase;
                }
                return false;
            }
        }
    }
    return true;
}
/* A colour whose low byte repeated over the pixel equals itself cannot
 * detect the T23 failure (b6b6b6b6, 66666666, e8e8e8e8, 4a4a4a4a). */
static uint32_t probe_marker(uint32_t before, unsigned bytes)
{
    if (bytes==1) return (before^0x5au)&0xffu;
    uint32_t mask = bytes == 2 ? 0xffffu : 0xffffffu;
    uint32_t marker = (before ^ 0x005aa55au) & mask;
    uint32_t repeated = (marker & 0xffu) * (bytes == 2 ? 0x0101u : 0x01010101u);
    if (repeated == marker) marker ^= 0x00a55a3cu & mask;
    return marker;
}
static int bci_probe_pixel(void *ctx)
{
    struct bci_probe *p = ctx;
    struct savage2d *s = p->s;
    const struct fb_device *d = p->d;
    p->mismatch = PROBE_PIXELS; p->phase = "prime";
    if (!d->mapped) return fail(s, "bci_test_unmapped");
    if (d->width < 2u * PROBE_W || d->height < PROBE_H) return fail(s, "bci_test_geometry");
    /* Only this saved-block transaction needs presenter/console exclusion.
     * No serial output or voluntary yield may extend that interval. */
    s->io.drain(s->io.ctx);
    for (unsigned i = 0; i < PROBE_PIXELS; i++) p->saved[i] = probe_read(d, i);
    p->before = p->saved[PROBE_PIXELS - 1];
    p->marker = probe_marker(p->before, d->bpp / 8u);
    int32_t x0 = (int32_t)(d->width - 2u * PROBE_W), y0 = (int32_t)(d->height - PROBE_H);
    struct fb_rect block = {x0, y0, (int32_t)(2u * PROBE_W), (int32_t)PROBE_H};
    struct fb_rect right = {x0 + (int32_t)PROBE_W, y0, (int32_t)PROBE_W, (int32_t)PROBE_H};
    /* Measured on the T23 (a395ffa8 sweep, f1-95 validation): the first
     * fill after the CR66 engine reset repeats the colour's low byte, every
     * later fill with the same descriptor is exact. A first fill with a
     * byte-uniform colour has the same result either way; it is checked,
     * never trusted as the acceptance. */
    int err = fill_rect(s, &block, PROBE_PRIME);
    bool ok = !err && s->cpu_safe;
    if (ok) (void)probe_check(p, PROBE_PRIME, PROBE_PRIME, true);
    if (ok) {
        p->phase = "fill";
        err = fill_rect(s, &right, p->marker);
        ok = !err && s->cpu_safe;
        if (ok) (void)probe_check(p, PROBE_PRIME, p->marker, true);
    }
    if (ok) {
        /* Linux savagefb_copyarea: RECT | DEST_GBD | SRC_GBD, ROP CC. */
        p->phase = "copy";
        err = copy_rect(s, &right, x0, y0);
        ok = !err && s->cpu_safe;
        if (ok) (void)probe_check(p, p->marker, p->marker, false);
    }
    p->valid = !err && s->cpu_safe;
    if (ok) {
        p->phase = "done";
        if (p->mismatch==PROBE_PIXELS) p->read = probe_read(d, PROBE_PIXELS - 1);
    }
    /* CPU writes only with no engine writer outstanding. */
    if (s->cpu_safe) {
        for (unsigned i = 0; i < PROBE_PIXELS; i++) {
            volatile uint8_t *pixel = probe_pixel(d, i);
            for (unsigned b = 0; b < d->bpp / 8u; b++) pixel[b] = (uint8_t)(p->saved[i] >> (8 * b));
        }
        s->io.drain(s->io.ctx);
        p->restored = true;
    }
    if (!err && !s->cpu_safe) err = fail(s, "bci_test_idle_unproved");
    return err;
}
static int bci_test(struct savage2d *s, const struct fb_device *d)
{
    struct bci_probe p = {.s = s, .d = d, .mismatch = PROBE_PIXELS};
    probing = true;
    int err = initializing ? fbdev_accel_probe(d, bci_probe_pixel, &p) : bci_probe_pixel(&p);
    probing = false;
    if (err == -EBUSY) err = fail(s, "bci_test_busy");
    unsigned x0 = d->width - 2u * PROBE_W, y0 = d->height - PROBE_H;
    klog("[accel] savage bci_test phase=prime x=%u y=%u w=%u h=%u wrote=%08x cmd=4bcc8000",
        x0, y0, 2u * PROBE_W, PROBE_H, PROBE_PRIME);
    klog("[accel] savage bci_test phase=fill x=%u y=%u wrote=%08x before=%08x cmd=4bcc8000 block=%u,%u+%ux%u",
        d->width - 1, d->height - 1, p.marker, p.before, x0 + PROBE_W, y0, PROBE_W, PROBE_H);
    klog("[accel] savage bci_test phase=copy src=%u,%u dst=%u,%u w=%u h=%u cmd=4bcc0020",
        x0 + PROBE_W, y0, x0, y0, PROBE_W, PROBE_H);
    if (p.mismatch < PROBE_PIXELS)
        klog("[accel] savage bci_test mismatch phase=%s x=%u y=%u read=%08x admission=unchanged",
            p.mismatch_phase, x0 + p.mismatch % (2u * PROBE_W), y0 + p.mismatch / (2u * PROBE_W), p.read);
    klog("[accel] savage bci_test result=%s error=%d wrote=%08x read=%08x read_valid=%u restored=%u status=%08x status_valid=%u phase=%s pixels=%u",
        err ? "failed" : "ok", err, p.marker, p.read, p.valid, p.restored, s->status, s->status_logged,
        p.phase ? p.phase : "none", PROBE_PIXELS);
    return err;
}
/* Caller holds the fbdev presenter mutex; this never reads hardware. */
void savage2d_snapshot(struct ciuki_accel_info *out)
{
    if (reg_claim < 0 && !engine.touched && !engine.quarantined) return;
    out->driver = CIUKI_ACCEL_DRIVER_SAVAGE;
    out->quarantined = engine.quarantined;
    out->operations = engine.operations;
    out->idle_waits = engine.idle_waits;
    out->fallbacks = engine.fallbacks;
}
static void hw_fault(void *ctx)
{
    (void)ctx;
    engine.active = false;
    /* A valid snapshot is still a hardware dependency. Restore it through
     * LeaveVT before releasing its aliases; never restore an unsafe writer. */
    if(engine.cpu_safe && engine.ddx && !savage_ddx_close(engine.ddx)) {
        engine.ddx=NULL;engine.mmio_saved=false;engine.touched=false;
    }
    relinquish_access();
    record();
}
static bool safe_extent(uint32_t base, uint32_t size)
{
    if (base < 0x100000 || size > UINT32_MAX - base) return false;
    uint64_t end = (uint64_t)base + size;
    for (unsigned i = 0; i < bootinfo_get()->e820_count; i++) {
        const struct ciuki_e820 *e = &bootinfo_get()->e820[i];
        if (e->type == CBI_E820_RAM && base < e->base + e->length && end > e->base) return false;
    }
    return !(base < bootinfo_get()->kernel_end && end > bootinfo_get()->kernel_start);
}
static bool cursor_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    if (!lease_quiet()) return false;
    if (cursor_mapping) vmm_revoke_mmio(cursor_mapping, PAGE_SIZE);
    cursor_mapping = 0;
    return true;
}
static bool register_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    if (!lease_quiet()) return false;
    /* fx-hangdiag2: the pointer goes before the mapping; hang_report reads
     * it from an NMI or the timer interrupt and must never see a revoked
     * window. */
    volatile uint8_t *window=registers;
    hw_bciwc_unmap(); engine.bciwc.mapped=false;   /* fx-bciwc: the alias goes with the registers */
    registers=0; register_base=0;
    __asm__ volatile("" ::: "memory");
    if (window) vmm_revoke_mmio((void *)window,SAVAGE_MMIO_BYTES);
    return true;
}
static bool offscreen_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    if (!lease_quiet()) return false;
    offscreen_unmap();   /* fx-animfluid round 4: no alias outlives the claim */
    return true;
}
/* Revocable cache, not permanent 2D storage. The caller owns the presenter
 * and idle drawing domain; existing batch snapshots are rechecked there.
 * fx-anim3d round 5 (lead decision 2026-11-22 21:25 item 1): a take with
 * s->cache_keep_rows leaves the first rows of the off-screen area to the 2D
 * cache and gives the 3D owner only the rest, as the X.Org savage driver
 * shares video memory between its DRI buffers and EXA's off-screen pixmaps
 * (xf86-video-savage 2.3.9 savage_accel.c SavageInitAccel: EXAendfb =
 * backOffset, the DRI buffers and the texture heap above it). The kept rows
 * are claimed again on their own (their contents stay; the caller's take
 * still advances the cache epoch, so the desktop places its caches anew in
 * them), the off-screen bound (offscreen_rows) and the write-combined alias
 * shrink to them, and every engine request beyond them is refused by the
 * existing bounds (fbdev row_band, batch snapshots of the target size). The
 * return claims the whole area again; the kept rows were never the 3D
 * owner's, so their proof (write_state, offscreen_ok) and contents stand
 * and no epoch is needed for them; the rows given back hold no cache of
 * this epoch (the desktop placed none beyond the kept end). */
static int offscreen_reclaim(uint32_t end_row)
{
    const struct fb_device *fb=engine.fb;
    uint32_t first=fb->phys+offscreen_first_row*fb->pitch,end=fb->phys+end_row*fb->pitch;
    int claim=registry_claim(RES_MMIO,first,end,"savage-offscreen",false);
    if (claim<0) return claim;
    gen_t generation=registry_get(claim)->generation;
    int e=registry_activate(claim,generation);
    if (e) { registry_quarantine(claim,generation); return e; }
    offscreen_claim=claim; offscreen_generation=generation;
    return 0;
}
int savage2d_cache_transfer(void *ctx,bool take)
{
    struct savage2d *s=ctx;
    uint32_t keep=s==&engine ? s->cache_keep_rows : 0;
    if (s==&engine) s->cache_keep_rows=0;   /* one take only */
    if (s==&engine && settle_marked(s)) return -EIO;   /* fx-deskmotion2 */
    if (s!=&engine || !s->active || s->quarantined || !s->cpu_safe || s->event_pending) return -EIO;
    if (take) {
        uint32_t kept_end=0;
        if (keep) {
            /* The kept rows end strictly inside the area (the 3D owner gets
             * the rest) and only a whole claim is split. */
            if (offscreen_claim<0 || offscreen_kept_end || offscreen_end_row<=offscreen_first_row ||
                keep>=offscreen_end_row-offscreen_first_row || !s->fb || !s->fb->pitch) return -EINVAL;
            kept_end=offscreen_first_row+keep;
        }
        offscreen_unmap();   /* fx-animfluid round 4: the rows become the 3D owner's */
        if (offscreen_claim>=0) {
            int e=registry_quiesce(offscreen_claim,offscreen_generation,offscreen_idle);
            if (!e) e=registry_release(offscreen_claim,offscreen_generation);
            if (e) { registry_quarantine(offscreen_claim,offscreen_generation); return e; }
            offscreen_claim=-1;
        }
        if (kept_end) {
            int e=offscreen_reclaim(kept_end);
            if (!e) {
                offscreen_kept_end=kept_end; s->offscreen_first=offscreen_first_row; s->rows=kept_end;
                if (savage_ddx_set_rows(s->ddx,s->rows)) e=-EIO;
            }
            if (!e) { offscreen_map(s->fb); return 0; }
            /* The kept claim failed: everything is the 3D owner's, as before. */
            if (offscreen_claim>=0) {
                int r=registry_quiesce(offscreen_claim,offscreen_generation,offscreen_idle);
                if (!r) r=registry_release(offscreen_claim,offscreen_generation);
                if (r) registry_quarantine(offscreen_claim,offscreen_generation);
                offscreen_claim=-1;
            }
            offscreen_kept_end=0; s->rows=s->height; s->offscreen_ok=false;
            (void)savage_ddx_set_rows(s->ddx,s->rows);
            return e;
        }
        s->rows=s->height; s->offscreen_ok=false;
        return 0;
    }
    if (offscreen_end_row<=offscreen_first_row) return 0;
    if (offscreen_claim>=0 && !offscreen_kept_end) return 0;
    bool kept=offscreen_claim>=0;
    if (kept) {
        /* fx-anim3d round 5: the kept rows' claim grows back to the area. */
        offscreen_unmap();
        int e=registry_quiesce(offscreen_claim,offscreen_generation,offscreen_idle);
        if (!e) e=registry_release(offscreen_claim,offscreen_generation);
        if (e) { registry_quarantine(offscreen_claim,offscreen_generation); return e; }
        offscreen_claim=-1;
    }
    offscreen_kept_end=0;
    int e=offscreen_reclaim(offscreen_end_row);
    if (e) { if (kept) { s->rows=s->height; s->offscreen_ok=false; (void)savage_ddx_set_rows(s->ddx,s->rows); } return e; }
    s->offscreen_first=offscreen_first_row; s->rows=offscreen_end_row;
    if (savage_ddx_set_rows(s->ddx,s->rows)) return -EIO;
    offscreen_map(s->fb);   /* fx-animfluid round 4 */
    if (kept) return 0;   /* fx-anim3d round 5: the kept rows' proof and contents stand */
    /* Contents were overwritten by 3D. First use proves a new cache. */
    s->offscreen_ok=false;
    if (s->write_state>0) s->write_state=0; /* never retry a failed hardware gate */
    return 0;
}
static bool port_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    /* VGA I/O is synchronous CPU work. An outstanding BCI command retains
     * MMIO and its guard, but cannot perform a CPU port access. */
    return !engine.active && !engine.mmio_saved;
}
static void release_access(int *handle, gen_t generation, registry_idle_proof_fn proof)
{
    if (*handle < 0) return;
    const struct resource *r = registry_get(*handle);
    if (!r || r->generation != generation || r->state == RS_RELEASED) {
        *handle = -1;
        return;
    }
    int e = -EIO;
    if (r->state == RS_ACTIVE) {
        e = registry_quiesce(*handle, generation, proof);
        if (!e) e = registry_release(*handle, generation);
    }
    if (e) e = registry_offer_takeover(*handle, generation, "savage-ddx", proof);
    if (!e) *handle = -1;
    else registry_quarantine(*handle, generation);
}
static void relinquish_access(void)
{
    /* Failed/unfinished DDX restoration retains all borrowed authority.
     * A later stop may recover it; no revoked alias is handed to the DDX. */
    if(engine.mmio_saved)return;
    release_access(&port_claim, port_generation, port_idle);
    /* fx-t29 review: under the 3D-only containment the MMIO leases stay
     * active with this driver (window mapped, nothing handed over while
     * MM48C60 bit 21 is unproven): its final observations and stop reset
     * still read the engine. runtime_stop releases them (stop_releasing). */
    if (ge_contained(&engine) && !stop_releasing) { offscreen_unmap(); engine.rows = engine.height; return; }
    offscreen_unmap();   /* fx-animfluid round 4 */
    release_access(&offscreen_claim, offscreen_generation, offscreen_idle);
    release_access(&cob_claim, cob_generation, offscreen_idle);
    engine.rows = engine.height;
    release_access(&cursor_claim, cursor_generation, cursor_idle);
    release_access(&reg_claim, reg_generation, register_idle);
}
static int stop_failure(const char *step,int error,int handle,gen_t generation)
{
    const struct resource *r=handle>=0 ? registry_get(handle) : 0;
    /* Only cached engine evidence: a failed idle proof forbids new bus reads.
     * The display service commits this record before returning windowed. */
    klog("[accel] savage stop_step=%s error=%d reason=%s cpu_safe=%u event_pending=%u status=%08x event_expected=%04x event_actual=%08x",
        step,error,engine.reason ? engine.reason : "none",engine.cpu_safe,engine.event_pending,
        engine.status,engine.event_tag,engine.event_status);
    klog("[accel] savage stop_lease step=%s handle=%d generation=%u lease_generation=%u lease_state=%d",
        step,handle,generation,
        r ? r->generation : 0,r ? (int)r->state : -1);
    return error;
}
/* fx-accellost (T23 74f361b1: after one unprovable stop every later mode set
 * failed at framebuffer-begin). X.Org SavagePreInit resets the graphics
 * engine "to avoid memory corruption" with CR66 bit 1, 10 ms each way: the
 * reset_engine() activation already uses. Bounded, then one fresh idle
 * observation; a fault may have released the VGA ports, so they are claimed
 * for the reset alone. A pending event tag died with the reset. */
static int stop_reset(struct savage2d *s)
{
    bool claimed = false;
    int e = 0;
    if (port_claim < 0) {
        int h = registry_claim(RES_PORT, CIUKI_VGA_COLOR_FIRST, CIUKI_VGA_COLOR_END, "savage-vga", false);
        if (h < 0) e = h;
        else {
            port_claim = h; port_generation = registry_get(h)->generation; claimed = true;
            if (registry_activate(h, port_generation)) { registry_quarantine(h, port_generation); port_claim = -1; e = -EIO; }
        }
    }
    bool pulsed = false;
    if (!e) { e = reset_engine(s); pulsed = !e; }
    int e3d=e;
    if (!e && s->render3d_hang) s->reset_raw[1]=s->reset_raw[2]=status_raw(s);
    if (!e) { s->event_pending = false; s->final_idle_checked = true; e = wait_idle(s); if (s->render3d_hang) s->reset_raw[3] = s->last_raw; }
    /* fx-t29: X.Org SavageGEReset's own success test after this pulse. */
    if (e && s->render3d_hang && !s->render3d_reset) {
        if (!pulsed || e3d) s->ge_idle = false;
        else if (raw_observed(s)) s->ge_idle = ge_reset_idle(s, s->last_raw);
    }
    klog("[accel] savage stop_reset error=%d reason=%s status=%08x cpu_safe=%u ports=%s raw=%08x ge_idle=%u",
        e, s->reason ? s->reason : "none", s->status, s->cpu_safe, claimed ? "reclaimed" : "held",
        s->last_raw, s->ge_idle);
    /* fx-t26 lead decision: both resets failed after a 3D hang. One
     * record; CPU drawing resumes only for a proven-offscreen job. */
    if (e && !s->ge_idle) confirm_lockup(s);
    if (claimed && port_claim >= 0) release_access(&port_claim, port_generation, port_idle);
    stop_resets++; stop_reset_error = e;
    return e;
}
/* fx-selftest2: the hardware cursor enable read back for the self-test: CR45
 * bit 0, the bit cursor_show writes and verifies (X.Org savage_cursor.c
 * SavageShowCursor/SavageHideCursor). The access is this driver's own. With
 * its VGA port lease (an activation, or a quarantine that still owes the
 * hide) it is cursor_show's read. Without it the colour ports are claimed for
 * the read alone, like stop_reset (a conflict leaves them to their owner), and
 * a firmware mode set may have locked the extensions again: the keys CR38/CR39
 * are saved, set as start_engine sets them (RE046-B) and restored, as
 * savage2d_hardware_sweep does. Presenter held. */
static int cursor_readback(void)
{ return engine.ddx ? savage_ddx_cursor_visible(engine.ddx) : -ENODEV; }
void savage2d_evidence(struct display_driver_evidence *out, bool read_cursor)
{
    out->stop_resets = stop_resets; out->stop_reset_error = stop_reset_error;
    out->recoveries = recoveries;
    out->cursor = read_cursor ? cursor_readback() : -ENODEV;
}
/* fx-modeset: the phases of a successful stop, for one cost record per
 * mode transaction (T23 boot 143: the framebuffer stop took 91 ms before
 * the 640x480 lease and 118 ms before the desktop restore, with no
 * breakdown). leave_vt: own (upstream LeaveVT of the engine DDX), provider
 * (the native lease's end restores, see stop_engine_as) or none. */
static uint64_t stop_now(const struct savage2d *s) { return s->io.now_us ? s->io.now_us(s->io.ctx) : 0; }
static int runtime_stop_steps(void *ctx);
static int runtime_stop(void *ctx)
{
    stop_delays=stop_delay_us=stop_wait_us=0; stop_metering=true;
    int err=runtime_stop_steps(ctx);
    stop_metering=false;
    return err;
}
static int runtime_stop_steps(void *ctx)
{
    /* fx-war2fs: the shared 3D owner requires proven idle, whereas its stop
     * check does not drain the 2D engine. Prove completion while fbdev has
     * excluded new submissions, before releasing either owner's resources.
     * Linux savagefb_set_par_int likewise waits before mode programming. */
    struct savage2d *cost=ctx;
    uint64_t t0=stop_now(cost),t1,t2,t3;
    owed_fault(ctx);
    int err=sync_engine(ctx);
    if (err && ctx==&engine && engine.touched && activated) err=stop_reset(ctx);
    if (err) { stop_failure("engine-idle",err,reg_claim,reg_generation); hw_fault(0); return err; }
    t1=stop_now(cost);
    if (savage3d_owner_stop) {
        int e=savage3d_owner_stop(ctx);
        if (e) return stop_failure("render3d-owner",e,reg_claim,reg_generation);
    }
    t2=stop_now(cost);
    stop_leave_vt="none";
    err = stop_engine(ctx);
    t3=stop_now(cost);
    if (err || engine.quarantined) {
        if (err) stop_failure("engine-restore",err,reg_claim,reg_generation);
        /* fx-t29 review: the stop's final observation kept the 3D-only
         * containment: release the leases now (registry release, no
         * takeover); the next activation claims and maps them again. */
        stop_releasing = !err && ge_contained(&engine);
        hw_fault(0); stop_releasing = false;
        return err;
    }
    if (cob_claim >= 0) {
        err = registry_quiesce(cob_claim, cob_generation, offscreen_idle);
        if (!err) err = registry_release(cob_claim, cob_generation);
        if (err) { stop_failure("cob-release",err,cob_claim,cob_generation); hw_fault(0); engine.quarantined = true; return err; }
        cob_claim = -1;
    }
    offscreen_unmap();   /* fx-animfluid round 4 */
    if (offscreen_claim >= 0) {
        err = registry_quiesce(offscreen_claim, offscreen_generation, offscreen_idle);
        if (!err) err = registry_release(offscreen_claim, offscreen_generation);
        if (err) { stop_failure("offscreen-release",err,offscreen_claim,offscreen_generation); hw_fault(0); engine.quarantined = true; return err; }
        offscreen_claim = -1; engine.rows = engine.height;
    }
    offscreen_kept_end = 0;   /* fx-anim3d round 5 */
    if (cursor_claim >= 0 && cursor_mapping) {
        err = registry_quiesce(cursor_claim, cursor_generation, cursor_idle);
        if (!err) err = registry_release(cursor_claim, cursor_generation);
        if (err) { stop_failure("cursor-release",err,cursor_claim,cursor_generation); hw_fault(0); engine.quarantined = true; return err; }
        cursor_claim = -1;
    }
    if (reg_claim >= 0) {
        err=registry_quiesce(reg_claim,reg_generation,register_idle);
        if (!err) err=registry_release(reg_claim,reg_generation);
        if (err) { stop_failure("register-release",err,reg_claim,reg_generation); hw_fault(0); engine.quarantined=true; return err; }
        reg_claim=-1;
    }
    if (port_claim >= 0) {
        err = registry_quiesce(port_claim, port_generation, port_idle);
        if (!err) err = registry_release(port_claim, port_generation);
        if (err) { stop_failure("port-release",err,port_claim,port_generation); hw_fault(0); engine.quarantined = true; return err; }
        port_claim = -1;
    }
    /* fx-kmod K2 (docs/design/kernel-modules.md KM10.6 step 9, KM10.7.1):
     * the lockup reporter was registered with the register lease (start,
     * below) and goes with it. The stop path itself withdraws it, so a
     * binding that ends never relies only on the display class's clear; a
     * stop that failed above keeps it (the engine's retained state is still
     * this module's, and the module stays loaded). hangdiag reads the pointer
     * once per dump, and the kernel is uniprocessor: after this store no
     * dump can enter hang_report (the Linux analogue: a notifier is
     * unregistered before its module text goes, kernel/notifier.c v6.12). */
    if (hangdiag_display_reporter) hangdiag_display_reporter(0);
    uint64_t t4=stop_now(cost);
    klog("[accel] savage stop-cost us=%llu sync_us=%llu render3d_us=%llu engine_us=%llu release_us=%llu leave_vt=%s "
         "delays=%llu delay_us=%llu wait_us=%llu level=%u",
         (unsigned long long)(t4-t0),(unsigned long long)(t1-t0),(unsigned long long)(t2-t1),
         (unsigned long long)(t3-t2),(unsigned long long)(t4-t3),stop_leave_vt,
         (unsigned long long)stop_delays,(unsigned long long)stop_delay_us,(unsigned long long)stop_wait_us,
         task_current() ? (unsigned)task_current()->effective_priority : 0u);
    return 0;
}
/* Private migration mapping; generic storage and filename policy live in the
 * registry. The exact PCI key is pinned before yielding to marker I/O. */
#define LEGACY_ATTEMPT_LEAF "accel.cfg" /* in the SETTINGS folder (display_attempt_marker) */
static bool attempt_blocked, marker_key_valid, marker_retained;
static uint16_t marker_vendor, marker_device;
/* fx-q3cpu round 8 (lead decision 2026-11-22 08:21 item 2): the shadow=1
 * status area's durable attempt (area_attempt_run below). pending: this
 * activation found the area eligible and has not run the area step yet;
 * open: a BEGIN of this boot not yet cleared; fallen: a fallback ran this
 * session (no area until a healthy stop); settled: the power settle ended it
 * with the area still programmed (a refused shutdown begins it again);
 * timeouts: engine.timeouts at its BEGIN (a quarantine since then keeps it);
 * vendor/device: the PCI identity pinned at its BEGIN. */
static struct {
    bool pending, open, fallen, settled;
    uint64_t timeouts;
    uint16_t vendor, device;
} area_attempt;
static void area_attempt_run(struct vfs *, bool published);
static int attempt_marker_io(struct vfs *vfs, bool clear, bool *previous, const char *diagnostic)
{
    if (!clear && !diagnostic) {
        const struct pci_func *gpu=0;
        unsigned displays=0;
        for (unsigned i=0;i<pci_count();i++) {
            const struct pci_func *p=pci_get(i);
            if (p && p->class_code==3) { gpu=p; displays++; }
        }
        marker_key_valid=false; marker_retained=false;
        if (displays!=1 || !savage2d_supported(gpu)) return -ENODEV;
        marker_vendor=gpu->vendor; marker_device=gpu->device;
        int err=display_attempt_marker(vfs,"s3savage",marker_vendor,marker_device,
            LEGACY_ATTEMPT_LEAF,false,previous,0);
        marker_retained=*previous;
        marker_key_valid=!err && !*previous;
        return err;
    }
    /* Retained diagnostic markers cannot authorize END or annotation, and a
     * failed BEGIN (including close failure) never authorizes a clear. */
    if (!marker_key_valid || marker_retained) return -EPERM;
    int err=display_attempt_marker(vfs,"s3savage",marker_vendor,marker_device,
        0,clear,previous,diagnostic);
    if (clear && !err) marker_key_valid=false;
    return err;
}
static int attempt_marker(struct vfs *vfs, bool clear, bool *previous)
{
    uint64_t start = hw_now(0);
    int err = attempt_marker_io(vfs, clear, previous, 0);
    klog("[accel] savage phase=marker_%s us=%llu error=%d", clear ? "clear" : "write", hw_now(0) - start, err);
    return err;
}
int savage2d_check_begin(struct vfs *vfs, bool *retained)
{
    if (!(bootinfo_get()->flags & CBI_F_HW_CHECK) || !retained) return -EPERM;
    if (engine.quarantined || engine.active) return -EIO;
    *retained=false;
    /* H is an explicit diagnostic with a disjoint VRAM target. A previous
     * boot's durable marker already provides fail-closed persistence; keep
     * it intact. Never lift an in-session quarantine or clear this marker. */
    return attempt_marker(vfs,false,retained);
}
/* f1-97: the one-line answer to "does 2D acceleration work?". Emitted when
 * the first decision exists and again only if it flips (a later quarantine
 * of an accelerated engine); the splash line and the device record follow it. */
extern void console_splash_accel(bool, bool, const char *) __attribute__((weak));
/* f2-92: `used` turns true at the first drawing request the engine executes
 * for a presenter (self-test, setup and cursor excluded); until then the
 * engine is "OK (drawing: software)", never "acceleration: YES". */
static struct {
    bool decided, accelerated, used, used_pending, fault_pending;
    bool recovery_pending, recovery_ready, recovery_used_pending;
    char reason[40];
    uint64_t fault_us, recovery_us;
} summary_state;
static void summary_record(void)
{
    klog("[accel] summary accelerated=%u driver=savage reason=%s used=%u",
        summary_state.accelerated ? 1u : 0u, summary_state.reason, summary_state.used ? 1u : 0u);
}
static void summary(bool accelerated, const char *reason)
{
    if (summary_state.decided && summary_state.accelerated == accelerated) return;
    const char *token = accelerated ? "none" : reason && *reason ? reason : "unknown";
    unsigned n = 0;
    for (; token[n] && n + 1 < sizeof(summary_state.reason); n++) summary_state.reason[n] = token[n];
    summary_state.reason[n] = 0;
    summary_state.decided = true; summary_state.accelerated = accelerated;
    summary_record();
    if (accelerated && summary_state.recovery_pending) {
        summary_state.recovery_pending=false; summary_state.recovery_ready=true;
        klog("[accel] savage recovery result=ready self_test=passed requires_mode_change=0 elapsed_us=%llu recoveries=%u",
            engine.io.now_us(engine.io.ctx)-summary_state.recovery_us,recoveries);
    }
    if (console_splash_accel)
        console_splash_accel(accelerated, summary_state.used, accelerated ? 0 : summary_state.reason);
}
/* Under the presenter lock: no serial output (38400 baud), only state and
 * the splash text copy; savage2d_record emits after the lock is released. */
static void note_used(void)
{
    if (summary_state.accelerated && summary_state.recovery_ready) {
        summary_state.recovery_ready=false; summary_state.recovery_used_pending=true;
    }
    if (summary_state.used || !summary_state.decided || !summary_state.accelerated) return;
    summary_state.used = summary_state.used_pending = true;
    if (console_splash_accel) console_splash_accel(true, true, 0);
}
static void runtime_fault(struct savage2d *s)
{
    summary_state.fault_pending = true;
    summary_state.fault_us = s->io.now_us ? s->io.now_us(s->io.ctx) : 0;
}
/* fx-bciwc round 2 (review F3): the containment's record, once, outside
 * the presenter like the quarantine record. "fault" and "marker=retained"
 * in a [3d] record also tell the next boot's attempt recovery that this
 * boot's attempt is not to be retried (attempt_recovery.h). */
static bool bciwc_fault_logged;
static void bciwc_fault_record(void)
{
    if (!engine.bciwc.fault || bciwc_fault_logged) return;
    bciwc_fault_logged = true;
    klog("[3d] bciwc fault reason=%s method=%s wc_words=%llu nmi_in_line=%u path=uc next=uncached marker=retained",
        engine.bciwc.fault, engine.bciwc.method == BCI_WC_PAT ? "pat" : engine.bciwc.method == BCI_WC_MTRR ? "mtrr" : "none",
        (unsigned long long)engine.bciwc.wc_total, engine.bciwc.nmi_in_line);
}
static void fault_record(void)
{
    bciwc_fault_record();
    if (!summary_state.fault_pending) return;
    summary_state.fault_pending = false;
    const char *reason = engine.reason ? engine.reason : "engine_fault";
    /* fx-t29: this record is deferred to the next presenter-free record
     * call (the desktop's first frames after a boot probe); owner= names
     * whose command faulted, the probe's or a runtime 3D job's (render3d)
     * or a 2D drawing request's (2d). */
    /* fx-t30 (T23 img30 BOOT.LOG 487, read as new work at the first desktop
     * frame): age_us says how long ago the fault happened (the 1024x768
     * gate's hang, 2.5 s before the desktop), hang_status the failing
     * wait's own last read (07800000), ops the 2D operations done by then. */
    uint64_t now = engine.io.now_us ? engine.io.now_us(engine.io.ctx) : 0;
    klog("[accel] savage quarantined reason=%s phase=draw ops=%llu writes=%llu status=%08x status_valid=%u owner=%s raw=%08x deferred=1 age_us=%llu hang=%u hang_status=%08x",
        reason, engine.operations, engine.writes, engine.status, engine.status_logged,
        engine.render3d_fault ? "render3d" : "2d", engine.last_raw,
        now >= summary_state.fault_us ? now - summary_state.fault_us : 0,
        engine.render3d_hang ? 1u : 0u, engine.hang_status);
    /* fx-savagehang: the DDX replaced CR3F's independent reset. Say what
     * actually ran, including its register evidence and final idle proof. */
    if (engine.render3d_hang)
        klog("[accel] savage reset3d applied=%u error=%d step=%s cr66=%02x/%02x cpu_safe=%u event_pending=%u raw=%08x/%08x/%08x/%08x",
            engine.reset3d_done ? 1u : 0u, engine.reset3d_error, engine.reset3d_step ? engine.reset3d_step : "none",
            engine.reset_cr66_before,engine.reset_cr66_after,engine.cpu_safe,engine.event_pending,
            engine.reset_raw[0], engine.reset_raw[1], engine.reset_raw[2], engine.reset_raw[3]);
    if (engine.render3d_hang && engine.drm_count)
        klog("[accel] savage event_fault source=%s sample=%04x observed=%04x oldest=%04x newest=%04x stale_reads=%llu",
            engine.hang_shadow ? "shadow" : "mmio",(uint16_t)engine.event_status,engine.drm_observed,
            engine.drm_ring[engine.drm_head].tag,engine.event_tag,engine.drm_stale_events);
    summary(false, reason);
}
/* Desktop and device list: false until a decision exists. */
extern bool savage3d_family_blocked(void) __attribute__((weak));
bool savage2d_summary(bool *accelerated, bool *used, const char **reason)
{
    if (!summary_state.decided) return false;
    if (accelerated) *accelerated = summary_state.accelerated;
    if (used) *used = summary_state.used;
    if (reason) *reason = summary_state.accelerated && savage3d_family_blocked && savage3d_family_blocked() ?
        DISPLAY_ATTEMPT_RETAINED : summary_state.reason;
    return true;
}
/* f2-92: the first host-to-screen write or offscreen use is proven on the
 * hardware with the self-test block (bottom-right 8x2, presenter lock and
 * full-screen drawing claim held by the caller): a 4x2 image write into
 * its right half, then, with offscreen rows, the same image written to the
 * first offscreen row and copied into the left half; each read back exactly
 * through the LFB, the 16 pixels restored after proven idle (fx-hlmenu4
 * round 4: and the 4x2 off-screen block, written back by the engine). A mismatch
 * disables only writes (and offscreen rows), or only offscreen rows; an
 * engine fault quarantines like any drawing request. */
struct write_record { bool pending, write_ok, offscreen_ok; const char *phase; uint32_t wrote, read, first, rows; int error; };
static struct write_record write_test;
static int verify_write(void *ctx)
{
    struct savage2d *s = ctx;
    if (s->write_state) return s->write_state > 0 ? 0 : -ENODEV;
    const struct fb_device *d = s->fb;
    if (!s->active || s->quarantined || !d || !d->mapped || d->width < 2u * PROBE_W || d->height < PROBE_H)
        return -ENODEV;
    if (sync_engine(s)) return -EIO;
    unsigned bytes = d->bpp / 8u;
    uint32_t saved[PROBE_PIXELS], image[PROBE_W * PROBE_H], mask = bytes == 1 ? 0xffu : bytes == 2 ? 0xffffu : 0xffffffu;
    uint8_t rows[PROBE_W * PROBE_H * 4];
    s->io.drain(s->io.ctx);
    for (unsigned i = 0; i < PROBE_PIXELS; i++) saved[i] = probe_read(d, i);
    for (unsigned i = 0; i < PROBE_W * PROBE_H; i++) {
        /* Distinct pixels whose low byte repeated cannot equal them. */
        image[i] = probe_marker(saved[PROBE_PIXELS - 1] ^ (i * 0x00102030u), bytes) & mask;
        for (unsigned b = 0; b < bytes; b++) rows[i * bytes + b] = (uint8_t)(image[i] >> (8 * b));
    }
    int32_t x0 = (int32_t)(d->width - 2u * PROBE_W), y0 = (int32_t)(d->height - PROBE_H);
    struct fb_rect left = {x0, y0, (int32_t)PROBE_W, (int32_t)PROBE_H};
    struct fb_rect right = {x0 + (int32_t)PROBE_W, y0, (int32_t)PROBE_W, (int32_t)PROBE_H};
    write_test = (struct write_record){.pending = true, .phase = "write", .wrote = image[0]};
    bool was = probing, offscreen = s->rows > s->height;
    probing = true;
    int err = write_rect(s, &right, &right, rows, PROBE_W * bytes);
    bool ok = !err;
    for (unsigned i = 0; ok && i < PROBE_PIXELS; i++) {
        if (i % (2u * PROBE_W) < PROBE_W) continue;
        uint32_t want = image[(i / (2u * PROBE_W)) * PROBE_W + i % (2u * PROBE_W) - PROBE_W];
        uint32_t got = probe_read(d, i) & mask;
        if (got != want) { ok = false; write_test.wrote = want; write_test.read = got; }
    }
    bool offscreen_ok = false;
    if (!err && offscreen) {
        write_test.phase = "offscreen";
        struct fb_rect below = {0, (int32_t)s->offscreen_first, (int32_t)PROBE_W, (int32_t)PROBE_H};
        /* fx-hlmenu4 round 4 (review F6): the off-screen block's own pixels
         * go back after the proof, as the visible block's do. They are read
         * through the visible block's left half (saved above): copied there
         * first, then written back from that copy. The proof runs at every
         * activation; at a lease's second page (fbdev_flip_page) these rows
         * can be the page still shown, and the 4x2 probe stayed on it. */
        uint8_t below_saved[PROBE_W * PROBE_H * 4];
        err = copy_rect(s, &below, left.x, left.y);
        bool below_read = !err;
        if (below_read) {
            s->io.drain(s->io.ctx);
            for (unsigned i = 0; i < PROBE_PIXELS; i++) {
                if (i % (2u * PROBE_W) >= PROBE_W) continue;
                uint32_t v = probe_read(d, i);
                unsigned at = ((i / (2u * PROBE_W)) * PROBE_W + i % (2u * PROBE_W)) * bytes;
                for (unsigned b = 0; b < bytes; b++) below_saved[at + b] = (uint8_t)(v >> (8 * b));
            }
        }
        if (!err) err = write_rect(s, &below, &below, rows, PROBE_W * bytes);
        if (!err) err = copy_rect(s, &below, left.x, left.y);
        offscreen_ok = !err;
        for (unsigned i = 0; offscreen_ok && i < PROBE_PIXELS; i++) {
            if (i % (2u * PROBE_W) >= PROBE_W) continue;
            uint32_t want = image[(i / (2u * PROBE_W)) * PROBE_W + i % (2u * PROBE_W)];
            uint32_t got = probe_read(d, i) & mask;
            if (got != want) { offscreen_ok = false; write_test.wrote = want; write_test.read = got; }
        }
        if (below_read && !s->quarantined) {
            int restored = write_rect(s, &below, &below, below_saved, PROBE_W * bytes);
            if (!err) err = restored;
        }
    }
    probing = was;
    if (s->cpu_safe) {
        for (unsigned i = 0; i < PROBE_PIXELS; i++) {
            volatile uint8_t *pixel = probe_pixel(d, i);
            for (unsigned b = 0; b < bytes; b++) pixel[b] = (uint8_t)(saved[i] >> (8 * b));
        }
        s->io.drain(s->io.ctx);
    }
    write_test.error = err;
    if (err) {
        if (s->quarantined) runtime_fault(s);
        s->write_state = -1;
        return -EIO;
    }
    if (ok && (offscreen_ok || !offscreen)) write_test.phase = "done";
    /* Pixel equality is diagnostic. Completed writes/copies keep both
     * transports available; only the real errors above refuse them. */
    s->write_state = 1; s->offscreen_ok = offscreen;
    write_test.write_ok = ok; write_test.offscreen_ok = offscreen_ok;
    write_test.first = s->offscreen_first; write_test.rows = s->rows;
    return 0;
}
void savage2d_record(void)
{
    if (savage3d_boot_diagnostic) savage3d_boot_diagnostic(&engine,engine.fb);
    /* f2-92 protected records, outside the presenter lock: the first
     * engine-drawn request and a drawing request's quarantine. */
    if (summary_state.used_pending) {
        summary_state.used_pending = false;
        if (summary_state.accelerated) summary_record();
    }
    if (write_test.pending) {
        write_test.pending = false;
        klog("[accel] savage write_test result=%s phase=%s write=%u offscreen=%u wrote=%08x read=%08x error=%d rows=%u-%u",
            write_test.write_ok && !write_test.error ? "ok" : "failed", write_test.phase, write_test.write_ok,
            write_test.offscreen_ok, write_test.wrote, write_test.read, write_test.error,
            write_test.first, write_test.rows);
    }
    fault_record();
    if (summary_state.recovery_used_pending) {
        summary_state.recovery_used_pending=false;
        klog("[accel] savage recovery result=drawing accelerated=1 elapsed_us=%llu operations=%llu",
            engine.io.now_us(engine.io.ctx)-summary_state.recovery_us,engine.operations);
    }
    /* fx-accellost: outside the presenter, once the 3D attempt or job that
     * faulted has released its pin and drawing claim (EBUSY: next record). */
    if (recover_pending && fbdev_accel_recover("render3d_fault") != -EBUSY)
        recover_pending = false;
    if (!initializing && reg_claim >= 0 && ktime_ticks() - last_log >= 1000) record();
}
/* Safe mode never reaches the activation code. */
void savage2d_summary_safe_mode(void) { summary(false, "safe_mode"); }
static const char framebuffer_absent[] = "framebuffer_absent";
static const struct accel_ops *decline(const char *reason)
{
    if (reason == framebuffer_absent) {
        /* fx-q3lease item 3: a mode transaction (a full-screen lease set by
         * the video BIOS, or its revoke) is in flight. The engine is not
         * quarantined and the session summary keeps its value: fbdev
         * defers this attempt and its fbdev_change_end schedules the next
         * one against the leased framebuffer (fx-accelrace). */
        klog("[accel] savage deferred reason=framebuffer_absent quarantined=0");
        attempt_in_progress = false;
        attempt_persisted = false;
        return 0;
    }
    summary(false, reason);
    klog("[accel] savage quarantined reason=%s us=%llu reset_us=%llu poll_us=%llu trace_us=%llu status=%08x status_valid=%u",
        reason, activation_elapsed(), engine.reset_us, engine.poll_us, trace_us, engine.status, engine.status_logged);
    attempt_in_progress = false;
    attempt_persisted = false;
    return 0;
}
static const char *eligibility(const struct fb_device *d, const struct pci_func **found)
{
    /* BOOT.CFG is bounded by the loader and preserved in boot-info. Exact
     * space/CR/LF-delimited tokens only; no ABI flag or registry I/O needed. */
    for (unsigned i = 0; i < sizeof(bootinfo_get()->options) && bootinfo_get()->options[i];) {
        unsigned start = i;
        while (i < sizeof(bootinfo_get()->options) && bootinfo_get()->options[i] &&
               bootinfo_get()->options[i] != ' ' && bootinfo_get()->options[i] != '\r' && bootinfo_get()->options[i] != '\n') i++;
        if (i - start == 7 && !memcmp(bootinfo_get()->options + start, "accel=0", 7)) return "boot_disabled";
        if (i < sizeof(bootinfo_get()->options) && bootinfo_get()->options[i]) i++;
    }
    if (engine.quarantined || attempt_blocked)
        return engine.reason ? engine.reason : "attempt_blocked";
    const struct pci_func *gpu = 0; unsigned displays = 0;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->class_code == 3) { displays++; gpu = p; }
    }
    if (displays != 1 || !savage2d_supported(gpu)) return "unsupported_device";
    if (!d || !d->present) return framebuffer_absent;
    if (!(gpu->command & 1u)) return "io_decode_disabled";
    if (!(gpu->command & 2u)) return "memory_decode_disabled";
    enum savage_chip chip = savage2d_chip(gpu->device);
    unsigned fb_bar = savage2d_framebuffer_bar(gpu);
    uint32_t base = gpu->bar[0] & ~15u;
    uint32_t delta = early_chip(chip) ? SAVAGE_EARLY_MMIO : 0;
    if ((gpu->header_type & 0x7fu) || (gpu->bar[0] & 7u) || (gpu->bar[fb_bar] & 7u) || !base ||
        (base & (SAVAGE_MMIO_BYTES-1u)) || base > UINT32_MAX-delta ||
        (gpu->bar[fb_bar] & ~15u) != d->phys ||
        !safe_extent(base+delta,SAVAGE_MMIO_BYTES) ||
        !safe_extent(d->phys,d->size) || !bootinfo_get()->display.vram_bytes ||
        d->size > bootinfo_get()->display.vram_bytes || d->size > UINT32_MAX-d->phys ||
        (d->phys < (uint64_t)base+delta+SAVAGE_MMIO_BYTES &&
         (uint64_t)d->phys+d->size > base+delta)) return "invalid_aperture";
    if(early_chip(chip) || chip==SAVAGE_2000) {
        uint32_t cob;
        if (bootinfo_get()->display.tag != CBI_DISPLAY_TAG ||
            !savage2d_cob_span(d,bootinfo_get()->display.vram_bytes,&cob) ||
            !safe_extent(d->phys+cob,SAVAGE_COB_BYTES)) return "cob_unavailable";
    }
    /* No side effects for unsupported geometry. */
    if (!mode_supported(d)) return "unsupported_mode";
    *found = gpu;
    return 0;
}
bool savage2d_eligible(const struct fb_device *d)
{
    const struct pci_func *gpu;
    const char *reason = eligibility(d, &gpu);
    if (reason) decline(reason);
    return !reason;
}

/* fx-savagecob: xf86-video-savage 2.3.9 SavagePreInit (savage_driver.c
 * 1815-1821): "Unlock system registers" (CR38 = 48h), then CR36
 * CONFG_REG1; on Savage4 also CR68 (memory control 1). The lock register
 * and CRTC index are given back; nothing else is written. */
static void probe_memory_config(const struct savage_io *io, enum savage_chip chip, uint8_t *cr36, uint8_t *cr68)
{
    uint8_t index = io->read_port(io->ctx, 0x3d4);
    io->write_port(io->ctx, 0x3d4, 0x38);
    uint8_t lock = io->read_port(io->ctx, 0x3d5);
    io->write_port(io->ctx, 0x3d5, 0x48);
    io->write_port(io->ctx, 0x3d4, 0x36); *cr36 = io->read_port(io->ctx, 0x3d5);
    if (chip == SAVAGE_4) { io->write_port(io->ctx, 0x3d4, 0x68); *cr68 = io->read_port(io->ctx, 0x3d5); }
    io->write_port(io->ctx, 0x3d4, 0x38); io->write_port(io->ctx, 0x3d5, lock);
    io->write_port(io->ctx, 0x3d4, index);
}
static const struct accel_ops *init_with_io(const struct fb_device *d, struct vfs *vfs,
                                          const struct savage_io *io)
{
    if (vfs || !attempt_in_progress) {
        activation_now = io->now_us; activation_ctx = io->ctx;
        activation_start = activation_now(activation_ctx);
    }
    trace_us = 0; init_count = 0; init_failure_fresh = false; activated = false;
    const struct pci_func *gpu;
    const char *reason = eligibility(d, &gpu);
    if (reason) return decline(reason);

    if (!vfs && !attempt_persisted) return decline("attempt_not_persisted");
    /* With a VFS the marker is handled here (host harness); the kernel caller
     * passes NULL and persists/clears it outside the presenter mutex
     * (savage2d_attempt_begin/end): file I/O takes the ATA channel mutex and
     * the T23 panicked on lock order on 2026-10-13. */
    bool previous = false;
    if (vfs) {
        (void)savage2d_attempt_retire(vfs);   /* fx-q3cpu round 8: as fbdev's worker does */
        int marker = attempt_marker(vfs, false, &previous);
        if (previous) {
            attempt_blocked = true;
            klog("[accel] savage skipped after a failed attempt");
            return decline("previous_attempt");
        }
        if (marker) { attempt_blocked = true; return decline("marker_unavailable"); }
        klog("[accel] savage attempt persisted");
    }
    /* Consume one durable authorization. BEGIN is allowed to yield during
     * file I/O, so its in-progress flag alone cannot authorize hardware. */
    attempt_persisted = false;
    klog("[accel] savage probe pci=%04x:%04x cmd=%04x bar0=%08x bar1=%08x lfb=%08x vram=%u",
        gpu->vendor, gpu->device, gpu->command, gpu->bar[0], gpu->bar[1], d->phys,
        bootinfo_get()->display.tag == CBI_DISPLAY_TAG ? bootinfo_get()->display.vram_bytes : 0);
    if (port_claim < 0) {
        port_claim = registry_claim(RES_PORT, CIUKI_VGA_COLOR_FIRST, CIUKI_VGA_COLOR_END, "savage-vga", false);
        if (port_claim < 0) { attempt_blocked = true; return decline("port_claim_failed"); }
        port_generation = registry_get(port_claim)->generation;
        if (registry_activate(port_claim, port_generation)) {
            hw_fault(0); engine.quarantined = true; return decline("port_activate_failed");
        }
    }
    if (reg_claim < 0) {
        uint32_t base = (gpu->bar[0] & ~15u) +
            (early_chip(savage2d_chip(gpu->device)) ? SAVAGE_EARLY_MMIO : 0);
        reg_claim = registry_claim(RES_MMIO, base, base + SAVAGE_MMIO_BYTES, "savage2d", false);
        if (reg_claim < 0) {
            hw_fault(0); engine.quarantined = true; return decline("register_claim_failed");
        }
        reg_generation = registry_get(reg_claim)->generation;
        if (hangdiag_display_reporter) hangdiag_display_reporter(hang_report);   /* fx-hangdiag */
        if (!register_window) register_window=vmm_reserve_mmio(SAVAGE_MMIO_BYTES);
        registers = register_window ? vmm_replace_mmio(register_window,SAVAGE_MMIO_BYTES,base,SAVAGE_MMIO_BYTES) : 0;
        register_base = base;   /* fx-bciwc: the BCI window's alias maps base + SAVAGE_BCI */
        if (!registers || registry_activate(reg_claim, reg_generation)) {
            hw_fault(0); engine.quarantined = true; return decline("register_map_failed");
        }
    }
    uint32_t vram = bootinfo_get()->display.tag == CBI_DISPLAY_TAG ? bootinfo_get()->display.vram_bytes : 0;
    enum savage_chip chip = savage2d_chip(gpu->device);
    uint32_t cob = 0, layout_vram = 0;
    {
        /* fx-savagecob: the upstream default layout (DisableCOB off) over
         * the memory upstream PreInit probes. Early chips and Savage2000
         * still require their COB; Savage4-class parts run without one
         * (upstream DisableCOB) only when none fits. */
        const bool required = early_chip(chip) || chip==SAVAGE_2000;
        uint8_t cr36 = 0, cr68 = 0;
        if (io->read_port && io->write_port) probe_memory_config(io, chip, &cr36, &cr68);
        uint32_t installed = savage_ddx_installed_vram(gpu->device, cr36, cr68);
        struct savage_ddx_layout plan = {0};
        int pe = vram ? savage_ddx_cob_plan(gpu->device, vram, installed, &plan) : -EINVAL;
        if (!pe && plan.cob_bytes && (plan.cob < d->size || d->phys > UINT32_MAX - plan.cob - SAVAGE_COB_BYTES ||
            !safe_extent(d->phys + plan.cob, SAVAGE_COB_BYTES))) pe = -ENOSPC;
        if (!pe && plan.cob_bytes) { cob = plan.cob; layout_vram = plan.vram; }
        klog("[accel] savage cob offset=%08x entries=%u index=%u installed=%u firmware=%u cr36=%02x result=%d",
            cob, cob && chip != SAVAGE_2000 ? SAVAGE_COB_BYTES/4u : 0, cob ? plan.cob_index : 0,
            installed, vram, cr36, pe);
        if (required && !cob) {
            hw_fault(0); attempt_blocked=true; return decline("cob_unavailable");
        }
    }
    if (cob) {
        if (cob_claim < 0) {
            cob_claim = registry_claim(RES_MMIO,d->phys+cob,d->phys+cob+SAVAGE_COB_BYTES,"savage-cob",false);
            if (cob_claim < 0) { hw_fault(0); engine.quarantined=true; return decline("cob_claim_failed"); }
            cob_generation = registry_get(cob_claim)->generation;
            if (registry_activate(cob_claim,cob_generation)) {
                hw_fault(0); engine.quarantined=true; return decline("cob_activate_failed");
            }
        }
    }
    /* A COB above the firmware total (fx-savagecob) leaves the cursor and
     * the offscreen rows inside it, where they were without a COB. */
    uint32_t usable = cob && cob < vram ? cob : vram;
    uint32_t off = usable >= PAGE_SIZE && usable <= 32 * 1024 * 1024u ? (usable - PAGE_SIZE) & ~(PAGE_SIZE - 1u) : 0;
    if (off >= d->size && off && d->phys <= UINT32_MAX - off - PAGE_SIZE) {
        uint32_t phys = d->phys + off;
        if (cursor_claim < 0 && safe_extent(phys, PAGE_SIZE)) {
            cursor_claim = registry_claim(RES_MMIO, phys, phys + PAGE_SIZE, "savage-cursor", false);
            if (cursor_claim >= 0) {
                cursor_generation = registry_get(cursor_claim)->generation; cursor_phys = phys;
                if (!cursor_window) cursor_window=vmm_reserve_mmio(PAGE_SIZE);
                cursor_mapping=cursor_window ? vmm_replace_mmio(cursor_window,PAGE_SIZE,phys,PAGE_SIZE) : 0;
                if (!cursor_mapping || registry_activate(cursor_claim, cursor_generation)) {
                    registry_quarantine(cursor_claim, cursor_generation); cursor_mapping = 0;
                }
            }
        }
    }
    uint8_t *cursor = cursor_mapping && cursor_phys >= d->phys + d->size ? cursor_mapping : 0;
    klog("[accel] savage mapped mmio=%p cursor=%p", (void *)registers, (void *)cursor);
    /* f2-92: rows after the scanout lease, below the cursor page and
     * X.Org's 2048-line limit, for the display service's offscreen copies. */
    offscreen_first_row = offscreen_end_row = 0;
    offscreen_kept_end = 0;   /* fx-anim3d round 5 */
    uint32_t first_row, end_row;
    if (offscreen_claim < 0 && savage2d_offscreen_span(d, usable, cursor ? off : 0, &first_row, &end_row)) {
        uint32_t base = d->phys + first_row * d->pitch, end = d->phys + end_row * d->pitch;
        if (safe_extent(base, end - base)) {
            offscreen_claim = registry_claim(RES_MMIO, base, end, "savage-offscreen", false);
            if (offscreen_claim >= 0) {
                offscreen_generation = registry_get(offscreen_claim)->generation;
                if (registry_activate(offscreen_claim, offscreen_generation)) {
                    registry_quarantine(offscreen_claim, offscreen_generation); offscreen_claim = -1;
                } else { offscreen_first_row = first_row; offscreen_end_row = end_row; }
            }
        }
    }
    /* fx-q3cpu round 7: display3d.cfg shadow=1 is X's Option "ShadowStatus"
     * "on" for the 2D engine too: the frame-buffer status area
     * (savage_driver.c 3192-3219), proven by the owner. auto (the default)
     * and 0 leave the 2D waits on the registers.
     * fx-q3cpu round 8: the attach runs without it; the area is programmed
     * once the 2D attempt has ended, under its own durable attempt
     * (area_attempt_run), so config= here says it will be. */
    engine.area_config = false; engine.area_eligible = false; area_attempt.pending = false;
    if (system_shadow_switch() == SYSTEM_SHADOW_ON) {
        const char *why = savage2d_area_eligible(&engine, chip, cob, cursor, cursor ? cursor_phys - d->phys : 0);
        engine.area_eligible = !why;
        if (why) engine.area_reason = why;
        klog("[accel] savage shadow area switch=1 config=%u reason=%s refused=%u phys=%08x",
            engine.area_eligible ? 1u : 0u, why ? why : "eligible", engine.area_refused ? 1u : 0u,
            why ? 0u : cursor_phys + SAVAGE_SHADOW_AREA_OFFSET);
    }
    initializing = true;
    engine.vram_bytes = layout_vram;
    int err = start_engine(&engine, io, d, chip, cursor, cursor_phys - d->phys, cob);

    if (!err) err = bci_test(&engine, d);
    else klog("[accel] savage bci_test result=skipped reason=%s", engine.reason ? engine.reason : "init_failed");
    initializing = false;
    engine.ops.stop = runtime_stop;
    if (!err && offscreen_claim >= 0) { engine.offscreen_first = offscreen_first_row; engine.rows = offscreen_end_row; err=savage_ddx_set_rows(engine.ddx,engine.rows); }
    klog("[accel] savage offscreen first=%u end=%u claim=%d", offscreen_first_row, offscreen_end_row, offscreen_claim >= 0);
    if (!err) offscreen_map(d);   /* fx-animfluid round 4 */
    klog("[accel] savage pci=%04x:%04x mmio=%08x lfb=%08x mode=%u bpp=%u pitch=%u caps=%u init_result=%d",
        gpu->vendor,gpu->device,gpu->bar[0]&~15u,d->phys,d->mode_id,d->bpp,d->pitch,capabilities(&engine),err);
    record();
    if (err) {
        /* A submitted writer gets one final proof before plain software
         * fallback; an unsafe writer retains only a cached rejecting guard. */
        if (!engine.quarantined) { engine.quarantined = true; hw_fault(0); }
        (void)savage2d_fallback_ops();
        init_report(&engine);
        if (vfs) savage2d_attempt_failed(vfs);
        return decline(engine.reason ? engine.reason : "init_failed");
    }
    init_report(&engine);
    area_attempt.pending = engine.area_eligible;   /* fx-q3cpu round 8 */
    if (vfs) {
        int marker = attempt_marker(vfs, true, &previous);
        if (marker) {
            /* The marker command completed; no writer remains. */
            klog("[accel] diagnostic driver=s3savage reason=marker_clear_failed error=%d admission=unchanged",marker);
        } else area_attempt_run(vfs, false);   /* not published yet: no drawer can run */
    }
    klog("[accel] savage ready us=%llu reset_us=%llu poll_us=%llu trace_us=%llu status=%08x status_valid=%u",
        activation_elapsed(), engine.reset_us, engine.poll_us, trace_us, engine.status, engine.status_logged);
    attempt_in_progress = false;
    activated = true;
    summary(true, 0);
    return &engine.ops;
}

/* Kernel callers: marker file I/O outside any presenter lock. */
int savage2d_attempt_begin(struct vfs *vfs)
{
    if (savage3d_bind_vfs) savage3d_bind_vfs(vfs);

    activation_now = hw_now; activation_ctx = 0; activation_start = hw_now(0);
    trace_us = 0; attempt_in_progress = true; attempt_persisted = false;
    if (engine.quarantined || attempt_blocked) { attempt_in_progress = false; return -1; }
    const struct pci_func *gpu;
    const char *reason = eligibility(fbdev_get(), &gpu);
    if (reason) {
        decline(reason ? reason : "config_unqualified");
        return -1;
    }
    bool previous = false;
    int marker = attempt_marker(vfs, false, &previous);
    if (previous) {
        attempt_blocked = true;
        klog("[accel] savage skipped after a failed attempt");
        decline("previous_attempt");
        return -1;
    }
    if (marker) { attempt_blocked = true; decline("marker_unavailable"); return -1; }
    attempt_persisted = true;
    klog("[accel] savage attempt persisted");
    return 0;
}

int savage2d_attempt_end(struct vfs *vfs)
{
    bool previous = false;
    int err = attempt_marker(vfs, true, &previous);
    /* fx-q3cpu round 8: then the shadow=1 area, under its own attempt. A
     * 2D marker that could not be cleared stays retained: no area either. */
    if (!err) area_attempt_run(vfs, true);
    else area_attempt.pending = false;
    return err;
}

int savage2d_attempt_failed(struct vfs *vfs)
{
    if (!engine.quarantined || !engine.status_logged) return 0;
    /* Best effort, outside presenter/device-work locks. Never truncate the
     * durable attempt: even a failed annotation must continue to block boot. */
    char marker[] = "accel=attempt\nstatus=00000000\n";
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 8; i++)
        marker[sizeof("accel=attempt\nstatus=")-1+i] = hex[(engine.status >> (28-i*4)) & 15u];
    uint64_t start = hw_now(0);
    int err = attempt_marker_io(vfs, false, 0, marker);
    klog("[accel] savage phase=marker_status us=%llu error=%d status=%08x",
        hw_now(0) - start, err, engine.status);
    return err;
}

/* fx-q3fps: the area has its own durable attempt. A fault falls back
 * until a healthy stop/settle, without changing the user's shadow switch. */
static bool area_retained_logged;
static int area_marker_io(struct vfs *vfs, bool clear, bool *previous, const char *why)
{
    if (!clear) { area_attempt.vendor = marker_vendor; area_attempt.device = marker_device; }
    uint64_t start = hw_now(0);
    int err = display_attempt_marker(vfs, "shadow-area", area_attempt.vendor, area_attempt.device, 0, clear, previous, 0);
    if (!err && clear) {
        area_attempt.open = false;
        if (area_attempt.fallen) {
            area_attempt.fallen = false;
            klog("[accel] savage shadow area recovery decision=retry reason=clean_session display3d=unchanged");
        }
    }
    else if (!err && !*previous) {
        area_attempt.open = true; area_attempt.timeouts = engine.timeouts; area_retained_logged = false;
    }
    char leaf[40], path[96];
    ksnprintf(leaf, sizeof(leaf), "accel-shadow-area-%04x-%04x.cfg", area_attempt.vendor, area_attempt.device);
    if (!system_settings_path(path, sizeof(path), "C:", leaf)) path[0] = 0;
    klog("[accel] savage shadow area attempt %s reason=%s pci=%04x:%04x marker=%s previous=%u error=%d us=%llu",
        clear ? "end" : "begin", why, area_attempt.vendor, area_attempt.device, path,
        previous && *previous ? 1u : 0u, err, hw_now(0) - start);
    return err;
}
/* END is owed only after a healthy fallback activation stops. */
static void area_fallback(struct vfs *vfs)
{
    (void)vfs;
    area_attempt.fallen = true;
    area_attempt.open = true;
    area_attempt.timeouts = engine.timeouts;
    engine.area_reason = "previous_attempt";
    klog("[accel] savage shadow area fallback shadow=auto reason=previous_attempt display3d=unchanged marker=retained waits=mmio retry=clean_session");
}
/* The area on the running engine: X's sequence with the option on, then the
 * owner's proof (area_qualify). With the DRI page programmed the DDX only
 * records the setting (ddx.c), as X applies it when the page goes. */
static int area_enable(struct savage2d *s)
{
    s->area_config = true;
    int (*pause)(void *) = s->pause; s->pause = 0;
    s->cpu_safe = false; s->submitted = true;
    int e = savage_ddx_shadow_config(s->ddx, true);
    if (e) { s->pause = pause; return fail(s, "upstream_shadow_area"); }
    if (wait_idle(s)) { s->pause = pause; return fault(s); }
    s->cpu_safe = true;
    e = s->shadow_requested ? 0 : area_qualify(s);
    s->pause = pause;
    return e;
}
/* -EBUSY stays fbdev_accel_exclusive's (a drawer held the claim). */
static int area_step(void *ctx) { int e = area_enable(ctx); return e == -EBUSY ? -EIO : e; }
static void area_attempt_run(struct vfs *vfs, bool published)
{
    struct savage2d *s = &engine;
    if (!area_attempt.pending) return;
    area_attempt.pending = false;
    if (area_attempt.fallen || s->area_refused || !s->area_eligible || !s->active || s->quarantined ||
        !s->ddx || !s->cpu_safe) return;
    bool previous = false;
    int marker = area_marker_io(vfs, false, &previous, "activation");
    if (!marker && previous) { area_fallback(vfs); return; }
    if (marker) {
        s->area_reason = "marker_unavailable";
        klog("[accel] savage shadow area off reason=marker_unavailable error=%d waits=mmio", marker);
        return;
    }
    /* The program and proof with the presenter and the drawing claim held:
     * fbdev already published this activation's ops (the kernel's worker),
     * and a CPU drawer's sync/cpu_ready must not run beside them. The host
     * harness path (init_with_io with a VFS) has not published them yet. */
    area_defer = true; area_deferred_count = 0;
    int e = !published ? area_step(s) : s->fb ? fbdev_accel_exclusive(s->fb, area_step, s) : -EBUSY;
    area_defer = false;
    for (unsigned i = 0; i < area_deferred_count; i++) klog("%s", area_deferred[i]);
    if (e == -EBUSY) {
        s->area_config = false; s->area_reason = "busy";
        klog("[accel] savage shadow area off reason=busy waits=mmio");
        (void)area_marker_io(vfs, true, 0, "busy");
        return;
    }
    if (e || s->quarantined) {
        area_retained_logged = true;
        klog("[accel] savage shadow area fault reason=%s area=%u marker=retained next=shadow_auto",
            s->reason ? s->reason : "engine_fault", s->area_on ? 1u : 0u);
        return;
    }
    if (!s->area_on && !s->shadow_requested) (void)area_marker_io(vfs, true, 0, "unused");
}
/* The area's clean close: stopped (the engine no longer runs it) or the
 * shutdown settle. 0, or -EBUSY when the attempt store is busy. */
static int area_attempt_end(struct vfs *vfs, bool stopped, const char *why)
{
    if (!area_attempt.open) return 0;
    if (engine.quarantined || engine.timeouts != area_attempt.timeouts) {
        if (!area_retained_logged)
            klog("[accel] savage shadow area fault reason=%s area=%u marker=retained next=shadow_auto",
                engine.reason ? engine.reason : "engine_fault", engine.area_on ? 1u : 0u);
        area_retained_logged = true;
        return 0;
    }
    if (stopped && engine.active) return 0;
    int e = area_marker_io(vfs, true, 0, why);
    return e == -EBUSY ? -EBUSY : 0;
}
int savage2d_attempt_retire(struct vfs *vfs)
{
    (void)area_attempt_end(vfs, true, "stop");
    /* fx-q3exit round 2: never blocks 2D either (a leftover END is read by
     * the next game client's BEGIN as its own fallback). */
    if (savage3d_attempt_owed) (void)savage3d_attempt_owed(vfs, false);
    return 0;
}
int savage2d_attempt_settle(struct vfs *vfs, bool shutdown)
{
    if (shutdown) {
        bool open = area_attempt.open;
        int e = area_attempt_end(vfs, false, "shutdown");
        if (open && !area_attempt.open && engine.active && engine.area_config) area_attempt.settled = true;
        /* fx-q3exit round 2: the 3D owner's owed ENDs before the first flush. */
        int owed = savage3d_attempt_owed ? savage3d_attempt_owed(vfs, true) : 0;
        return e ? e : owed;
    }
    /* A refused shutdown: the area still runs; its attempt begins again. */
    if (!area_attempt.settled) return 0;
    if (!engine.active || engine.quarantined || !engine.area_config || area_attempt.fallen) {
        area_attempt.settled = false;
        return 0;
    }
    bool previous = false;
    int e = area_marker_io(vfs, false, &previous, "resumed");
    if (e == -EBUSY) return -EBUSY;
    area_attempt.settled = false;
    return 0;
}

void savage2d_quarantine(const char *reason)
{
    if (!engine.quarantined && engine.touched)
        (void)savage_ddx_cursor_quiesce(engine.ddx);
    engine.quarantined = true; engine.active = false; engine.reason = reason;
    hw_fault(0);
    decline(reason);
}
/* fx-accellost. The 3D owner used to set the quarantine flags itself: the
 * cursor stayed enabled at its last position (T23 74f361b1: a frozen copy
 * while the software pointer moved) and no 2D quarantine was recorded.
 * With the presenter held this is fault() (cursor hidden, 2D registers left
 * as found, leases released). Without it no CRTC index/data pair may race
 * the desktop's cursor writes: like the Mach64 owner, close the engine now
 * (idle re-proved once) and owe the hide and release (owed_fault). */
void savage2d_render3d_fault(struct savage2d *s, bool locked)
{
    if (s->quarantined) return;
    s->reason = "render3d_fault"; s->render3d_fault = true;
    if (s == &engine) recover_pending = true;
    if (locked) { (void)fault(s); return; }
    s->quarantined = true; s->active = false; s->cpu_safe = false;
    s->timeouts++; s->fallbacks++; s->fault_owed = true;
    runtime_fault(s);
}
/* Windows 98 re-initialises the display engine at every mode set and keeps
 * the DIB engine for a driver that cannot start. A 3D fault is not a 2D
 * driver failure: only that cause, never a 2D drawing/idle fault, earns one
 * new production activation (marker, reset, BCI self-test), twice a boot. */
bool savage2d_recoverable(const char *trigger, const char **why)
{
    *why = 0;
    if (!engine.quarantined) return false;
    if (display_reset_rearm && !strncmp(trigger,"mode_change",sizeof("mode_change")) && !attempt_blocked) return true;
    *why = !engine.render3d_fault ? "engine_fault" : engine.lockup_confirmed ? "lockup" :
        attempt_blocked ? "attempt_blocked" :
        recoveries >= SAVAGE_RECOVERIES ? "budget" : 0;
    return !*why;
}
/* A new successful activation (active, strict idle checked by the caller)
 * must follow the fault; an old active bit alone is no reset proof. */
uint32_t savage2d_recovery_epoch(const struct savage2d *s)
{ return s==&engine ? recoveries : 0; }
int savage2d_recover(const char **why)
{
    /* The stop resolved any owed hide and proved idle; never re-arm without. */
    bool ge = ge_contained(&engine);
    *why = engine.fault_owed || (!engine.cpu_safe && !ge) || engine.event_pending ? "unproven_idle" : 0;
    if (*why) return -EIO;
    if (display_reset_rearm) {
        /* A new firmware mode supersedes all pre-reset saved registers. */
        display_reset_rearm=false;  
        recover_pending=false; engine.quarantined=false; engine.reason=0;
        engine.render3d_fault=engine.render3d_hang=engine.lockup_confirmed=false;
        engine.final_idle_checked=false;
        *why="display_reset";
        return 0;
    }
    fault_record(); /* never after the new activation's summary */
    recoveries++; recover_pending = false;
    summary_state.recovery_pending=true;
    summary_state.recovery_us=summary_state.fault_us;
    engine.quarantined = false; engine.active = false; engine.reason = 0;
    engine.final_idle_checked = false;
    *why = "render3d_fault";
    return 0;
}
/* fx-q3lease: the mode provider's permanent DDX storage is taken at driver
 * start, while large page runs are still available (platform.c). Fixtures of
 * the 2D owner alone do not link the provider. */
extern int savage_display_reserve(void) __attribute__((weak));
const struct accel_ops *savage2d_init(const struct fb_device *d, struct vfs *vfs)
{
    if (savage_display_reserve) (void)savage_display_reserve();
    const struct savage_io io = {0, hw_read, hw_write, hw_now, hw_delay,
        hw_drain, hw_fault, hw_read8, hw_write8, hw_port_read, hw_port_write, hw_read16, hw_write16, NULL, hw_write_bci};
    engine.bciwc.map = hw_bciwc_map; engine.bciwc.write = hw_write_bci_wc;   /* fx-bciwc */
    engine.bciwc.release = hw_bciwc_release;
    return init_with_io(d, vfs, &io);
}

/* Qualified reset access is a CPU lease, distinct from GPU target memory.
 * The presenter excludes every caller; fbdev excluded preparation/native
 * consumers and the BIOS broker stopped its worker before lending ports.
 * Revoking a register alias here proves CPU access stopped, not GPU idle. */

/* The engine is strictly idle before target-memory quarantine is handed
 * back to its own driver. Ordinary release never clears quarantine. */

int savage2d_display_reset(const struct fb_device *d)
{
    if (!d || display_resets>=2 || !engine.ddx || !registers) return -EOPNOTSUPP;
    display_resets++;activated=false;
    int e=reset_engine(&engine);
    if (!e) { engine.event_pending=false;e=wait_idle(&engine); }
    if (!e) e=stop_engine_as(&engine,false); /* fx-modeset: the reset keeps its LeaveVT */
    if (!e) { display_reset_rearm=true;recover_pending=false; }
    else { engine.quarantined=true;engine.cpu_safe=false; }
    relinquish_access();return e;
}

/* Hardware diagnostic uses the same upstream provider as production. */
int savage2d_sweep_model(struct savage2d *s,const struct savage_io *io,const struct fb_device *d,
    bool super,uint8_t *scratch,uint32_t offset,uint64_t until,savage_sweep_line line,
    savage_sweep_checkpoint checkpoint,void *ctx,struct savage_sweep_result *out)
{
    if (!out || !s || !io || !io->now_us || !d || !scratch || !d->pitch || offset%d->pitch ||
        offset/d->pitch>4093 || offset>UINT32_MAX-32) return -EINVAL;
    *out=(struct savage_sweep_result){.first=-1,.restored=true};
    if (io->now_us(io->ctx)>=until || (checkpoint && checkpoint(ctx))) return out->error=-ETIMEDOUT;
    int e=savage2d_start(s,io,d,super,NULL,0);
    if (e) return out->error=e;
    unsigned first=offset/d->pitch,rows=first+2;
    e=savage_ddx_set_rows(s->ddx,rows);s->rows=rows;
    uint8_t saved[32];memcpy(saved,scratch,sizeof(saved));
    if (!e && (io->now_us(io->ctx)>=until || (checkpoint && checkpoint(ctx))))e=-ETIMEDOUT;
    if (!e) { out->tried=1;struct fb_rect r={0,(int32_t)first,4,1};e=fill_rect(s,&r,0x55aa55aa); }
    if (!e) {
        unsigned bytes=d->bpp/8;
        bool equal=true;for(unsigned i=0;i<4*bytes;i++) if (scratch[i]!=(uint8_t)(0x55aa55aa>>(8*(i%bytes)))) equal=false;
        if (!equal) e=-EIO;
        else out->passed=out->completed=1;
    }
    if (s->cpu_safe) { memcpy(scratch,saved,sizeof(saved));io->drain(io->ctx); }
    int stopped=stop_engine_as(s,false);out->restored=!stopped; /* fx-modeset round 2: a diagnostic keeps its LeaveVT */
    if (!e) e=stopped;
    if (e==-ETIMEDOUT) out->timeouts++;
    if (out->passed) out->first=0;
    if (line) line(ctx,e ? "Savage DDX diagnostic failed" : "Savage DDX diagnostic passed");
    out->error=e;return e;
}
static bool sweep_idle_proof(int handle,gen_t generation)
{ (void)handle; (void)generation; return true; } /* called only after model restored */
static bool sweep_sync_cancel(void *ctx)
{ return hw_now(0)>=*(uint64_t *)ctx; }
static void sweep_sync_pause(void *ctx)
{ (void)ctx; task_sleep_ms(1); }
static int sweep_checkpoint(void *ctx)
{
    /* Both sinks received the page line through klog. Do not issue commands
     * when either durability path is unavailable or has lost evidence. */
    struct bootlog_stats log; bootlog_snapshot(&log);
    if (!blackbox_available()) return -ENODEV;
    int raw=blackbox_checkpoint();
    if (raw) return raw;
    if (!log.active || log.error || log.dropped) return log.error ? log.error : -EIO;
    return bootlog_sync(sweep_sync_cancel,sweep_sync_pause,ctx);
}
struct sweep_sink { savage_sweep_line line; void *ctx; uint64_t until; };
static void sweep_sink_line(void *ctx,const char *line)
{
    struct sweep_sink *sink=ctx;
    sink->line(sink->ctx,line);
}
static int sweep_sink_checkpoint(void *ctx)
{ return sweep_checkpoint(&((struct sweep_sink *)ctx)->until); }
int savage2d_hardware_sweep(uint64_t deadline_ms, savage_sweep_line line, void *ctx,
    struct savage_sweep_result *out)
{
    *out=(struct savage_sweep_result){.first=-1,.restored=true};
    if (!(bootinfo_get()->flags&CBI_F_HW_CHECK)) return out->error=-EPERM;
    const struct fb_device *d=fbdev_get(); const struct pci_func *gpu=0;
    if (eligibility(d,&gpu)) return out->error=-ENODEV;
    enum savage_chip chip=savage2d_chip(gpu->device);
    /* This configuration sweep diagnoses the qualified T23/Savage4 recipes.
     * Other families use DM9's generic native-versus-software check. */
    if (chip != SAVAGE_4 && chip != SAVAGE_SUPER) return out->error=-EOPNOTSUPP;
    uint32_t vram=bootinfo_get()->display.tag==CBI_DISPLAY_TAG ? bootinfo_get()->display.vram_bytes : 0;
    if (d->size>UINT32_MAX-(PAGE_SIZE-1u)) return out->error=-ENOSPC;
    uint32_t offset=PAGE_ALIGN_UP(d->size); /* tile and mapping alignment */
    if (d->pitch>8192 || vram>32*1024*1024u || offset>vram || SAVAGE_SWEEP_BYTES>vram-offset ||
        d->phys>UINT32_MAX-offset-SAVAGE_SWEEP_BYTES || !safe_extent(d->phys+offset,SAVAGE_SWEEP_BYTES))
        return out->error=-ENOSPC;
    int claims[3]={-1,-1,-1}; gen_t generations[3]={0};
    uint32_t base=gpu->bar[0]&~15u;
    claims[0]=registry_claim(RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END,"savage-check-vga",false);
    if (claims[0]>=0) claims[1]=registry_claim(RES_MMIO,base,base+SAVAGE_MMIO_BYTES,"savage-check",false);
    if (claims[1]>=0) claims[2]=registry_claim(RES_MMIO,d->phys+offset,d->phys+offset+SAVAGE_SWEEP_BYTES,"savage-check-vram",false);
    int e=0; bool safe=true;
    for (unsigned i=0;i<3;i++) if (claims[i]>=0) {
        generations[i]=registry_get(claims[i])->generation;
        if (registry_activate(claims[i],generations[i])) { e=-EIO; out->restored=false; }
    } else e=-EBUSY;
    uint8_t *scratch=0;
    if (!e) {
        if (!mmio_window) mmio_window=vmm_reserve_mmio(SAVAGE_MMIO_BYTES);
        if (!scratch_window) scratch_window=vmm_reserve_mmio(SAVAGE_SWEEP_BYTES);
        registers=mmio_window ? vmm_replace_mmio(mmio_window,SAVAGE_MMIO_BYTES,base,SAVAGE_MMIO_BYTES) : 0;
        scratch=scratch_window ? vmm_replace_mmio(scratch_window,SAVAGE_SWEEP_BYTES,d->phys+offset,SAVAGE_SWEEP_BYTES) : 0;
        if (!registers || !scratch) e=-ENOMEM;
    }
    if (!e) {
        const struct savage_io io={0,hw_read,hw_write,hw_now,hw_delay,hw_drain,0,
            hw_read8,hw_write8,hw_port_read,hw_port_write,hw_read16,hw_write16,NULL,hw_write_bci};
        /* lowmem2: the sweep's engine record (about 34 KiB) is a NORMAL
         * page run for the duration of this hardware check, not image .bss
         * inside the 16 MiB boot map. */
        struct savage2d *test=kpages_alloc(sizeof(*test));
        if (!test) e=-ENOMEM;
        else {
            uint64_t now=deadline_after_ms(0);
            uint64_t limit=hw_now(0)+(deadline_ms>now ? deadline_ms-now : 0)*1000u;
            /* The model's line context belongs to the caller, while persistence
             * needs the absolute independent-clock deadline. */
            struct sweep_sink sink={line,ctx,limit};
            e=savage2d_sweep_model(test,&io,d,gpu->device!=0x8a22,scratch,offset,limit,
                sweep_sink_line,sweep_sink_checkpoint,&sink,out);
            safe=out->restored;
            kpages_free(test,sizeof(*test));
        }
    }
    if (safe) {
        if (scratch) vmm_revoke_mmio(scratch,SAVAGE_SWEEP_BYTES);
        volatile uint8_t *window=registers;   /* fx-hangdiag2: as register_idle */
        hw_bciwc_unmap(); engine.bciwc.mapped=false;
        registers=0; register_base=0;
        __asm__ volatile("" ::: "memory");
        if (window) vmm_revoke_mmio((void *)window,SAVAGE_MMIO_BYTES);
    }
    for (unsigned i=0;i<3;i++) if (claims[i]>=0) {
        if (!safe) registry_quarantine(claims[i],generations[i]);
        else {
            int released=registry_quiesce(claims[i],generations[i],sweep_idle_proof);
            if (!released) released=registry_release(claims[i],generations[i]);
            if (released) {
                registry_quarantine(claims[i],generations[i]); out->restored=false;
                if (!e) e=released;
            }
        }
    }
    if (!safe) {
        engine.quarantined=true; engine.active=false; engine.reason="check_writer_unsafe";
    }
    out->error=e; return e;
}

/* fx-hangdiag: the engine's state for a lockup report (core/hangdiag.c),
 * from the NMI or a stalled timer interrupt: no lock, wait or allocation.
 * The retained values first; live adds one read of the status word (MM48C60
 * on Savage4/SuperSavage, Linux v6.1 savage_bci_wait_fifo_s4 reads
 * SAVAGE_ALT_STATUS_WORD0) and of the event word (MM48C64,
 * savage_bci_wait_event_reg) through the existing mapping, the way Linux
 * savage reads them. Returns the length, 0 without an engine. */
static int hang_report(char *out, size_t cap, bool live)
{
    struct savage2d *s = &engine;
    if (!cap || (!s->active && !s->quarantined && !s->submitted)) return 0;
    if (!live)
        return ksnprintf(out, cap, "driver=savage active=%u quarantined=%u cpu_safe=%u event_pending=%u tag=%04x status=%08x raw=%08x event=%08x reason=%s fifo_used=%u drm=%u/%llu/%llu r3d_hang=%u timeouts=%llu",
            s->active, s->quarantined, s->cpu_safe, s->event_pending, s->event_tag, s->status, s->last_raw,
            s->event_status, s->reason ? s->reason : "-", s->fifo_used_last, s->drm_count,
            (unsigned long long)s->drm_done, (unsigned long long)s->drm_tail, s->render3d_hang,
            (unsigned long long)s->timeouts);
    volatile uint8_t *r = registers;
    if (!r || !s->status_reg) return ksnprintf(out, cap, "driver=savage mmio=unmapped");
    uint32_t status = *(volatile uint32_t *)(r + s->status_reg);
    uint32_t event = *(volatile uint32_t *)(r + savage_family_event_reg(s->chip));
    return ksnprintf(out, cap, "driver=savage status_reg=%05x status=%08x fifo_used=%u event=%08x idle=%u",
        s->status_reg, status, status & s->fifo_mask, event,
        status != UINT32_MAX && s->idle_mask && (status & s->idle_mask) == s->idle_value);
}
/* fx-kmod K2 (KM3, KM10.5, section 11): SAVAGE.CKM's exit returns the kernel MMIO windows the
 * 2D owner reserved once per load: the register and cursor windows of start(), the write-combined
 * off-screen alias, and the two windows of the self-test sweep. The settled stop revoked every
 * alias and released the claims (register_idle, release_access); an unsettled stop keeps the
 * binding QUARANTINED and never reaches exit, and the guard keeps the windows then. */
void savage2d_module_release(void)
{
    if (registers || cursor_mapping || offscreen_alias || bciwc_alias || reg_claim >= 0 || cursor_claim >= 0 ||
        port_claim >= 0 || offscreen_claim >= 0 || cob_claim >= 0) return;
    if (bciwc_window) vmm_release_mmio(bciwc_window, BCI_WC_WINDOW_BYTES);   /* fx-bciwc */
    bciwc_window = 0;
    hw_bciwc_release(0);   /* fx-bciwc round 2 (review F6): the device MTRR pair goes with the device */
    if (register_window) vmm_release_mmio(register_window, SAVAGE_MMIO_BYTES);
    if (cursor_window) vmm_release_mmio(cursor_window, PAGE_SIZE);
    if (mmio_window) vmm_release_mmio(mmio_window, SAVAGE_MMIO_BYTES);
    if (scratch_window) vmm_release_mmio(scratch_window, SAVAGE_SWEEP_BYTES);
    if (offscreen_window) vmm_release_mmio(offscreen_window, offscreen_capacity);
    register_window = cursor_window = mmio_window = scratch_window = offscreen_window = 0;
    offscreen_capacity = 0;
}
