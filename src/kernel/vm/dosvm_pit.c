/* Migrated latch/access machinery from src/vm/guest_peripherals.c; modes and
 * gates follow Intel 8254. See f3-acceptance.md. GPL-2.0-only. */
#include <ciuki/kernel.h>
#include <ciuki/timing.h>
#include "dosvm_internal.h"

static uint32_t pit_modulus(const struct dosvm_pit_channel *c) { return c->bcd ? 10000u : 65536u; }
static uint16_t pit_encode(const struct dosvm_pit_channel *c, uint32_t n)
{
    if (!c->bcd) return (uint16_t)n; /* binary wrap needs no runtime division */
    n %= 10000u;
    return (n % 10) | ((n / 10 % 10) << 4) | ((n / 100 % 10) << 8) | ((n / 1000) << 12);
}
static uint16_t pit_counter(const struct dosvm_pit_channel *c)
{
    uint32_t n = c->reload - c->phase;
    if (c->mode == 3 && c->reload) {
        unsigned high = (c->reload + 1) / 2;
        unsigned t = c->phase < high ? c->phase : c->phase - high;
        n = c->phase < high ? c->reload - 2 * t : (c->reload & ~1u) - 2 * t;
    }
    return pit_encode(c, n);
}
static void pit_latch(struct dosvm_pit_channel *c, bool count, bool status)
{
    if (count && !c->latched) { c->latch = pit_counter(c); c->latched = true; c->latch_phase = 0; }
    if (status && !c->status_latched) {
        c->status = (c->out << 7) | (c->null_count << 6) | (c->access << 4) | (c->mode << 1) | c->bcd;
        c->status_latched = true;
    }
}
static int pit_load_count(struct dosvm_pit_channel *c, uint16_t raw)
{
    uint32_t n = raw;
    if (c->bcd) {
        n = 0; unsigned power = 1;
        for (unsigned i = 0; i < 4; i++, power *= 10) {
            unsigned digit = (raw >> (4 * i)) & 15;
            if (digit > 9) return -V86_EPERM;
            n += digit * power;
        }
    }
    if (!n) n = pit_modulus(c);
    c->pending = n;
    c->null_count = true;
    if ((c->mode == 2 || c->mode == 3) && c->running && c->gate) return 0;
    if (c->mode == 1 || c->mode == 5) { if (!c->running) c->reload = n; return 0; }
    c->load = true;
    c->running = true;
    return 0;
}
/* fx-dukeirq r2: OUT0 fell before INTA. In mode 0 OUT "goes high and
 * remains high until a new count or a new Mode 0 Control Word is written",
 * and a control word sets OUT to its initial state, low for mode 0 (Intel
 * 82C54 data sheet, order 231244: MODE 0, PDF p. 9; Programming, p. 14).
 * IR0 is edge-triggered through the 8259A's transparent request latch, so
 * a request not yet acknowledged disappears with the line (8259A data
 * sheet p. 18; docs/validation/fx-dukeirq.md). In modes 2 and 3 a new
 * control word leaves OUT high and the request stands. */
