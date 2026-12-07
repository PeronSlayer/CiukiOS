/* Register transport also used by the host engine model.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SAVAGE2D_H
#define CIUKI_SAVAGE2D_H
#include <ciuki/accel.h>
#include "ddx.h"
#include "../drm/submitq.h"
/* Private source compatibility for the frozen legacy snapshot. */
#define CIUKI_ACCEL_DRIVER_SAVAGE CIUKI_ACCEL_DRIVER_LEGACY_NATIVE
const struct accel_ops *savage2d_init(const struct fb_device *, struct vfs *);
void savage2d_record(void);
struct ciuki_accel_info;
void savage2d_snapshot(struct ciuki_accel_info *);
struct pci_func;
#define SAVAGE_MMIO_BYTES 0x80000u
#define SAVAGE_BCI 0x10000u
#define SAVAGE_STATUS 0x48c60u
#define SAVAGE_EVENT_STATUS 0x48c64u
#define SAVAGE_EARLY_STATUS 0x48c00u
#define SAVAGE_EARLY_MMIO 0x1000000u
#define SAVAGE_COB_BYTES 0x20000u
#define SAVAGE_DRM_RING 64u
enum savage_chip {
    SAVAGE_UNKNOWN, SAVAGE_3D, SAVAGE_MX, SAVAGE_4, SAVAGE_PRO,
    SAVAGE_TWISTER, SAVAGE_DDR, SAVAGE_SUPER, SAVAGE_2000
};
enum savage_chip savage2d_chip(uint16_t device);
unsigned savage2d_framebuffer_bar(const struct pci_func *);
struct savage_io {
    void *ctx;
    uint32_t (*read32)(void *, uint32_t);
    void (*write32)(void *, uint32_t, uint32_t);
    uint64_t (*now_us)(void *);
    int (*delay_us)(void *, uint32_t);
    void (*drain)(void *);
    void (*fault)(void *);
    /* Optional MMIO VGA alias diagnostic, never the operational transport. */
    uint8_t (*read8)(void *, uint32_t);
    void (*write8)(void *, uint32_t, uint8_t);
    /* Byte VGA colour-range I/O only: 0x3c0 inclusive, 0x3e0 exclusive. */
    uint8_t (*read_port)(void *, uint16_t);
    void (*write_port)(void *, uint16_t, uint8_t);
    /* RE046-B section 7: 2D readback supports halfword bus cycles only. */
    uint16_t (*read16)(void *, uint32_t);
    void (*write16)(void *, uint32_t, uint16_t);
    /* fx-q3cpu round 7, optional: one word of the status shadow (the
     * frame-buffer area through the cursor page's UC alias, or the DRI
     * page) as the DDX's 2D waits read it; NULL: a plain volatile load.
     * The host model sets it to give the read its bus time. */
    uint32_t (*read_status)(void *, const volatile uint32_t *);
    /* Optional bulk PIO: same ascending volatile BCI writes as write32,
     * only inside FIFO credit already proved by the owner. */
    void (*write_bci)(void *, const uint32_t *, unsigned);
};
/* fx-bciwc: the word-order qualification's target, a linear 32-bit row the
 * caller owns exclusively: `width` pixels at VRAM offset `base` with the
 * destination descriptor `bd` (the Mesa clear's explicit PBD), and how the
 * CPU reads pixel x of it back once the engine is idle. */
