/* Independently implemented from register references in docs/design/savage-2d.md
 * and docs/validation/fx-savagereset.md. Firmware programs scanout timings;
 * qualified recovery protects output and resets the engines before VBE.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/abi.h>
#include <ciuki/swdib.h>
#include <ciuki/mm.h>
#include <ciuki/mtrr.h>
#include <ciuki/registry.h>
#include <ciuki/vga_ports.h>
#include "savage2d.h"
#include <ciuki/display_driver.h>
#include <ciuki/task.h>
#include <ciuki/timing.h>
#include <ciuki/registry_value.h>
#include <ciuki/bootlog.h>
#include <ciuki/blackbox.h>
#include "../../../fs/vfs.h"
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
/* X.Org caps the addressable video memory at 2048 lines
 * (savage_accel.c:271-272, cyMemory) and the scissor at 2047
 * (savage_xaa.c:319-320); offscreen rows stay below that. */
#define OFFSCREEN_ROWS_MAX 2048u
static unsigned selected_config;
static bool initializing, probing;
static struct savage2d engine; /* the production instance (defined below) */
extern void savage3d_boot_diagnostic(struct savage2d *, const struct fb_device *) __attribute__((weak));
extern void savage3d_bind_vfs(struct vfs *) __attribute__((weak));
extern int savage3d_owner_stop(struct savage2d *) __attribute__((weak));
static bool recover_pending;
static unsigned recoveries;
/* fx-t29: the next activation re-initialises an engine whose 3D unit only
 * was left unproven by a 3D hang (ge_contained); consumed by that attempt. */
static bool recover_ge;
static bool display_reset_rearm;
static unsigned display_resets;
/* fx-selftest2: bounded stop resets this boot and the last one's result. */
static unsigned stop_resets;
static int stop_reset_error;
/* fx-accellost: this activation completed; only its runtime faults earn the
 * stop's bounded reset (an activation's unsafe guard keeps refusing). */
static bool activated;
#define SAVAGE_RECOVERIES 2u
/* fx-accellost: firmware register values carried over a recovery. */
static struct firmware_values {
    bool valid; uint32_t bci, gbd[2], c10, c0c;
    uint8_t r31, r50, r45, r55, vga, misc, r38, r39, sr08, sr26;
} firmware;
static void init_record(const char *, uint32_t, unsigned, uint32_t, uint32_t);
static void init_failure_readback(struct savage2d *);
static void relinquish_access(void);
static void runtime_fault(struct savage2d *);
static bool lockup_fallback(const struct savage2d *);
static bool raw_observed(const struct savage2d *);
static void note_used(void);
static int verify_write(void *);
static uint8_t port_cr_read(struct savage2d *s, uint8_t index)
{
    s->io.write_port(s->io.ctx, 0x3d4, index);
    return s->io.read_port(s->io.ctx, 0x3d5);
}
static void port_cr_write(struct savage2d *s, uint8_t index, uint8_t value)
{
    s->io.write_port(s->io.ctx, 0x3d4, index);
    s->io.write_port(s->io.ctx, 0x3d5, value);
}
static uint8_t init_cr_write(struct savage2d *s, uint8_t index, uint8_t value)
{
    port_cr_write(s, index, value);
    uint8_t check = port_cr_read(s, index);
    init_record("cr", index, 8, value, check);
    return check;
}
static uint8_t init_port_write(struct savage2d *s, uint16_t port, uint16_t read_port, uint8_t value)
{
    s->io.write_port(s->io.ctx, port, value);
    uint8_t check = s->io.read_port(s->io.ctx, read_port);
    init_record("port", port, 8, value, check);
    return check;
}
static uint8_t init_seq_write(struct savage2d *s, uint8_t index, uint8_t value)
{
    s->io.write_port(s->io.ctx, 0x3c4, index);
    s->io.write_port(s->io.ctx, 0x3c5, value);
    uint8_t check = s->io.read_port(s->io.ctx, 0x3c5);
    init_record("sr", index, 8, value, check);
    return check;
}
static uint32_t read_2d(struct savage2d *s, uint32_t reg)
{
    uint32_t lo = s->io.read16(s->io.ctx, reg);
    return lo | ((uint32_t)s->io.read16(s->io.ctx, reg + 2) << 16);
}
static uint32_t init_write(struct savage2d *s, uint32_t reg, uint32_t value, bool bank_2d)
{
    s->io.write32(s->io.ctx, reg, value);
    uint32_t check = bank_2d ? read_2d(s, reg) : s->io.read32(s->io.ctx, reg);
    init_record("mmio", reg, 32, value, check);
    return check;
}
static void init_mix(struct savage2d *s, uint32_t reg, uint16_t value)
{
    s->io.write16(s->io.ctx, reg, value);
    init_record("mmio", reg, 16, value, s->io.read16(s->io.ctx, reg));
}
static void restore_mmio(struct savage2d *s)
{
    if (!s->mmio_saved) return;
    /* This is the final VGA access, including when the MMIO alias is dead.
     * Restore only our bit, never overwrite another CR40 field. */
    uint8_t value = port_cr_read(s, 0x40);
    uint8_t restored = (value & ~1u) | (s->saved40 & 1u);
    if (initializing) init_cr_write(s, 0x40, restored);
    else port_cr_write(s, 0x40, restored);
    s->mmio_saved = false;
}
/* fx-q3vbe (T23 712f000a: the first INT 10h 4F02 after an activation spun
 * at C000:01BF for its whole 2 s budget). Give the video BIOS back the VGA
 * enable, I/O address select, extension keys and pipe selector it left, as
 * supersavage_mode.c locks() and savage2d_hardware_sweep do. After
 * restore_mmio: its CR40 write still needs the keys. Only a driver that
 * still holds its VGA port lease (never a quarantined one) writes them. */
static void restore_ports(struct savage2d *s)
{
    if (!s->ports_saved) return;
    if (s->supersavage) { s->io.write_port(s->io.ctx, 0x3c4, 0x26); s->io.write_port(s->io.ctx, 0x3c5, s->saved_sr26); }
    s->io.write_port(s->io.ctx, 0x3c4, 0x08); s->io.write_port(s->io.ctx, 0x3c5, s->saved_sr08);
    port_cr_write(s, 0x39, s->saved39); port_cr_write(s, 0x38, s->saved38);
    s->io.write_port(s->io.ctx, 0x3c2, s->saved_misc); s->io.write_port(s->io.ctx, 0x3c3, s->saved_vga);
    s->ports_saved = false;
}
static uint32_t xy(uint32_t x, uint32_t y) { return (y << 16) | x; }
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
struct bci_budget { uint64_t start, last, max_gap, deadline, yield_after; unsigned reads; bool untimed; };
/* Untimed waits: past WAIT_US of the window, yield every SLICE_US. */
static void stream_yield_slice(struct savage2d *s, const struct bci_budget *budget, uint64_t now, uint64_t *last)
{
    if (!budget || !budget->untimed || !s->stream_yield || now < budget->yield_after || now - *last < SLICE_US) return;
    s->stream.yields++;
    s->stream_yield(s->stream_yield_arg);
    *last = s->io.now_us(s->io.ctx);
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
    int result = -EIO;
    bool last_idle = false;
    for (unsigned i = 0; i < polls; i++) {
        bool final = false;
        /* No pacing before the first read of a new idle check. Reset has
         * already settled; only consecutive busy reads need the interval. */
        if (i) {
            uint64_t now = s->io.now_us(s->io.ctx), elapsed = now - start;
            /* A stream wait is bounded by its window's shared deadline. */
            bool over = untimed ? now >= budget->deadline : elapsed >= bound;
            if (over && !untimed) break;
            final = over; /* paced, then one last read */
            if (sliced && now - slice >= SLICE_US) {
                /* The engine runs on; the next read follows the usual pacing. */
                s->pauses++;
                (void)s->pause(s->pause_arg);
                slice = s->io.now_us(s->io.ctx);
            }
            stream_yield_slice(s, budget, now, &yielded);
            uint32_t delay = interval;
            uint64_t left = untimed ? deadline_left(budget, now) : bound - elapsed;
            if (!final && delay > left) delay = (uint32_t)left;
            if (s->io.delay_us(s->io.ctx, delay)) { s->reason = "delay_failed"; break; }
        }
        if (!budget_read(s,budget)) break;
        uint32_t status = s->io.read32(s->io.ctx, s->status_reg);
        s->last_raw = status;
        uint64_t elapsed = s->io.now_us(s->io.ctx) - start;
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
            s->event_status = s->io.read32(s->io.ctx, SAVAGE_EVENT_STATUS);
            /* One owner, one outstanding event. BIOS zero, another tag and
             * dead MMIO are never proof that this packet has executed. */
            complete = s->event_status != UINT32_MAX &&
                (uint16_t)s->event_status == s->event_tag;
            if (s->event_status == UINT32_MAX) { s->reason = "dead_event_mmio"; break; }
        }
        if (idle && complete) {
            s->event_pending = false;
            result = 0; break;
        }
        if (status == UINT32_MAX || (s->reason && !strncmp(s->reason, "status_contradiction", sizeof("status_contradiction"))) ||
            (!untimed && elapsed >= bound) || final) break;
    }
    s->poll_us += s->io.now_us(s->io.ctx) - start;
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
        /* Cursor is not an engine writer; hide it without touching scanout.
         * Never reset/re-enable or release an engine with unproven idle. */
        if (s->touched) {
            if (initializing) init_cr_write(s, 0x45, s->saved45 & ~1u);
            else port_cr_write(s, 0x45, s->saved45 & ~1u);
        }
        restore_mmio(s);
        if (s->io.fault) s->io.fault(s->io.ctx);
        /* f2-92: a drawing request's failure flips the indicator; the
         * records are emitted after the presenter lock is released. */
        if (!initializing && !probing) runtime_fault(s);
    }
    s->fallbacks++;
    return -EIO;
}
static int fail(struct savage2d *s, const char *reason)
{ s->reason = reason; return fault(s); }

/* VGA port reset remains usable when the command engine is busy. It does
 * not depend on any engine MMIO read or on the experimental descriptor. */
static int reset_engine(struct savage2d *s)
{
    uint8_t cr66 = port_cr_read(s, 0x66) & 0xbbu;
    if (!(cr66 & 1u)) { s->reason="engine_disabled"; return -ENODEV; }
    uint64_t start=s->io.now_us(s->io.ctx);
    port_cr_write(s,0x66,cr66|2u);
    int delay=s->io.delay_us(s->io.ctx,10000);
    uint8_t asserted=port_cr_read(s,0x66);
    init_record("cr",0x66,8,cr66|2u,asserted);
    /* Deassert even after a failed delay; never change CR66.0. */
    port_cr_write(s,0x66,cr66&~2u);
    int settled=s->io.delay_us(s->io.ctx,10000);
    uint8_t cleared=port_cr_read(s,0x66);
    init_record("cr",0x66,8,cr66&~2u,cleared);
    s->reset_us+=s->io.now_us(s->io.ctx)-start;
    if (delay || settled) { s->reason="delay_failed"; return -EIO; }
    if ((asserted&0xbbu)!=((cr66|2u)&0xbbu) || (cleared&0xbbu)!=((cr66&~2u)&0xbbu)) {
        s->reason="reset_readback_failed"; return -EIO;
    }
    return 0;
}

/* fx-t30 review H1: the 3D engine reset. RE046-B p. 89 and p. 133: CR66
 * bit 1 (and MM8504 bit 15) is the software reset of the 2D graphics
 * engine only. The 3D engine software reset is CR3F bit 3 (p. 77), and
 * CR3F takes effect only while CR6F bit 0 is set (p. 93: "set only if CR3F
 * is to be programmed, and immediately cleared to 0 after programming
 * CR3F"); CR6F also carries SGRAM timing bits, so it is read, bit 0 set,
 * and the value restored with bit 0 clear. Linux savagefb savage_init_hw
 * (savagefb_driver.c 1902-1913) pulses CR3F bit 3 on this chip, 10 ms
 * set and 10 ms clear, right after its CR66 pulse. img29's 07c00000 after
 * a CR66 pulse (bit 21 clear) is a command parser still waiting for the
 * rest of a half-sent triangle, which a 2D reset does not clear. CR3F is
 * unlocked by CR38=48h and CR6F by CR39=A0h, both written at activation;
 * a readback that does not show the bit says so (reset3d_readback). */
static uint32_t status_raw(struct savage2d *s)
{
    uint32_t raw = s->io.read32(s->io.ctx, s->status_reg);
    (void)s->io.delay_us(s->io.ctx, POLL_US); /* keeps the next read paced */
    return raw;
}
static int reset_engine3d(struct savage2d *s)
{
    /* Review (RE046-B p. 76, p. 93): CR6F is written only after A5h in
     * CR39; the activation's A0h opens CR40-CRFF but not CR6F. A5h still
     * matches 101xxxxx (CR40-CRFF stay open; supersavage_mode.c uses it on
     * this chip); CR39 is restored afterwards. */
    uint8_t cr39 = port_cr_read(s, 0x39);
    s->reset3d_done = true; s->reset3d_cr39 = cr39; s->reset3d_step = "none";
    for (unsigned i = 0; i < 4; i++) s->reset3d_bytes[i] = 0;
    port_cr_write(s, 0x39, 0xa5);
    uint8_t cr6f = port_cr_read(s, 0x6f), cr3f = port_cr_read(s, 0x3f);
    s->reset3d_cr6f = cr6f; s->reset3d_cr3f = cr3f;
    int e = 0;
    /* Bits 0 (memory interface), 1, 2, 4, 5 of CR3F are other resets; a
     * read-modify-write would pulse them too. Never do that. */
    if (cr3f & 0x37u) { s->reset3d_step = "cr3f_other_resets"; e = -EBUSY; }
    else {
        uint64_t start = s->io.now_us(s->io.ctx);
        port_cr_write(s, 0x6f, cr6f | 1u);
        uint8_t gated = port_cr_read(s, 0x6f);
        port_cr_write(s, 0x3f, cr3f | 8u);
        int delay = s->io.delay_us(s->io.ctx, 10000);
        uint8_t asserted = port_cr_read(s, 0x3f);
        init_record("cr", 0x3f, 8, cr3f | 8u, asserted);
        port_cr_write(s, 0x3f, cr3f & ~8u);
        /* p. 93: CR6F bit 0 is cleared immediately after programming CR3F. */
        port_cr_write(s, 0x6f, cr6f & ~1u);
        int settled = s->io.delay_us(s->io.ctx, 10000);
        uint8_t cleared = port_cr_read(s, 0x3f);
        init_record("cr", 0x3f, 8, cr3f & ~8u, cleared);
        uint8_t restored = port_cr_read(s, 0x6f);
        init_record("cr", 0x6f, 8, cr6f & ~1u, restored);
        s->reset3d_bytes[0] = gated; s->reset3d_bytes[1] = asserted;
        s->reset3d_bytes[2] = cleared; s->reset3d_bytes[3] = restored;
        s->reset_us += s->io.now_us(s->io.ctx) - start;
        /* Only the CR3F readbacks decide; the CR6F bytes are diagnostics. */
        if (delay || settled) { s->reset3d_step = "delay"; e = -EIO; }
        else if (!(asserted & 8u)) { s->reset3d_step = "cr3f_assert"; e = -EIO; }
        else if (cleared & 8u) { s->reset3d_step = "cr3f_clear"; e = -EIO; }
    }
    port_cr_write(s, 0x39, cr39);
    s->reset3d_error = e;
    return e;
}