static void pit_out0_fell(struct dosvm *v)
{
    v->monitor.pic[0].irr &= (uint8_t)~1u;
    v->monitor.pic[0].pulse &= (uint8_t)~1u;
    v->pit.owed = 0; /* a terminal-count edge not yet raised falls too */
}
static void pit_gate(struct dosvm_pit_channel *c, bool gate)
{
    bool rising = gate && !c->gate;
    c->gate = gate;
    if (!gate && (c->mode == 2 || c->mode == 3)) { c->out = true; c->running = false; }
    if (rising && (c->mode == 1 || c->mode == 2 || c->mode == 3 || c->mode == 5) && c->pending) {
        c->load = true; c->running = true;
    }
}
void dosvm_pit_init(struct dosvm *v)
{
    memset(&v->pit, 0, sizeof(v->pit));
    v->pit_coalesced = 0;
    v->pit.guest_at = dosvm_guest_clock(v) + dosvm_io_clock(v);
    v->pit.wall_set = g_tsc_per_ms != 0;
    v->pit.wall_at = v->pit.wall_set ? dosvm_perf_stamp() : 0;
    for (unsigned i = 0; i < 3; i++) {
        struct dosvm_pit_channel *c = &v->pit.channel[i];
        /* fx-port61: POST leaves counter 1 at 18 (IBM PC AT BIOS TEST1
         * "START REFRESH TIMER"; ICH4 290744-001 5.6): 15.085 us refresh. */
        c->reload = c->pending = i == 1 ? 18 : 65536; c->access = i == 1 ? 1 : 3;
        c->mode = i == 1 ? 2 : 3;
        c->gate = i != 2; c->running = i != 2; c->out = true;
    }
}
int dosvm_pit_port(struct dosvm *v, uint16_t port, unsigned width, bool write, uint32_t *value, void *arg)
{
    (void)arg;
    if (width != 1) return -V86_EPERM;
    dosvm_pit_sync(v);
    uint8_t b = *value;
    if (port == 0x61) {
        if (write) {
            bool started=(b&3)==3 && v->pit.speaker!=3;
            v->pit.speaker = b & 3; pit_gate(&v->pit.channel[2], b & 1);
            if (started && dosvm_sound_played) dosvm_sound_played(v->info.key);
        }
        else {
            /* fx-port61: ICH4 NMI_SC bit 4 REF_TOGGLE changes per refresh
             * request (counter 1 period), not the raw mode-2 OUT1 pulse. */
            if (v->pit.refresh_edges) { v->pit.refresh ^= 0x10; v->pit.refresh_edges = 0; }
            *value = v->pit.speaker | v->pit.refresh | (v->pit.channel[2].out ? 0x20 : 0);
        }
        return 0;
    }
    if (port == 0x43) {
        if (!write) { *value = 0xFF; return 0; }
        unsigned ch = b >> 6, access = b >> 4 & 3;
        if (ch == 3) {
            if (b & 1) return -V86_EPERM; /* reserved */
            for (unsigned i = 0; i < 3; i++) if (b & (2u << i))
                pit_latch(&v->pit.channel[i], !(b & 0x20), !(b & 0x10));
            return 0;
        }
        struct dosvm_pit_channel *c = &v->pit.channel[ch];
        if (!access) { pit_latch(c, true, false); return 0; }
        if (!ch) {
            v->pit.owed = 0; /* a reprogrammed timer owes nothing */
            v->irq.owed &= ~1u;
            v->irq.owed_pulse &= ~1u;
        }
        bool gate = c->gate;
        memset(c, 0, sizeof(*c));
        c->gate = gate; c->access = access; c->mode = b >> 1 & 7;
        if (c->mode >= 6) c->mode -= 4;
        c->bcd = b & 1; c->null_count = true; c->out = c->mode != 0;
        if (!ch && !c->out) pit_out0_fell(v);
        return 0;
    }
    if (port < 0x40 || port > 0x42) return -ENOSYS;
    struct dosvm_pit_channel *c = &v->pit.channel[port - 0x40];
    if (!write) {
        if (c->status_latched) { c->status_latched = false; *value = c->status; return 0; }
        uint16_t n = c->latched ? c->latch : pit_counter(c);
        uint8_t *phase = c->latched ? &c->latch_phase : &c->read_phase;
        *value = c->access == 2 || (c->access == 3 && *phase) ? n >> 8 : n & 255;
        if (c->access == 3) { *phase ^= 1; if (!*phase) c->latched = false; }
        else c->latched = false;
        return 0;
    }
    if (c->mode == 0 && c == &v->pit.channel[0] && (c->access != 3 || !c->write_phase))
        pit_out0_fell(v); /* a new mode 0 count sets OUT low */
    if (c->access == 1) return pit_load_count(c, b);
    if (c->access == 2) return pit_load_count(c, (uint16_t)b << 8);
    if (!c->write_phase) {
        c->write_byte = b; c->write_phase = 1;
        if (c->mode == 0) { c->running = false; c->out = false; }
        return 0;
    }
    int e = pit_load_count(c, c->write_byte | (uint16_t)b << 8);
    if (!e) c->write_phase = 0;
    return e;
}
static uint64_t pit_advance_channel(struct dosvm_pit_channel *c, uint64_t clocks)
{
    if (!clocks || !c->running) return 0;
    if (!c->gate && (c->mode == 0 || c->mode == 4)) return 0;
    if (c->load) {
        c->reload = c->pending; c->phase = 0; c->null_count = false; c->load = false;
        c->out = c->mode != 0 && c->mode != 1;
        if (!--clocks) return 0; /* count transfer uses one CLK */
    }
    if (!c->reload) return 0;
    uint64_t edges = 0;
    if (c->mode == 2 || c->mode == 3) {
        /* A pending periodic count takes effect at the next reload/half cycle. */
        if (c->null_count) {
            uint32_t boundary = c->mode == 3 && c->phase < (c->reload + 1) / 2 ?
                                (c->reload + 1) / 2 : c->reload;
            uint32_t distance = boundary - c->phase;
            if (clocks >= distance) {
                clocks -= distance;
                bool low_half = c->mode == 3 && boundary != c->reload;
                if (!low_half) edges++;
                c->reload = c->pending; c->null_count = false;
                c->phase = low_half ? (c->reload + 1) / 2 : 0;
            }
        }
        uint64_t total = c->phase + clocks;
        if (total < c->reload) c->phase = total;
        else {
            edges += total / c->reload;
            c->phase = total % c->reload;
        }
        c->out = c->mode == 2 ? c->phase != c->reload - 1 : c->phase < (c->reload + 1) / 2;
    } else {
        uint32_t old = c->phase;
        uint64_t phase = old + clocks;
        if (c->mode == 0 || c->mode == 1) {
            if (old < c->reload && phase >= c->reload) { c->out = true; edges = 1; }
        } else { /* modes 4/5: one-clock low strobe then a rising edge */
            c->out = phase != c->reload;
            if (old <= c->reload && phase > c->reload) edges = 1;
        }
        if (phase > c->reload + pit_modulus(c)) phase = c->reload + 1 +
            (phase - c->reload - 1) % pit_modulus(c);
        c->phase = phase;
    }
    return edges;
}
void dosvm_pit_complete(struct dosvm *v)
{
    v->pit.irq0_clock = v->pit.clocks;
    v->pit.irq0_guest = v->pit.foreground_cycles;
    v->pit.irq0_paced = true;
}
/* IRQ0 completion leaves foreground time before another handler. HLT and
 * the monitor's BIOS/idle wait differ from descheduling: a future edge can
 * wake them without retiring instructions. Old debt alone cannot do so. */