struct savage_bciwc_target {
    uint32_t base, bd, width;
    uint32_t (*read)(void *ctx, uint32_t x);
    void *ctx;
};
struct savage2d {
    struct savage_ddx *ddx;
    _Alignas(8) uint8_t ddx_storage[32768];
    struct savage_io io;
    struct accel_ops ops;
    uint32_t width, height, descriptor, offset, cursor_offset;
    uint8_t *cursor;
    uint32_t idle_mask, idle_value, status;
    uint32_t event_before, event_status;
    uint16_t event_tag;
    const char *reason;
    uint64_t operations, idle_waits, fallbacks, timeouts;
    uint64_t marked;   /* fx-deskmotion2: copies returned before the engine finished (copy_mark) */
    bool mark_pending;   /* fx-deskmotion2: a marked copy may still run (owner.c settle_marked) */
    uint64_t reset_us, poll_us;
    /* fx-modeset round 2 (F4): the next attach (engine_ddx.c) runs upstream
     * EnterVT's SavageGEReset before the 2D engine set-up. */
    bool attach_reset;
    /* f2-92: engine-only rows [offscreen_first, rows) beyond the visible
     * height (rows == height without an offscreen lease), service counters
     * and the display service's slice hook. */
    uint32_t rows, offscreen_first;
    uint32_t scanout_row;   /* fx-deskaccel round 3: the page shown (0: the visible frame) */
    uint32_t flip_reported; /* fx-hlblack: the page whose display-start record was written */
    uint64_t writes, write_words, pauses, fifo_waits;
    uint64_t fifo_wait_us,fifo_used_sum,fifo_samples;
    unsigned fifo_used_last,fifo_used_max,drm_high_water;
    int (*pause)(void *);
    void *pause_arg;
    /* Write self-test: 0 untested, 1 passed, -1 failed (writes and offscreen
     * rows unavailable; fills and copies unaffected). */
    const struct fb_device *fb;
    int write_state;
    /* fx-anim3d round 5: rows of the off-screen area, from its first row,
     * the next savage2d_cache_transfer(take) leaves to the 2D cache (the
     * desktop's 3D client takes only the rows after them, as X.Org's
     * savage driver gives EXA the memory below the DRI buffers); consumed
     * by that call. 0: the 3D owner takes every off-screen row. */
    uint32_t cache_keep_rows;
    bool offscreen_ok;
    bool active, quarantined, cpu_safe, touched, supersavage, cursor_loaded, status_logged;
    /* submitted includes BCI register setup, before drawing is enabled. */
    bool mmio_saved, status_ready, submitted, final_idle_checked;
    bool event_pending;
    /* Private retained Mesa PIO completion ring. Tickets survive batches;
     * tags are reconciled with 2D's hardware baseline at each idle entry. */
    /* fx-hlperf: queued_us, the time the batch was queued (the [3d] gpu
     * estimate's proof starts there, owner.c gpu_ring_read). */
    struct { uint16_t tag; uint64_t ticket, deadline, queued_us; } drm_ring[SAVAGE_DRM_RING];
    unsigned drm_head, drm_count;
    uint16_t drm_observed;
    uint64_t drm_tail, drm_done;
    /* Older MMIO/shadow observations never retire a ticket or renew its bound. */
    uint64_t drm_stale_events;
    /* fx-q3cpu round 4: words queued by savage2d_drm_queue_more, which a
     * later fence covers (counter only, for records and tests). */
    uint64_t drm_unfenced;
    /* fx-agpport Part B: the last ticket whose batch writes the visible
     * scanout (the presentation's queued front->scanout copy; Mesa 7.11.2
     * savageioctl.c:440-474 queues SAVAGE_CMD_SWAP in the command stream).
     * While it is not proven complete (drm_visible > drm_done) a hang's
     * target includes the scanout: render3d_hang never claims the
     * offscreen-only proof for such a ring. The 3D owner sets it to
     * drm_tail+1 before it queues the copy. */
    uint64_t drm_visible;
    /* fx-q3submit (docs/validation/fx-q3submit.md): the words of the Mesa
     * stream the engine had no room for (../drm/submitq.h), in submission
     * order, while a runtime client with one frame in flight (drm_overlap)
     * owns the ring and the 3D owner gave the queue its storage
     * (savage2d_drm_defer_attach). The submission returns instead of
     * sleeping for FIFO credit; the words follow without a wait at every
     * later entry of the transport (queue, poll, savage2d_drm_drain) and
     * with the old bounded waits where the caller needs them in the engine
     * (a full queue, savage2d_drm_wait for a ticket still here,
     * savage2d_drm_finish). drm_tail counts every ticket issued, also for
     * a fence still in this queue (the queue's fences hold the newest
     * tickets). A hang or an engine restart drops the queue: its tickets
     * never complete, like the ring's after a reset.
     * Counters: nonblocking hand-overs that wrote words and their words,
     * blocking ones (back-pressure: a full queue, a wait, a finish),
     * entries that found the engine idle and empty while words waited
     * (dry: the engine ran out of work, of defer_checks status reads), and
     * submissions that returned with words left here. */
    struct drm_submitq defer;
    bool defer_blocked;
    uint64_t defer_blocked_since;
    uint64_t defer_drains, defer_drained_words, defer_backpressure, defer_dry, defer_checks, defer_returns;
    /* fx-q3cpu3: the cost of BCI stores where they are written (owner.c
     * store_sample): the direct feed, the deferred queue's hand-overs that
     * do not wait, and those that wait; exact_reads / exact_blocked:
     * MM48C60 credit reads of the feed that does not wait, and those that
     * found no room for a burst. The 3D owner prints and clears them every
     * second. */
#define SAVAGE_STORE_DIRECT 0u
#define SAVAGE_STORE_QUEUE 1u
#define SAVAGE_STORE_QUEUE_WAIT 2u
    struct savage_store_stats { uint64_t words, us, max_us; uint32_t bursts, slow, stalled; } store[3];
    uint64_t exact_reads, exact_blocked;
    /* fx-bciwc (owner.c savage2d_bciwc_qualify, docs/validation/fx-bciwc.md):
     * state 0 = not decided this boot, 1 = the WC path is on (the
     * qualification passed on this machine), -1 = uncached for the boot
     * (reason). mapped: the WC alias is live (it goes with the register
     * mapping at a stop and comes back at the next activation); testing:
     * the qualification's own WC bursts. method/line_words: the mapping and
     * the CPU's WC buffer line. bursts/mismatches/control_bursts: the last
     * qualification's WC bursts, their wrong pixels, and the uncached
     * control bursts before them. wc_words/uc_words: BCI words of the feed
     * by path, cleared by the 3D owner every second ([3d] store). */
    struct savage_bciwc {
        /* The transport, set by the production init (hw_bciwc_map,
         * hw_write_bci_wc) or a host model; NULL: no write-combining path.
         * map: on = a second, write-combining mapping of the BCI window
         * beside the uncached registers; returns the method (BCI_WC_PAT,
         * BCI_WC_MTRR), 0 when the machine has none, or a negative error,
         * and the words of one WC buffer line; off = that mapping revoked.
         * write: the same ascending words as io.write_bci; the whole buffer
         * lines go through the WC mapping, each drained by its fence before
         * the next store, the rest through the uncached one; returns the
         * words that went write-combined. No word is left in a WC buffer
         * when it returns. Both take io.ctx. */
        int (*map)(void *, bool on, unsigned *line_words);
        unsigned (*write)(void *, const uint32_t *, unsigned);
        /* fx-bciwc round 2 (review F6): give back what map(on) took beyond
         * the page tables (the one device MTRR pair of the MTRR method),
         * once the path is refused for the boot. NULL: nothing to give. */
        void (*release)(void *);
        int state;
        bool mapped, testing;
        int method;
        unsigned line_words;
        const char *reason;
        uint32_t bursts, mismatches, control_bursts;
        uint64_t test_us, test_words;
        uint64_t wc_words, uc_words;
        /* fx-bciwc round 2: cpu = CPUID.1:EAX of the machine (the PAT
         * erratum decision, review F2), set by map(on); wc_total = words
         * sent write-combined this boot (never cleared); fault = the
         * runtime reason that switched a qualified machine to uncached
         * (review F3: a hang or fault with WC words this boot), the 3D
         * owner keeps the durable attempt for it; nmi_in_line = NMIs taken
         * between the first store and the fence of a WC line this boot
         * (review F4, hw_write_bci_wc). */
        uint32_t cpu;
        uint64_t wc_total;
        const char *fault;
        uint32_t nmi_in_line;
        /* fx-q3fps4: the fence that ends every WC line, set by map(on):
         * true = SFENCE (CPUID SSE), false = a locked add (bci_wc.h). */
        bool sfence;
    } bciwc;
    /* fx-agpport Part B switch (display3d.cfg present_overlap=1), set by the
     * 3D owner per Mesa client. Off: the ring deadlines of before Part B
     * (a batch inherits the oldest pending batch's deadline, no renewal on
     * progress), as the presentation drains the ring every frame. */
    bool drm_overlap;
    /* fx-savage16: GPU busy estimate from the reads the owner already makes
     * (no extra register access). gpu_busy_us adds only time the engine is
     * proven to hold work: from the queueing of a fully written Mesa batch
     * to the last read that still saw queued words or a pending event,
     * a FIFO credit wait with no batch outstanding, and a synchronous
     * completion wait up to its last busy read. A queue read showing no
     * word ends the proof. fx-hlperf: queueing a batch proves only that
     * batch, from its queueing; a read that finds a batch pending proves the
     * engine busy since the previous proof only when that batch was already
     * queued then (in-order engine), else from its own queueing (trial
     * upd12t: no read ever closed the proof while each frame queued before
     * its next read, busy_us = window_us at 13-31 frames/s although the CPU
     * waited 0.1 ms a second for the GPU). gpu_pending_us runs from the first queued batch
     * to the read that proved the ring complete (busy plus observation
     * latency). GPU work done while the CPU still writes a batch onto an
     * idle ring overlaps CPU work and is attributed to neither. */
    uint64_t gpu_busy_us, gpu_pending_us;
    uint64_t gpu_proof_since, gpu_proof_seen, gpu_pending_since;
    bool gpu_proof_open, gpu_pending_open;
    /* Never set by normal 2D activation. Only a completed guarded offscreen
     * 3D qualification may enable this shared-owner transport. */
    bool render3d_qualified;
    /* fx-accellost: quarantine imposed by the shared 3D owner, and its
     * cursor hide/resource release still owed to a presenter-held entry. */
    bool render3d_fault, fault_owed;
    /* fx-t26 (lead decision 2026-11-06): a 3D command whose completion was
     * never proven (render3d_hang), whether the CR66 reset that followed
     * proved the engine idle again (render3d_reset), the busy status that
     * timed out and the reset's error. Cleared by the next activation. */
    bool render3d_hang, render3d_reset;
    bool hang_shadow;
    uint32_t hang_status;
    int hang_reset_error;
    /* The hang reset uses upstream SavageGEReset (CR66 bit 1).
     * raw: before reset, after reset (two retained samples), final idle read. */
    bool reset3d_done;
    int reset3d_error;
    uint8_t reset_cr66_before, reset_cr66_after;
    const char *reset3d_step;
    uint32_t reset_raw[4];
    /* Set by the 3D owner around one job: gives back the MMIO registers the
     * job borrowed once the reset proved idle, before fault() hands the
     * MMIO enable (CR40) back to the firmware value. Presenter held. */
    int (*render3d_restore)(void *);
    void *render3d_restore_ctx;
    /* fx-t26 lead decision: the VRAM byte range [first, end) every target
     * of the running 3D job lies in (0/0: unknown), and whether a hang whose
     * resets both failed is proven to have targeted only offscreen 3D
     * memory, never the scanout or the cursor page; lockup_confirmed: the
     * stop's second reset failed too (lockup fallback, 2D off for the boot). */
    uint32_t render3d_first, render3d_end;
    bool hang_offscreen, lockup_confirmed;
    /* fx-t29: the last raw MM48C60 read, kept even while quarantined (the
     * retained status above is the fault's value), and whether a CR66 reset
     * after a 3D hang that could not prove the whole engine idle still met
     * X.Org SavageGEReset's success test for the Savage4 family:
     * (MM48C60 & 0081ffff) == 00800000, graphics engine idle and command
     * FIFO empty. Only the 3D unit is then unproven; the 2D engine may be
     * re-initialised and must pass its own idle check and BCI self-test. */
    uint32_t last_raw;
    bool ge_idle;
    /* fx-t29 review: the hung job's target range, kept after the job has
     * withdrawn render3d_first/end, so a later mode can re-check it. */
    uint32_t hang_first, hang_end;
    /* fx-t29: the last 3D command stream (savage2d_render3d_stream), for the
     * 3D owner's evidence records. Words/commands actually submitted, status
     * reads, the longest gap between two consecutive status reads (a CPU
     * stall shows up here, an engine that stops draining does not), the last
     * raw status and the stage that ended it (feed, fence, complete, done). */
    struct savage_stream_record {
        const char *stage;
        unsigned words, total, commands, reads;
        unsigned yields; /* fx-t30 review F2: presenter yields inside the window's waits */
        uint32_t last_status, event_expected, event_actual;
        uint64_t us, max_gap_us, last_read_us;
        bool closed; /* the window closed at a command boundary */
        int error;
    } stream;
    /* fx-t30 review F2: a runtime 3D job's yield (fbdev_render3d_yield:
     * presenter released, drawing claim and accel_inflight kept), called in
     * SLICE_US slices once a window's untimed wait has passed WAIT_US, so a
     * slow or hung 3D unit never spins the single CPU for the 3D bound.
     * Null for qualification (its engine windows do not yield). */
    void (*stream_yield)(void *);
    void *stream_yield_arg;
    /* fx-q3disp: a runtime 3D job's sleep (fbdev_render3d_sleep: presenter
     * released, the task sleeps one scheduler tick, claim and accel_inflight
     * kept). Set with stream_yield by the Mesa/render3d runtime job only.
     * While it is set, an untimed wait for GPU backpressure (FIFO/COB
     * credit, a ring event, the final idle) sleeps instead of polling the
     * status register every POLL_US: the queued work keeps the engine busy
     * meanwhile, and the single CPU goes to the game, desktop and audio
     * (Linux Documentation/timers/delay_sleep_functions.rst: sleep, not
     * udelay, for waits of milliseconds). Returns 0 when it slept. */
    int (*stream_sleep)(void *);
    void *stream_sleep_arg;
    /* fx-gq3: a runtime 3D job's notice (fbdev_render3d_notice: presenter
     * released, drawing claim and accel_inflight kept, the line logged, the
     * task sleeps flush_ms in scheduler ticks so the log writers (netlog,
     * the boot log) run, presenter retaken). Set and cleared with
     * stream_sleep. Used before the CR66 reset of a hung 3D engine and when
     * a ring event is late, so a reset that never returns still leaves its
     * cause in the trial log. late/hang: notices given. */
    void (*stream_notice)(void *, const char *, unsigned);
    void *stream_notice_arg;
    uint64_t late_notices, hang_notices;
    /* fx-q3disp counters: sleeps by wait kind and their wall time. */
    uint64_t fifo_sleeps, fence_sleeps, idle_sleeps, sleep_us;
    /* fx-savageagp: GPU feed measured from the status word (owner.c
     * feed_observe), runtime 3D waits only. feed_busy/queued/idle: reads
     * with an engine busy, with entries queued but every engine idle, and
     * idle and empty (WaitIdleEmpty4). fed_sleeps: sleeps after which the
     * engine still held work (proven fed throughout: only this CPU adds
     * words); starved_sleeps/starve_sleep_us: sleeps after which it was
     * idle and empty, and their length (an upper bound of the idle time the
     * sleep caused). drain_peak_wpms/drain_prev_wpms: the fastest drain
     * (entries per ms over at least half a tick) in this and the previous
     * one-second window; sleep_tick_us: the measured sleep length.
     * feed_raw/feed_raw_since: the last status word and when it last
     * changed; last_consumed_us: the last read that proved consumption;
     * frozen_stops: hangs declared with the status word frozen. agp_heap:
     * the 3D owner's client has its AGP texture heap bound. */
    uint64_t feed_busy, feed_queued, feed_idle;
    uint64_t fed_sleeps, starved_sleeps, starve_sleep_us;
    uint32_t drain_peak_wpms, drain_prev_wpms, sleep_tick_us, feed_raw;
    uint64_t drain_window_start, feed_raw_since, last_consumed_us, frozen_stops;
    bool agp_heap;
    enum savage_chip chip;
    uint32_t status_reg, fifo_mask, cob_offset, saved_cob;
    /* fx-savagecob: BCI entries the COB adds to the 32 on-chip ones (Linux
     * cob_size; 0 without a COB and on Savage2000, whose count is COB-only
     * qwords), and the videoRambytes the upstream layout used (0: the
     * firmware total). */
    uint32_t cob_entries, vram_bytes;
    /* fx-q3vbe: what the video BIOS left in the VGA enable, I/O address
     * select, extension keys, pipe selector and BCI status controls before
     * this activation. Every stop gives it back before a firmware call. */
    bool ports_saved;
    /* fx-q3cpu round 5 (lead decision 2026-11-21 23:40 item 5): the DRI
     * shadow status page. xf86-video-savage 2.3.9 savage_dri.c 649-686
     * enables ShadowStatus for direct rendering with one 4096-byte
     * DRM_CONSISTENT page, whose bus address SavageInitialize2DEngine
     * writes to MM48C0C with bit 0 (savage_accel.c 173-182); the chip then
     * writes status word 0 (the FIFO used count, at the 48C10 threshold
     * crossings) and word 1 (the event tag) into it, and the Linux savage
     * DRM's waits read it instead of the MMIO status registers
     * (savage_bci.c 53-79 savage_bci_wait_fifo_shadow, 134-155
     * savage_bci_wait_event_shadow, 858-878 savage_do_init_bci). shadow:
     * the page (1024 words, never freed while the boot lasts), shadow_phys
     * its bus address; shadow_requested: the 2D programs (attach, a later
     * restart) enable it; shadow_on: the last enable passed the CiukiOS
     * qualification (an event tag reached the page) and the DRM waits read
     * it; shadow_hi/lo: bciThresholdHi/Lo (savage_driver.c 1938-1939).
     * Counters: shadow_reads (page reads by the DRM waits), mmio_reads
     * (status/event register reads of the same waits and idle proofs),
     * shadow_waits (FIFO credit waits answered from the page). */
    volatile uint32_t *shadow;
    uint32_t shadow_phys, shadow_hi, shadow_lo;
    bool shadow_requested, shadow_on;
    const char *shadow_reason;
    uint64_t shadow_reads, mmio_reads, shadow_waits, shadow_qualified, shadow_refused;
    /* fx-q3cpu round 7 (lead decision 2026-11-22 04:38 item 1): display3d.cfg
     * shadow=1 is X's Option "ShadowStatus" "on" (savage_driver.c 1363-1371)
     * in full: without DRI, SavageInitShadowStatus (3192-3219) puts the
     * status area in the last 32 bytes of the cursor area (the chip writes
     * its own memory: no bus mastering) and the 2D waits become
     * ShadowWaitQueue/ShadowWait (455-475, 429-452). area_config: the
     * switch, set by the activation for an eligible engine; area_on: the
     * area is programmed and passed the CiukiOS qualification (as the
     * page: a tag within SHADOW_LATENCY_US); area_refused: refused for the
     * boot (upstream's off program ran). ddx_status: the shadow the DDX's
     * waits read during the current owner entry (NULL: the registers),
     * ddx_deadline its bound. Counters: entries run on the shadow, the
     * shadow words they read, the event tags their ShadowWaits emitted,
     * and the DDX's MM48C60 reads (its register waits). drm_open: 3D words
     * queued without a fence since the last fence or idle proof
     * (savage2d_drm_queue_more), so a 2D ShadowWait (WAIT 2D only) cannot
     * vouch for them.
     * fx-q3cpu round 8 (lead decision 2026-11-22 08:21 item 2):
     * area_eligible: shadow=1 and an eligible engine at this activation
     * (init_with_io); area_config is then set only by the area's own durable
     * attempt, after the 2D activation (owner.c area_attempt_run). */
    bool area_eligible;
    bool area_config, area_on, area_refused, drm_open;
    uint32_t area_phys;
    const char *area_reason;
    volatile uint32_t *ddx_status;
    uint64_t ddx_deadline;
    uint64_t area_qualified, ddx_shadow_ops, ddx_shadow_reads, ddx_tags, ddx_status_reads;
};
/* fx-q3cpu round 7: the frame-buffer status area of X's non-DRI
 * ShadowStatus, savage_driver.c 3201-3206: CursorKByte*1024 + 4096 - 32,
 * i.e. the last 32 bytes of the owner's 4 KiB cursor page. */