static int disable_bci(struct savage2d *s, uint32_t control)
{
    s->io.write32(s->io.ctx, BCI_CONTROL, control & 0x3ff0u);
    uint32_t check = s->io.read32(s->io.ctx, BCI_CONTROL);
    if (check == UINT32_MAX || (check & 0x0fu)) return fail(s, "bci_disable_failed");
    return 0;
}
static int queue_finish(struct savage2d *s);
static int queue_send(struct savage2d *s, const uint32_t *words, unsigned n);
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
    if (s->queue_pending && queue_finish(s)) return fault(s);
    s->io.drain(s->io.ctx);
    if (wait_idle(s)) return fault(s);
    return 0;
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
static int render3d_hang(struct savage2d *s)
{
    if (s->quarantined) return -EIO;
    s->render3d_hang = true; s->render3d_reset = false; s->ge_idle = false;
    /* The failing wait's own last read, not the retained completed status. */
    s->hang_status = s->last_raw ? s->last_raw : s->status;
    s->hang_first = s->render3d_first; s->hang_end = s->render3d_end;
    s->hang_offscreen = hang_target_offscreen(s);
    const char *why = s->reason ? s->reason : "idle_timeout";
    int e = -ENODEV;
    if (s->touched && s->io.read_port && s->io.write_port) {
        s->reason = 0;
        /* H2: the raw status at every step, for the next T23 log. */
        s->reset_raw[0] = s->hang_status; s->reset_raw[1] = s->reset_raw[2] = s->reset_raw[3] = 0;
        s->reset3d_done = false; s->reset3d_error = 0;
        e = reset_engine(s);
        if (!e) s->reset_raw[1] = status_raw(s);
        /* H1: the 2D pulse above does not stop the 3D unit; CR3F bit 3
         * does (savagefb's sequence). A reset that could not be applied
         * (readback) keeps the strict proof below as the only acceptance:
         * the 3D-only containment is not granted without it. */
        int e3d = e ? -ENODEV : reset_engine3d(s);
        if (!e) s->reset_raw[2] = status_raw(s);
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
    s->render3d_reset = !e;
    s->reason = why;
    s->render3d_fault = true;
    if (s == &engine) recover_pending = true;
    return fault(s);
}
static int send_bci_domain(struct savage2d *s, const uint32_t *words, unsigned n, uint32_t wait, bool render3d)
{
    if (n > BCI_FIFO_WORDS - (s->supersavage ? 2u : 0u)) return -EINVAL;
    if (sync_engine(s)) return -EIO;
    if (s->supersavage) {
        s->event_before = s->io.read32(s->io.ctx, SAVAGE_EVENT_STATUS);
        if (s->event_before == UINT32_MAX) return fail(s, "dead_event_mmio");
        s->event_tag = (uint16_t)(s->event_before + 1u);
        if (!s->event_tag) s->event_tag = 1;
        s->event_pending = true;
    }
    s->io.drain(s->io.ctx);
    s->cpu_safe = false;
    s->submitted = true;
    for (unsigned i = 0; i < n; i++) s->io.write32(s->io.ctx, SAVAGE_BCI + i * 4, words[i]);
    if (s->supersavage) {
        /* X.Org ShadowWait / DRM emit_event: wait for the selected engines before
         * publishing the parser tag. Poll the MMIO tag without shadow DMA.
         * Keep the burst consecutive and below the no-COB on-chip capacity. */
        s->io.write32(s->io.ctx, SAVAGE_BCI + n * 4, wait);
        s->io.write32(s->io.ctx, SAVAGE_BCI + (n + 1) * 4, BCI_EVENT | s->event_tag);
    }
    /* UC read flushes posted command writes before observing completion. */
    int err = wait_idle(s);
    if (s->supersavage && initializing)
        init_record("event", SAVAGE_EVENT_STATUS, 32, s->event_tag, s->event_status);
    if (err) return render3d ? render3d_hang(s) : fault(s);
    return 0;
}
static int send_bci(struct savage2d *s, const uint32_t *words, unsigned n)
{ return send_bci_domain(s,words,n,BCI_WAIT_2D,false); }
int savage2d_render3d_packet(struct savage2d *s, const uint32_t *words, unsigned n)
{
    if (!s || !words || !n || n>30) return -EINVAL;
    if (!s->active || s->quarantined) return -EIO;
    if (!s->render3d_qualified || s->chip!=SAVAGE_SUPER || s->cob_offset) return -EOPNOTSUPP;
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
    if (!s || !bitmap || !s->active || s->quarantined || !s->cpu_safe || s->event_pending ||
        s->chip!=SAVAGE_SUPER || s->cob_offset) return -EIO;
    const uint32_t words[]={0x960100d7u,mask,0x960400e2u,bitmap[0],bitmap[1],bitmap[2],bitmap[3]};
    int (*pause)(void *)=s->pause;s->pause=0;
    int e=send_bci_domain(s,words,ARRAY_SIZE(words),BCI_WAIT_2D|0x00010000u,true);
    s->pause=pause;return e;
}
static int submit(struct savage2d *s, const uint32_t *words, unsigned n)
{
    if (!s->active || s->quarantined) { s->fallbacks++; return -ENODEV; }
    int err = s->queueing ? queue_send(s, words, n) : send_bci(s, words, n);
    if (err) return err;
    s->operations++;
    if (s == &engine && !initializing && !probing) note_used();
    return 0;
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
 * (no command overflow buffer: X.Org sets bciThresholdHi = 32 then,
 * savage_driver.c:1941). X.Org's WaitQueue4 polls the same used count
 * (savage_driver.c:501-516); savagefb's savage4_waitfifo too. Same
 * deadline, pacing and slices as the completion wait. */
static bool fifo_busy; /* the last queue read showed used entries */
static unsigned fifo_free; /* entries known free since that read */
static int fifo_space(struct savage2d *s, unsigned need,struct bci_budget *budget)
{
    if (fifo_free >= need) return 0;
    uint64_t start = s->io.now_us(s->io.ctx), slice = start, yielded = start;
    bool sliced = s->pause && !initializing && !probing;
    const bool untimed = final_observation(budget);
    const uint32_t bound = wait_bound_us(budget);
    const unsigned polls = wait_bound_polls(budget);
    bool waited=false;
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
        /* Busy reads keep the completion wait's pacing. */
        if ((i || fifo_busy) && s->io.delay_us(s->io.ctx, POLL_US)) { s->reason = "delay_failed"; goto failed; }
        if (!budget_read(s,budget)) goto failed;
        uint32_t status = s->io.read32(s->io.ctx, s->status_reg);
        s->last_raw = status;
        if (status == UINT32_MAX) { s->reason = "dead_mmio"; goto failed; }
        uint32_t used = status & s->fifo_mask;
        s->fifo_used_last=used; s->fifo_used_sum+=used; s->fifo_samples++;
        if (used>s->fifo_used_max) s->fifo_used_max=used;
        fifo_busy = used != 0;
        fifo_free = used < BCI_FIFO_WORDS ? BCI_FIFO_WORDS - used : 0;
        if (fifo_free >= need) {
            if (waited) s->fifo_wait_us+=s->io.now_us(s->io.ctx)-start;
            return 0;
        }
        s->fifo_waits++;
        waited=true;
        if (final) break;
    }
    s->reason = "fifo_timeout";
failed:
    if (waited) s->fifo_wait_us+=s->io.now_us(s->io.ctx)-start;
    return -EIO;
}
/* Chunked BCI writes, each chunk from the window start like every packet
 * here (X.Org rewinds with BCI_RESET, savage_bci.h:48; the queue does not
 * decode the offset). */
static int fifo_send_budget(struct savage2d *s, const uint32_t *words, unsigned n,
                            struct bci_budget *budget)
{
    while (n) {
        /* As many entries as the last read proved free, at least one. */
        if (budget_expired(s,budget) || fifo_space(s,1,budget)) return -EIO;
        unsigned chunk = n < fifo_free ? n : fifo_free;
        if (chunk > FIFO_CHUNK) chunk = FIFO_CHUNK;
        for (unsigned i = 0; i < chunk; i++) s->io.write32(s->io.ctx, SAVAGE_BCI + i * 4, words[i]);
        fifo_free -= chunk; words += chunk; n -= chunk;
    }
    return 0;
}
static int fifo_send(struct savage2d *s,const uint32_t *words,unsigned n)
{ return fifo_send_budget(s,words,n,0); }
/* xf86-video-savage 2.3.9 savage_exa.c SavageSolid/SavageCopy:
 * WaitQueue + BCI_SEND, no idle wait in DoneSolid/DoneCopy. The retained
 * batch owns the engine until sync, including across FIFO wait slices. */
static int queue_send(struct savage2d *s, const uint32_t *words, unsigned n)
{
    if (!s->queue_pending) {
        if (sync_engine(s)) return -EIO;
        s->queue_free=0;
        s->queue_busy=false;
        s->io.drain(s->io.ctx);
    }
    s->queue_pending=true; s->cpu_safe=false; s->submitted=true;
    fifo_free=s->queue_free; fifo_busy=s->queue_busy;
    int e=fifo_send(s,words,n);
    s->queue_free=fifo_free;
    s->queue_busy=fifo_busy;
    fifo_free=0; fifo_busy=false;
    return e ? fault(s) : 0;
}
static int queue_finish(struct savage2d *s)
{
    s->queue_pending=false;
    if (s->supersavage) {
        /* 2.3.9 savage_driver.c ShadowWait: one nonzero tag after the
         * stream, never a tag per rectangle. MMIO instead of shadow DMA. */
        s->event_before=s->io.read32(s->io.ctx,SAVAGE_EVENT_STATUS);
        if (s->event_before==UINT32_MAX) { s->reason="dead_event_mmio"; return -EIO; }
        s->event_tag=(uint16_t)(s->event_before+1u);
        if (!s->event_tag) s->event_tag=1;
        s->event_pending=true;
        uint32_t fence[]={BCI_WAIT_2D,BCI_EVENT|s->event_tag};
        fifo_free=s->queue_free; fifo_busy=s->queue_busy;
        int e=fifo_send(s,fence,ARRAY_SIZE(fence));
        s->queue_busy=fifo_busy;
        fifo_free=0; fifo_busy=false; s->queue_free=0;
        if (e) return e;
    }
    if (s->queue_busy && s->io.delay_us(s->io.ctx,POLL_US)) { s->reason="delay_failed"; return -EIO; }
    s->queue_busy=false;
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
static unsigned mesa_packet_words(uint32_t h)
{
    if((h&0xff000000u)==0x96000000u) return 1+((h>>16)&255u);
    if((h&0xf8000000u)==0x80000000u) {
        unsigned stride=10;
        for(unsigned i=0;i<8;i++) stride-=(h>>i)&1u;
        unsigned n=(h>>16)&255u;
        return n ? 1+n*stride : 0;
    }
    if(h==0x4bcc8c00u) return 6; /* clear to explicit PBD */
    if((h&0xffff0000u)==0x98000000u || h==0x40000000u ||
       (h&0xfffcffffu)==0xc0000000u) return 1;
    return 0;
}
/* fx-q3swap: the swap is the X.Org EXA copy, one packet so a window close
 * or yield cannot separate its E2-E5 descriptors from the blit. */
static unsigned mesa_packet_size(const uint32_t *w,unsigned left)
{
    if(w[0]==0x960400e2u && left>=9 && w[5]==0x4bcc0900u) return 9;
    return mesa_packet_words(w[0]);
}
static int render3d_stream(struct savage2d *s,const uint32_t *words,unsigned n,unsigned *consumed,bool mesa,bool setup_mask)
{
    if (consumed) *consumed=0;
    /* Only validated triangle-list packets may enter this stream. Validate
     * every header/length before sync or the first MMIO write. */
    if (!s || !words || !n || n>(mesa ? 131072u : 256u*28u) || !consumed) return -EINVAL;
    unsigned triangles=0;
    for (unsigned at=0;at<n;) {
        unsigned size=mesa ? mesa_packet_size(words+at,n-at) : words[at]==0x800300c8u ? 22 : words[at]==0x80030008u ? 28 : 0;
        if (!size || size>n-at || (!mesa && ++triangles>256)) return -EINVAL;
        at+=size;
    }
    if (!s->active || s->quarantined) return -EIO;
    if (!s->render3d_qualified || s->chip!=SAVAGE_SUPER || s->cob_offset) return -EOPNOTSUPP;
    int (*pause)(void *)=s->pause; s->pause=0;
    int e=sync_engine(s);
    if (!e) {
        s->event_before=s->io.read32(s->io.ctx,SAVAGE_EVENT_STATUS);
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
            unsigned size=mesa ? mesa_packet_size(words+at,n-at) : words[at]==0x800300c8u ? 22 : 28;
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
{ return render3d_stream(s,p,n,done,false,false); }
int savage2d_drm_stream(struct savage2d *s,const uint32_t *p,unsigned n,unsigned *done)
{ return render3d_stream(s,p,n,done,true,true); }
int savage2d_drm_continue(struct savage2d *s,const uint32_t *p,unsigned n,unsigned *done)
{ return render3d_stream(s,p,n,done,true,false); }
/* The retained Mesa owner is the only writer of these tags. A tag proves
 * its ordered prefix (WAIT both engines precedes it), never later work.
 * Do not use Linux's BIOS-zero shortcut: a reset invalidates our tickets. */
int savage2d_drm_poll(struct savage2d *s)
{
    if (!s || !s->active || s->quarantined) return -EIO;
    if (!s->drm_count) return 0;
    uint32_t raw=s->io.read32(s->io.ctx,SAVAGE_EVENT_STATUS);
    s->event_status=raw;
    if (raw==UINT32_MAX) { s->reason="dead_event_mmio"; return render3d_hang(s); }
    uint16_t tag=(uint16_t)raw;
    if (tag!=s->drm_observed) {
        unsigned i;
        for (i=0;i<s->drm_count;i++)
            if (s->drm_ring[(s->drm_head+i)%SAVAGE_DRM_RING].tag==tag) break;
        if (!tag || i==s->drm_count) { s->reason="unexpected_event"; return render3d_hang(s); }
        unsigned at=(s->drm_head+i)%SAVAGE_DRM_RING;
        s->drm_done=s->drm_ring[at].ticket; s->drm_observed=tag;
        s->drm_head=(at+1)%SAVAGE_DRM_RING; s->drm_count-=i+1;
    }
    s->event_pending=s->drm_count!=0;
    /* Even an empty ring needs strict idle before CPU access/restoration. */
    if (s->drm_count && s->io.now_us(s->io.ctx)>=s->drm_ring[s->drm_head].deadline) {
        s->reason="event_timeout"; return render3d_hang(s);
    }
    return 0;
}
int savage2d_drm_wait(struct savage2d *s,uint64_t ticket)
{
    if (!s || !s->active || s->quarantined || ticket>s->drm_tail) return -EIO;
    if (ticket<=s->drm_done) return 0;
    uint64_t start=s->io.now_us(s->io.ctx),yielded=start;
    uint64_t deadline=s->drm_ring[s->drm_head].deadline;
    struct bci_budget budget={.untimed=true,.deadline=deadline,.yield_after=start+WAIT_US};
    int e=0;
    for (unsigned i=0;i<RENDER3D_POLLS;i++) {
        e=savage2d_drm_poll(s);
        if (e || s->drm_done>=ticket) break;
        uint64_t now=s->io.now_us(s->io.ctx);
        stream_yield_slice(s,&budget,now,&yielded);
        if (s->io.delay_us(s->io.ctx,POLL_US)) { s->reason="delay_failed"; e=render3d_hang(s); break; }
    }
    s->poll_us+=s->io.now_us(s->io.ctx)-start;
    if (!e && s->drm_done<ticket) { s->reason="render3d_poll_limit"; e=render3d_hang(s); }
    return e;
}
int savage2d_drm_finish(struct savage2d *s)
{
    int e=savage2d_drm_wait(s,s->drm_tail);
    if (e) return e;
    uint64_t start=s->io.now_us(s->io.ctx);
    struct bci_budget budget={.untimed=true,.deadline=start+RENDER3D_WAIT_US,.yield_after=start+WAIT_US};
    e=wait_idle_budget(s,&budget);
    return e ? render3d_hang(s) : 0;
}
int savage2d_drm_validate(const uint32_t *p,unsigned n)
{
    if (!p || !n || n>131072u) return -EINVAL;
    for (unsigned at=0;at<n;) {
        unsigned size=mesa_packet_size(p+at,n-at);
        /* Upstream logical tags must never enter this physical namespace. */
        if (!size || size>n-at || (p[at]&0xffff0000u)==BCI_EVENT) return -EINVAL;
        at+=size;
    }
    return 0;
}
int savage2d_drm_queue(struct savage2d *s,const uint32_t *p,unsigned n,unsigned *done,bool setup)
{
    if (done) *done=0;
    if (!s || !done) return -EINVAL;
    int valid=savage2d_drm_validate(p,n); if (valid) return valid;
    if (!s->active || s->quarantined) return -EIO;
    if (!s->render3d_qualified || s->chip!=SAVAGE_SUPER || s->cob_offset) return -EOPNOTSUPP;
    if (s->drm_tail==UINT64_MAX) return -ENOSPC;
    if (s->drm_count==SAVAGE_DRM_RING) {
        int e=savage2d_drm_wait(s,s->drm_ring[s->drm_head].ticket);
        if (e) return e;
    }
    if (s->cpu_safe) {
        uint32_t raw=s->io.read32(s->io.ctx,SAVAGE_EVENT_STATUS);
        if (raw==UINT32_MAX) return fail(s,"dead_event_mmio");
        s->drm_observed=(uint16_t)raw; s->event_tag=(uint16_t)raw;
    }
    uint16_t tag=(uint16_t)(s->event_tag+1u); if (!tag) tag=1;
    uint64_t start=s->io.now_us(s->io.ctx),deadline=start+RENDER3D_WAIT_US;
    if (s->drm_count && s->drm_ring[s->drm_head].deadline<deadline)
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
    while (!e && at<n) {
        if (at && (window_closed(s,&window) || budget.reads>=SLICED_POLLS)) { s->stream.closed=true; break; }
        unsigned size=mesa_packet_size(p+at,n-at);
        e=fifo_send_budget(s,p+at,size,&budget);
        if (!e) { at+=size; s->stream.commands++; }
    }
    const uint32_t fence[]={BCI_WAIT_2D|0x00010000u,BCI_EVENT|tag};
    if (!e) e=fifo_send_budget(s,fence,2,&budget);
    fifo_free=0; fifo_busy=false;
    stream_merge(s,&budget); s->stream.words=at; s->stream.error=e;
    s->stream.us=s->io.now_us(s->io.ctx)-start;
    if (e) return render3d_hang(s);
    unsigned slot=(s->drm_head+s->drm_count)%SAVAGE_DRM_RING;
    s->drm_ring[slot].tag=tag; s->drm_ring[slot].ticket=++s->drm_tail;
    s->drm_ring[slot].deadline=deadline; s->drm_count++;
    if (s->drm_count>s->drm_high_water) s->drm_high_water=s->drm_count;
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
static int write_rect(void *ctx, const struct fb_rect *dst, const struct fb_rect *clip,
                      const void *rows, uint32_t stride)
{
    struct savage2d *s = ctx;
    if (!s->active || s->quarantined || s->write_state < 0 || (!s->write_state && !probing)) {
        s->fallbacks++; return -ENODEV;
    }
    if (!dst || !clip || !rows || !fbdev_rect_valid(dst) || !fbdev_rect_valid(clip)) return -EINVAL;
    int32_t x0 = dst->x > clip->x ? dst->x : clip->x, y0 = dst->y > clip->y ? dst->y : clip->y;
    int64_t x1 = (int64_t)dst->x + dst->width, y1 = (int64_t)dst->y + dst->height;
    if ((int64_t)clip->x + clip->width < x1) x1 = (int64_t)clip->x + clip->width;
    if ((int64_t)clip->y + clip->height < y1) y1 = (int64_t)clip->y + clip->height;
    if (x1 <= x0 || y1 <= y0) return 0;
    struct fb_rect c = {x0, y0, (int32_t)(x1 - x0), (int32_t)(y1 - y0)};
    if (!valid_rect(s, &c)) return -EINVAL;
    unsigned bytes = ((s->descriptor >> 16) & 255u) / 8u;
    if (bytes != 2 && bytes != 4) return -EINVAL;
    uint32_t row_bytes = (uint32_t)c.width * bytes, row_words = (row_bytes + 3u) / 4u;
    if (stride < (uint32_t)dst->width * bytes) return -EINVAL;
    const uint8_t *first = (const uint8_t *)rows + (uint32_t)(c.y - dst->y) * stride +
        (uint32_t)(c.x - dst->x) * bytes;
    if (sync_engine(s)) return -EIO;
    if (s->supersavage) {
        s->event_before = s->io.read32(s->io.ctx, SAVAGE_EVENT_STATUS);
        if (s->event_before == UINT32_MAX) return fail(s, "dead_event_mmio");
        s->event_tag = (uint16_t)(s->event_before + 1u);
        if (!s->event_tag) s->event_tag = 1;
        s->event_pending = true;
    }
    s->io.drain(s->io.ctx);
    s->cpu_safe = false;
    s->submitted = true;
    fifo_busy = false; fifo_free = 0;
    uint32_t header[] = {RECT | XP | YP | CLIP_LR | DEST_GBD | SRC_COLOR | (0xccu << 16),
        ((uint32_t)(c.x + c.width - 1) << 16) | (uint32_t)c.x,
        xy((uint32_t)c.x, (uint32_t)c.y), xy((uint32_t)c.width, (uint32_t)c.height)};
    if (fifo_send(s, header, ARRAY_SIZE(header))) return fault(s);
    uint32_t chunk[FIFO_CHUNK];
    for (int32_t y = 0; y < c.height; y++) {
        const uint8_t *row = first + (uint32_t)y * stride;
        for (uint32_t w = 0; w < row_words; w += FIFO_CHUNK) {
            unsigned n = row_words - w > FIFO_CHUNK ? FIFO_CHUNK : row_words - w;
            uint32_t at = w * 4u, have = row_bytes - at < n * 4u ? row_bytes - at : n * 4u;
            chunk[n - 1] = 0; /* dword padding of the row's last word */
            memcpy(chunk, row + at, have);
            if (fifo_send(s, chunk, n)) return fault(s);
        }
    }
    if (s->supersavage) {
        uint32_t fence[] = {BCI_WAIT_2D, BCI_EVENT | s->event_tag};
        if (fifo_send(s, fence, ARRAY_SIZE(fence))) return fault(s);
    }
    if (fifo_busy && s->io.delay_us(s->io.ctx, POLL_US)) { s->reason = "delay_failed"; return fault(s); }
    fifo_busy = false; fifo_free = 0;
    if (wait_idle(s)) return fault(s);
    s->operations++; s->writes++; s->write_words += (uint64_t)row_words * (uint32_t)c.height;
    if (s == &engine && !initializing && !probing) note_used();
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
static void set_pause(void *ctx, int (*pause)(void *), void *arg)
{
    struct savage2d *s = ctx;
    s->pause = pause; s->pause_arg = arg;
}
static int copy_rect(void *ctx, const struct fb_rect *r, int32_t dx, int32_t dy)
{
    struct savage2d *s = ctx;
    struct fb_rect dst = {dx, dy, r ? r->width : 0, r ? r->height : 0};
    if (!valid_rect(s, r) || !valid_rect(s, &dst)) return -EINVAL;
    uint32_t sx = r->x, sy = r->y, x = dx, y = dy, cmd = RECT | DEST_GBD | SRC_GBD | (0xccu << 16);
    if (dx <= r->x) cmd |= XP;
    else { sx += r->width - 1; x += r->width - 1; }
    if (dy <= r->y) cmd |= YP;
    else { sy += r->height - 1; y += r->height - 1; }
    uint32_t packet[] = {cmd, xy(sx,sy), xy(x,y), xy(r->width,r->height)};
    return submit(s, packet, ARRAY_SIZE(packet));
}
static int fill_rect(void *ctx, const struct fb_rect *r, uint32_t colour)
{
    struct savage2d *s = ctx;
    if (!valid_rect(s, r)) return -EINVAL;
    /* Linux savagefb's solid GBD fill: command, full colour, XY, WH.
     * No inline primary descriptor, pattern or mono-expansion flags. */
    uint32_t packet[] = {RECT | XP | YP | DEST_GBD | COLOR | (0xccu << 16),
        colour, xy(r->x,r->y), xy(r->width,r->height)};
    return submit(s, packet, ARRAY_SIZE(packet));
}
static int pattern_rect(void *ctx, const struct fb_rect *r, const uint8_t pattern[8], uint32_t fg, uint32_t bg)
{
    struct savage2d *s = ctx;
    if (!valid_rect(s, r) || !pattern) return -EINVAL;
    uint32_t lo = 0, hi = 0;
    for (unsigned i = 0; i < 4; i++) { lo |= (uint32_t)pattern[i] << (i * 8); hi |= (uint32_t)pattern[i+4] << (i * 8); }
    uint32_t packet[] = {RECT | XP | YP | DEST_GBD | COLOR | 3u | (0xf0u << 16),
        fg, bg, xy(r->x,r->y), xy(r->width,r->height), lo, hi};
    return submit(s, packet, ARRAY_SIZE(packet));
}
static uint32_t command_bits(void *ctx)
{
    struct savage2d *s=ctx;
    return s->active && !s->quarantined ? (1u<<CIUKI_CMD_FILL)|(1u<<CIUKI_CMD_COPY) : 0;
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
static int command(void *ctx, const struct swdib_command *c)
{
    struct savage2d *s=ctx;
    const struct ciuki_batch_record *r=c->record;
    uint32_t dst_row,src_row=0;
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
    s->queueing=true;
    int e=r->opcode==CIUKI_CMD_FILL ? fill_rect(s,&dst,swdib_pack(s->fb,r->foreground)) :
        copy_rect(s,&src,dst.x,dst.y);
    s->queueing=false;
    return e;
}
static int cursor_show(void *ctx, bool show)
{
    struct savage2d *s = ctx;
    if (!s->active || s->quarantined || !s->cursor || (show && !s->cursor_loaded)) return -ENODEV;
    port_cr_write(s, 0x45, (s->saved45 & ~0x11u) | (show ? 1u : 0u));
    if ((port_cr_read(s, 0x45) & 1u) != (show ? 1u : 0u)) return fault(s);
    s->operations++;
    return 0;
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
static int cursor_set(void *ctx, const struct accel_cursor *c)
{
    struct savage2d *s = ctx;
    if (!c || !s->cursor || !s->active || s->quarantined) return -ENODEV;
    if (sync_engine(s) || cursor_show(s, false)) return -EIO;
    for (unsigned y = 0; y < 64; y++) for (unsigned group = 0; group < 4; group++) {
        uint16_t mask = 0, image = 0;
        if (y < 32 && group < 2) {
            unsigned shift = 16 - group * 16;
            mask = (uint16_t)(c->mask[y] >> shift);
            image = (uint16_t)(c->image[y] >> shift) & mask;
        }
        uint8_t *p = s->cursor + y * 16 + group * 4;
        uint16_t and_bits = ~mask;
        /* X.Org savage_cursor.c:115-119: MSB-first bytes, AND/XOR
         * interleaved every 16 pixels. A little-endian uint16_t store
         * exchanges the two eight-pixel halves of every group (f2-99). */
        p[0] = (uint8_t)(and_bits >> 8); p[1] = (uint8_t)and_bits;
        p[2] = (uint8_t)(image >> 8); p[3] = (uint8_t)image;
    }
    s->io.drain(s->io.ctx);
    port_cr_write(s, 0x55, s->saved55 & ~0x10u);
    /* With the streams engine X.Org uses full RGB even at 16-bpp
     * scanout (savage_cursor.c:314-355); reset each colour stack. */
    unsigned bytes = 3;
    uint32_t foreground=cursor_rgb(s->fb,c->foreground), background=cursor_rgb(s->fb,c->background);
    (void)port_cr_read(s, 0x45);
    for (unsigned i = 0; i < bytes; i++) port_cr_write(s, 0x4a, foreground >> (i * 8));
    (void)port_cr_read(s, 0x45);
    for (unsigned i = 0; i < bytes; i++) port_cr_write(s, 0x4b, background >> (i * 8));
    port_cr_write(s, 0x4c, (s->cursor_offset >> 18) & 0x7f);
    port_cr_write(s, 0x4d, (s->cursor_offset >> 10) & 0xfc);
    if (port_cr_read(s,0x4c) != ((s->cursor_offset >> 18)&0x7f) ||
        port_cr_read(s,0x4d) != ((s->cursor_offset >> 10)&0xfc)) return fault(s);
    s->cursor_loaded = true;
    return 0;
}
static int cursor_move(void *ctx, int32_t x, int32_t y)
{
    struct savage2d *s = ctx;
    if (!s->active || s->quarantined || !s->cursor) return -ENODEV;
    if (x < -63 || y < -63 || x > 2047 || y > 2047) return -EINVAL;
    uint32_t px = x < 0 ? 0u : (uint32_t)x, py = y < 0 ? 0u : (uint32_t)y;
    port_cr_write(s, 0x4e, x < 0 ? (uint32_t)-x : 0);
    port_cr_write(s, 0x4f, y < 0 ? (uint32_t)-y : 0);
    port_cr_write(s, 0x46, px >> 8); port_cr_write(s, 0x47, px);
    port_cr_write(s, 0x49, py); port_cr_write(s, 0x48, py >> 8);
    s->operations++;
    return 0;
}
static int stop_engine(void *ctx)
{
    struct savage2d *s = ctx;
    if (!s->touched) {
        int err = s->cpu_safe ? 0 : sync_engine(s);
        restore_mmio(s);
        if (!err && !s->quarantined) restore_ports(s);
        return err;
    }
    if (sync_engine(s)) return -EIO;
    /* Never touch quarantined resources beyond idle observation. */
    if (s->quarantined) return 0;
    port_cr_write(s, 0x45, s->saved45 & ~1u);
    if (disable_bci(s, s->saved_bci)) return -EIO;
    if (s->cob_offset) s->io.write32(s->io.ctx, 0x48c14, s->saved_cob & 0xe0000fffu);
    /* fx-q3vbe: the BCI is off; then its status thresholds and shadow status
     * control as firmware left them (X.Org SavageInitialize2DEngine programs
     * them only between its BCI disable and enable). */
    s->io.write32(s->io.ctx, 0x48c10, s->saved_c10);
    s->io.write32(s->io.ctx, 0x48c0c, s->saved_c0c);
    s->io.write32(s->io.ctx, 0x8168, s->saved_gbd[0]);
    s->io.write32(s->io.ctx, 0x816c, s->saved_gbd[1]);
    port_cr_write(s, 0x31, s->saved31);
    port_cr_write(s, 0x50, s->saved50);
    port_cr_write(s, 0x55, s->saved55);
    restore_mmio(s);
    restore_ports(s);
    s->active = false; s->touched = false; s->cursor_loaded = false;
    return 0;
}
/* fx-accellost: a 3D quarantine taken without the presenter left the cursor
 * enabled and the leases held (savage2d_render3d_fault). Presenter held:
 * what fault() would have done, after the one final idle observation. */
static void owed_fault(struct savage2d *s)
{
    if (!s->fault_owed) return;
    s->fault_owed = false;
    if (s->touched) port_cr_write(s, 0x45, s->saved45 & ~1u);
    (void)sync_engine(s);
    restore_mmio(s);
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
static unsigned chip_config(enum savage_chip chip)
{ return chip >= SAVAGE_PRO ? 1u : 0u; }
bool savage2d_supported(const struct pci_func *p)
{
    return p && p->class_code == 3 && p->vendor == 0x5333 &&
        savage2d_chip(p->device) != SAVAGE_UNKNOWN;
}
/* Upstream COB ends at a 4 MiB boundary. Never round firmware VRAM up;
 * the scanout, COB and (later) cursor/offscreen leases must be disjoint. */
bool savage2d_cob_span(const struct fb_device *d, uint32_t vram, uint32_t *offset)
{
    if (!d || !offset || vram > SAVAGE_EARLY_MMIO) return false;
    uint32_t end = (vram < SAVAGE_COB_LIMIT ? vram : SAVAGE_COB_LIMIT) & ~0x3fffffu;
    if (end < SAVAGE_COB_BYTES || end - SAVAGE_COB_BYTES < d->size ||
        d->phys > UINT32_MAX - end) return false;
    *offset = end - SAVAGE_COB_BYTES;
    return true;
}
static bool mode_supported(const struct fb_device *d)
{
    return d && d->present && (d->bpp==16 || d->bpp==32) && d->width && d->height &&
        d->width<=2048 && d->height<=2048 && !(d->pitch%(16*(d->bpp/8))) &&
        d->pitch/(d->bpp/8)<=4095 && d->pitch>=d->width*(d->bpp/8) &&
        (uint64_t)d->pitch*d->height<=d->size;
}
bool savage2d_config(unsigned id, const struct fb_device *d, struct savage_config *out)
{
    if (!out || id >= SAVAGE_CONFIGS || !mode_supported(d)) return false;
    uint8_t depths[] = {d->bpp == 16 ? 1 : 3, 0, d->bpp == 16 ? 3 : 1};
    out->depth = depths[(id / 8) % 3];
    unsigned stride = id & 4 ? d->pitch / 8 : d->pitch / (d->bpp / 8);
    out->descriptor = ((uint32_t)d->bpp << 16) | stride | 1u |
        (id & 1 ? 0 : 8u) | (id & 2 ? 0 : 0x10000000u) | ((id / 24) << 24);
    return true;
}
static int start_chip_config(struct savage2d *s, const struct savage_io *io, const struct fb_device *d,
    enum savage_chip chip, uint8_t *cursor, uint32_t cursor_offset, unsigned config, uint32_t cob_offset)
{
    if (s->quarantined) return -EIO;
    if (chip <= SAVAGE_UNKNOWN || chip > SAVAGE_SUPER) return -EINVAL;
    bool supersavage = chip == SAVAGE_SUPER;
    if (early_chip(chip) && (!d || !cob_offset || (cob_offset & (SAVAGE_COB_BYTES-1u)) ||
        (cob_offset + SAVAGE_COB_BYTES) % 0x400000u ||
        cob_offset > SAVAGE_COB_LIMIT - SAVAGE_COB_BYTES || cob_offset < d->size ||
        (cursor && (cursor_offset < d->size || cursor_offset > cob_offset ||
                    PAGE_SIZE > cob_offset - cursor_offset)))) return -EINVAL;
    if (!io || !io->read32 || !io->write32 || !io->read16 || !io->write16 ||
        !io->now_us || !io->delay_us || !io->drain ||
        !io->read_port || !io->write_port || !mode_supported(d) ||
        (cursor && (cursor_offset & 4095u))) return -EINVAL;
    s->io = *io; s->width = d->width; s->height = d->height; s->offset = 0;
    s->supersavage = supersavage; s->cursor = cursor; s->cursor_offset = cursor_offset;
    s->chip = chip; s->cob_offset = cob_offset;
    s->status_reg = early_chip(chip) ? SAVAGE_EARLY_STATUS : SAVAGE_STATUS;
    s->fifo_mask = early_chip(chip) ? 0xffffu : FIFO_USED_MASK;
    struct savage_config cfg;
    if (!savage2d_config(config, d, &cfg)) return -EINVAL;
    s->descriptor = cfg.descriptor;
    s->ops = (struct accel_ops){s, sync_engine, copy_rect, fill_rect, pattern_rect,
        cursor_set, cursor_move, cursor_show, stop_engine, capabilities, cpu_ready,
        write_rect, offscreen_rows, set_pause, .verify_write=verify_write, .cursor_off=cursor_off,
        .command_bits=command_bits, .command=command, .queued_commands=true};
    s->queueing=s->queue_pending=false; s->queue_free=0;
    /* Old tickets belong to the retired/lost 3D owner. Reactivation cannot
     * turn a reset into completion; keep the monotonic ticket frontier. */
    s->drm_head=s->drm_count=0;s->drm_observed=0;
    /* fx-t29: consumed by this attempt, successful or not. Until it
     * succeeds, the 3D-only containment (the hang, its offscreen target and
     * the graphics-engine-idle proof) stays: a failed re-initialisation
     * keeps the CPU desktop and never turns into an unproven 2D state. */
    bool ge_reinit = s == &engine && recover_ge, strict_after_enable = false;
    if (s == &engine) recover_ge = false;
    s->fault_owed = false;
    if (!ge_reinit) {
        s->render3d_fault = false;
        s->render3d_hang = s->render3d_reset = false; s->hang_status = 0; s->hang_reset_error = 0;
        s->hang_offscreen = s->lockup_confirmed = false;
        s->ge_idle = false; s->hang_first = s->hang_end = 0;
        s->reset3d_done = false; s->reset3d_error = 0;
    }
    s->last_raw = 0;
    s->stream = (struct savage_stream_record){0};
    s->rows = d->height; s->offscreen_first = d->height; s->pause = 0; s->pause_arg = 0;
    s->fb = d; s->write_state = 0; s->offscreen_ok = false;
    /* fx-t29 review: a mode change may have come first; the hung job must
     * still lie outside this mode's scanout and cursor page. */
    if (ge_reinit) s->hang_offscreen = s->hang_offscreen && hang_target_offscreen(s);
    s->reason = 0; s->idle_mask = s->idle_value = s->status = 0; s->status_logged = false;
    /* The 3D unit's work stays outstanding until the strict proof. */
    s->status_ready = false; s->submitted = ge_reinit; s->final_idle_checked = false;
    s->event_before = s->event_status = s->event_tag = 0; s->event_pending = false;
    s->render3d_qualified=false;
    s->cpu_safe = false; s->ports_saved = false;
    s->reset_us = s->poll_us = 0;
    /* All operational VGA access stays on the exclusively owned ports.
     * RE046-B CR39: A0 unlocks extensions without the extra A5 permissions. */
    bool carried = s == &engine && firmware.valid; /* fx-accellost recovery */
    uint8_t vga = io->read_port(io->ctx, 0x3c3);
    init_port_write(s, 0x3c3, 0x3c3, vga | 1u);
    uint8_t port_misc = io->read_port(io->ctx, 0x3cc);
    init_port_write(s, 0x3c2, 0x3cc, port_misc | 1u);
    /* fx-q3vbe: firmware's keys, sequencer lock and pipe for restore_ports.
     * SR26 reads back only with SR08 open (supersavage_mode_save). */
    s->saved_vga = vga; s->saved_misc = port_misc;
    s->saved38 = port_cr_read(s, 0x38); s->saved39 = port_cr_read(s, 0x39);
    io->write_port(io->ctx, 0x3c4, 0x08); s->saved_sr08 = io->read_port(io->ctx, 0x3c5);
    s->ports_saved = true;
    /* RE046-B pp. 75–76: unspecified key bits need not read back as
     * written (T23: 68/A8). Keep both reads in the diagnostic transport. */
    uint8_t cr38 = init_cr_write(s, 0x38, 0x48);
    init_cr_write(s, 0x39, 0xa0);
    s->saved40 = port_cr_read(s, 0x40); s->mmio_saved = true;
    if (!(init_cr_write(s, 0x40, s->saved40 | 1u) & 1u))
        return fail(s, "crtc_locked");
    if (io->read8 && io->write8) {
        io->write8(io->ctx, 0x83d4, 0x38);
        uint8_t alias = io->read8(io->ctx, 0x83d5);
        klog("[accel] savage vga_alias reg=083d5 port=%02x alias=%02x match=%u",
            cr38, alias, alias == cr38);
    }
    /* Nothing in the engine domain, especially MM48C60, before CR66 reset. */
    init_seq_write(s, 0x08, 0x06);
    if (supersavage) {
        io->write_port(io->ctx, 0x3c4, 0x26); s->saved_sr26 = io->read_port(io->ctx, 0x3c5);
        if (init_seq_write(s, 0x26, 0x40) != 0x40) return fail(s, "pipe_select_failed");
    }
    if (carried) {
        s->saved_vga = firmware.vga; s->saved_misc = firmware.misc; s->saved38 = firmware.r38;
        s->saved39 = firmware.r39; s->saved_sr08 = firmware.sr08; s->saved_sr26 = firmware.sr26;
    }
    uint8_t misc = io->read_port(io->ctx, 0x3cc);
    if (misc == 0xff) return fail(s, "dead_vga");
    if (!(init_port_write(s, 0x3c2, 0x3cc, misc | 1u) & 1u)) return fail(s, "crtc_select_failed");
    /* CR66.0 may only change during blank/retrace. Preserve the VBE engine
     * enablement; a firmware mode without it retains software presentation. */
    uint8_t cr66 = port_cr_read(s, 0x66) & 0xbbu;
    if (!(cr66 & 1u)) {
        s->cpu_safe=true; s->reason="engine_disabled"; restore_mmio(s); restore_ports(s); return -ENODEV;
    }
    if (reset_engine(s)) return fault(s);
    /* Independent engine-window probe after reset. RE046-B gives MM48C18
     * a zero power-on default, but not a guaranteed CR66 reset value. Test
     * the defined controls, preserving firmware counters/reserved fields;
     * never guess GBD1's explicitly undefined default. */
    s->saved_bci = io->read32(io->ctx, BCI_CONTROL);
    klog("[accel] savage engine_probe reg=48c18 raw=%08x", s->saved_bci);
    if (s->saved_bci == UINT32_MAX) return fail(s, "dead_bci");
    if (s->saved_bci & 7u) return fail(s, "firmware_command_buffer");
    s->saved_c10 = io->read32(io->ctx, 0x48c10); s->saved_c0c = io->read32(io->ctx, 0x48c0c);
    if (carried) { s->saved_bci = firmware.bci; s->saved_c10 = firmware.c10; s->saved_c0c = firmware.c0c; }
    s->status_ready = true;
    if (ge_reinit) {
        /* fx-t29: re-initialising after a 3D hang whose resets left only the
         * 3D unit unproven. X.Org SavageGEReset accepts its pulse on the
         * graphics engine idle with an empty FIFO; SavageInitialize2DEngine
         * then disables, reprograms and re-enables the BCI (below). The
         * strict empty-and-idle proof is required after that re-enable,
         * before any command; the BCI self-test decides 2D acceleration. */
        if (wait_idle(s)) {
            /* Re-check the containment on this pulse (fx-t29 review); a
             * failed one, or a target now visible, is the fx-t26 lockup. */
            s->ge_idle = raw_observed(s) && ge_reset_idle(s, s->last_raw);
            if (!s->ge_idle || !s->hang_offscreen) { confirm_lockup(s); return fault(s); }
            s->reason = 0; strict_after_enable = true;
        }
    } else if (sync_engine(s)) return -EIO;
    /* VBE linear aperture only: do not reinterpret a tiled primary stream. */
    if (io->read32(io->ctx, 0x81c8) & 0xc0000000u) return fail(s, "tiled_scanout");
    s->saved31 = port_cr_read(s, 0x31);
    s->saved50 = port_cr_read(s, 0x50); s->saved45 = port_cr_read(s, 0x45);
    s->saved55 = port_cr_read(s, 0x55);
    if (carried) { s->saved31 = firmware.r31; s->saved50 = firmware.r50; s->saved45 = firmware.r45; s->saved55 = firmware.r55; }
    /* Repeat the upstream engine access sequence after the reset. Reserved
     * CR40 fields are zero in both acceleration initializers. */
    if (!(init_cr_write(s, 0x40, 1) & 1u)) return fail(s, "crtc_locked");
    init_cr_write(s, 0x31, 0x0c);
    uint32_t disabled = init_write(s, BCI_CONTROL, s->saved_bci & 0x3ff0u, false);
    if (disabled == UINT32_MAX || (disabled & 0x0fu)) return fail(s, "bci_disable_failed");
    s->saved_gbd[0] = read_2d(s, 0x8168); s->saved_gbd[1] = read_2d(s, 0x816c) & GBD_READ_MASK;
    if (carried) { s->saved_gbd[0] = firmware.gbd[0]; s->saved_gbd[1] = firmware.gbd[1]; }
    s->touched = true;
    init_write(s, 0x8128, UINT32_MAX, true); init_write(s, 0x812c, UINT32_MAX, true);
    init_mix(s, 0x8134, 0x27); init_mix(s, 0x8136, 0x07);
    if (early_chip(chip)) {
        /* Haiku r1beta5 Savage_Initialize2DEngine / Linux v6.12:
         * private VRAM COB, 128 KiB, no host/shadow DMA. Its lease exists
         * before any engine register is touched. Count bits are read-only. */
        s->saved_cob = io->read32(io->ctx, 0x48c14);
        uint32_t cob = (cob_offset >> 11) | (7u << 29);
        uint32_t read = init_write(s, 0x48c14, cob, false);
        if (read == UINT32_MAX || (read & 0xe0000fffu) != cob)
            return fail(s, "cob_readback_failed");
    }
    init_write(s, 0x48c10, early_chip(chip) ? 0x78207220u : 0x00700040u, false);
    init_write(s, 0x48c0c, 0, false);
    uint32_t enable_bits = early_chip(chip) ? 12u : 8u;
    uint32_t enabled = (s->saved_bci & 0x3ff0u) | enable_bits;
    uint32_t control = init_write(s, BCI_CONTROL, enabled, false);
    if (control == UINT32_MAX || (control & 0x0fu) != enable_bits) return fail(s, "bci_enable_failed");
    if (strict_after_enable && wait_idle(s)) {
        s->ge_idle = raw_observed(s) && ge_reset_idle(s, s->last_raw);
        if (!s->ge_idle) confirm_lockup(s);
        return fault(s);
    }
    /* Establish mode depth BEFORE the PM descriptor preamble, as X.Org's
     * mode setup and savagefb_set_par do before their 2D initializers.
     * A final GBD mirror of 32 bpp did not prevent the T23's byte-lane
     * replication. Do not expose the preamble to firmware's VGA depth.
     * See f1-88 validation for the unconfirmed depth-latch hypothesis. */
    uint8_t cr50 = (s->saved50 & ~0x30u) | (cfg.depth << 4) | 0xc1u;
    if ((init_cr_write(s, 0x50, cr50) & 0xf1u) != (cr50 & 0xf1u))
        return fail(s, "depth_readback_failed");
    /* X.Org's PM preamble, with the selected controls in both transports.
     * The a395ffa8 sweep's configuration-0 failure was its first fill after
     * the reset, not its bit 3 (configuration 8 passed): see bci_test. */
    if (supersavage) init_write(s, 0x816c, 0x10000000u | (cfg.descriptor & 9u), true);
    init_write(s, 0x8168, 0, true);
    uint32_t gbd = cfg.descriptor;
    uint32_t check = init_write(s, 0x816c, gbd, true);
    uint8_t cr40 = port_cr_read(s, 0x40);
    klog("[accel] savage descriptor wrote=%08x read=%08x mask=%08x cr40=%02x", gbd, check, GBD_READ_MASK, cr40);
    if (check == UINT32_MAX || (check & GBD_READ_MASK) != gbd || !(cr40 & 1u))
        return fail(s, "descriptor_readback_failed");
    if (chip != SAVAGE_4) {
        /* MMIO readback does not establish the BCI's active colour depth.
         * Send the descriptor through its own register commands, twice as
         * in the upstream fbdev setup. Eight words fit the empty FIFO;
         * use the same controls in both transports and require completion
         * before drawing. See the conflicting references in the design. */
        uint32_t packet[] = {
            BCI_SET_REGISTER | BCI_REGISTER_COUNT_ONE | BCI_GBD_LOW, s->offset,
            BCI_SET_REGISTER | BCI_REGISTER_COUNT_ONE | BCI_GBD_HIGH, gbd,
            BCI_SET_REGISTER | BCI_REGISTER_COUNT_ONE | BCI_GBD_LOW, s->offset,
            BCI_SET_REGISTER | BCI_REGISTER_COUNT_ONE | BCI_GBD_HIGH, gbd
        };
        if (send_bci(s, packet, ARRAY_SIZE(packet))) return -EIO;
        /* These are the MMIO equivalents, not an independent read of any
         * private BCI latch. Preserve the post-command raw values too. */
        init_record("bci", BCI_GBD_LOW, 32, s->offset, read_2d(s, 0x8168));
        init_record("bci", BCI_GBD_HIGH, 32, gbd, read_2d(s, 0x816c));
    } else if (wait_idle(s)) return fault(s);
    if (ge_reinit) {
        /* The whole engine proved idle and the BCI ran our commands: the
         * hang is over; the self-test (verify) decides acceleration. */
        s->render3d_fault = false;
        s->render3d_hang = s->render3d_reset = false; s->hang_status = 0; s->hang_reset_error = 0;
        s->hang_offscreen = s->lockup_confirmed = false;
        s->ge_idle = false; s->hang_first = s->hang_end = 0;
    }
    s->active = true;
    return 0;
}
/* Frozen model/sweep entry point: preserve the qualified legacy recipes. */
static int start_config(struct savage2d *s, const struct savage_io *io, const struct fb_device *d,
    bool supersavage, uint8_t *cursor, uint32_t cursor_offset, unsigned config)
{
    return start_chip_config(s,io,d,supersavage ? SAVAGE_SUPER : SAVAGE_4,
        cursor,cursor_offset,config,0);
}
int savage2d_start_chip(struct savage2d *s, const struct savage_io *io, const struct fb_device *d,
    enum savage_chip chip, uint8_t *cursor, uint32_t cursor_offset, uint32_t cob_offset)
{
    return start_chip_config(s,io,d,chip,cursor,cursor_offset,chip_config(chip),cob_offset);
}
int savage2d_start(struct savage2d *s, const struct savage_io *io, const struct fb_device *d,
                   bool supersavage, uint8_t *cursor, uint32_t cursor_offset)
{ return start_config(s, io, d, supersavage, cursor, cursor_offset, supersavage ? 1 : 0); }

static volatile uint8_t *registers;
static int reg_claim = -1, cursor_claim = -1, port_claim = -1;
static gen_t reg_generation, cursor_generation, port_generation;
/* f2-92: engine-only rows below the scanout, an exclusive lease that is
 * never CPU-mapped (only BCI writes/copies reach it). */
static int offscreen_claim = -1;
static gen_t offscreen_generation;
static int cob_claim = -1;
static gen_t cob_generation;
static uint32_t offscreen_first_row, offscreen_end_row;
static uint32_t cursor_phys;
static uint8_t *cursor_mapping;
static void *register_window, *cursor_window;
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
static uint64_t hw_now(void *ctx)
{
    (void)ctx;
    if (!g_cpu_tsc || !g_tsc_per_ms) return g_ticks * 1000;
    uint64_t cycles = ktime_cycles();
    return cycles / g_tsc_per_ms * 1000 + cycles % g_tsc_per_ms * 1000 / g_tsc_per_ms;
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
        klog("[accel] savage depth firmware_cr50=%02x bpp=%u descriptor=%08x order=cr50_before_gbd",
            s->saved50, (s->descriptor >> 16) & 255u, s->descriptor);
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
static uint32_t hw_read(void *ctx, uint32_t offset)
{
    (void)ctx;
    uint32_t value = registers ? *(volatile uint32_t *)(registers + offset) : UINT32_MAX;
    return value;
}
static uint8_t hw_read8(void *ctx, uint32_t offset)
{
    (void)ctx;
    uint8_t value = registers ? registers[offset] : 0xff;
    return value;
}
static void hw_write8(void *ctx, uint32_t offset, uint8_t value)
{
    (void)ctx;
    if (registers) registers[offset] = value;
}
static void hw_write(void *ctx, uint32_t offset, uint32_t value)
{
    (void)ctx;
    if (registers) *(volatile uint32_t *)(registers + offset) = value;
}
static uint16_t hw_read16(void *ctx, uint32_t offset)
{
    (void)ctx;
    uint16_t value = registers ? *(volatile uint16_t *)(registers + offset) : UINT16_MAX;
    return value;
}
static void hw_write16(void *ctx, uint32_t offset, uint16_t value)
{
    (void)ctx;
    if (registers) *(volatile uint16_t *)(registers + offset) = value;
}
static uint8_t hw_port_read(void *ctx, uint16_t port)
{
    (void)ctx;
    uint8_t value = ciuki_vga_color_port(port) ? inb(port) : 0xff;
    return value;
}
static void hw_port_write(void *ctx, uint16_t port, uint8_t value)
{
    (void)ctx;
    if (ciuki_vga_color_port(port)) outb(port, value);
}
static int hw_delay(void *ctx, uint32_t us)
{
    (void)ctx;
    while (us) {
        uint32_t part = us > 500 ? 500 : us;
        int err = udelay(part);
        if (err) return err;
        us -= part;
        if (initializing && !probing) task_yield();
    }
    return 0;
}
static void hw_drain(void *ctx) { (void)ctx; framebuffer_write_drain(); }
static void record(void)
{
    if (probing || !(g_boot.flags & CBI_F_DIAG_VERBOSE)) return;
    uint64_t elapsed = g_ticks - last_log;
    uint64_t delta = engine.operations >= recorded_ops ? engine.operations - recorded_ops : 0;
    uint64_t rate = elapsed ? delta * 1000 / elapsed : 0;
    klog("[accel] driver=savage ops=%llu ops_per_s=%llu window_ms=%llu idle_waits=%llu fallbacks=%llu quarantined=%u status=%08x status_valid=%u",
        engine.operations, rate, elapsed, engine.idle_waits, engine.fallbacks, engine.quarantined, engine.status, engine.status_logged);
    last_log = g_ticks; recorded_ops = engine.operations;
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
    restore_mmio(&engine);
    relinquish_access();
    record();
}
static bool safe_extent(uint32_t base, uint32_t size)
{
    if (base < 0x100000 || size > UINT32_MAX - base) return false;
    uint64_t end = (uint64_t)base + size;
    for (unsigned i = 0; i < g_boot.e820_count; i++) {
        const struct ciuki_e820 *e = &g_boot.e820[i];
        if (e->type == CBI_E820_RAM && base < e->base + e->length && end > e->base) return false;
    }
    return !(base < g_boot.kernel_end && end > g_boot.kernel_start);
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
    if (registers) vmm_revoke_mmio((void *)registers,SAVAGE_MMIO_BYTES);
    registers=0;
    return true;
}
static bool offscreen_idle(int handle, gen_t generation)
{
    (void)handle; (void)generation;
    return lease_quiet();
}
/* Revocable cache, not permanent 2D storage. The caller owns the presenter
 * and idle drawing domain; existing batch snapshots are rechecked there. */
int savage2d_cache_transfer(void *ctx,bool take)
{
    struct savage2d *s=ctx;
    if (s!=&engine || !s->active || s->quarantined || !s->cpu_safe || s->event_pending) return -EIO;
    if (take) {
        if (offscreen_claim>=0) {
            int e=registry_quiesce(offscreen_claim,offscreen_generation,offscreen_idle);
            if (!e) e=registry_release(offscreen_claim,offscreen_generation);
            if (e) { registry_quarantine(offscreen_claim,offscreen_generation); return e; }
            offscreen_claim=-1;
        }
        s->rows=s->height; s->offscreen_ok=false;
        return 0;
    }
    if (offscreen_claim>=0 || offscreen_end_row<=offscreen_first_row) return 0;
    const struct fb_device *fb=s->fb;
    uint32_t first=fb->phys+offscreen_first_row*fb->pitch,end=fb->phys+offscreen_end_row*fb->pitch;
    int claim=registry_claim(RES_MMIO,first,end,"savage-offscreen",false);
    if (claim<0) return claim;
    gen_t generation=registry_get(claim)->generation;
    int e=registry_activate(claim,generation);
    if (e) { registry_quarantine(claim,generation); return e; }
    offscreen_claim=claim; offscreen_generation=generation;
    s->offscreen_first=offscreen_first_row; s->rows=offscreen_end_row;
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
    if (e) e = registry_offer_takeover(*handle, generation, "supersavage-mode", proof);
    if (!e) *handle = -1;
    else registry_quarantine(*handle, generation);
}
static void relinquish_access(void)
{
    release_access(&port_claim, port_generation, port_idle);
    /* fx-t29 review: under the 3D-only containment the MMIO leases stay
     * active with this driver (window mapped, nothing handed over while
     * MM48C60 bit 21 is unproven): its final observations and stop reset
     * still read the engine. runtime_stop releases them (stop_releasing). */
    if (ge_contained(&engine) && !stop_releasing) { engine.rows = engine.height; return; }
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
    /* fx-t30 review H1: the stop's second reset of a 3D hang also pulses
     * the 3D engine reset; a containment needs it applied. */
    int e3d = 0;
    if (!e && s->render3d_hang) { s->reset_raw[1] = status_raw(s); e3d = reset_engine3d(s); s->reset_raw[2] = status_raw(s); }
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
 * are saved, set as start_chip_config sets them (RE046-B) and restored, as
 * savage2d_hardware_sweep does. Presenter held. */
static int cursor_readback(void)
{
    struct savage2d *s = &engine;
    if (!s->io.read_port || !s->io.write_port) return -ENODEV;
    if (port_claim >= 0) return port_cr_read(s, 0x45) & 1u;
    int h = registry_claim(RES_PORT, CIUKI_VGA_COLOR_FIRST, CIUKI_VGA_COLOR_END, "savage-vga", false);
    if (h < 0) return h;
    port_claim = h; port_generation = registry_get(h)->generation;
    if (registry_activate(h, port_generation)) { registry_quarantine(h, port_generation); port_claim = -1; return -EIO; }
    uint8_t cr38 = port_cr_read(s, 0x38), cr39 = port_cr_read(s, 0x39);
    port_cr_write(s, 0x38, 0x48); port_cr_write(s, 0x39, 0xa0);
    int enabled = port_cr_read(s, 0x45) & 1u;
    port_cr_write(s, 0x39, cr39); port_cr_write(s, 0x38, cr38);
    release_access(&port_claim, port_generation, port_idle);
    return enabled;
}
void savage2d_evidence(struct display_driver_evidence *out, bool read_cursor)
{
    out->stop_resets = stop_resets; out->stop_reset_error = stop_reset_error;
    out->recoveries = recoveries;
    out->cursor = read_cursor ? cursor_readback() : -ENODEV;
}
static int runtime_stop(void *ctx)
{
    /* fx-war2fs: the shared 3D owner requires proven idle, whereas its stop
     * check does not drain the 2D engine. Prove completion while fbdev has
     * excluded new submissions, before releasing either owner's resources.
     * Linux savagefb_set_par_int likewise waits before mode programming. */
    owed_fault(ctx);
    int err=sync_engine(ctx);
    if (err && ctx==&engine && engine.touched && activated) err=stop_reset(ctx);
    if (err) { stop_failure("engine-idle",err,reg_claim,reg_generation); hw_fault(0); return err; }
    if (savage3d_owner_stop) {
        int e=savage3d_owner_stop(ctx);
        if (e) return stop_failure("render3d-owner",e,reg_claim,reg_generation);
    }
    err = stop_engine(ctx);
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
    if (offscreen_claim >= 0) {
        err = registry_quiesce(offscreen_claim, offscreen_generation, offscreen_idle);
        if (!err) err = registry_release(offscreen_claim, offscreen_generation);
        if (err) { stop_failure("offscreen-release",err,offscreen_claim,offscreen_generation); hw_fault(0); engine.quarantined = true; return err; }
        offscreen_claim = -1; engine.rows = engine.height;
    }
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
    return 0;
}
/* Private migration mapping; generic storage and filename policy live in the
 * registry. The exact PCI key is pinned before yielding to marker I/O. */
#define LEGACY_ATTEMPT_PATH "C:/system/settings/accel.cfg"
static bool attempt_blocked, marker_key_valid, marker_retained;
static uint16_t marker_vendor, marker_device;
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
            LEGACY_ATTEMPT_PATH,false,previous,0);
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
    if (!(g_boot.flags & CBI_F_HW_CHECK) || !retained) return -EPERM;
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
static struct { bool decided, accelerated, used, used_pending, fault_pending; char reason[40]; uint64_t fault_us; } summary_state;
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
    if (console_splash_accel)
        console_splash_accel(accelerated, summary_state.used, accelerated ? 0 : summary_state.reason);
}
/* Under the presenter lock: no serial output (38400 baud), only state and
 * the splash text copy; savage2d_record emits after the lock is released. */
static void note_used(void)
{
    if (summary_state.used || !summary_state.decided || !summary_state.accelerated) return;
    summary_state.used = summary_state.used_pending = true;
    if (console_splash_accel) console_splash_accel(true, true, 0);
}
static void runtime_fault(struct savage2d *s)
{
    summary_state.fault_pending = true;
    summary_state.fault_us = s->io.now_us ? s->io.now_us(s->io.ctx) : 0;
}
static void fault_record(void)
{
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
    /* fx-t30 review H1/H2: the 3D reset of this hang and the raw status at
     * each step (before, after CR66, after CR3F, after the idle check). */
    if (engine.render3d_hang)
        klog("[accel] savage reset3d applied=%u error=%d step=%s cr39=%02x cr3f=%02x cr6f=%02x bytes=%02x/%02x/%02x/%02x raw=%08x/%08x/%08x/%08x",
            engine.reset3d_done ? 1u : 0u, engine.reset3d_error, engine.reset3d_step ? engine.reset3d_step : "none",
            engine.reset3d_cr39, engine.reset3d_cr3f, engine.reset3d_cr6f,
            engine.reset3d_bytes[0], engine.reset3d_bytes[1], engine.reset3d_bytes[2], engine.reset3d_bytes[3],
            engine.reset_raw[0], engine.reset_raw[1], engine.reset_raw[2], engine.reset_raw[3]);
    summary(false, reason);
}
/* Desktop and device list: false until a decision exists. */
bool savage2d_summary(bool *accelerated, bool *used, const char **reason)
{
    if (!summary_state.decided) return false;
    if (accelerated) *accelerated = summary_state.accelerated;
    if (used) *used = summary_state.used;
    if (reason) *reason = summary_state.reason;
    return true;
}
/* f2-92: the first host-to-screen write or offscreen use is proven on the
 * hardware with the self-test block (bottom-right 8x2, presenter lock and
 * full-screen drawing claim held by the caller): a 4x2 image write into
 * its right half, then, with offscreen rows, the same image written to the
 * first offscreen row and copied into the left half; each read back exactly
 * through the LFB, the 16 pixels restored after proven idle. A mismatch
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
    uint32_t saved[PROBE_PIXELS], image[PROBE_W * PROBE_H], mask = bytes == 2 ? 0xffffu : 0xffffffu;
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
        err = write_rect(s, &below, &below, rows, PROBE_W * bytes);
        if (!err) err = copy_rect(s, &below, left.x, left.y);
        offscreen_ok = !err;
        for (unsigned i = 0; offscreen_ok && i < PROBE_PIXELS; i++) {
            if (i % (2u * PROBE_W) >= PROBE_W) continue;
            uint32_t want = image[(i / (2u * PROBE_W)) * PROBE_W + i % (2u * PROBE_W)];
            uint32_t got = probe_read(d, i) & mask;
            if (got != want) { offscreen_ok = false; write_test.wrote = want; write_test.read = got; }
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
    /* fx-accellost: outside the presenter, once the 3D attempt or job that
     * faulted has released its pin and drawing claim (EBUSY: next record). */
    if (recover_pending && fbdev_accel_recover("render3d_fault") != -EBUSY)
        recover_pending = false;
    if (!initializing && reg_claim >= 0 && g_ticks - last_log >= 1000) record();
}
/* Safe mode never reaches the activation code. */
void savage2d_summary_safe_mode(void) { summary(false, "safe_mode"); }
static const struct accel_ops *decline(const char *reason)
{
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
    for (unsigned i = 0; i < sizeof(g_boot.options) && g_boot.options[i];) {
        unsigned start = i;
        while (i < sizeof(g_boot.options) && g_boot.options[i] &&
               g_boot.options[i] != ' ' && g_boot.options[i] != '\r' && g_boot.options[i] != '\n') i++;
        if (i - start == 7 && !memcmp(g_boot.options + start, "accel=0", 7)) return "boot_disabled";
        if (i < sizeof(g_boot.options) && g_boot.options[i]) i++;
    }
    if (engine.quarantined || attempt_blocked)
        return engine.reason ? engine.reason : "attempt_blocked";
    const struct pci_func *gpu = 0; unsigned displays = 0;
    for (unsigned i = 0; i < pci_count(); i++) {
        const struct pci_func *p = pci_get(i);
        if (p && p->class_code == 3) { displays++; gpu = p; }
    }
    if (displays != 1 || !savage2d_supported(gpu)) return "unsupported_device";
    if (!d || !d->present) return "framebuffer_absent";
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
        !safe_extent(d->phys,d->size) || !g_boot.display.vram_bytes ||
        d->size > g_boot.display.vram_bytes || d->size > UINT32_MAX-d->phys ||
        (d->phys < (uint64_t)base+delta+SAVAGE_MMIO_BYTES &&
         (uint64_t)d->phys+d->size > base+delta)) return "invalid_aperture";
    if (early_chip(chip)) {
        uint32_t cob;
        if (g_boot.display.tag != CBI_DISPLAY_TAG ||
            !savage2d_cob_span(d,g_boot.display.vram_bytes,&cob) ||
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
static void load_config(struct vfs *vfs)
{
    int32_t setting=0;
    selected_config=0;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *gpu=pci_get(i);
        if (savage2d_supported(gpu)) selected_config=chip_config(savage2d_chip(gpu->device));
    }
    if (kernel_registry_int && kernel_registry_int(vfs,"System\\Display\\Savage","EngineConfig",&setting) &&
        setting>=0 && setting<(int32_t)SAVAGE_CONFIGS) selected_config=(unsigned)setting;
    klog("[accel] savage EngineConfig=%u",selected_config);
}
static bool production_config(const struct pci_func *gpu)
{
    /* Hardware-check evidence qualifies the established linear production
     * recipe, not every diagnostic EngineConfig override. */
    return selected_config == chip_config(savage2d_chip(gpu->device));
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
    if (vfs) load_config(vfs);
    if (!production_config(gpu)) return decline("config_unqualified");
    if (!vfs && !attempt_persisted) return decline("attempt_not_persisted");
    /* With a VFS the marker is handled here (host harness); the kernel caller
     * passes NULL and persists/clears it outside the presenter mutex
     * (savage2d_attempt_begin/end): file I/O takes the ATA channel mutex and
     * the T23 panicked on lock order on 2026-10-13. */
    bool previous = false;
    if (vfs) {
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
        g_boot.display.tag == CBI_DISPLAY_TAG ? g_boot.display.vram_bytes : 0);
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
        if (!register_window) register_window=vmm_reserve_mmio(SAVAGE_MMIO_BYTES);
        registers = register_window ? vmm_replace_mmio(register_window,SAVAGE_MMIO_BYTES,base,SAVAGE_MMIO_BYTES) : 0;
        if (!registers || registry_activate(reg_claim, reg_generation)) {
            hw_fault(0); engine.quarantined = true; return decline("register_map_failed");
        }
    }
    uint32_t vram = g_boot.display.tag == CBI_DISPLAY_TAG ? g_boot.display.vram_bytes : 0;
    enum savage_chip chip = savage2d_chip(gpu->device);
    uint32_t cob = 0;
    if (early_chip(chip)) {
        if (!savage2d_cob_span(d,vram,&cob)) {
            hw_fault(0); attempt_blocked=true; return decline("cob_unavailable");
        }
        if (cob_claim < 0) {
            cob_claim = registry_claim(RES_MMIO,d->phys+cob,d->phys+cob+SAVAGE_COB_BYTES,"savage-cob",false);
            if (cob_claim < 0) { hw_fault(0); engine.quarantined=true; return decline("cob_claim_failed"); }
            cob_generation = registry_get(cob_claim)->generation;
            if (registry_activate(cob_claim,cob_generation)) {
                hw_fault(0); engine.quarantined=true; return decline("cob_activate_failed");
            }
        }
    }
    uint32_t usable = cob ? cob : vram;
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
    initializing = true;
    int err = start_chip_config(&engine, io, d, chip, cursor, cursor_phys - d->phys, selected_config, cob);
    firmware.valid = false;
    if (!err) err = bci_test(&engine, d);
    else klog("[accel] savage bci_test result=skipped reason=%s", engine.reason ? engine.reason : "init_failed");
    initializing = false;
    engine.ops.stop = runtime_stop;
    if (!err && offscreen_claim >= 0) { engine.offscreen_first = offscreen_first_row; engine.rows = offscreen_end_row; }
    klog("[accel] savage offscreen first=%u end=%u claim=%d", offscreen_first_row, offscreen_end_row, offscreen_claim >= 0);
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
    if (vfs) {
        int marker = attempt_marker(vfs, true, &previous);
        if (marker) {
            /* The marker command completed; no writer remains. */
            klog("[accel] diagnostic driver=s3savage reason=marker_clear_failed error=%d admission=unchanged",marker);
        }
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
    load_config(vfs);
    activation_now = hw_now; activation_ctx = 0; activation_start = hw_now(0);
    trace_us = 0; attempt_in_progress = true; attempt_persisted = false;
    if (engine.quarantined || attempt_blocked) { attempt_in_progress = false; return -1; }
    const struct pci_func *gpu;
    const char *reason = eligibility(fbdev_get(), &gpu);
    if (reason || !production_config(gpu)) {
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
    return attempt_marker(vfs, true, &previous);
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

void savage2d_quarantine(const char *reason)
{
    if (!engine.quarantined && engine.touched)
        port_cr_write(&engine, 0x45, engine.saved45 & ~1u);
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
int savage2d_recover(const char **why)
{
    /* The stop resolved any owed hide and proved idle; never re-arm without. */
    bool ge = ge_contained(&engine);
    *why = engine.fault_owed || (!engine.cpu_safe && !ge) || engine.event_pending ? "unproven_idle" : 0;
    if (*why) return -EIO;
    if (display_reset_rearm) {
        /* A new firmware mode supersedes all pre-reset saved registers. */
        display_reset_rearm=false; firmware.valid=false; recover_ge=false;
        recover_pending=false; engine.quarantined=false; engine.reason=0;
        engine.render3d_fault=engine.render3d_hang=engine.lockup_confirmed=false;
        engine.final_idle_checked=false;
        *why="display_reset";
        return 0;
    }
    /* fx-t29: only the 3D unit was unproven; the activation follows
     * SavageGEReset's test after its CR66 pulse and must prove the strict
     * idle once SavageInitialize2DEngine's BCI re-enable is done. */
    recover_ge = ge;
    /* A quarantined stop restored nothing: the activation below reads this
     * driver's own programming. The next real stop must still restore what
     * firmware set (before its mode set), so the saved values carry over. */
    firmware = (struct firmware_values){.valid = true, .bci = engine.saved_bci,
        .gbd = {engine.saved_gbd[0], engine.saved_gbd[1]}, .c10 = engine.saved_c10, .c0c = engine.saved_c0c,
        .r31 = engine.saved31, .r50 = engine.saved50, .r45 = engine.saved45, .r55 = engine.saved55,
        .vga = engine.saved_vga, .misc = engine.saved_misc, .r38 = engine.saved38, .r39 = engine.saved39,
        .sr08 = engine.saved_sr08, .sr26 = engine.saved_sr26};
    fault_record(); /* never after the new activation's summary */
    recoveries++; recover_pending = false;
    engine.quarantined = false; engine.active = false; engine.reason = 0;
    engine.final_idle_checked = false;
    *why = "render3d_fault";
    return 0;
}
const struct accel_ops *savage2d_init(const struct fb_device *d, struct vfs *vfs)
{
    const struct savage_io io = {0, hw_read, hw_write, hw_now, hw_delay,
        hw_drain, hw_fault, hw_read8, hw_write8, hw_port_read, hw_port_write, hw_read16, hw_write16};
    return init_with_io(d, vfs, &io);
}

/* Qualified reset access is a CPU lease, distinct from GPU target memory.
 * The presenter excludes every caller; fbdev excluded preparation/native
 * consumers and the BIOS broker stopped its worker before lending ports.
 * Revoking a register alias here proves CPU access stopped, not GPU idle. */
static bool reset_cpu_idle(int handle, gen_t generation)
{
    if (handle==reg_claim && generation==reg_generation) {
        if (registers) vmm_revoke_mmio((void *)registers,SAVAGE_MMIO_BYTES);
        registers=0; return true;
    }
    return handle==port_claim && generation==port_generation;
}
static int reset_claim(int *handle,gen_t *generation,enum res_type type,
                       uint32_t first,uint32_t end,const char *owner)
{
    if (*handle>=0) {
        const struct resource *r=registry_get(*handle);
        if (!r || r->generation!=*generation || r->type!=type || r->start!=first ||
            r->end!=end || !r->owner || strncmp(r->owner,owner,strlen(owner)+1)) return -EIO;
        if (r->state==RS_ACTIVE) return 0;
        if (r->state!=RS_RELEASED) {
            int e=registry_offer_takeover(*handle,*generation,owner,reset_cpu_idle);
            if (e) return e;
        }
    }
    int h=registry_claim(type,first,end,owner,false);
    if (h<0) return h;
    *handle=h; *generation=registry_get(h)->generation;
    return registry_activate(h,*generation);
}
/* The engine is strictly idle before target-memory quarantine is handed
 * back to its own driver. Ordinary release never clears quarantine. */
static int reset_release(int *handle,gen_t *generation,registry_idle_proof_fn proof)
{
    if (*handle<0) return 0;
    const struct resource *r=registry_get(*handle);
    if (!r || r->generation!=*generation) return -EIO;
    if (r->state==RS_RELEASED) { *handle=-1; return 0; }
    if (r->state==RS_QUARANTINED) {
        struct resource old=*r;
        int e=registry_offer_takeover(*handle,*generation,old.owner,proof);
        if (e) return e;
        int h=registry_claim(old.type,old.start,old.end,old.owner,false);
        if (h<0) return h;
        *handle=h; *generation=registry_get(h)->generation;
        e=registry_activate(h,*generation);
        if (e) return e;
    }
    int e=registry_quiesce(*handle,*generation,proof);
    if (!e) e=registry_release(*handle,*generation);
    if (!e) *handle=-1;
    return e;
}
int savage2d_display_reset(const struct fb_device *d)
{
    const struct pci_func *gpu=0;
    unsigned displays=0;
    for (unsigned i=0;i<pci_count();i++) {
        const struct pci_func *p=pci_get(i);
        if (p && p->class_code==3) { gpu=p; displays++; }
    }
    if (displays!=1 || !savage2d_supported(gpu) || !d || !d->size) return -EOPNOTSUPP;
    enum savage_chip chip=savage2d_chip(gpu->device);
    uint32_t base=gpu->bar[0]&~15u,delta=early_chip(chip) ? SAVAGE_EARLY_MMIO : 0;
    if ((gpu->command&3u)!=3u || (gpu->header_type&0x7fu) || (gpu->bar[0]&7u) ||
        !base || (base&(SAVAGE_MMIO_BYTES-1u)) || base>UINT32_MAX-delta ||
        (gpu->bar[savage2d_framebuffer_bar(gpu)]&7u) ||
        (gpu->bar[savage2d_framebuffer_bar(gpu)]&~15u)!=d->phys ||
        !safe_extent(base+delta,SAVAGE_MMIO_BYTES) || !safe_extent(d->phys,d->size) ||
        !g_boot.display.vram_bytes || d->size>g_boot.display.vram_bytes ||
        (d->phys<(uint64_t)base+delta+SAVAGE_MMIO_BYTES &&
         (uint64_t)d->phys+d->size>base+delta)) return -ENODEV;
    if (display_resets>=2) return -EAGAIN;
    display_resets++; display_reset_rearm=false;
    struct savage2d *s=&engine;
    if (!s->io.read32) s->io=(struct savage_io){0,hw_read,hw_write,hw_now,hw_delay,
        hw_drain,hw_fault,hw_read8,hw_write8,hw_port_read,hw_port_write,hw_read16,hw_write16};
    s->chip=chip; s->supersavage=chip==SAVAGE_SUPER;
    s->status_reg=early_chip(chip) ? SAVAGE_EARLY_STATUS : SAVAGE_STATUS;
    if (!s->ops.cpu_ready) s->ops=(struct accel_ops){.ctx=s,.sync=sync_engine,
        .stop=runtime_stop,.cpu_ready=cpu_ready,.capabilities=capabilities};
    int e=reset_claim(&port_claim,&port_generation,RES_PORT,CIUKI_VGA_COLOR_FIRST,CIUKI_VGA_COLOR_END,"savage-vga");
    if (e) return e;
    e=reset_claim(&reg_claim,&reg_generation,RES_MMIO,base+delta,base+delta+SAVAGE_MMIO_BYTES,"savage2d");
    if (e) { (void)reset_release(&port_claim,&port_generation,reset_cpu_idle); return e; }
    if (!register_window) register_window=vmm_reserve_mmio(SAVAGE_MMIO_BYTES);
    registers=register_window ? vmm_replace_mmio(register_window,SAVAGE_MMIO_BYTES,base+delta,SAVAGE_MMIO_BYTES) : 0;
    if (!registers) { e=-ENOMEM; goto release_reset; }
    uint8_t vga=s->io.read_port(s->io.ctx,0x3c3),misc=s->io.read_port(s->io.ctx,0x3cc);
    if (vga==0xff || misc==0xff) { e=-ENODEV; goto release_reset; }
    s->io.write_port(s->io.ctx,0x3c3,vga|1u); s->io.write_port(s->io.ctx,0x3c2,misc|1u);
    s->io.write_port(s->io.ctx,0x3c4,0x08); uint8_t sr08=s->io.read_port(s->io.ctx,0x3c5);
    s->io.write_port(s->io.ctx,0x3c5,0x06);
    uint8_t sr26=0;
    if (s->supersavage) {
        s->io.write_port(s->io.ctx,0x3c4,0x26); sr26=s->io.read_port(s->io.ctx,0x3c5);
        s->io.write_port(s->io.ctx,0x3c5,0x40);
    }
    uint8_t cr38=port_cr_read(s,0x38),cr39=port_cr_read(s,0x39);
    port_cr_write(s,0x38,0x48); port_cr_write(s,0x39,0xa5);
    uint8_t cr40=port_cr_read(s,0x40);
    s->io.write_port(s->io.ctx,0x3c4,1); uint8_t sr01=s->io.read_port(s->io.ctx,0x3c5);
    /* SavageWriteMode/vgaHWProtect: protect output before reset/mode write. */
    s->io.write_port(s->io.ctx,0x3c5,sr01|0x20u);
    port_cr_write(s,0x40,cr40|1u);
    bool mmio=(port_cr_read(s,0x40)&1u)!=0;
    s->active=false; s->cpu_safe=false; s->submitted=true;
    /* This reset retires the old activation. A failed full reset must not
     * let watchdog stops pulse its old reset again through revoked MMIO. */
    activated=false;
    s->final_idle_checked=true; /* a failed reset leaves a cached guard */
    /* SavageGEReset(from_timeout): non-mobile parts preserve MIU/FIFO
     * controls and both timeout words across the reset. Mobile firmware
     * owns those registers and the upstream sequence leaves them alone. */
    uint32_t memory[4]={0};
    bool preserve=chip!=SAVAGE_MX && chip!=SAVAGE_SUPER;
    e=mmio ? 0 : -EIO;
    if (!e && preserve) for (unsigned i=0;i<ARRAY_SIZE(memory);i++) {
        memory[i]=s->io.read32(s->io.ctx,0x8200+4*i);
        if (memory[i]==UINT32_MAX) e=-EIO;
    }
    if (!e) e=reset_engine(s);
    if (!e) e=reset_engine3d(s);
    /* Observe the post-reset engine before any command-control write,
     * independently of the stricter proof after BCI disable below. */
    if (mmio) (void)status_raw(s);
    if (!e && preserve) for (unsigned i=0;i<ARRAY_SIZE(memory);i++) {
        s->io.write32(s->io.ctx,0x8200+4*i,memory[i]);
        if (s->io.read32(s->io.ctx,0x8200+4*i)!=memory[i]) e=-EIO;
    }
    /* BCI disable is the upstream Initialize2DEngine preamble. Do not
     * re-enable it, shadow status or COB before the new VBE mode exists. */
    bool command_off=false;
    if (mmio) {
        uint32_t bci=s->io.read32(s->io.ctx,BCI_CONTROL);
        int disabled=bci==UINT32_MAX ? -EIO : disable_bci(s,bci);
        if (!disabled) {
            s->io.write32(s->io.ctx,0x48c0c,0);
            if (s->io.read32(s->io.ctx,0x48c0c)!=0) disabled=-EIO;
        }
        command_off=!disabled;
        if (!e) e=disabled;
    }
    /* Even after a failed pulse/readback, independently prove whether a
     * text fallback is safe. A dead bus, partial idle or frozen time fails. */
    uint64_t start=s->io.now_us(s->io.ctx);
    uint32_t raw=UINT32_MAX;
    if (mmio) for (unsigned i=0;i<INITIAL_POLLS;i++) {
        raw=s->io.read32(s->io.ctx,s->status_reg);
        if (idle_status(s,raw)) { s->cpu_safe=command_off; break; }
        if (raw==UINT32_MAX || s->io.now_us(s->io.ctx)-start>=WAIT_US ||
            s->io.delay_us(s->io.ctx,INITIAL_POLL_US)) break;
    }
    s->last_raw=raw;
    if (!s->cpu_safe && !e) e=-ETIMEDOUT;
    if (s->cpu_safe) {
        s->event_pending=s->queue_pending=s->queueing=s->queue_busy=false;
        s->queue_free=0; s->fault_owed=false; s->final_idle_checked=true;
        if (savage3d_owner_stop) { int owner=savage3d_owner_stop(s); if (!e) e=owner; }
        if (s->touched) {
            /* Restore only registers borrowed by this activation. A mode
             * already stopped has no live snapshot to replay. Shadow DMA
             * stays disabled even if firmware left an address here. */
            s->io.write32(s->io.ctx,0x48c10,s->saved_c10);
            s->io.write32(s->io.ctx,0x48c0c,s->saved_c0c&~1u);
            s->io.write32(s->io.ctx,0x8168,s->saved_gbd[0]);
            s->io.write32(s->io.ctx,0x816c,s->saved_gbd[1]);
            port_cr_write(s,0x31,s->saved31); port_cr_write(s,0x50,s->saved50); port_cr_write(s,0x55,s->saved55);
        }
        /* SavageWriteMode: streams are disabled before firmware restores
         * clocks/timings. Do not replay stale display registers or pixels. */
        if (!e) {
            uint8_t cr67=port_cr_read(s,0x67);
            port_cr_write(s,0x67,cr67&~0x0eu);
            port_cr_write(s,0x45,port_cr_read(s,0x45)&~1u);
            if ((port_cr_read(s,0x67)&0x0eu) || (port_cr_read(s,0x45)&1u)) e=-EIO;
        }
    }
    port_cr_write(s,0x40,s->mmio_saved ? (cr40&~1u)|(s->saved40&1u) : cr40);
    s->io.write_port(s->io.ctx,0x3c4,1); s->io.write_port(s->io.ctx,0x3c5,sr01);
    if (s->cpu_safe && s->ports_saved) restore_ports(s);
    else {
        port_cr_write(s,0x39,cr39); port_cr_write(s,0x38,cr38);
        if (s->supersavage) { s->io.write_port(s->io.ctx,0x3c4,0x26); s->io.write_port(s->io.ctx,0x3c5,sr26); }
        s->io.write_port(s->io.ctx,0x3c4,0x08); s->io.write_port(s->io.ctx,0x3c5,sr08);
        s->io.write_port(s->io.ctx,0x3c2,misc); s->io.write_port(s->io.ctx,0x3c3,vga);
    }
    s->mmio_saved=false;
    if (s->cpu_safe) s->touched=false;
    klog("[accel] savage display_reset count=%u budget=2 error=%d idle=%u raw=%08x reset3d=%d",
        display_resets,e,s->cpu_safe,raw,s->reset3d_error);
release_reset:
    s->quarantined=true; s->active=false; s->reason="display_reset_failed";
    if (s->cpu_safe) {
        int released=reset_release(&cob_claim,&cob_generation,offscreen_idle);
        if (!released) released=reset_release(&offscreen_claim,&offscreen_generation,offscreen_idle);
        if (!released) released=reset_release(&cursor_claim,&cursor_generation,cursor_idle);
        if (released && !e) e=released;
    }
    int released=reset_release(&reg_claim,&reg_generation,reset_cpu_idle);
    if (!released) released=reset_release(&port_claim,&port_generation,reset_cpu_idle);
    if (released && !e) e=released;
    if (!e) {
        s->touched=false; s->render3d_qualified=false;
        s->reason="display_reset"; display_reset_rearm=true;
        firmware.valid=false; recover_ge=false; recover_pending=false;
    }
    return e;
}

/* A diagnostic timeout must not enter the production quarantine teardown:
 * keep VGA access until the one bounded reset has either proved idle or
 * failed. Both a clock deadline and a read cap bound a responsive bus. */
static int sweep_wait(struct savage2d *s, uint64_t until)
{
    s->cpu_safe=false; s->idle_waits++;
    for (unsigned poll=0;poll<=WAIT_US/100u;poll++) {
        if (s->io.now_us(s->io.ctx)>=until) return -ETIMEDOUT;
        uint32_t status=s->io.read32(s->io.ctx,s->status_reg);
        s->status=status; s->status_logged=true;
        if (idle_status(s,status)) { s->cpu_safe=true; return 0; }
        if (status==UINT32_MAX || (s->reason && !strncmp(s->reason,"status_contradiction",sizeof("status_contradiction")))) return -EIO;
        uint64_t now=s->io.now_us(s->io.ctx);
        if (now>=until) break;
        uint32_t delay=until-now<100 ? (uint32_t)(until-now) : 100;
        if (s->io.delay_us(s->io.ctx,delay)) return -EIO;
    }
    return -ETIMEDOUT;
}
static int sweep_send(struct savage2d *s,const uint32_t *words,unsigned n,uint64_t until)
{
    int e=sweep_wait(s,until);
    if (e) return e;
    if (s->io.now_us(s->io.ctx)>=until) return -ETIMEDOUT;
    s->io.drain(s->io.ctx); s->cpu_safe=false; s->submitted=true;
    /* An empty command FIFO has room for each of our <=8-word packets.
     * Never stream further words into an engine with unproven completion. */
    for (unsigned i=0;i<n;i++) s->io.write32(s->io.ctx,SAVAGE_BCI+4*i,words[i]);
    return sweep_wait(s,until);
}
static int sweep_recover(struct savage2d *s,const struct fb_device *d)
{
    s->cpu_safe=false; s->reason=0;
    int e=reset_engine(s);
    if (e) return e;
    uint64_t until=s->io.now_us(s->io.ctx)+WAIT_US;
    if ((e=sweep_wait(s,until))) return e;
    /* Rebuild only engine state used by this diagnostic; no stream, memory,
     * PCI or scanout controls. Seed a known safe descriptor, never retry the
     * timed-out candidate. A reset alone is not evidence of completion. */
    s->io.write32(s->io.ctx,BCI_CONTROL,s->saved_bci&0x3ff0u);
    uint32_t control=s->io.read32(s->io.ctx,BCI_CONTROL);
    if (control==UINT32_MAX || (control&15u)) return -EIO;
    s->io.write32(s->io.ctx,0x8128,UINT32_MAX); s->io.write32(s->io.ctx,0x812c,UINT32_MAX);
    s->io.write16(s->io.ctx,0x8134,0x27); s->io.write16(s->io.ctx,0x8136,7);
    s->io.write32(s->io.ctx,0x48c10,0x00700040u); s->io.write32(s->io.ctx,0x48c0c,0);
    s->io.write32(s->io.ctx,BCI_CONTROL,(s->saved_bci&0x3ff0u)|8u);
    control=s->io.read32(s->io.ctx,BCI_CONTROL);
    if (control==UINT32_MAX || (control&15u)!=8) return -EIO;
    struct savage_config cfg; savage2d_config(0,d,&cfg);
    port_cr_write(s,0x50,(s->saved50&~0x30u)|(cfg.depth<<4)|0xc1u);
    s->io.write32(s->io.ctx,0x8168,s->offset); s->io.write32(s->io.ctx,0x816c,cfg.descriptor);
    uint32_t packet[]={BCI_SET_REGISTER|BCI_REGISTER_COUNT_ONE|BCI_GBD_LOW,s->offset,
        BCI_SET_REGISTER|BCI_REGISTER_COUNT_ONE|BCI_GBD_HIGH,cfg.descriptor};
    return sweep_send(s,packet,ARRAY_SIZE(packet),until);
}
static const char *sweep_exclusion(unsigned id,bool supersavage,const struct fb_device *d,
    const struct savage_config *cfg)
{
    /* Upstream disables block writes; H has no qualified memory setup for
     * them. Tiled PM destinations additionally need unsaved surface state.
     * On Savage4, unlike PM, descriptor bit 3 is explicitly BCI enable. */
    if (id&2) return "block_write_unqualified";
    if (id/24) return "tiled_surface_unconfigured";
    if (!supersavage && (id&1)) return "bci_disabled";
    /* Qword hypotheses must not leak stride bits into endian/BCI controls.
     * Even if CR50's depth wins over the descriptor, the farthest 32-bpp
     * destination must stay entirely inside our reservation. */
    if ((id&4) && ((d->pitch/8)&15u)) return "stride_control_overlap";
    if (17u*(cfg->descriptor&0x1ff0u)*4u+31u*4u+4u>SAVAGE_SWEEP_BYTES)
        return "scratch_range_unproven";
    return 0;
}
static int sweep_record(savage_sweep_line line,savage_sweep_checkpoint checkpoint,void *ctx,
    const struct fb_device *d,unsigned id,const struct savage_config *cfg,const char *result)
{
    char msg[240];
    ksnprintf(msg,sizeof(msg),"Savage bpp=%u config=%u bit3=%u BW_DISABLE=%u stride=%s CR50=%u tile=%u depth=%u descriptor=%08x %s",
        d->bpp,id,!(id&1),!(id&2),id&4 ? "qwords" : "pixels",cfg->depth,id/24,d->bpp,cfg->descriptor,result);
    line(ctx,msg);
    return checkpoint(ctx);
}

/* The sweep owns a disjoint VRAM reservation. Exclude unsupported memory
 * commands before submission: a CPU deadline cannot break a stuck bus cycle. */
int savage2d_sweep_model(struct savage2d *s, const struct savage_io *io,
    const struct fb_device *d, bool supersavage, uint8_t *scratch, uint32_t offset,
    uint64_t deadline_us, savage_sweep_line line, savage_sweep_checkpoint checkpoint, void *ctx,
    struct savage_sweep_result *out)
{
    *out = (struct savage_sweep_result){.first = -1, .restored = true};
    if (!io || !io->read_port || !io->write_port || !io->read16 || !io->write16 ||
        !io->read32 || !io->write32 || !io->now_us || !io->delay_us || !io->drain ||
        !line || !checkpoint || !mode_supported(d) || d->pitch>8192 ||
        !scratch || (offset & 2047u) || offset > UINT32_MAX-SAVAGE_SWEEP_BYTES)
        return out->error = -EINVAL;
    uint8_t *saved = fs_contig_alloc(SAVAGE_SWEEP_BYTES);
    if (!saved) return out->error = -ENOMEM;
    out->restored=false;
    struct savage2d access = {.io = *io, .status_reg = SAVAGE_STATUS};
    uint8_t cr_index = io->read_port(io->ctx, 0x3d4), sr_index = io->read_port(io->ctx, 0x3c4);
    uint8_t vga = io->read_port(io->ctx, 0x3c3), misc = io->read_port(io->ctx, 0x3cc);
    uint8_t cr38 = port_cr_read(&access, 0x38), cr39 = port_cr_read(&access, 0x39);
    port_cr_write(&access, 0x38, 0x48); port_cr_write(&access, 0x39, 0xa0);
    io->write_port(io->ctx, 0x3c4, 8); uint8_t sr08 = io->read_port(io->ctx, 0x3c5);
    io->write_port(io->ctx, 0x3c5, 6);
    uint8_t sr26=0;
    if (supersavage) {
        io->write_port(io->ctx, 0x3c4, 0x26); sr26 = io->read_port(io->ctx, 0x3c5);
        io->write_port(io->ctx, 0x3c5, 0x40);
    }
    const uint8_t crs[] = {0x31,0x40,0x45,0x50,0x55,0x66};
    uint8_t cr_saved[ARRAY_SIZE(crs)];
    for (unsigned i=0;i<ARRAY_SIZE(crs);i++) cr_saved[i]=port_cr_read(&access,crs[i]);
    port_cr_write(&access,0x40,cr_saved[1]|1u);
    port_cr_write(&access,0x31,0x0c); /* packed halfword snapshot access, saved above */
    const uint32_t regs[] = {0x8120,0x8124,0x8128,0x812c,0x8168,0x816c,0x48c0c,0x48c10,0x48c18};
    uint32_t values[ARRAY_SIZE(regs)];
    bool captured=false;
    access.status_ready=true;
    if (wait_idle(&access)) { out->error=-EIO; goto vga_restore; }
    for (unsigned i=0;i<ARRAY_SIZE(regs);i++)
        values[i]=regs[i]<0x8500 ? read_2d(&access,regs[i]) : io->read32(io->ctx,regs[i]);
    uint16_t mix_bg=io->read16(io->ctx,0x8134), mix_fg=io->read16(io->ctx,0x8136);
    io->drain(io->ctx); memcpy(saved,scratch,SAVAGE_SWEEP_BYTES); captured=true;
    memset(s,0,sizeof(*s));
    unsigned setup_id=supersavage ? 1u : 0u;
    struct savage_config setup; savage2d_config(setup_id,d,&setup);
    out->error=sweep_record(line,checkpoint,ctx,d,setup_id,&setup,"result=begin phase=setup");
    if (!out->error && io->now_us(io->ctx)>=deadline_us) out->error=-ETIMEDOUT;
    if (!out->error) out->error=savage2d_start(s,io,d,supersavage,0,0);
    if (out->error) goto engine_restore;
    uint16_t immediate_mix=io->read16(io->ctx,0x8136);
    s->offset=offset;
    for (unsigned id=0;id<SAVAGE_CONFIGS;id++) {
        if (io->now_us(io->ctx)>=deadline_us) { out->error=-ETIMEDOUT; break; }
        struct savage_config cfg;
        savage2d_config(id,d,&cfg);
        const char *excluded=sweep_exclusion(id,supersavage,d,&cfg);
        char result[112];
        if (excluded) ksnprintf(result,sizeof(result),"result=skip reason=%s",excluded);
        else ksnprintf(result,sizeof(result),"result=begin");
        int e=sweep_record(line,checkpoint,ctx,d,id,&cfg,result);
        if (e) { out->error=e; break; }
        if (excluded) { out->skipped++; out->completed++; continue; }
        uint64_t now=io->now_us(io->ctx), until=now+WAIT_US;
        if (until>deadline_us) until=deadline_us;
        if (now>=until) { out->error=-ETIMEDOUT; break; }
        out->tried++;
        /* The pre-command record is durable. The previous candidate has
         * completed or recovered; still require idle before changing state. */
        e=sweep_wait(s,until);
        if (e) goto candidate_done;
        port_cr_write(s,0x50,(s->saved50&~0x30u)|(cfg.depth<<4)|0xc1u);
        io->write32(io->ctx,0x8168,offset); io->write32(io->ctx,0x816c,cfg.descriptor);
        uint32_t packet[]={BCI_SET_REGISTER|BCI_REGISTER_COUNT_ONE|BCI_GBD_LOW,offset,
            BCI_SET_REGISTER|BCI_REGISTER_COUNT_ONE|BCI_GBD_HIGH,cfg.descriptor,
            BCI_SET_REGISTER|BCI_REGISTER_COUNT_ONE|BCI_GBD_LOW,offset,
            BCI_SET_REGISTER|BCI_REGISTER_COUNT_ONE|BCI_GBD_HIGH,cfg.descriptor};
        e=sweep_send(s,packet,ARRAY_SIZE(packet),until);
        if (e) goto candidate_done; /* no CPU VRAM access with a pending writer */
        uint32_t got=0, want=d->bpp==16 ? 0x41b6u : 0x008641b6u;
        /* Nonzero X/Y discriminate stride/tiling as well as colour depth.
         * For every matrix member the greatest possible destination touched
         * by this one pixel fits inside the 256 KiB saved reservation. */
        unsigned pos=17*d->pitch+31*(d->bpp/8);
        for (unsigned j=0;j<4;j++) scratch[pos+j]=0x5a;
        io->drain(io->ctx);
        struct fb_rect r={31,17,1,1};
        uint32_t fill[]={RECT|XP|YP|DEST_GBD|COLOR|(0xccu<<16),want,xy(r.x,r.y),xy(r.width,r.height)};
        if (!e) e=sweep_send(s,fill,ARRAY_SIZE(fill),until);
        if (!e) for (unsigned j=0;j<d->bpp/8;j++) got|=(uint32_t)scratch[pos+j]<<(8*j);
        bool exact=!e && got==want;
        bool winner=exact && out->first<0;
        if (exact) { out->passed++; if (winner) out->first=(int)id; }
        /* The first exact winner shares the durable result checkpoint;
         * do not duplicate the candidate record in another logging path. */
        ksnprintf(result,sizeof(result),"result=%s wrote=%08x read=%08x idle=%u first_exact=%u",
            e ? e==-ETIMEDOUT ? "timeout" : "error" : exact ? "pass" : "fail",want,got,s->cpu_safe,winner);
        if (!e) {
            out->completed++;
            int saved_result=sweep_record(line,checkpoint,ctx,d,id,&cfg,result);
            if (saved_result) { out->error=saved_result; break; }
        }
        if (!id && !e && line) {
            char msg[160];
            ksnprintf(msg,sizeof(msg),"Savage registers: MM8136 wrote=0007 immediate=%04x post_command=%04x CR45=%02x defined_mask=15",
                immediate_mix,io->read16(io->ctx,0x8136),port_cr_read(s,0x45));
            line(ctx,msg);
        }
candidate_done:
        if (e) {
            if (e==-ETIMEDOUT) out->timeouts++;
            out->error=e;
            /* Checkpoint before reset too, so a failed recovery is named.
             * No engine reads, writes or retries precede the port reset. */
            int saved_result=sweep_record(line,checkpoint,ctx,d,id,&cfg,
                e==-ETIMEDOUT ? "result=timeout recovery=begin" : "result=error recovery=begin");
            int recovered=sweep_recover(s,d);
            out->completed++;
            ksnprintf(result,sizeof(result),"result=%s recovery=%s",
                e==-ETIMEDOUT ? "timeout" : "error",recovered ? "failed" : "ok");
            int saved_recovery=sweep_record(line,checkpoint,ctx,d,id,&cfg,result);
            if (recovered) { s->cpu_safe=false; fault(s); break; }
            if (saved_result || saved_recovery) { out->error=saved_result ? saved_result : saved_recovery; break; }
        }
    }
engine_restore:
    if (line) line(ctx,"Savage stage=engine-restore");
    if ((s->cpu_safe || (!s->submitted && access.cpu_safe)) && captured) {
        /* Restore the BCI's descriptor latch as well as its MMIO mirror. */
        uint32_t packet[]={BCI_SET_REGISTER|BCI_REGISTER_COUNT_ONE|BCI_GBD_LOW,values[4],
            BCI_SET_REGISTER|BCI_REGISTER_COUNT_ONE|BCI_GBD_HIGH,values[5]};
        int e=s->submitted && !s->quarantined ?
            sweep_send(s,packet,ARRAY_SIZE(packet),io->now_us(io->ctx)+WAIT_US) : 0;
        if (!e) {
            for (unsigned i=0;i<ARRAY_SIZE(regs);i++) io->write32(io->ctx,regs[i],values[i]);
            io->write16(io->ctx,0x8134,mix_bg); io->write16(io->ctx,0x8136,mix_fg);
            memcpy(scratch,saved,SAVAGE_SWEEP_BYTES); io->drain(io->ctx);
            out->restored=true;
        } else {
            out->error=e;
            /* No more experimental work follows, but try the documented
             * reset once so restoration can still finish after latch timeout. */
            if (!sweep_recover(s,d) && !sweep_send(s,packet,ARRAY_SIZE(packet),io->now_us(io->ctx)+WAIT_US)) {
                for (unsigned i=0;i<ARRAY_SIZE(regs);i++) io->write32(io->ctx,regs[i],values[i]);
                io->write16(io->ctx,0x8134,mix_bg); io->write16(io->ctx,0x8136,mix_fg);
                memcpy(scratch,saved,SAVAGE_SWEEP_BYTES); io->drain(io->ctx);
                out->restored=true;
            } else { s->cpu_safe=false; fault(s); }
        }
    }
vga_restore:
    /* An uncertain writer retains its leases and the durable attempt marker.
     * Restoring register configuration underneath it would conceal a hang. */
    if (!captured || out->restored) {
        for (unsigned i=0;i<ARRAY_SIZE(crs);i++) port_cr_write(&access,crs[i],cr_saved[i]);
        if (supersavage) { io->write_port(io->ctx,0x3c4,0x26); io->write_port(io->ctx,0x3c5,sr26); }
        io->write_port(io->ctx,0x3c4,8); io->write_port(io->ctx,0x3c5,sr08);
        port_cr_write(&access,0x39,cr39); port_cr_write(&access,0x38,cr38);
        io->write_port(io->ctx,0x3c2,misc); io->write_port(io->ctx,0x3c3,vga);
        io->write_port(io->ctx,0x3d4,cr_index); io->write_port(io->ctx,0x3c4,sr_index);
    }
    fs_contig_free(saved,SAVAGE_SWEEP_BYTES);
    if (line) {
        char msg[128];
        ksnprintf(msg,sizeof(msg),"Savage stage=engine-restored restored=%u tried=%u passed=%u first=%d error=%d",
            out->restored,out->tried,out->passed,out->first,out->error);
        line(ctx,msg);
    }
    return out->error;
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
    if (!(g_boot.flags&CBI_F_HW_CHECK)) return out->error=-EPERM;
    const struct fb_device *d=fbdev_get(); const struct pci_func *gpu=0;
    if (eligibility(d,&gpu)) return out->error=-ENODEV;
    enum savage_chip chip=savage2d_chip(gpu->device);
    /* This configuration sweep diagnoses the qualified T23/Savage4 recipes.
     * Other families use DM9's generic native-versus-software check. */
    if (chip != SAVAGE_4 && chip != SAVAGE_SUPER) return out->error=-EOPNOTSUPP;
    uint32_t vram=g_boot.display.tag==CBI_DISPLAY_TAG ? g_boot.display.vram_bytes : 0;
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
    static void *mmio_window,*scratch_window;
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
            hw_read8,hw_write8,hw_port_read,hw_port_write,hw_read16,hw_write16};
        struct savage2d test={0};
        uint64_t now=deadline_after_ms(0);
        uint64_t limit=hw_now(0)+(deadline_ms>now ? deadline_ms-now : 0)*1000u;
        /* The model's line context belongs to the caller, while persistence
         * needs the absolute independent-clock deadline. */
        struct sweep_sink sink={line,ctx,limit};
        e=savage2d_sweep_model(&test,&io,d,gpu->device!=0x8a22,scratch,offset,limit,
            sweep_sink_line,sweep_sink_checkpoint,&sink,out);
        safe=out->restored;
    }
    if (safe) {
        if (scratch) vmm_revoke_mmio(scratch,SAVAGE_SWEEP_BYTES);
        if (registers) vmm_revoke_mmio((void *)registers,SAVAGE_MMIO_BYTES);
        registers=0;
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