static bool pit_foreground_ready(const struct dosvm *v, uint32_t half)
{
    if (!v->pit.irq0_paced) return true;
    if (v->pit.halted && v->pit.edges > v->pit.halt_edges) return true;
    if (!g_tsc_per_ms) return v->pit.clocks - v->pit.irq0_clock >= half;
    uint64_t budget = g_tsc_per_ms / 10u; /* at most 100 us */
    uint64_t period_budget = g_tsc_per_ms * half * 1000u / DOSVM_PIT_HZ;
    if (period_budget < budget) budget = period_budget;
    if (!budget) budget = 1;
    return v->pit.foreground_cycles - v->pit.irq0_guest >= budget;
}
/* fx-dosvideo r2 (vm_perf_irqlat): the TSC of the oldest of this advance's
 * channel 0 edges. The oscillator follows wall time (dosvm_pit_sync), so
 * an edge `phase` CLKs back on the counter is that long ago. */
static uint64_t pit_edge_at(const struct dosvm *v, uint64_t edges)
{
    if (!g_tsc_per_ms || !edges) return 0;
    const struct dosvm_pit_channel *c = &v->pit.channel[0];
    uint64_t age = (edges - 1) * (uint64_t)c->reload + c->phase, limit = 10ull * DOSVM_PIT_HZ;
    if (age > limit) age = limit;
    uint64_t now = dosvm_perf_stamp(), cycles = age * g_tsc_per_ms * 1000u / DOSVM_PIT_HZ;
    return now > cycles ? now - cycles : now;
}
static void pit_irq0(struct dosvm *v, uint64_t edges)
{
    /* irq0_owed_at: the oldest edge not yet raised (zero with nothing owed;
     * a reprogrammed counter clears pit.owed directly). */
    if (!v->pit.owed) v->cad.irq0_owed_at = 0;
    if (edges && !v->cad.irq0_owed_at) v->cad.irq0_owed_at = pit_edge_at(v, edges);
    uint32_t flags = irq_save();
    bool masked = v->monitor.pic[0].imr & 1u;
    bool requested = v->monitor.pic[0].irr & 1u;
    bool in_service = v->monitor.pic[0].isr & 1u;
    bool held = dosvm_irq_held(v, 0);
    irq_restore(flags);
    uint64_t owed = v->pit.owed + edges;
    if (!owed) return;
    /* A latched request already represents this interval. Retain only one
     * following request behind an unfinished handler, never a replay train:
     * the oscillator and dosvm_bios_clock retain all elapsed time. An early
     * EOI cannot re-enter a still-held PM/RM handler. */
    if (requested) {
        if (owed > 1) v->pit_coalesced += owed - 1;
        v->pit.owed = 1;
        if (!v->pit.owed_max) v->pit.owed_max = 1;
        return;
    }
    if (in_service || held) {
        /* Like an edge-triggered PIC, retain one following request while
         * the current ISR is active. More edges coalesce; an early EOI
         * still cannot re-enter the monitor's held interrupt record. */
        if (owed > 1) v->pit_coalesced += owed - 1;
        v->pit.owed = 1;
        if (!v->pit.owed_max) v->pit.owed_max = 1;
        return;
    }
    uint32_t half = (v->pit.channel[0].reload + 1u) / 2u; /* at least one CLK */
    bool paced = edges || (!in_service && v->pit.clocks - v->pit.irq0_clock >= half);
    if (!v->fullscreen_parked && !masked && !held && !requested && paced && pit_foreground_ready(v, half)) {
        /* PIT requests never enter generic irq.owed, including masked
         * edges and early EOI. This is their only route into PIC IRR. */
        dosvm_cad_irq_request(v, 0, v->cad.irq0_owed_at);
        v86_irq_raise(&v->monitor, 0);
        dosvm_idle_wake(v);
        dosvm_pit_complete(v); /* consume the allowance even across timeout */
        v->pit.halt_edges = v->pit.edges;
        if (!edges) v->pit.reinjected++;
        owed--;
        /* What stays owed is no older than this advance's latest edge. */
        if (owed && edges) v->cad.irq0_owed_at = pit_edge_at(v, 1);
    }
    uint32_t limit = DOSVM_PIT_OWED_MAX - !!(v->monitor.pic[0].irr & 1u);
    if (owed > limit) { v->pit_coalesced += owed - limit; owed = limit; }
    if (owed > v->pit.owed_max) v->pit.owed_max = owed;
    v->pit.owed = owed;
    if (!owed) v->cad.irq0_owed_at = 0;
}
static void pit_advance_clock(struct dosvm *v, uint64_t us, uint64_t exec_us)
{
    uint32_t flags = irq_save();
    v->pit.exec_us += exec_us;
    uint64_t fraction = us % 1000000u * DOSVM_PIT_HZ + v->pit.clock_fraction;
    uint64_t clocks = us / 1000000u * DOSVM_PIT_HZ + fraction / 1000000u;
    v->pit.clock_fraction = fraction % 1000000u;
    v->pit.us += us;
    uint64_t old = v->pit.clocks;
    v->pit.clocks += clocks;
    for (unsigned i = 0; i < 3; i++) {
        uint64_t edges = pit_advance_channel(&v->pit.channel[i], clocks);
        if (!i) {
            const struct dosvm_pit_channel *c = &v->pit.channel[0];
            /* With the BIOS divisor, follow actual OUT wraps, including
             * the one-CLK load delay. Custom divisors retain the BIOS
             * oscillator's 65536-clock rate independently of INT 8. */
            v->bios_guest_pending += c->reload == 65536u &&
                (c->mode == 2 || c->mode == 3) ? edges : v->pit.clocks / 65536u - old / 65536u;
            v->pit.edges += edges; pit_irq0(v, edges);
        }
        if (i == 1) v->pit.refresh_edges += edges;
    }
    if (clocks) dosvm_bios_clock(v);
    irq_restore(flags);
}
/* Wall and VM time together: the uncalibrated tick path, park credit. */
static inline void pit_advance_us(struct dosvm *v, uint64_t us) { pit_advance_clock(v, us, us); }
void dosvm_pit_advance(struct dosvm *v, uint64_t ticks)
{
    pit_advance_us(v, ticks * 1000u);
}
/* Retired ISA accesses consume device time even when a monitor burst
 * retires them without returning to the CPU. This is not PCM wall time
 * or foreground instruction credit. The uncalibrated OPL has its own
 * existing elapsed-ms/I/O fallback. fx-exitcost: the time is added at the
 * next dosvm_pit_sync, which every reader of PIT state (the PIT ports, a
 * burst boundary, lean_after, the exit tail, the VM clock) runs first; an
 * OPL status poll synced and advanced the PIT twice per read before. */