#define SAVAGE_SHADOW_AREA_OFFSET (4096u - 32u)
/* Whether shadow=1 can program the area on this engine: NULL, or the
 * reason it cannot ("chip", "no_cob", "no_cursor"). Before the start. */
const char *savage2d_area_eligible(const struct savage2d *, enum savage_chip, uint32_t cob_offset,
                                   const uint8_t *cursor, uint32_t cursor_offset);
/* fx-q3cpu round 5: the DRI screen's shadow status enable (savage_dri.c
 * 649-686, then SavageInitialize2DEngine as savage_driver.c 3483-3486
 * reruns it when the shadow setting changes). page: 4096 bytes of
 * coherent RAM the chip may write by bus mastering, phys its bus address
 * (page aligned, below 4 GiB). Caller holds the presenter 3D section with
 * the engine idle (cpu_safe). 0: done, s->shadow_on says whether the
 * DRM waits now read the page (s->shadow_reason why not); an error only
 * when the engine itself faulted. */
int savage2d_shadow_enable(struct savage2d *, volatile uint32_t *page, uint32_t phys);
/* fx-q3cpu round 6: upstream's off program for the rest of the boot (the
 * reason is recorded and kept in shadow_reason), after draining queued 2D
 * work; -EBUSY while 3D work or an event is outstanding. Presenter 3D
 * section held. 0 also when no page is programmed. */
int savage2d_shadow_disable(struct savage2d *, const char *reason);
/* Idle presenter/drawing exclusion is required for a cache transfer. */
int savage2d_cache_transfer(void *, bool);
/* Strict status predicates of upstream WaitIdleEmpty3D/4/2K. The retained
 * PIO owner needs a nonblocking CPU-access proof; no alternative manual
 * signature, mask learning or status-bit relaxation is permitted. */
static inline bool savage2d_status_idle(struct savage2d *s,uint32_t value)
{
    if(s->chip==SAVAGE_2000){s->idle_mask=0x009fffffu;s->idle_value=0;}
    else if(s->chip==SAVAGE_3D || s->chip==SAVAGE_MX){s->idle_mask=0x0008ffffu;s->idle_value=0x00080000u;}
    else {s->idle_mask=0x00e1ffffu;s->idle_value=0x00e00000u;}
    if(value==UINT32_MAX){s->reason="dead_mmio";return false;}
    return (value&s->idle_mask)==s->idle_value;
}

bool savage2d_supported(const struct pci_func *);
/* f2-92: engine-only rows [first, end) for a mode, VRAM size and cursor
 * page offset (0: none); false when nothing fits. */
bool savage2d_offscreen_span(const struct fb_device *, uint32_t vram, uint32_t cursor_offset,
                             uint32_t *first, uint32_t *end);