void dosvm_pit_io_delay(struct dosvm *v, unsigned us)
{
    if (!g_tsc_per_ms || v->fullscreen_parked) return;
    uint32_t flags = irq_save();
    v->pit.io_delay_us += us;
    irq_restore(flags);
}
/* fx-duke-t23 (T23 Duke3D, boot 48): the oscillator ran on the VM's own
 * execution clock (native guest time plus trapped I/O). Monitor work for
 * every other exit (timer, PM INT/flags, host IRQ, mode switches: 12-18 %
 * of the T23's CPU) and the time other tasks ran (audio refill, desktop:
 * about 17 %) stopped it, so IRQ 0, and with it the game clock and the
 * timer-driven OPL music, ran at 65-80 % of real time and slowed further
 * as monitor load rose. The 8254 counts its own 1.193182 MHz CLK whatever
 * the CPU does (Intel 231164-005); DOSBox advances one emulated ms per real
 * ms and lowers the CPU budget instead (dosbox.cpp increaseticks, SVN
 * r4494); Windows 9x VTD simulates the rate the VM programmed and delivers
 * a missed tick once the previous handler has returned (Win 3.1 DDK, VPICD
 * VID_IRET_Proc: "The Virtual Timer uses similar logic"). The oscillator
 * now follows wall time while the VM is not parked. The previous clock
 * stays a floor: an interval never advances less than its native guest
 * and I/O time plus the ISA cycles a burst retired (dosvm_pit_io_delay),
 * and what that floor ran ahead of wall time (lead) is paid back from the
 * following wall time, so the oscillator neither falls behind nor drifts
 * ahead of real time. Delivery is unchanged: at most two requests
 * (DOSVM_PIT_OWED_MAX), coalescing behind an unfinished handler, and the
 * foreground gate (pit_foreground_ready) between two handlers. */