/* No register/file access: decide before scheduling marker persistence. */
bool savage2d_eligible(const struct fb_device *);
/* Part-B marker export boundary: BEGIN preserves eligibility
 * and grants one durable activation only after keyed commit + close. END
 * clears that pinned key only after fresh BEGIN; failure annotates it without
 * truncation. Retained diagnostic markers grant neither permission. All three
 * run in worker context outside presenter/device-work locks. */
struct vfs;
int savage2d_attempt_begin(struct vfs *);
int savage2d_attempt_end(struct vfs *);
int savage2d_attempt_failed(struct vfs *);
/* fx-q3cpu round 8: the shadow=1 status area's durable attempt (key
 * "shadow-area", owner.c area_attempt_run). attempt_retire (before the next
 * BEGIN, the engine stopped) and attempt_settle (power settle before the
 * first flush; shutdown=false when the shutdown was refused) end it when no
 * quarantine happened since its BEGIN, and keep it otherwise, so the area's
 * next BEGIN falls back. Worker/power context, no presenter. retire always
 * returns 0: the area's attempt never blocks 2D (a leftover is the area's
 * own fallback); settle returns 0, or -EBUSY to be called again. */
int savage2d_attempt_retire(struct vfs *);
int savage2d_attempt_settle(struct vfs *, bool shutdown);
int savage2d_check_begin(struct vfs *, bool *retained_marker);
void savage2d_quarantine(const char *reason);
/* fx-accellost: the shared 3D owner's quarantine of this engine; locked
 * means the caller holds the presenter (an entered render3d job). */