void dosvm_pit_sync(struct dosvm *v)
{
    if (!g_tsc_per_ms) return;
    uint32_t flags = irq_save();
    /* A polled IN/OUT executes in the monitor. Excluding that execution
     * made the floor run slower as polling becomes more frequent. */
    uint64_t now = dosvm_perf_stamp();
    uint64_t guest = dosvm_guest_clock(v) + dosvm_io_clock(v), cycles = guest - v->pit.guest_at;
    /* No stamp yet (created before calibration) or a stamp ahead of the
     * clock: this interval runs on the VM's own clock alone. */
    bool stamped = v->pit.wall_set && now >= v->pit.wall_at;
    uint64_t wall = stamped ? now - v->pit.wall_at : 0;
    uint32_t delay = v->pit.io_delay_us;
    v->pit.guest_at = guest; v->pit.wall_at = now; v->pit.wall_set = true; v->pit.io_delay_us = 0;
    if (v->pit.halted) {
        /* HLT begins/ends at synchronized boundaries. Use its precise
         * interval instead of whole host ticks, which can overlap the
         * execution preceding HLT by nearly a millisecond every cycle.
         * No guest executes inside this interval, even if a task switch
         * restored the guest accounting phase before its monitor woke. */
        cycles = now - v->pit.halt_stamp;
        v->pit.halt_stamp = now;
    }
    /* Rebase both clocks while suspended. Callers synchronize before
     * setting parked and once more before clearing it, even if the clock
     * worker never ran between those two boundaries. */
    if (v->fullscreen_parked) {
        v->pit.lead = 0;
        if (delay) pit_advance_us(v, delay); /* earned before the park */
        irq_restore(flags); return;
    }
    uint64_t floor = cycles + (uint64_t)delay * g_tsc_per_ms / 1000u;
    if (!stamped) wall = floor;
    uint64_t advance = wall > v->pit.lead ? wall - v->pit.lead : 0;
    if (advance < floor) advance = floor;
    v->pit.lead = v->pit.lead + advance - wall;
    uint64_t fraction = advance % g_tsc_per_ms * 1000u + v->pit.cycle_fraction;
    uint64_t us = advance / g_tsc_per_ms * 1000u + fraction / g_tsc_per_ms;
    v->pit.cycle_fraction = fraction % g_tsc_per_ms;
    /* The VM's own time keeps the previous clock exactly (whole delay
     * microseconds, its own cycle residue). */
    fraction = cycles % g_tsc_per_ms * 1000u + v->pit.exec_fraction;
    uint64_t exec = cycles / g_tsc_per_ms * 1000u + fraction / g_tsc_per_ms + delay;
    v->pit.exec_fraction = fraction % g_tsc_per_ms;
    if (us || exec) pit_advance_clock(v, us, exec);
    irq_restore(flags);
}
void dosvm_pit_halt(struct dosvm *v, bool halted)
{
    uint32_t flags = irq_save();
    dosvm_pit_sync(v);
    if (halted != v->pit.halted) {
        v->pit.halted = halted;
        v->pit.halt_stamp = dosvm_perf_stamp();
        v->pit.halt_edges = v->pit.edges;
    }
    irq_restore(flags);
}