void savage2d_render3d_fault(struct savage2d *, bool locked);
/* Display-driver recovery hooks (display_driver.h), presenter held. */
bool savage2d_recoverable(const char *trigger, const char **why);
uint32_t savage2d_recovery_epoch(const struct savage2d *);
int savage2d_recover(const char **why);
int savage2d_display_reset(const struct fb_device *);
/* fx-selftest2: display_driver.evidence (cursor read-back, stop resets). */
struct display_driver_evidence;
void savage2d_evidence(struct display_driver_evidence *, bool read_cursor);
/* f1-97: the activation decision (false before it exists); the reason is the
 * quarantine token, "none" when accelerated. f2-92: used is true once the
 * engine has executed a drawing request of a presenter (not the self-test). */
bool savage2d_summary(bool *accelerated, bool *used, const char **reason);
void savage2d_summary_safe_mode(void);
/* Final idle proof once; return a rejecting guard only for an unsafe writer. */
const struct accel_ops *savage2d_fallback_ops(void);
int savage2d_start(struct savage2d *, const struct savage_io *, const struct fb_device *,
                   bool supersavage, uint8_t *cursor, uint32_t cursor_offset);
/* Internal packet transport, caller holds presenter then engine ownership.
 * Uses this exact 2D owner/status/quarantine; creates no mapping or reset. */
int savage2d_render3d_packet(struct savage2d *, const uint32_t *, unsigned);
int savage2d_drm_stream(struct savage2d *,const uint32_t *,unsigned,unsigned *);
/* Later windows retain a preceding masked clear's write mask. The caller
 * keeps the drawing claim across the completed-window presenter yield. */
int savage2d_drm_continue(struct savage2d *,const uint32_t *,unsigned,unsigned *);
int savage2d_drm_queue(struct savage2d *,const uint32_t *,unsigned,unsigned *,bool);
/* fx-q3cpu round 4: the same without a fence or ring slot (a Mesa command
 * buffer continued by a later call of the same control, as Linux's faked
 * DMA flushes reach the BCI with no event between them). */
int savage2d_drm_queue_more(struct savage2d *,const uint32_t *,unsigned,unsigned *,bool);
int savage2d_drm_validate(const uint32_t *,unsigned);
int savage2d_drm_validate_chip(const struct savage2d *,const uint32_t *,unsigned);
int savage2d_drm_wait(struct savage2d *,uint64_t);
int savage2d_drm_poll(struct savage2d *);
int savage2d_drm_finish(struct savage2d *);
/* fx-q3submit: the deferred queue's storage (`words` 32-bit entries; the
 * caller keeps it allocated until it detaches with NULL/0). New storage is
 * refused -EBUSY while words wait; detaching drops them (the client's end:
 * after its idle proof none are left). Without storage every submission
 * waits for its own FIFO credit as before. */
int savage2d_drm_defer_attach(struct savage2d *,uint32_t *storage,uint32_t words,uint32_t chunk_words,unsigned chunks);
/* fx-q3net2: with chunks (chunk_words each, at the end of the storage; at
 * most half of it) the verifier writes its faked-DMA words into the chunk
 * savage2d_drm_defer_buffer returns, and a batch the FIFO has no room for
 * is lent to the queue instead of copied (submitq.h drm_submitq_lend). The
 * chunk returned is valid until the next submission or poll returns; NULL
 * when `storage` is not the attached queue's. */
uint32_t *savage2d_drm_defer_buffer(struct savage2d *,const uint32_t *storage);
/* fx-savage16: closes the proven/pending GPU intervals at `now` for a
 * per-second record; open intervals continue from there. */
void savage2d_gpu_split(struct savage2d *,uint64_t now);
int savage2d_drm_restore(struct savage2d *,uint32_t,const uint32_t [4]);
int savage2d_render3d_batch(struct savage2d *, const uint32_t *, unsigned);
/* fx-t29: one bounded window of a validated triangle stream. Whole commands
 * only: the 20 ms window is checked at command boundaries, a started command
 * and the closing WAIT+EVENT fence are always written completely (each with
 * its own bounded FIFO wait, as Linux savage_bci_wait_fifo_s4 bounds every
 * wait), then completion is proven. Returns 0 with *consumed words completed
 * (< n when the window closed at a boundary: the engine is idle, the caller
 * may continue in a new window); an error only for an unproven completion
 * (render3d_hang) or a refused/invalid request. */
int savage2d_render3d_stream(struct savage2d *, const uint32_t *, unsigned, unsigned *consumed);
/* fx-bciwc (owner.c; docs/validation/fx-bciwc.md): the word-order
 * qualification of the write-combining BCI path, once a boot, inside the 3D
 * owner's presenter section with 3D qualified and nothing in flight. 0 with
 * bciwc.state decided (1 on, -1 off and bciwc.reason), -EBUSY with nothing
 * decided, or the engine's fault after a burst that did not complete
 * (contained by the stream's hang path; the caller withdraws 3D).
 * savage2d_bciwc_switch: the boot option, -1 "bciwc=0" (uncached), 1
 * "bciwc=1" (qualify again over a retained attempt marker), else 0. */
int savage2d_bciwc_qualify(struct savage2d *, const struct savage_bciwc_target *);
int savage2d_bciwc_switch(void);
/* A disjoint driver-owned 128 KiB VRAM COB: required on early chips and
 * Savage2000, the upstream default on Savage4-class parts (fx-savagecob).
 * Zero means none. No register access on invalid family/geometry/reservation. */
int savage2d_start_chip(struct savage2d *, const struct savage_io *, const struct fb_device *,
    enum savage_chip, uint8_t *cursor, uint32_t cursor_offset, uint32_t cob_offset);
bool savage2d_cob_span(const struct fb_device *, uint32_t vram, uint32_t *offset);
#define SAVAGE_SWEEP_BYTES (256u * 1024u)
struct savage_sweep_result {
    unsigned tried, passed, skipped, timeouts, completed;
    int first, error;
    bool restored;
};
typedef void (*savage_sweep_line)(void *, const char *);
typedef int (*savage_sweep_checkpoint)(void *);
int savage2d_sweep_model(struct savage2d *, const struct savage_io *, const struct fb_device *,
    bool supersavage, uint8_t *scratch, uint32_t offset, uint64_t deadline_us,
    savage_sweep_line, savage_sweep_checkpoint, void *, struct savage_sweep_result *);
int savage2d_hardware_sweep(uint64_t deadline_ms, savage_sweep_line, void *, struct savage_sweep_result *);
/* fx-t29: the 3D-only containment after a 3D hang. The CR66 reset met X.Org
 * SavageGEReset's loop-exit test (graphics engine idle, FIFO empty) but not
 * the whole-engine idle; the hung job was proven to target offscreen 3D
 * memory only. Shared by the 2D driver and the 3D owner (one predicate). */
static inline bool savage2d_render3d_contained(const struct savage2d *s)
{
    return s->quarantined && s->render3d_hang && !s->render3d_reset && s->ge_idle &&
        s->hang_offscreen && !s->event_pending && !s->cpu_safe;
}
#endif
