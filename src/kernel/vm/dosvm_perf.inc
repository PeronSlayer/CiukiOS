/* f0-34: live disk summaries are protected; rec_diag stop-time history is
 * droppable regardless of a shared group=vm_perf_* name.
 * f1-86: independent bounded UART snapshots every two seconds; existing
 * disk families retain their five-second banks and the verbose UART history
 * is dumped after the worker stops.
 * TSC accounting pauses across task switches; it never includes a sleeping
 * monitor's wall time as VM CPU time. SPDX-License-Identifier: GPL-2.0-only */
#include "dos_file.h"
extern bool dos_file_trace_pop(struct dos_file *,struct dos_file_trace *) __attribute__((weak));
extern bool dos_file_wait_pop(struct dos_file *,struct dos_file_wait *) __attribute__((weak));
uint64_t dosvm_perf_clock(void)
{
    /* Ordinary hardware boots need the same accounting as diagnostics. */
    return g_tsc_per_ms ? read_tsc_serialized() : 0;
}
/* fx-doomwin: the stamps at a VM exit's boundaries (trap entry, exit end,
 * return to guest time) read the TSC without CPUID. RDTSC alone "is not a
 * serializing instruction" and may read the counter before earlier
 * instructions complete (Intel SDM Vol. 2B, RDTSC), an error of at most
 * the P6 reorder window (tens of cycles) against exits of thousands; the
 * exit's IRET after the closing stamp is itself serializing (SDM Vol. 3A,
 * "Serializing Instructions"). Each CPUID costs about 130 clocks on the
 * P6/Pentium M line (Agner Fog, instruction tables), so the two pairs
 * these boundaries read cost about 0.46 us per exit on the T23, inside
 * every vm_perf_cost figure. Interior measurements keep dosvm_perf_clock. */
uint64_t dosvm_perf_stamp(void)
{
    return g_tsc_per_ms ? read_tsc_unserialized() : 0;
}
uint64_t dosvm_perf_task_clock(void)
{
    /* Presenter/port calls can be preempted. The native scheduler clock
     * excludes suspension and physical IRQ time; host seams use fake TSC. */
    return g_tsc_per_ms ? (cpu_path_clock ? cpu_path_clock() : dosvm_perf_clock()) : 0;
}
/* The physical frame's IF stays set at CPL 3. Count only changes to the
 * software virtual flag, at the instruction/host return that restores it. */
void dosvm_vif_restore(struct dosvm *v, bool enabled, enum dosvm_if_path path)
{
    if (enabled && !v86_vif(&v->monitor)) v->perf.if_enable[path]++;
    v86_set_vif(&v->monitor, enabled);
}
void dosvm_isr_begin(struct dosvm *v, struct dpmi_record *r, unsigned irq)
{
    r->isr_measured = true; r->isr_irq = irq;
    r->isr_tsc = dosvm_perf_clock(); r->isr_tick = g_ticks;
    unsigned depth = 0;
    for (unsigned i = 0; i < v->dpmi.depth; i++)
        if ((v->dpmi.rec[i].flags & DPMI_RF_HWINT) && !v->dpmi.rec[i].isr_expired) depth++;
    if (depth > v->perf.isr_max_depth) v->perf.isr_max_depth = depth;
}
void dosvm_isr_end(struct dosvm *v, const struct dpmi_record *r)
{
    if (!r->isr_measured) return;
    struct dosvm_isr_cost *s = &v->perf.isr[r->isr_irq];
    uint64_t ms = g_ticks - r->isr_tick;
    uint64_t us = g_tsc_per_ms ? (dosvm_perf_clock() - r->isr_tsc) * 1000 / g_tsc_per_ms : ms * 1000;
    static const uint32_t bounds[7] = {10, 100, 500, 1000, 2000, 5000, 10000};
    unsigned bin = 0;
    while (bin < ARRAY_SIZE(bounds) && us > bounds[bin]) bin++;
    s->vector = r->vector; s->count++; s->us += us; s->ms += ms; s->bins[bin]++;
    if (us > s->max_us) s->max_us = us > UINT32_MAX ? UINT32_MAX : (uint32_t)us;
    if (ms > s->max_ms) s->max_ms = ms > UINT32_MAX ? UINT32_MAX : (uint32_t)ms;
}
static bool perf_guest_isr(const struct dosvm *v)
{
    if (v->irq.rm_active) return true;
    /* Expiry permits VPICD recovery; it does not turn ISR execution into
     * foreground CPU. Only returning/unwinding the record does that. */
    for (unsigned i = 0; i < v->dpmi.depth; i++) {
        const struct dpmi_record *r = &v->dpmi.rec[i];
        if (r->flags & DPMI_RF_HWINT) return true;
    }
    return false;
}
/* A trap can be preempted, or sampled by the VM clock worker while off CPU.
 * The production task counter excludes both suspension and physical IRQs.
 * Host transports without that counter retain the phase/switch clock. */
static uint64_t perf_io_stamp(const struct dosvm *v)
{
    if (!g_tsc_per_ms) return 0;
    /* fx-exitcost: an exit retired at trap entry (dosvm_trap_fast) keeps
     * IF clear from the gate to its IRET: no IRQ or task switch enters it,
     * so the monitor phase clock is its I/O clock, without cpu_path_clock
     * (an RDTSC and a PUSHF/CLI/POPF section a call, three calls an exit). */
    if (cpu_path_clock && !v->perf.io_raw)
        return g_current == v->task ? cpu_path_clock() : v->task->run_cycles;
    return v->perf.monitor_cycles +
        (v->perf.phase == 2 ? dosvm_perf_stamp() - v->perf.stamp : 0);
}
static void perf_io_begin(struct dosvm *v, bool candidate)
{
    v->perf.io_timed = candidate; v->perf.soft_valid = false;
    if (!candidate) return;
    /* fx-exitcost: on the phase clock the exit's entry stamp opened it. */
    v->perf.io_stamp = v->perf.io_raw && v->perf.phase == 2 ? v->perf.monitor_cycles : perf_io_stamp(v);
    v->perf.io_foreground = !perf_guest_isr(v);
}
static uint64_t perf_io_close(struct dosvm *v, uint64_t now)
{
    if (v->perf.io_timed && v->perf.trap_active && (v->perf.io_valid || v->perf.soft_valid)) {
        uint64_t cycles = now - v->perf.io_stamp;
        v->perf.io_stamp = now;
        if (!v->fullscreen_parked) {
            v->perf.io_cycles += cycles;
            if (v->perf.io_foreground) v->pit.foreground_cycles += cycles;
        }
    }
    return v->perf.io_cycles;
}
uint64_t dosvm_io_clock(struct dosvm *v)
{
    bool timed = v->perf.io_timed && v->perf.trap_active && (v->perf.io_valid || v->perf.soft_valid);
    return perf_io_close(v, timed ? perf_io_stamp(v) : 0);
}
/* fx-exitcost: every phase change reads the TSC without CPUID, the exit
 * boundary rule above, now also at task switches, the worker's mode-switch
 * boundaries and the INT/BIOS vector stamps (perf_monitor_stamp): a PM INT
 * or V86 INT exit took four CPUIDs there (two serialized reads), a mode
 * switch four more, about 0.5 us each on the T23 against an error of the
 * P6 reorder window. */
static void perf_phase(struct dosvm *v, unsigned phase)
{
    uint32_t flags = irq_save();
    uint64_t now = dosvm_perf_stamp();
    if (v->perf.phase == 1) {
        uint64_t cycles = now - v->perf.stamp;
        v->perf.guest_cycles += cycles;
        if (cycles && !perf_guest_isr(v)) {
            v->pit.foreground_cycles += cycles;
            if (v->perf.return_pending) v->perf.return_pending_cycles += cycles;
        }
    }
    if (v->perf.phase == 2) {
        uint64_t cycles = now - v->perf.stamp;
        v->perf.monitor_cycles += cycles;
        if (v->perf.trap_active) v->perf.trap_cycles += cycles;
    }
    /* fx-exitcost: a sampled exit's phase clock stops off the monitor
     * (a task switch, the guest) and restarts with it. */
    if (v->perf.phase_on) {
        if (v->perf.phase == 2) v->perf.phase_cycles[v->perf.phase_now] += now - v->perf.phase_at;
        v->perf.phase_at = now;
    }
    v->perf.stamp = now; v->perf.phase = phase;
    irq_restore(flags);
}
/* An exit boundary stamp: the same clock since fx-exitcost. */
static void perf_boundary(struct dosvm *v, unsigned phase) { perf_phase(v, phase); }
/* fx-exitcost: the first monitor stamp of an exit (trap entry, the host
 * IRQ entry or dosvm_trap), and every DOSVM_PHASE_EVERY-th exit sampled. */
static void perf_exit_begin(struct dosvm *v)
{
    perf_boundary(v, 2);
    v->perf.phase_on = !(++v->perf.phase_seq % DOSVM_PHASE_EVERY);
    if (!v->perf.phase_on) return;
    memset(v->perf.phase_cycles, 0, sizeof(v->perf.phase_cycles));
    v->perf.phase_now = DOSVM_PH_ENTRY; v->perf.phase_route = DOSVM_ROUTE_ORDINARY;
    v->perf.phase_at = v->perf.stamp;
}
/* A timestamp before IRET includes its kernel return tail. Even with IF
 * clear a physical IRQ can follow IRET without executing a guest instruction
 * (Intel SDM 3A 5.6-5.8). Keep that interval out of keyboard progress until
 * the incoming execution state proves progress. This is a lower bound:
 * an identical-state loop cannot prove an application sample either.
 * While a guest make needs this proof, all foreground returns arm here;
 * all entry routes resolve via vme_import, before physical IRQ dispatch
 * or instruction emulation changes the frame. */
static void perf_guest_return(struct dosvm *v, const struct v86_frame *f)
{
    v->perf.phase = 1; /* caller closed monitor accounting, IF clear */
    if (!v->perf.return_watch || perf_guest_isr(v)) return;
    v->perf.return_frame = f->tf;
    /* trap_return's ESPFIX makes ESP[31:16] zero for a ring-3 SS.B=0
     * return, without executing guest code. Record the expected resumed
     * state so this transformation cannot prove foreground progress.
     * SS.B=1 and V86 IRET restore all of ESP, independently of CS.D. */
    struct dpmi_seg stack;
    if (!(f->tf.eflags & V86_VM) && (f->tf.cs & 3) == 3 &&
        dpmi_seg(v, (uint16_t)f->tf.user_ss, &stack) && !stack.big)
        v->perf.return_frame.user_esp = (uint16_t)f->tf.user_esp;
    v->perf.return_pending_cycles = 0;
    v->perf.return_pending = true;
}
static void perf_guest_arrive(struct dosvm *v, const struct v86_frame *f)
{
    if (!v->perf.return_pending) return;
    const struct trap_frame *a = &v->perf.return_frame, *b = &f->tf;
    /* No esp_dummy (PUSHAD's kernel ESP), vector/err, RF or protected
     * segment saves: they can change on entry without guest execution. */
    bool progress = a->eip != b->eip || (uint16_t)a->cs != (uint16_t)b->cs ||
        ((a->eflags ^ b->eflags) & (V86_VM | 0xCD5u)) ||
        a->eax != b->eax || a->ebx != b->ebx || a->ecx != b->ecx || a->edx != b->edx ||
        a->esi != b->esi || a->edi != b->edi || a->ebp != b->ebp ||
        a->user_esp != b->user_esp || (uint16_t)a->user_ss != (uint16_t)b->user_ss;
    if (v->perf.phase != 2) perf_exit_begin(v);
    if (!progress) v->perf.return_unproven_cycles += v->perf.return_pending_cycles;
    /* One nonzero confirmed interval proves progress for every make
     * already read. A later make re-arms the filter at its own baseline.
     * An identical-state loop remains unproven, as before. */
    else if (v->perf.return_pending_cycles) v->perf.return_watch = false;
    v->perf.return_pending_cycles = 0;
    v->perf.return_pending = false;
}
/* A sampled exit enters phase next: one RDTSC (dosvm_perf_mark). */
void dosvm_perf_phase_mark(struct dosvm *v, unsigned next)
{
    if (!v->perf.phase_on || v->perf.phase != 2 || v->perf.phase_now == next) return;
    uint32_t flags = irq_save();
    uint64_t now = dosvm_perf_stamp();
    v->perf.phase_cycles[v->perf.phase_now] += now - v->perf.phase_at;
    v->perf.phase_at = now; v->perf.phase_now = (uint8_t)next;
    irq_restore(flags);
}
/* Include an open guest interval without closing/reclassifying accounting.
 * Caller serializes this snapshot with the phase/task-switch boundaries. */
uint64_t dosvm_guest_clock(const struct dosvm *v)
{
    return v->perf.guest_cycles +
        (v->perf.phase == 1 ? dosvm_perf_stamp() - v->perf.stamp : 0);
}
/* fx-acc21: a make read by IRQ1 is not yet an application execution
 * interval. Include open foreground CPU/I/O intervals without charging
 * guest hardware handlers, descheduling, another task's CPU time, or an
 * IRET interval without observed guest execution-state progress. */
uint64_t dosvm_foreground_clock(struct dosvm *v)
{
    uint32_t flags = irq_save();
    (void)dosvm_io_clock(v);
    uint64_t cycles = v->pit.foreground_cycles - v->perf.return_unproven_cycles -
        v->perf.return_pending_cycles;
    if (v->perf.phase == 1 && !v->perf.return_pending && !perf_guest_isr(v))
        cycles += dosvm_perf_stamp() - v->perf.stamp;
    irq_restore(flags);
    return cycles;
}
static struct dosvm *perf_current;
static uint64_t perf_us(uint64_t cycles)
{ return g_tsc_per_ms ? cycles * 1000u / g_tsc_per_ms : 0; }
/* ---- fx-dosvideo round 2: stutter records ----
 * T23 5aa45cc4 (Warcraft II intro, full screen): the CPU had no idle time
 * (cpu idle_pm=0, dosvm 80 %), the guest ran 14 % and the monitor 70 %, and
 * no record could show whether frames came late, when the VM stood off the
 * CPU, or how late IRQ 0 and the Sound Blaster IRQ reached the guest. These
 * window counters answer that on the next run; none changes behaviour. */
/* With IF clear (scheduler, exit return): no division. bound_us in us. */
static void cad_hist(struct dosvm_cad_hist *h, uint64_t cycles, const uint32_t bound_us[DOSVM_CAD_BINS - 1])
{
    unsigned bin = 0;
    while (bin < DOSVM_CAD_BINS - 1 && cycles * 1000u >= (uint64_t)bound_us[bin] * g_tsc_per_ms) bin++;
    h->count++; h->bins[bin]++; h->sum += cycles;
    if (cycles > h->max) h->max = cycles;
}
/* One on-CPU bucket closes at the first switch boundary a second or more
 * after it opened. Its share is kept as run/length (TSC/1024) and compared
 * by cross products: the reporter divides, with IF set. */
static void cad_bucket(struct dosvm *v, uint64_t now)
{
    struct dosvm_cadence *c = &v->cad;
    uint64_t run = c->run_cycles + (c->running && now >= c->run_at ? now - c->run_at : 0);
    if (!c->bucket_at || now < c->bucket_at) { c->bucket_at = now; c->bucket_run = run; return; }
    uint64_t length = now - c->bucket_at;
    if (length < g_tsc_per_ms * 1000u) return;
    struct dosvm_cad_window *w = &c->w[c->bank];
    uint64_t r = (run - c->bucket_run) >> 10, l = length >> 10;
    if (!w->buckets || r * w->min_len < w->min_run * l) { w->min_run = r; w->min_len = l; }
    if (!w->buckets || r * w->max_len > w->max_run * l) { w->max_run = r; w->max_len = l; }
    w->sum_run += r; w->sum_len += l; w->buckets++;
    c->bucket_at = now; c->bucket_run = run;
}
static const uint32_t cad_ready_us[DOSVM_CAD_BINS - 1] = {1000, 5000, 20000, 50000};
/* by: the incoming task when the VM's worker leaves the CPU. A ready
 * (preempted) worker's wait ends when it runs again; a blocked one's
 * (HLT/idle sleep, I/O wait) is a voluntary block. */
static void cad_switch(struct dosvm *out, struct dosvm *in, const struct task *by, uint64_t now)
{
    if (!g_tsc_per_ms || !now) return;
    if (out) {
        struct dosvm_cadence *c = &out->cad;
        if (c->running && now >= c->run_at) c->run_cycles += now - c->run_at;
        c->running = false;
        c->out_at = now;
        c->out_ready = out->task && out->task->state == T_READY;
        c->out_by = by ? (uint16_t)by->id : 0;
        for (unsigned i = 0; i < sizeof(c->out_name); i++)
            c->out_name[i] = by && i + 1 < sizeof(c->out_name) ? by->name[i] : 0;
        c->out_slot = DOSVM_PRE_TASKS;
        if (c->out_ready) {
            /* fx-duke3dperf round 3: who preempted the ready VM, and why
             * (the pick of this same schedule(): task.c sets it first). */
            struct dosvm_cad_window *w = &c->w[c->bank];
            unsigned reason = sched_pick_reason ? sched_pick_reason() : SCHED_PICK_NONE;
            w->pre_reason[reason < DOSVM_PRE_REASONS ? reason : SCHED_PICK_NONE]++;
            unsigned slot = DOSVM_PRE_TASKS;
            for (unsigned i = 0; i < DOSVM_PRE_TASKS && slot == DOSVM_PRE_TASKS; i++)
                if (!w->pre_task[i].count || w->pre_task[i].id == c->out_by) slot = i;
            if (slot < DOSVM_PRE_TASKS) {
                struct dosvm_pre_task *e = &w->pre_task[slot];
                if (!e->count) {
                    e->id = c->out_by;
                    for (unsigned i = 0; i < sizeof(e->name); i++) e->name[i] = c->out_name[i];
                }
                e->count++; e->reason = (uint8_t)reason;
                c->out_slot = (uint8_t)slot; c->out_bank = (uint8_t)c->bank;
            } else w->pre_other++;
        }
        cad_bucket(out, now);
    }
    if (in) {
        struct dosvm_cadence *c = &in->cad;
        struct dosvm_cad_window *w = &c->w[c->bank];
        if (c->out_at && now >= c->out_at) {
            uint64_t gap = now - c->out_at;
            if (c->out_ready) {
                if (gap >= w->ready.max) {
                    for (unsigned i = 0; i < sizeof(w->by_name); i++) w->by_name[i] = c->out_name[i];
                    w->by_id = c->out_by;
                }
                cad_hist(&w->ready, gap, cad_ready_us);
                if (c->out_slot < DOSVM_PRE_TASKS && c->out_bank == c->bank) w->pre_task[c->out_slot].wait += gap;
            } else {
                w->blocks++;
                if (gap > w->block_max) w->block_max = gap;
            }
        }
        c->out_at = 0;
        c->running = true; c->run_at = now;
        cad_bucket(in, now);
    }
}
static void perf_switch_by(struct dosvm *next, const struct task *t)
{
    cad_switch(perf_current != next ? perf_current : 0, perf_current != next ? next : 0, t, dosvm_perf_stamp());
    if (perf_current) {
        perf_current->perf.resume_phase = perf_current->perf.phase;
        perf_phase(perf_current, 0);
        perf_current->perf.switched_out++;
    }
    perf_current = next;
    if (next) perf_phase(next, next->perf.resume_phase ? next->perf.resume_phase : 1);
}
static inline void perf_switch(struct dosvm *next) { perf_switch_by(next, 0); }
/* A request for line irq at TSC at (IRQ 0: its 8254 edge). The oldest
 * outstanding request is kept until the guest accepts the line. */
void dosvm_cad_irq_request(struct dosvm *v, unsigned irq, uint64_t at)
{
    if (irq < 16 && at && !v->cad.irq_request[irq]) v->cad.irq_request[irq] = at;
}
/* At the IF-clear return of an exit: an acceptance of IRQ 0 or the Sound
 * Blaster line since the previous check (every delivery route counts it in
 * monitor.stats.delivered) closes the line's oldest request. */
static const uint32_t cad_irq_us[DOSVM_CAD_BINS - 1] = {500, 2000, 5000, 20000};
void dosvm_cad_irq_check(struct dosvm *v)
{
    if (!g_tsc_per_ms) return;
    unsigned lines[2] = {0, v->audio.sb.irq};
    for (unsigned i = 0; i < 2; i++) {
        unsigned irq = lines[i];
        if (irq >= 16 || (i && !irq)) continue;
        uint32_t delivered = v->monitor.stats.delivered[irq];
        if (delivered == v->cad.irq_seen[irq]) continue;
        v->cad.irq_seen[irq] = delivered;
        uint64_t at = v->cad.irq_request[irq], now = dosvm_perf_stamp();
        v->cad.irq_request[irq] = 0;
        if (at && now >= at) cad_hist(&v->cad.w[v->cad.bank].irq[i], now - at, cad_irq_us);
    }
}
/* dosvm_file_fast21's service time for an INT 21h 3Fh, served or declined. */
static const uint32_t cad_ifs_us[DOSVM_CAD_BINS - 1] = {100, 1000, 5000, 20000};
void dosvm_cad_ifs(struct dosvm *v, uint64_t cycles, uint32_t bytes, bool served)
{
    if (!g_tsc_per_ms) return;
    uint32_t flags = irq_save();
    struct dosvm_cad_window *w = &v->cad.w[v->cad.bank];
    if (served) { cad_hist(&w->ifs, cycles, cad_ifs_us); w->ifs_bytes += bytes; }
    else { w->ifs_declined++; w->ifs_declined_cycles += cycles; }
    irq_restore(flags);
}
/* One display sample of the full-screen owner (dosvm_fullscreen_poll):
 * dirty when the guest wrote the visible aperture or LFB since the last. */
void dosvm_cad_frame_sample(struct dosvm *v, bool dirty)
{
    if (!g_tsc_per_ms) return;
    static const uint32_t bound_ms[DOSVM_CAD_FRAME_BINS - 1] = {50, 84, 134, 250, 500};
    uint32_t flags = irq_save();
    struct dosvm_cadence *c = &v->cad;
    struct dosvm_cad_window *w = &c->w[c->bank];
    uint64_t now = dosvm_perf_stamp();
    if (c->frame_sample_at && now > c->frame_sample_at && now - c->frame_sample_at > w->frame_gap_max)
        w->frame_gap_max = now - c->frame_sample_at;
    c->frame_sample_at = now; w->frame_samples++;
    if (dirty) {
        w->frame_updates++;
        if (!c->frame_dirty) {
            w->frames++;
            if (c->frame_start_at && now > c->frame_start_at) {
                uint64_t interval = now - c->frame_start_at;
                unsigned bin = 0;
                while (bin < DOSVM_CAD_FRAME_BINS - 1 && interval >= (uint64_t)bound_ms[bin] * g_tsc_per_ms) bin++;
                w->frame_bins[bin]++; w->frame_intervals++; w->frame_int_sum += interval;
                if (interval > w->frame_int_max) w->frame_int_max = interval;
            }
            c->frame_start_at = now;
        }
    }
    c->frame_dirty = dirty;
    irq_restore(flags);
}
static void perf_cadence_live(struct dosvm *, unsigned n, bool fullscreen);
/* Leaving full screen ends the cadence: the next entry starts afresh. */
void dosvm_cad_frame_reset(struct dosvm *v)
{
    uint32_t flags = irq_save();
    v->cad.frame_sample_at = v->cad.frame_start_at = 0; v->cad.frame_dirty = false;
    irq_restore(flags);
}
static uint64_t perf_monitor_stamp(struct dosvm *v)
{
    if (!g_tsc_per_ms) return 0;
    if (perf_current == v) perf_phase(v, v->perf.phase);
    return v->perf.monitor_cycles;
}
uint64_t dosvm_file_monitor_us(void *arg) { return perf_us(perf_monitor_stamp(arg)); }
static void perf_vector_end(struct dosvm *v, unsigned path, uint8_t vector, uint16_t ax, uint64_t begin)
{
    uint32_t flags = irq_save();
    uint64_t cycles = perf_monitor_stamp(v) - begin;
    struct dosvm_vector_cost *c = &v->perf.vector[path][vector];
    c->count++; c->cycles += cycles;
    struct dosvm_hot_cost *h = &v->perf.interval[v->perf.active_interval].vectors[path][vector];
    h->id = (uint16_t)(path * 256 + vector); h->count++; h->cycles += cycles; h->ax = ax;
    if (cycles >= c->max_cycles) { c->max_cycles = cycles; c->ax = ax; }
    unsigned id = path * 256 + vector, slot = id % DOSVM_SERIAL_VECTORS;
    for (unsigned n = 0; n < DOSVM_SERIAL_VECTORS; n++, slot = (slot + 1) % DOSVM_SERIAL_VECTORS) {
        struct dosvm_hot_cost *q = &v->perf.serial.vectors[v->perf.serial.active][slot];
        if (!q->count || q->id == id) { q->id = (uint16_t)id; q->count++; q->cycles += cycles; q->ax = ax; break; }
    }
    irq_restore(flags);
}

/* Live startup evidence is emitted at safe boundaries, never per interrupt.
 * Snapshot before printing; the native owner can run while the VM sleeps.
 * 40 raw characters per record leave space for full-width IDs/counters. */
void dosvm_startup_report(struct dosvm *v, bool force)
{
    if (!(g_boot.flags & (CBI_F_VERBOSE | CBI_F_DIAG_VERBOSE)) || v->startup.busy ||
        (dosvm_in_irq(v) && v->info.state < DOSVM_STOPPING) ||
        (!force && (!v->startup.started || v->video_frames || g_ticks - v->startup.tick < 5000))) return;
    v->startup.busy = v->startup.started = true;
    v->startup.tick = g_ticks;
    uint32_t number = ++v->startup.number;
    uint8_t bda[64] = {0};
    int error = dosvm_read(v, 0x449, bda, sizeof(bda));
    unsigned mode = bda[0], cols = bda[1] | (bda[2] << 8), rows = bda[0x3B] + 1u;
    unsigned page = bda[5] | (bda[6] << 8);
    bool text = !error && (mode <= 3 || mode == 7) && cols && cols <= 80 && rows <= 25;
    if (text) error = dosvm_read(v, (mode == 7 ? 0xB0000 : 0xB8000) + page,
                                 v->startup.text, cols * rows * 2u);
    uint64_t begin = dosvm_perf_clock();
    rec_diag(dosvm_probe(v), "group=guest vm=%u gen=%u src=screen n=%u mode=%u cols=%u rows=%u error=%d",
             v->info.key.id, v->info.key.generation, number, mode, cols, rows, error);
    if (text && !error) for (unsigned row = 0; row < rows; row++) {
        unsigned length = cols;
        while (length && ((v->startup.text[row * cols + length - 1] & 255) == ' ' ||
                         !(v->startup.text[row * cols + length - 1] & 255))) length--;
        unsigned parts = (length + 39) / 40;
        for (unsigned part = 0; part < parts; part++) {
            char data[81];
            unsigned bytes = length - part * 40;
            if (bytes > 40) bytes = 40;
            for (unsigned i = 0; i < bytes; i++) {
                uint8_t ch = v->startup.text[row * cols + part * 40 + i];
                data[i * 2] = "0123456789abcdef"[ch >> 4];
                data[i * 2 + 1] = "0123456789abcdef"[ch & 15];
            }
            data[bytes * 2] = 0;
            rec_diag(dosvm_probe(v), "group=guest vm=%u gen=%u src=screen n=%u row=%u part=%u parts=%u data=%s",
                     v->info.key.id, v->info.key.generation, number, row, part + 1, parts, data);
        }
        if (g_need_resched) schedule();
    }
    for (unsigned path = 0; path < 2; path++) for (unsigned vector = 0; vector < 256; vector++) {
        /* Copy each counter while the native owner may preempt the worker. */
        uint32_t flags = irq_save();
        struct dosvm_vector_cost c = v->perf.vector[path][vector];
        irq_restore(flags);
        if (!c.count) continue;
        rec_diag(dosvm_probe(v), "group=vm_perf_v vm=%u gen=%u n=%u path=%s vector=%02x calls=%u us=%llu max_us=%llu ax=%04x",
                 v->info.key.id, v->info.key.generation, number, path ? "bios" : "int", vector,
                 c.count, perf_us(c.cycles), perf_us(c.max_cycles), c.ax);
        if (g_need_resched) schedule();
    }
    rec_diag(dosvm_probe(v), "group=vm_perf_disk vm=%u gen=%u n=%u reads=%u bytes=%llu max=%u hits=%u",
             v->info.key.id, v->info.key.generation, number, v->perf.disk_reads, v->perf.disk_bytes, v->perf.disk_max, v->perf.disk_hits);
    v->perf.log_cycles += dosvm_perf_clock() - begin;
    v->startup.tick = g_ticks; /* slow output never creates a catch-up burst */
    v->startup.busy = false;
}
static void perf_exit_end(struct dosvm *v)
{
    uint32_t flags = irq_save();
    /* Close I/O time before clearing trap_active. On the phase clock
     * (fx-exitcost) the closing stamp is the I/O clock's last reading. */
    if (v->perf.io_raw) { perf_boundary(v, 2); (void)perf_io_close(v, v->perf.monitor_cycles); }
    else { (void)dosvm_io_clock(v); perf_boundary(v, 2); }
    if (v->perf.phase_on) {
        /* The closing stamp ends the sampled exit's last phase. */
        struct dosvm_phase_cost *c = &v->perf.interval[v->perf.active_interval].phase[v->perf.cause];
        v->perf.phase_cycles[v->perf.phase_now] += v->perf.stamp - v->perf.phase_at;
        c->exits[v->perf.phase_route]++;
        for (unsigned i = 0; i < DOSVM_PHASES; i++) c->cycles[i] += v->perf.phase_cycles[i];
        v->perf.phase_on = false;
    }
    {
        v->perf.cost_count[v->perf.cause]++;
        v->perf.cost_cycles[v->perf.cause] += v->perf.trap_cycles;
        if (v->perf.cause == DOSVM_COST_VGA_IO) {
            unsigned r = v->perf.vga_reg;
            v->perf.port_exits[r]++;
            v->perf.port_exit_cycles[r] += v->perf.trap_cycles;
        }
    }
    if (v->perf.io_valid) {
        unsigned slot = v->perf.io_port % DOSVM_PERF_PORTS, n;
        for (n = 0; n < DOSVM_PERF_PORTS; n++, slot = (slot + 1) % DOSVM_PERF_PORTS) {
            struct dosvm_hot_cost *h = &v->perf.interval[v->perf.active_interval].ports[slot];
            if (!h->count || h->id == v->perf.io_port) {
                h->id = v->perf.io_port; h->count++; h->cycles += v->perf.trap_cycles;
                break;
            }
        }
        if (n == DOSVM_PERF_PORTS) v->perf.port_overflow++;
        for (n=0,slot=v->perf.io_port%DOSVM_PERF_PORTS; n<DOSVM_PERF_PORTS; n++,slot=(slot+1)%DOSVM_PERF_PORTS) {
            struct dosvm_hot_cost *h=&v->perf.serial.ports[v->perf.serial.active][slot];
            if (!h->count || h->id==v->perf.io_port) {
                h->id=v->perf.io_port; h->count++; h->cycles+=v->perf.trap_cycles; break;
            }
        }
    }
    v->perf.trap_active = false;
    irq_restore(flags);
}

#define DOSVM_PERF_FIRST 4u
static unsigned perf_sample_slot(unsigned n)
{
    return n < DOSVM_PERF_FIRST ? n : DOSVM_PERF_FIRST +
        (n - DOSVM_PERF_FIRST) % (16u - DOSVM_PERF_FIRST);
}

/* Fixed-size selection: ties use the numeric key, never allocation/order.
 * Stored cycles are converted only when emitted, after the atomic snapshot. */
static void perf_top(struct dosvm_hot_cost top[DOSVM_PERF_TOP], struct dosvm_hot_cost h)
{
    if (!h.count) return;
    for (unsigned i = 0; i < DOSVM_PERF_TOP; i++) {
        if (!top[i].count || h.cycles > top[i].cycles ||
            (h.cycles == top[i].cycles && h.id < top[i].id)) {
            for (unsigned j = DOSVM_PERF_TOP - 1; j > i; j--) top[j] = top[j-1];
            top[i] = h; break;
        }
    }
}
static const char *const perf_names[DOSVM_COST_COUNT] = {
    "rm_int", "rm_iret", "rm_flags", "pm_int", "pm_flags", "switch",
    "vga_io", "vga_pf", "pit_pic", "kbd", "io", "db", "timer", "other",
    "rm_pushf", "rm_popf", "rm_cli", "rm_sti", "rm_hlt", "pm_hlt", "dpmi", "host_irq"
};
/* f3-44 (lead): cumulative virtual-IF and ISR counters on the disk record,
 * so a hardware trial shows which path re-enables IF and how long ISRs run.
 * Copied under IF-off because producers update them in trap context. */
static void perf_if_live(struct dosvm *v, unsigned n)
{
    uint32_t enable[DOSVM_IF_PATHS], depth, retired, expired, c0, m0, c7, m7, c5, m5;
    uint64_t samples, clear, outside;
    uint32_t flags = irq_save();
    memcpy(enable, v->perf.if_enable, sizeof(enable));
    samples = v->perf.if_samples_ms; clear = v->perf.if_clear_ms; outside = v->perf.if_outside_ms;
    depth = v->perf.isr_max_depth; retired = v->perf.isr_retired; expired = v->perf.isr_expired;
    c0 = v->perf.isr[0].count; m0 = v->perf.isr[0].max_us;
    c7 = v->perf.isr[7].count; m7 = v->perf.isr[7].max_us;
    c5 = v->perf.isr[5].count; m5 = v->perf.isr[5].max_us;
    irq_restore(flags);
    /* fx-war2lag: the single row overflowed at ordinary hardware counts
     * (260 bytes in the supplied trial), losing the virtual-IF evidence.
     * Each part fits the 240-byte wire limit even with full-width counters;
     * all parts describe the one coherent snapshot above. */
    uint32_t id=v->info.key.id, gen=v->info.key.generation;
    /* Disjoint field sets identify the three parts without extra tags;
     * a fourth row exceeds the four-VM stalled-drain slot budget. */
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_if vm=%u gen=%u n=%u samples_ms=%llu clear_ms=%llu outside_ms=%llu isr_depth=%u",
                  id, gen, n, samples, clear, outside, depth);
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_if vm=%u gen=%u n=%u enable=%u,%u,%u,%u,%u,%u isr_retired=%u",
                  id, gen, n, enable[0], enable[1], enable[2], enable[3], enable[4], enable[5], retired);
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_if vm=%u gen=%u n=%u isr_expired=%u isr0=%u/%u isr5=%u/%u isr7=%u/%u",
                  id, gen, n, expired, c0, m0, c5, m5, c7, m7);
}
/* fx-rottirq: the ordinary serial profile identifies an RM INT exit but
 * not its vector. Reuse the disk window's existing ranking only while a
 * DSP cause has been unacknowledged for 500 ms. Snapshot gates/PC together;
 * formatting stays outside the IF-clear transaction. No IRQ repair here. */
static void perf_sb_wait_live(struct dosvm *v, const struct dosvm_perf_sample *s, unsigned n)
{
    uint32_t flags = irq_save();
    const struct dosvm_sb16 *sb = &v->audio.sb;
    uint64_t age = g_ticks - sb->irq_tick;
    if (!(flags & V86_IF) || !(sb->causes & 3) || age < 500 || v->info.state >= DOSVM_STOPPING) {
        irq_restore(flags); return;
    }
    uint16_t cs = v->frame.tf.cs, ax = v->frame.tf.eax, owed = v->irq.owed;
    uint32_t ip = v->frame.tf.eip;
    uint16_t irr = v->monitor.pic[0].irr | (uint16_t)v->monitor.pic[1].irr << 8;
    uint16_t isr = v->monitor.pic[0].isr | (uint16_t)v->monitor.pic[1].isr << 8;
    uint16_t imr = v->monitor.pic[0].imr | (uint16_t)v->monitor.pic[1].imr << 8;
    unsigned irq = sb->irq, cause = sb->causes, depth = v->dpmi.depth;
    bool vif = v86_vif(&v->monitor), pm = v->frame_pm;
    irq_restore(flags);
    klog_periodic("[dosvm] irq_wait vm=%u gen=%u n=%u ms=%llu irq=%u cause=%u vif=%u pm=%u depth=%u pc=%04x:%08x ax=%04x irr=%04x isr=%04x imr=%04x owed=%04x",
        v->info.key.id, v->info.key.generation, n, age, irq, cause, vif, pm, depth,
        cs, ip, ax, irr, isr, imr, owed);
    for (unsigned i = 0; i < 3 && i < DOSVM_PERF_TOP; i++) {
        const struct dosvm_hot_cost *q = &s->top_vector[i];
        if (q->count) klog_periodic("[dosvm] perf_vector vm=%u gen=%u n=%u window_ms=%u rank=%u path=%s vector=%02x calls=%u us=%llu",
            v->info.key.id, v->info.key.generation, n, s->ms, i + 1,
            q->id < 256 ? "int" : q->id < 512 ? "bios" : "pm",
            q->id & 255, q->count, perf_us(q->cycles));
    }
}
static void perf_live(struct dosvm *v, const struct dosvm_perf_sample *s, unsigned n,
                      const struct dosvm_disk_cost *disk)
{
    const struct dosvm_pm_flags_count *pm = &s->pm_flags;
    if (pm->pvi_checks) {
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_pvi vm=%u gen=%u n=%u checks=%u enabled=%u",
            v->info.key.id, v->info.key.generation, n, pm->pvi_checks, pm->pvi_returns);
        klog_periodic("[dosvm] pvi vm=%u gen=%u n=%u checks=%u enabled=%u",
            v->info.key.id, v->info.key.generation, n, pm->pvi_checks, pm->pvi_returns);
        static const char *const reasons[DOSVM_PVI_REFUSALS] = {
            "config", "state", "if_on", "pending", "recovery", "ownership", "prefix",
            "nonresident", "no_sti", "ss_load", "restore", "length", "no_cli"
        };
        for (unsigned i = 0; i < DOSVM_PVI_REFUSALS; i++) if (pm->pvi_refused[i]) {
            rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_pvi vm=%u gen=%u n=%u reason=%s refused=%u",
                v->info.key.id, v->info.key.generation, n, reasons[i], pm->pvi_refused[i]);
            klog_periodic("[dosvm] pvi vm=%u gen=%u n=%u reason=%s refused=%u",
                v->info.key.id, v->info.key.generation, n, reasons[i], pm->pvi_refused[i]);
        }
    }
    /* fx-claude-exitcost: the route ledger. checks: lean/trap-entry
     * decisions; lean/fast: exits those routes retired (vm_perf_remap,
     * vm_perf_checkpoint); one row per refusal reason seen. */
    bool lean_rows = pm->lean_checks || s->lean_exits || s->fast_exits;
    for (unsigned i = 0; i < DOSVM_LEAN_REFUSALS; i++) lean_rows |= pm->lean_refused[i] != 0;
    if (lean_rows) {
        /* lean: the lean route only; fast: the trap-entry route (perf.lean_exits
         * includes it, as vm_perf_remap reports). checks == lean + fast + refused. */
        uint32_t lean_only = s->lean_exits - s->fast_exits;
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_lean vm=%u gen=%u n=%u checks=%u lean=%u fast=%u",
            v->info.key.id, v->info.key.generation, n, pm->lean_checks, lean_only, s->fast_exits);
        klog_periodic("[dosvm] lean vm=%u gen=%u n=%u checks=%u lean=%u fast=%u",
            v->info.key.id, v->info.key.generation, n, pm->lean_checks, lean_only, s->fast_exits);
        static const char *const lean_reasons[DOSVM_LEAN_REFUSALS] = {
            "state", "hold", "idle", "network", "sb_irq", "resched", "dpmi", "mouse",
            "shadow", "pending", "dma", "return", "frame", "decode", "error"
        };
        for (unsigned i = 0; i < DOSVM_LEAN_REFUSALS; i++) if (pm->lean_refused[i]) {
            rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_lean vm=%u gen=%u n=%u reason=%s refused=%u",
                v->info.key.id, v->info.key.generation, n, lean_reasons[i], pm->lean_refused[i]);
            klog_periodic("[dosvm] lean vm=%u gen=%u n=%u reason=%s refused=%u",
                v->info.key.id, v->info.key.generation, n, lean_reasons[i], pm->lean_refused[i]);
        }
    }
    if (pm->cli || pm->sti || pm->pvi_returns || pm->pvi_gp) {
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_pm_flags vm=%u gen=%u n=%u cli=%u sti=%u cli_off=%u armed=%u pvi_returns=%u pvi_gp=%u",
            v->info.key.id, v->info.key.generation, n, pm->cli, pm->sti,
            pm->cli_off, pm->cli_armed, pm->pvi_returns, pm->pvi_gp);
        klog_periodic("[dosvm] pm_flags vm=%u gen=%u n=%u cli=%u sti=%u cli_off=%u armed=%u pvi_returns=%u pvi_gp=%u",
            v->info.key.id, v->info.key.generation, n, pm->cli, pm->sti,
            pm->cli_off, pm->cli_armed, pm->pvi_returns, pm->pvi_gp);
    }
    if (s->control_fast[0] || s->control_fast[1] || s->control_fast[2] || s->control_fast[3] || s->control_fast[9])
        klog_periodic("[dosvm] control_fast vm=%u gen=%u window_ms=%u flags=%u time=%u mouse=%u vme_returns=%u vme_if_min=%u vme_vip_gp=%u hooked=%u",
            v->info.key.id, v->info.key.generation, s->ms,
            s->control_fast[0], s->control_fast[1], s->control_fast[2],
            s->control_fast[3], s->control_fast[4], s->control_fast[5], s->control_fast[9]);
    if (s->control_fast[6] || s->control_fast[7] || s->control_fast[8])
        klog_periodic("[dosvm] control_refused vm=%u gen=%u window_ms=%u hooked=%u form=%u frame=%u",
            v->info.key.id, v->info.key.generation, s->ms,
            s->control_fast[6], s->control_fast[7], s->control_fast[8]);
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_disk vm=%u gen=%u n=%u reads=%u bytes=%llu writes=%u hm=%u/%u regions=%u",
        v->info.key.id, v->info.key.generation, n, disk->reads, disk->bytes, disk->writes,
        disk->hits, disk->misses, disk->regions);
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_disk vm=%u gen=%u n=%u part=lat bins=%u,%u,%u,%u,%u",
        v->info.key.id, v->info.key.generation, n, disk->latency[0], disk->latency[1],
        disk->latency[2], disk->latency[3], disk->latency[4]);
    uint32_t memory_flags = irq_save();
    struct dosvm_memory_cost m = v->perf.memory;
    irq_restore(memory_flags);
    if (m.queries) rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_mem vm=%u gen=%u n=%u queries=%u first=%u/%u latest=%u/%u",
        v->info.key.id, v->info.key.generation, n, m.queries, m.first_largest, m.first_total, m.largest, m.total);
    if (m.allocations) rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_mem vm=%u gen=%u n=%u allocs=%u request=%u after=%u/%u",
        v->info.key.id, v->info.key.generation, n, m.allocations, m.requested, m.after_largest, m.after_total);
    /* fx-wc2-ems: this window's LIM EMS work (struct dosvm_ems_count), only
     * when a program used EMS. route=rm/pm/call/stub: calls answered at the
     * first trap (V86 INT 67h, PM INT 67h, DPMI 0300h/0302h) and calls the
     * F100:0000 stub served (two exits each, three without VME);
     * map=requests/windows/ptes/same; move=Function 23 copies/KiB. */
    struct dosvm_ems_count ec = v->perf.ems, el = v->perf.last_ems;
    v->perf.last_ems = ec;
    if (ec.calls != el.calls) {
        uint32_t calls = ec.calls - el.calls, rm = ec.rm - el.rm, pm = ec.pm - el.pm, call = ec.call - el.call;
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_ems vm=%u gen=%u n=%u calls=%u route=%u/%u/%u/%u map=%u/%u/%u/%u move=%u/%llu us=%llu",
            v->info.key.id, v->info.key.generation, n, calls, rm, pm, call, calls - rm - pm - call,
            ec.maps - el.maps, ec.windows - el.windows, ec.ptes - el.ptes, ec.same - el.same,
            ec.moves - el.moves, (ec.move_bytes - el.move_bytes) >> 10, perf_us(ec.cycles - el.cycles));
    }
    unsigned id = v->info.key.id, gen = v->info.key.generation;
    /* f3-46 (contract D1): pool quota/commitment/residency/pins, page-in
     * waits and the guest IRQ delay split; cache and overlay index rows. */
    if (v->memory.pool.pages) {
        uint32_t page_flags = irq_save();
        struct vm_pool_stats ps = v->memory.pool.stats;
        uint32_t resident = v->memory.pool.resident, swapped = v->memory.pool.swapped, pinned = v->memory.pool.pinned;
        irq_restore(page_flags);
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_page vm=%u gen=%u n=%u mode=%s quota=%u resident=%u swapped=%u pinned=%u zero=%u in=%u in_err=%u out=%u clean=%u",
            id, gen, n, v->memory.pool.locked ? "locked" : "paged", v->memory.pool.pages, resident, swapped, pinned,
            ps.zero_fills, ps.page_ins, ps.page_in_errors, ps.pageouts, ps.clean_discards);
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_page vm=%u gen=%u n=%u part=wait waits=%u wait_us=%llu max_us=%u late=%u frame=%u dma=%u irq_ms=%llu/%llu/%llu",
            id, gen, n, ps.waits, ps.wait_us, ps.max_wait_us, ps.late_waits, ps.frame_waits, ps.dma_waits,
            ps.irq_page_ms, ps.irq_guest_if_ms, ps.irq_host_ms);
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_page vm=%u gen=%u n=%u part=cache pages=%u reclaimed=%u regrown=%u overlay_rows=%u",
            id, gen, n, v->read_pages, v->read_reclaimed, v->read_regrown, v->sector_count);
    }
    uint64_t wall = (uint64_t)s->ms * 1000, cpu = s->guest_us + s->monitor_us;
    /* fx-oplpoll: oplpoll=runs/reads/insns, the exits that retired an OPL
     * status-read run (dosvm_opl_poll.inc), the reads (exits saved) and the
     * instructions they retired; on this row, the one with room for it
     * within the 240-byte record (vm_perf_exits has 34 bytes left). */
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_cpu vm=%u gen=%u n=%u ms=%u guest_us=%llu monitor_us=%llu oplpoll=%u/%u/%u",
                  id, gen, n, s->ms, s->guest_us, s->monitor_us, s->oplpoll.runs, s->oplpoll.reads, s->oplpoll.insns);
    /* fx-wc2-pmflags: oplw=, the OPL index/data writes those runs retired
     * (vm_perf_cpu has no room left for a fourth field). */
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_share vm=%u gen=%u n=%u guest_permille=%llu monitor_permille=%llu off_cpu_us=%llu oplw=%u",
                  id, gen, n, wall ? s->guest_us * 1000 / wall : 0,
                  wall ? s->monitor_us * 1000 / wall : 0, wall > cpu ? wall - cpu : 0, s->oplpoll.writes);
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_chain vm=%u gen=%u n=%u cumulative=1 bios=%u iret=%u cache=%u/%u",
                  id, gen, n, v->dpmi.chain.bios, v->dpmi.chain.iret,
                  v->dpmi.chain.cache_hits, v->dpmi.chain.cache_misses);
    /* fx-dosvideo r2: a full-screen window's windowed-presenter rows are
     * all zero (T23 5aa45cc4); they give their slots to its stutter rows. */
    bool fs = (s->vga_mode >> 16) & 1u;
    if (!fs || s->frames || s->flips || s->harvests || s->pages || s->present_rate)
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_video vm=%u gen=%u n=%u frames=%u flips=%u harvests=%u pages=%u present_rate=%u",
                  id, gen, n, s->frames, s->flips, s->harvests, s->pages, s->present_rate);
    /* Compare steady-state windows before/after a port policy change.
     * These are measured exits, never an invented count of direct cycles. */
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_vga vm=%u gen=%u n=%u fullscreen=%u vbe=%u exits=%u us=%llu",
                  id, gen, n, (s->vga_mode>>16)&1u, s->vga_mode&0xFFFFu,
                  s->cost_count[DOSVM_COST_VGA_IO], s->cost_us[DOSVM_COST_VGA_IO]);
    if (!fs || s->present_us || s->harvest_us || s->rows)
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_present vm=%u gen=%u n=%u present_us=%llu harvest_us=%llu rows=%u",
                  id, gen, n, s->present_us, s->harvest_us, s->rows);
    /* t23-dosperf: presenter samples (PRESENT calls that sampled), VIDEO
     * wakes of WAIT_PRESENT and their dispatch delay (avg/max us). */
    if (!fs || s->present_samples || s->present_waits)
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_presenter vm=%u gen=%u n=%u samples=%u waits=%u wait_avg_us=%llu wait_max_us=%llu",
                  id, gen, n, s->present_samples, s->present_waits,
                  s->present_waits ? s->present_wait_us / s->present_waits : 0, s->present_wait_max_us);
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_remap vm=%u gen=%u n=%u remaps=%u remap_us=%llu batched=%u lean=%u dac=%u linear=%u",
                  id, gen, n, s->port_remaps, s->remap_us, s->batched, s->lean_exits, s->dac_batched, s->linear_direct);
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_exits vm=%u gen=%u n=%u gp=%u pf=%u db=%u timer=%u other=%u pm=%u",
                  id, gen, n, s->exits[0], s->exits[1], s->exits[2], s->exits[3], s->exits[4], s->exits[5]);
    /* fx-duke-t23: pit=E/D, the window's channel 0 periods E and the divisor D
     * now: the oscillator follows wall time, so E is about ms * 1193.182 / D
     * (Duke3D's slow spots: 65-80 % of that). One compact field keeps the
     * worst-case row within the 240-byte record (E per window fits 32 bits,
     * D is the 8254's 16-bit reload as programmed: 0 means 65536). */
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_service vm=%u gen=%u n=%u ticks=%u timer_us=%llu audio_us=%llu port_overflow=%u pit=%u/%u",
                  id, gen, n, s->ticks, s->timer_us, s->audio_us, s->port_overflow,
                  (unsigned)s->edges, (unsigned)(v->pit.channel[0].reload & 0xffffu));
    /* Reuse the short decoder checkpoint row: another row exceeds the
     * four-VM stalled-drain record budget; remap's row is already full. */
    /* fx-doomwin: fast= counts the lean exits retired at trap entry
     * (dosvm_trap_fast), a subset of vm_perf_remap lean=. */
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_checkpoint vm=%u gen=%u n=%u hits=%u segmented=%u fallback=%u dac_counted=%u fast=%u",
                         id, gen, n, s->return_hits, s->return_segmented, s->return_fallbacks, s->dac_counted,
                         s->fast_exits);
    if (!fs || s->return_armed || s->return_hits || s->return_expired || s->return_fallbacks ||
        s->return_reacquired || s->return_segmented)
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_tracker vm=%u gen=%u n=%u armed=%u hits=%u expired=%u fallback=%u reacquired=%u segmented=%u",
                         id, gen, n, s->return_armed, s->return_hits, s->return_expired,
                         s->return_fallbacks, s->return_reacquired, s->return_segmented);
    perf_if_live(v, n);
    for (unsigned i = 0; i < DOSVM_COST_COUNT; i++) if (s->cost_count[i])
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_cost vm=%u gen=%u n=%u cause=%s exits=%u us=%llu",
                      id, gen, n, perf_names[i], s->cost_count[i], s->cost_us[i]);
    for (unsigned i = 0; i < DOSVM_PERF_TOP; i++) {
        const struct dosvm_hot_cost *p = &s->top_port[i], *q = &s->top_vector[i];
        if (p->count) rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_port vm=%u gen=%u n=%u rank=%u port=%04x exits=%u us=%llu",
                      id, gen, n, i + 1, p->id, p->count, perf_us(p->cycles));
        if (q->count) rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_vector vm=%u gen=%u n=%u rank=%u path=%s vector=%02x ax=%04x calls=%u us=%llu",
                      id, gen, n, i + 1, q->id < 256 ? "int" : q->id < 512 ? "bios" : "pm",
                      q->id & 255, q->ax, q->count, perf_us(q->cycles));
    }
    perf_sb_wait_live(v, s, n);
    perf_cadence_live(v, n, fs);
}

/* fx-dosvideo round 2: the window's stutter rows. Every producer reads
 * cad.bank and writes that bank in one IF-clear section, so on this
 * uniprocessor one store detaches the bank: no IF-clear work is added to
 * the report (f3-31). The detached bank is read, formatted and cleared
 * with IF set; buckets close at switches only. */
/* fx-duke3dperf round 3: vm_perf_preempt, the window's preemptions of the
 * full-screen VM by the scheduler's reason, and the foreground slice counters
 * (task.c sched_fg_snapshot, deltas: slices, background turns, picks that kept
 * ordinary work waiting, device turns inside a slice, the longest slice in
 * ticks since boot); vm_perf_preempt_by, the four tasks that preempted it most
 * (name#id:reason:count/summed ready wait in us) and the rest. Two rows only
 * while the VM holds the full screen, in place of the presenter rows the full
 * screen skips (perf_disk_live), so the f1-86 four-VM budget holds. */
static const char *const pre_reason_names[DOSVM_PRE_REASONS] = {
    "none", "svc", "sb", "starved", "dev", "boost", "share", "over", "present", "focus", "fwd", "order", "idle",
    "r13", "r14", "r15" };
static void perf_preempt_live(struct dosvm *v, const struct dosvm_cad_window *c, unsigned n)
{
    static struct sched_fg_stats base;
    struct sched_fg_stats fg = {0};
    if (sched_fg_snapshot) sched_fg_snapshot(&fg);
    const uint32_t *r = c->pre_reason;
    unsigned id = v->info.key.id, gen = v->info.key.generation;
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_preempt vm=%u gen=%u n=%u pre=%u svc=%u sb=%u starved=%u dev=%u boost=%u share=%u over=%u present=%u other=%u fg=%u/%u/%u/%u/%u",
        id, gen, n, c->ready.count, r[SCHED_PICK_SERVICE], r[SCHED_PICK_AUDIO_IRQ], r[SCHED_PICK_STARVED], r[SCHED_PICK_DEVICE],
        r[SCHED_PICK_BOOST], r[SCHED_PICK_SHARE], r[SCHED_PICK_OVER_VM], r[SCHED_PICK_PRESENT],
        r[SCHED_PICK_NONE] + r[SCHED_PICK_FOCUS] + r[SCHED_PICK_FORWARD] + r[SCHED_PICK_ORDER] + r[SCHED_PICK_IDLE],
        fg.slices - base.slices, fg.background_turns - base.background_turns, fg.deferred - base.deferred,
        fg.device_turns - base.device_turns, fg.slice_max);
    base = fg;
    /* The four largest counts, in order, by selection (no sort buffer);
     * an unused slot prints none#0:none:0/0. */
    const struct dosvm_pre_task *top[4] = {0};
    static const struct dosvm_pre_task empty = {.name = "none"};
    uint8_t taken = 0;
    for (unsigned k = 0; k < 4; k++) {
        unsigned best = DOSVM_PRE_TASKS;
        for (unsigned i = 0; i < DOSVM_PRE_TASKS; i++)
            if (c->pre_task[i].count && !(taken & (1u << i)) &&
                (best == DOSVM_PRE_TASKS || c->pre_task[i].count > c->pre_task[best].count)) best = i;
        if (best < DOSVM_PRE_TASKS) { taken |= (uint8_t)(1u << best); top[k] = &c->pre_task[best]; }
        else top[k] = &empty;
    }
    uint32_t rest = c->pre_other;
    for (unsigned i = 0; i < DOSVM_PRE_TASKS; i++) if (!(taken & (1u << i))) rest += c->pre_task[i].count;
#define PRE_TOP(e) (e)->name[0] ? (e)->name : "none", (unsigned)(e)->id, \
        pre_reason_names[(e)->reason < DOSVM_PRE_REASONS ? (e)->reason : 0], (e)->count, (unsigned long long)perf_us((e)->wait)
    rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_preempt_by vm=%u gen=%u n=%u top=%s#%u:%s:%u/%llu,%s#%u:%s:%u/%llu,%s#%u:%s:%u/%llu,%s#%u:%s:%u/%llu rest=%u",
        id, gen, n, PRE_TOP(top[0]), PRE_TOP(top[1]), PRE_TOP(top[2]), PRE_TOP(top[3]), rest);
#undef PRE_TOP
}
static uint32_t cad_permille(uint64_t run, uint64_t length)
{ return length ? (uint32_t)(run * 1000u / length) : 0; }
static void perf_cadence_live(struct dosvm *v, unsigned n, bool fullscreen)
{
    unsigned bank = v->cad.bank;
    __atomic_store_n(&v->cad.bank, bank ^ 1u, __ATOMIC_SEQ_CST);
    struct dosvm_cad_window *c = &v->cad.w[bank];
    /* Only a VM that held the full screen in this window reports: one VM
     * at a time, within the f1-86 stalled-drain slot budget together with
     * the zero windowed-presenter rows it skips (perf_disk_live). */
    if (fullscreen || c->frame_samples) {
        unsigned id = v->info.key.id, gen = v->info.key.generation;
        const struct dosvm_cad_hist *r = &c->ready;
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_sched vm=%u gen=%u n=%u run=%u/%u/%u/%u pre=%u wait_ms=%llu/%llu hist=%u,%u,%u,%u,%u by=%s#%u blk=%u/%llu",
            id, gen, n, c->buckets ? cad_permille(c->min_run, c->min_len) : 0, cad_permille(c->sum_run, c->sum_len),
            c->buckets ? cad_permille(c->max_run, c->max_len) : 0, c->buckets,
            r->count, perf_us(r->sum) / 1000, perf_us(r->max) / 1000, r->bins[0], r->bins[1], r->bins[2], r->bins[3], r->bins[4],
            c->by_name[0] ? c->by_name : "none", c->by_id, c->blocks, perf_us(c->block_max) / 1000);
        if (fullscreen) perf_preempt_live(v, c, n);
        if (c->irq[0].count || c->irq[1].count) {
            const struct dosvm_cad_hist *a = &c->irq[0], *b = &c->irq[1];
            rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_irqlat vm=%u gen=%u n=%u irq0=%u/%llu/%llu h0=%u,%u,%u,%u,%u sb=%u:%u/%llu/%llu hsb=%u,%u,%u,%u,%u",
                id, gen, n, a->count, a->count ? perf_us(a->sum) / a->count : 0, perf_us(a->max),
                a->bins[0], a->bins[1], a->bins[2], a->bins[3], a->bins[4],
                v->audio.sb.irq, b->count, b->count ? perf_us(b->sum) / b->count : 0, perf_us(b->max),
                b->bins[0], b->bins[1], b->bins[2], b->bins[3], b->bins[4]);
        }
        if (c->ifs.count || c->ifs_declined) {
            const struct dosvm_cad_hist *f = &c->ifs;
            rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_ifs vm=%u gen=%u n=%u reads=%u bytes=%llu us=%llu max_us=%llu hist=%u,%u,%u,%u,%u declined=%u declined_us=%llu",
                id, gen, n, f->count, (unsigned long long)c->ifs_bytes, perf_us(f->sum), perf_us(f->max),
                f->bins[0], f->bins[1], f->bins[2], f->bins[3], f->bins[4], c->ifs_declined, perf_us(c->ifs_declined_cycles));
        }
        if (c->frame_samples)
            rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_frames vm=%u gen=%u n=%u samples=%u gap_max_ms=%llu updates=%u frames=%u int_ms=%llu/%llu hist=%u,%u,%u,%u,%u,%u",
                id, gen, n, c->frame_samples, perf_us(c->frame_gap_max) / 1000, c->frame_updates, c->frames,
                c->frame_intervals ? perf_us(c->frame_int_sum) / 1000 / c->frame_intervals : 0, perf_us(c->frame_int_max) / 1000,
                c->frame_bins[0], c->frame_bins[1], c->frame_bins[2], c->frame_bins[3], c->frame_bins[4], c->frame_bins[5]);
        if (c->site_len || c->pit_run) {
            char hex[2 * sizeof(c->site_bytes) + 1];
            static const char digits[] = "0123456789abcdef";
            unsigned len = c->site_len < sizeof(c->site_bytes) ? c->site_len : sizeof(c->site_bytes);
            for (unsigned i = 0; i < len; i++) {
                hex[2 * i] = digits[c->site_bytes[i] >> 4]; hex[2 * i + 1] = digits[c->site_bytes[i] & 15];
            }
            hex[2 * len] = 0;
            rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_site vm=%u gen=%u n=%u port=%02x hits=%u run=%u %s=%04x:%08x bytes=%s",
                id, gen, n, c->site_port, c->site_hits, c->pit_run, c->site_pm ? "pm" : "rm", c->site_cs, c->site_eip, hex);
        }
    }
    /* fx-war2cur: pointer reports received (in) against event-handler calls
     * delivered (out), reports folded into another report's call (merged),
     * INT33 reads (polls), report-to-call latency avg/max, the longest
     * handler run, and the report/call interval histograms (hin/hout:
     * <4,4-10,10-20,20-50,50-250 ms). In a window or full screen; only the
     * focused VM receives pointer input, so one VM writes this row. */
    if (c->mouse_reports || c->mouse_callbacks || c->mouse_polls)
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_mouse vm=%u gen=%u n=%u in=%u merged=%u out=%u polls=%u lat_us=%llu/%llu cb_us=%llu hin=%u,%u,%u,%u,%u hout=%u,%u,%u,%u,%u",
            v->info.key.id, v->info.key.generation, n, c->mouse_reports, c->mouse_merged, c->mouse_callbacks, c->mouse_polls,
            c->mouse_lat_count ? perf_us(c->mouse_lat_sum) / c->mouse_lat_count : 0, perf_us(c->mouse_lat_max),
            perf_us(c->mouse_cb_max), c->mouse_in_bins[0], c->mouse_in_bins[1], c->mouse_in_bins[2], c->mouse_in_bins[3],
            c->mouse_in_bins[4], c->mouse_out_bins[0], c->mouse_out_bins[1], c->mouse_out_bins[2], c->mouse_out_bins[3],
            c->mouse_out_bins[4]);
    memset(c, 0, sizeof(*c));
}
/* disk=false (fx-accdos): a window fx-t23logs D2 leaves out of the boot log
 * outside a selected run still reaches the serial wire, every 2 s. */
static void perf_periodic(struct dosvm *v, const struct dosvm_perf_sample *s, bool disk)
{
    void (*publish)(const char *, ...) = disk ? klog_periodic : klog_wire;
    uint32_t id = v->info.key.id, gen = v->info.key.generation;
    uint64_t exits = 0;
    for (unsigned i = 0; i < 5; i++) exits += s->exits[i]; /* pm overlaps */
    publish("[dosvm] perf vm=%u gen=%u exits=%llu gp=%u pf=%u db=%u timer=%u other=%u pm=%u busy_pm=%u idle_2f=%u idle_28=%u idle_16=%u idle_hlt=%u",
        id, gen, exits, s->exits[0], s->exits[1], s->exits[2], s->exits[3], s->exits[4], s->exits[5],
        s->busy_permille, s->idle_count[DOSVM_IDLE_2F], s->idle_count[DOSVM_IDLE_28],
        s->idle_count[DOSVM_IDLE_16], s->idle_count[DOSVM_IDLE_HLT]);
    for (unsigned i = 0; i < 3 && i < DOSVM_PERF_TOP; i++) {
        const struct dosvm_hot_cost *p = &s->top_port[i];
        if (p->count) publish("[dosvm] perf_port vm=%u port=%04x exits=%u us=%llu",
            id, p->id, p->count, perf_us(p->cycles));
    }
    unsigned top = 0;
    for (unsigned i = 1; i < DOSVM_COST_COUNT; i++)
        if (s->cost_us[i] > s->cost_us[top] ||
            (s->cost_us[i] == s->cost_us[top] && s->cost_count[i] > s->cost_count[top])) top = i;
    /* fx-dosvm-beta1: the window's hottest software interrupt (its latest
     * AX) and IRQ 0 deliveries ride on this row: a separate row per window
     * would exceed the four-VM stalled-drain record budget (f1-86). */
    const struct dosvm_hot_cost *hot = &s->top_vector[0];
    if (!hot->count) publish("[dosvm] perf_cost vm=%u cause=%s exits=%u us=%llu",
        id, perf_names[top], s->cost_count[top], s->cost_us[top]);
    else publish("[dosvm] perf_cost vm=%u cause=%s exits=%u us=%llu path=%s vector=%02x ax=%04x calls=%u vector_us=%llu irq0=%u",
        id, perf_names[top], s->cost_count[top], s->cost_us[top], hot->id < 256 ? "int" : hot->id < 512 ? "bios" : "pm",
        hot->id & 255, hot->ax, hot->count, perf_us(hot->cycles), s->irqs[0]);
    /* fx-t34-dos: cumulative ticks whose VM clock turn ran on the VM's own
     * worker (no vm-clock dispatch) and ticks that woke the vm-clock task,
     * when they changed (the periodic serial and boot-log budgets count
     * rows: contention_budget_test, dosvm_perf_irq_test). */
    if (v->clock_inline_ticks + v->clock_signal_ticks != v->perf.clock_seen) {
        v->perf.clock_seen = v->clock_inline_ticks + v->clock_signal_ticks;
        publish("[dosvm] clock vm=%u inline=%u signalled=%u", id, v->clock_inline_ticks, v->clock_signal_ticks);
    }
    /* fx-t34-dos: cumulative INT 21h 3Fh/42h answered by the monitor (no
     * V86 kernel entry) and declined to the kernel, when they changed. */
    struct dosvm_unified_info u;
    if (dosvm_file_unified_info && dosvm_file_unified_info(v, &u) &&
        u.fast_reads + u.fast_seeks + u.fast_declined != v->perf.ifs_fast_seen) {
        v->perf.ifs_fast_seen = u.fast_reads + u.fast_seeks + u.fast_declined;
        publish("[dosvm] ifs_fast vm=%u reads=%u seeks=%u bytes=%llu declined=%u gate_reads=%u",
            id, u.fast_reads, u.fast_seeks, (unsigned long long)u.fast_bytes, u.fast_declined, u.reads - u.fast_reads);
    }
}

/* fx-exitcost: the window's DOSVM_PHASE_ROWS costliest causes, each with
 * its sampled exits by route (exits=fast/lean/ordinary) and the average
 * nanoseconds of a sampled exit in each phase (ns=entry/dispatch/handler/
 * tail/return, enum dosvm_exit_phase). Formatted after the bank is
 * detached, IF enabled; one row stays within the 240-byte record. */
static void perf_phase_live(struct dosvm *v, const struct dosvm_perf_sample *s, unsigned n,
                            const struct dosvm_phase_cost phase[DOSVM_COST_COUNT])
{
    bool shown[DOSVM_COST_COUNT] = {0};
    for (unsigned row = 0; row < DOSVM_PHASE_ROWS; row++) {
        unsigned top = DOSVM_COST_COUNT;
        for (unsigned i = 0; i < DOSVM_COST_COUNT; i++) {
            const struct dosvm_phase_cost *c = &phase[i];
            if (shown[i] || !(c->exits[0] + c->exits[1] + c->exits[2])) continue;
            if (top == DOSVM_COST_COUNT || s->cost_us[i] > s->cost_us[top]) top = i;
        }
        if (top == DOSVM_COST_COUNT) return;
        shown[top] = true;
        const struct dosvm_phase_cost *c = &phase[top];
        uint32_t sampled = c->exits[0] + c->exits[1] + c->exits[2];
        uint64_t ns[DOSVM_PHASES];
        for (unsigned i = 0; i < DOSVM_PHASES; i++)
            ns[i] = c->cycles[i] * 1000000u / g_tsc_per_ms / sampled;
        rec_diag_disk_bootlog(dosvm_probe(v), "group=vm_perf_phase vm=%u gen=%u n=%u cause=%s exits=%u/%u/%u ns=%llu/%llu/%llu/%llu/%llu",
            v->info.key.id, v->info.key.generation, n, perf_names[top], c->exits[0], c->exits[1], c->exits[2],
            ns[0], ns[1], ns[2], ns[3], ns[4]);
    }
}
static void perf_disk_report(struct dosvm *v)
{
    if (!g_tsc_per_ms || g_ticks - v->perf.report_tick < DOSVM_PERF_INTERVAL) return;
    uint32_t flags = irq_save();
    /* Report only from preemptible task context, including native STATUS. */
    if (!(flags & 0x200) || !g_tsc_per_ms || v->perf.reporting ||
        g_ticks - v->perf.report_tick < DOSVM_PERF_INTERVAL) {
        irq_restore(flags); return;
    }
    if (crit_label) crit_label("dosvm_perf_snapshot");
    v->perf.reporting = true;
    /* STATUS must not restart a suspended VM clock. Only close the current
     * phase here; ranking, clearing, deltas and all divisions follow IF restore.
     * The critical work is bounded by sizeof(raw), independent of table use. */
    if (perf_current == v) perf_phase(v, v->perf.phase);
    struct dosvm_perf_interval *bank = &v->perf.interval[v->perf.active_interval];
    struct dosvm_perf_raw *r = &bank->raw;
    uint64_t tick = g_ticks;
    r->ms = (uint32_t)(tick - v->perf.report_tick);
    r->frames = v->video_frames; r->starts = v->video_starts;
    r->present_rate = v->video_present_rate;
    r->vga_mode = v->vbe_mode | ((uint32_t)v->fullscreen<<16);
    /* Idle API counters stay cumulative. Each reporter owns its previous copy;
     * neither the five-second disk nor two-second UART window consumes them. */
    r->edges = v->pit.edges; r->idle_blocks = v->idle.blocks;
    memcpy(r->idle_count, v->idle.count, sizeof(r->idle_count));
    memcpy(r->irqs, v->monitor.stats.delivered, sizeof(r->irqs));
    memcpy(r->insn, v->monitor.stats.insn, sizeof(r->insn));
#define CAPTURE(field) r->field = v->perf.field
    CAPTURE(harvests); CAPTURE(direct_pages); CAPTURE(trapped_bytes);
    CAPTURE(converted_bytes); CAPTURE(rows); CAPTURE(port_remaps);
    CAPTURE(burst_insn); CAPTURE(latch_read_windows); CAPTURE(batched);
    CAPTURE(lean_exits); CAPTURE(dac_batched); CAPTURE(dac_counted); CAPTURE(linear_direct);
    CAPTURE(fast_exits);
    memcpy(r->control_fast, v->perf.control_fast, sizeof(r->control_fast));
    CAPTURE(pm_flags);
    CAPTURE(port_overflow); CAPTURE(ticks);
    CAPTURE(present_waits); CAPTURE(present_wait_cycles); CAPTURE(present_wait_max_cycles);
    r->present_samples = v->present_samples;
    v->perf.present_wait_max_cycles = 0;
    CAPTURE(return_hits); CAPTURE(return_segmented); CAPTURE(return_fallbacks);
    CAPTURE(return_armed); CAPTURE(return_expired); CAPTURE(return_reacquired);
    CAPTURE(guest_cycles); CAPTURE(monitor_cycles); CAPTURE(present_cycles);
    CAPTURE(harvest_cycles); CAPTURE(log_cycles); CAPTURE(remap_cycles);
    CAPTURE(timer_cycles); CAPTURE(audio_cycles);
#undef CAPTURE
#define CAPTURE_ARRAY(field) memcpy(r->field, v->perf.field, sizeof(r->field))
    CAPTURE_ARRAY(exits); CAPTURE_ARRAY(cost_count); CAPTURE_ARRAY(cost_cycles);
    CAPTURE_ARRAY(port_count); CAPTURE_ARRAY(port_exits);
    CAPTURE_ARRAY(port_cycles); CAPTURE_ARRAY(port_exit_cycles);
#undef CAPTURE_ARRAY
    v->perf.port_overflow = 0;
    v->perf.report_tick = tick;
    /* The spare bank was cleared by the previous reporter (or VM init).
     * Producers can run as soon as the bank index is published. reporting
     * excludes a second reporter until this detached bank is cleared. */
    v->perf.active_interval ^= 1u;
    irq_restore(flags);
    /* fx-oplpoll: read after the IRQ-off capture (its block bound, f3-31,
     * has no room): only this VM's #GP exits change these counters, and a
     * word read skews the window boundary by at most an exit, never a count. */
    r->oplpoll = v->perf.oplpoll;
#define DELTA(field, last) (r->field - v->perf.last)
    struct dosvm_perf_sample *s = &v->perf.sample[perf_sample_slot(v->perf.sample_count)];
    *s = (struct dosvm_perf_sample){
        .vga_mode = r->vga_mode,
        .ms = r->ms,
        .present_rate = r->present_rate,
        .frames = r->frames - v->perf.last_frames, .flips = r->starts - v->perf.last_starts,
        .harvests = DELTA(harvests, last_harvests), .pages = DELTA(direct_pages, last_pages),
        .converted = DELTA(converted_bytes, last_converted), .rows = DELTA(rows, last_rows),
        .trapped = DELTA(trapped_bytes, last_trapped), .guest_us = perf_us(DELTA(guest_cycles, last_guest)),
        .monitor_us = perf_us(DELTA(monitor_cycles, last_monitor)), .log_us = perf_us(DELTA(log_cycles, last_log)),
        .present_us = perf_us(DELTA(present_cycles, last_present)),
        .harvest_us = perf_us(DELTA(harvest_cycles, last_harvest)), .edges = r->edges - v->perf.last_edges
    };
    s->return_hits = DELTA(return_hits, last_return_hits);
    s->return_segmented = DELTA(return_segmented, last_return_segmented);
    s->return_fallbacks = DELTA(return_fallbacks, last_return_fallbacks);
    v->perf.last_return_hits = r->return_hits;
    v->perf.last_return_segmented = r->return_segmented;
    v->perf.last_return_fallbacks = r->return_fallbacks;
    s->return_armed = DELTA(return_armed, last_return_armed);
    s->return_expired = DELTA(return_expired, last_return_expired);
    s->return_reacquired = DELTA(return_reacquired, last_return_reacquired);
    v->perf.last_return_armed = r->return_armed;
    v->perf.last_return_expired = r->return_expired;
    v->perf.last_return_reacquired = r->return_reacquired;
    s->present_samples = r->present_samples - v->perf.last_present_samples;
    s->present_waits = DELTA(present_waits, last_present_waits);
    s->present_wait_us = perf_us(DELTA(present_wait_cycles, last_present_wait_cycles));
    s->present_wait_max_us = perf_us(r->present_wait_max_cycles);
    v->perf.last_present_samples = r->present_samples; v->perf.last_present_waits = r->present_waits;
    v->perf.last_present_wait_cycles = r->present_wait_cycles;
    s->ticks = DELTA(ticks, last_ticks); s->timer_us = perf_us(DELTA(timer_cycles, last_timer));
    s->audio_us = perf_us(DELTA(audio_cycles, last_audio));
    v->perf.last_ticks = r->ticks; v->perf.last_timer = r->timer_cycles;
    v->perf.last_audio = r->audio_cycles;
    for (unsigned i = 0; i < DOSVM_PERF_PORTS; i++) perf_top(s->top_port, bank->ports[i]);
    for (unsigned path = 0; path < 3; path++) for (unsigned i = 0; i < 256; i++)
        perf_top(s->top_vector, bank->vectors[path][i]);
    s->port_overflow = r->port_overflow;
    s->port_remaps = DELTA(port_remaps, last_port_remaps);
    s->remap_us = perf_us(DELTA(remap_cycles, last_remap));
    s->burst_insn = DELTA(burst_insn, last_burst_insn);
    s->latch_read_windows = DELTA(latch_read_windows, last_latch_read_windows);
    for (unsigned i = 0; i < DOSVM_VGA_REGS; i++) {
        s->port_count[i] = r->port_count[i] - v->perf.last_port_count[i];
        s->port_exits[i] = r->port_exits[i] - v->perf.last_port_exits[i];
        s->port_us[i] = perf_us(r->port_cycles[i] - v->perf.last_port_cycles[i]);
        s->port_exit_us[i] = perf_us(r->port_exit_cycles[i] - v->perf.last_port_exit_cycles[i]);
        v->perf.last_port_count[i] = r->port_count[i];
        v->perf.last_port_exits[i] = r->port_exits[i];
        v->perf.last_port_cycles[i] = r->port_cycles[i];
        v->perf.last_port_exit_cycles[i] = r->port_exit_cycles[i];
    }
    v->perf.last_port_remaps = r->port_remaps; v->perf.last_remap = r->remap_cycles;
    v->perf.last_burst_insn = r->burst_insn; v->perf.last_latch_read_windows = r->latch_read_windows;
    s->batched = DELTA(batched, last_batched);
    s->lean_exits = DELTA(lean_exits, last_lean_exits);
    s->fast_exits = DELTA(fast_exits, last_fast_exits);
    v->perf.last_fast_exits = r->fast_exits;
    for (unsigned i = 0; i < ARRAY_SIZE(s->control_fast); i++) {
        s->control_fast[i] = r->control_fast[i] - v->perf.last_control_fast[i];
        v->perf.last_control_fast[i] = r->control_fast[i];
    }
#define PM_DELTA(field) s->pm_flags.field = r->pm_flags.field - v->perf.last_pm_flags.field
    PM_DELTA(cli); PM_DELTA(sti); PM_DELTA(cli_off); PM_DELTA(cli_armed);
    PM_DELTA(pvi_returns); PM_DELTA(pvi_gp);
    PM_DELTA(pvi_checks);
    for (unsigned i = 0; i < DOSVM_PVI_REFUSALS; i++) PM_DELTA(pvi_refused[i]);
    PM_DELTA(lean_checks);
    for (unsigned i = 0; i < DOSVM_LEAN_REFUSALS; i++) PM_DELTA(lean_refused[i]);
#undef PM_DELTA
    v->perf.last_pm_flags = r->pm_flags;
    s->oplpoll.runs = r->oplpoll.runs - v->perf.last_oplpoll.runs;
    s->oplpoll.reads = r->oplpoll.reads - v->perf.last_oplpoll.reads;
    s->oplpoll.insns = r->oplpoll.insns - v->perf.last_oplpoll.insns;
    s->oplpoll.writes = r->oplpoll.writes - v->perf.last_oplpoll.writes;
    v->perf.last_oplpoll = r->oplpoll;
    s->dac_batched = DELTA(dac_batched, last_dac_batched);
    s->dac_counted = DELTA(dac_counted, last_dac_counted);
    v->perf.last_dac_counted = r->dac_counted;
    s->linear_direct = DELTA(linear_direct, last_linear_direct);
    v->perf.last_lean_exits = r->lean_exits; v->perf.last_dac_batched = r->dac_batched;
    v->perf.last_linear_direct = r->linear_direct;
    s->idle_blocks = r->idle_blocks - v->perf.last_idle_blocks;
    v->perf.last_idle_blocks = r->idle_blocks;
    s->idle_reasons = 0;
    for (unsigned i = 0; i < DOSVM_IDLE_REASONS; i++) {
        s->idle_count[i] = r->idle_count[i] - v->perf.last_idle_count[i];
        v->perf.last_idle_count[i] = r->idle_count[i];
        if (s->idle_count[i]) s->idle_reasons |= 1u << i;
    }
    uint64_t wall_us = (uint64_t)s->ms * 1000u;
    uint64_t busy = wall_us ? (s->guest_us + s->monitor_us) * 1000u / wall_us : 0;
    s->busy_permille = v->idle.busy_permille = busy < 1000 ? (uint32_t)busy : 1000;
    v->perf.last_batched = r->batched;
    for (unsigned i = 0; i < DOSVM_COST_COUNT; i++) {
        s->cost_count[i] = r->cost_count[i] - v->perf.last_cost_count[i];
        s->cost_us[i] = perf_us(r->cost_cycles[i] - v->perf.last_cost_cycles[i]);
        v->perf.last_cost_count[i] = r->cost_count[i];
        v->perf.last_cost_cycles[i] = r->cost_cycles[i];
    }
    for (unsigned i = 0; i < 6; i++) s->exits[i] = r->exits[i] - v->perf.last_exits[i];
    for (unsigned i = 0; i < 16; i++) s->irqs[i] = r->irqs[i] - v->perf.last_irqs[i];
    for (unsigned i = 0; i < V86_INSNS; i++) {
        uint64_t count = r->insn[i];
        s->insn[i] = count - v->perf.last_insn[i];
        v->perf.last_insn[i] = count;
    }
    v->perf.last_frames = r->frames; v->perf.last_starts = r->starts;
    v->perf.last_harvests = r->harvests; v->perf.last_pages = r->direct_pages;
    v->perf.last_converted = r->converted_bytes; v->perf.last_rows = r->rows;
    v->perf.last_trapped = r->trapped_bytes;
    memcpy(v->perf.last_exits, r->exits, sizeof(r->exits));
    memcpy(v->perf.last_irqs, r->irqs, sizeof(r->irqs)); v->perf.last_edges = r->edges;
    v->perf.last_guest = r->guest_cycles; v->perf.last_monitor = r->monitor_cycles;
    v->perf.last_present = r->present_cycles; v->perf.last_log = r->log_cycles;
    v->perf.last_harvest = r->harvest_cycles;
    memset(bank->ports, 0, sizeof(bank->ports));
    memset(bank->vectors, 0, sizeof(bank->vectors));
    unsigned n = ++v->perf.sample_count;
    /* IF is restored before ranking, formatting and publication. reporting prevents a
     * preempting STATUS call from overwriting this sample during emission. */
    uint64_t begin = dosvm_perf_clock();
    /* fx-t23logs D2: every window under evidence, otherwise the first ones
     * and one a minute (the sample itself is always taken). */
    if (rec_active() || n <= DOSVM_PERF_LOG_FIRST || !(n % DOSVM_PERF_LOG_EVERY)) {
        perf_live(v, s, n, &bank->disk);
        perf_phase_live(v, s, n, bank->phase);
    }
    memset(&bank->disk, 0, sizeof(bank->disk));
    memset(bank->phase, 0, sizeof(bank->phase));
    v->perf.log_cycles += dosvm_perf_clock() - begin;
    v->perf.reporting = false;
#undef DELTA
}

/* The serial counter snapshot is independent of the five-second disk banks
 * and leaves the cumulative idle counters and disk baselines untouched.
 * Only fixed raw fields and a bank index are touched with IF clear. */
static void perf_serial_report(struct dosvm *v) {
    if (!g_tsc_per_ms || g_ticks-v->perf.serial.tick<DOSVM_SERIAL_INTERVAL) return;
    struct {
        uint32_t exits[6],idle[DOSVM_IDLE_REASONS],count[DOSVM_COST_COUNT],irq0;
        uint64_t cost[DOSVM_COST_COUNT],guest,monitor,tick;
    } raw;
    uint32_t flags=irq_save();
    if (!(flags&0x200) || !g_tsc_per_ms || v->perf.serial.reporting ||
        g_ticks-v->perf.serial.tick<DOSVM_SERIAL_INTERVAL) { irq_restore(flags); return; }
    if (crit_label) crit_label("dosvm_serial_snapshot");
    v->perf.serial.reporting=true;
    if (perf_current==v) perf_phase(v,v->perf.phase);
    memcpy(raw.exits,v->perf.exits,sizeof(raw.exits));
    memcpy(raw.idle,v->idle.count,sizeof(raw.idle));
    memcpy(raw.count,v->perf.cost_count,sizeof(raw.count));
    memcpy(raw.cost,v->perf.cost_cycles,sizeof(raw.cost));
    raw.guest=v->perf.guest_cycles; raw.monitor=v->perf.monitor_cycles; raw.tick=g_ticks;
    raw.irq0=v->monitor.stats.delivered[0];
    struct dosvm_hot_cost *ports=v->perf.serial.ports[v->perf.serial.active];
    struct dosvm_hot_cost *vectors=v->perf.serial.vectors[v->perf.serial.active];
    v->perf.serial.active^=1u;
    irq_restore(flags);
    struct dosvm_perf_sample s={0};
    s.ms=(uint32_t)(raw.tick-v->perf.serial.tick);
    for (unsigned i=0;i<6;i++) { s.exits[i]=raw.exits[i]-v->perf.serial.exits[i]; v->perf.serial.exits[i]=raw.exits[i]; }
    for (unsigned i=0;i<DOSVM_IDLE_REASONS;i++) { s.idle_count[i]=raw.idle[i]-v->perf.serial.idle[i]; v->perf.serial.idle[i]=raw.idle[i]; }
    for (unsigned i=0;i<DOSVM_COST_COUNT;i++) {
        s.cost_count[i]=raw.count[i]-v->perf.serial.cost_count[i];
        s.cost_us[i]=perf_us(raw.cost[i]-v->perf.serial.cost_cycles[i]);
        v->perf.serial.cost_count[i]=raw.count[i]; v->perf.serial.cost_cycles[i]=raw.cost[i];
    }
    uint64_t cpu=perf_us(raw.guest-v->perf.serial.guest)+perf_us(raw.monitor-v->perf.serial.monitor);
    uint64_t busy=s.ms ? cpu/s.ms : 0;
    s.busy_permille=busy<1000 ? (uint32_t)busy : 1000;
    v->perf.serial.guest=raw.guest; v->perf.serial.monitor=raw.monitor; v->perf.serial.tick=raw.tick;
    for (unsigned i=0;i<DOSVM_PERF_PORTS;i++) perf_top(s.top_port,ports[i]);
    memset(ports,0,sizeof(v->perf.serial.ports[0]));
    for (unsigned i=0;i<DOSVM_SERIAL_VECTORS;i++) perf_top(s.top_vector,vectors[i]);
    memset(vectors,0,sizeof(v->perf.serial.vectors[0]));
    s.irqs[0]=raw.irq0-v->perf.serial.irq0; v->perf.serial.irq0=raw.irq0;
    uint64_t begin=dosvm_perf_clock();
    /* fx-t23logs D2 cadence for the boot log, as the five-second banks;
     * the serial wire keeps every window (fx-accdos: acc-t23 waits on them). */
    unsigned w=++v->perf.serial.windows;
    perf_periodic(v,&s,rec_active() || w<=DOSVM_SERIAL_LOG_FIRST || !(w%DOSVM_SERIAL_LOG_EVERY));
    v->perf.log_cycles+=dosvm_perf_clock()-begin;
    v->perf.serial.reporting=false;
}
void dosvm_perf_report(struct dosvm *v) {
    if (v->perf.reporting || v->perf.serial.reporting) return;
    perf_disk_report(v);
    perf_serial_report(v);
}

static void file_trace_record(struct dosvm *v,const char *format,...) {
    char line[180]; va_list args; va_start(args,format);
    int n=kvsnprintf(line,sizeof(line),format,args); va_end(args);
    if (n<0 || n>=(int)sizeof(line)) { v->files->dropped++;return; }
    if (rec_dos_trace) rec_dos_trace(dosvm_probe(v),line);
    else if (rec_active()) rec_emit(dosvm_probe(v),"DATA","%s",line);
    else rec_diag_disk_bootlog(dosvm_probe(v),"%s",line);
}
void dosvm_file_dump(struct dosvm *v) {
    if (!v->files || !dos_file_trace_pop) return;
    uint32_t flags=irq_save();
    if (v->file_trace_busy) { irq_restore(flags);return; }
    v->file_trace_busy=true;irq_restore(flags);
    struct dos_file_trace r;
    while (dos_file_trace_pop(v->files,&r)) {
        unsigned long long record=++v->file_trace_exported;
        file_trace_record(v,"group=dos_api vm=%u gen=%u row=%llu part=1 call=%llu edge=%u psp=%04x origin=%u vector=%02x",
            v->info.key.id,r.generation,record,r.sequence,r.terminated ? r.terminated+1 : r.returning,r.psp,r.origin,r.vector);
        file_trace_record(v,"group=dos_api vm=%u gen=%u row=%llu part=2 ax=%04x bx=%04x cx=%04x dx=%04x ds=%04x es=%04x si=%04x di=%04x",
            v->info.key.id,r.generation,record,r.frame.ax,r.frame.bx,r.frame.cx,r.frame.dx,r.frame.ds,r.frame.es,r.frame.si,r.frame.di);
        file_trace_record(v,"group=dos_api vm=%u gen=%u row=%llu part=3 bp=%04x flags=%04x cs=%04x ip=%04x ss=%04x sp=%04x bytes=%u",
            v->info.key.id,r.generation,record,r.frame.bp,r.frame.flags,r.frame.cs,r.frame.ip,r.frame.ss,r.frame.sp,r.bytes);
        file_trace_record(v,"group=dos_api vm=%u gen=%u row=%llu part=4 monitor_us=%llu wall_us=%llu dropped=%u",
            v->info.key.id,r.generation,record,r.monitor_us,r.wall_us,r.dropped);
    }
    if (dos_file_wait_pop) {
        struct dos_file_wait w;
        static const char *const reason[]={"-","namespace","volume","provider","transport","cache"};
        while (dos_file_wait_pop(v->files,&w))
            rec_diag(dosvm_probe(v),"group=vfs_wait vm=%u gen=%u call=%llu drive=%c owner=%llu psp=%04x reason=%s elapsed_ms=%llu outcome=%s",
                v->info.key.id,w.generation,w.sequence,'A'+w.drive,w.info.owner,w.psp,
                w.info.reason<=VFS_WAIT_CACHE ? reason[w.info.reason] : "-",w.info.elapsed_us/1000,
                w.info.outcome==-VFS_ETIMEOUT ? "timeout" : w.info.outcome==-VFS_ECANCELLED ? "cancelled" : "done");
    }
    flags=irq_save();v->file_trace_busy=false;irq_restore(flags);
}

void dosvm_file_trace_close(struct dosvm *v,unsigned pending) {
    if (!v->files || !v->files->trace_enabled) return;
    file_trace_record(v,"group=dos_trace_end vm=%u gen=%u records=%llu dropped=%u pending=%u",
        v->info.key.id,v->info.key.generation,v->file_trace_exported,v->files->dropped,pending);
    if (rec_sequence_ledger && (!v->probe || strncmp(v->probe,"dos-conformance",sizeof("dos-conformance"))))
        rec_sequence_ledger(dosvm_probe(v));
}

void dosvm_perf_dump(struct dosvm *v)
{
    if (dosvm_file_dump) dosvm_file_dump(v);
    if (!(g_boot.flags & CBI_F_DIAG_VERBOSE)) return;
    if (g_boot.flags & CBI_F_DIAG_VERBOSE) {
        static const char hex[] = "0123456789abcdef";
        for (unsigned offset = 0; offset < v->boot_log_count; offset += 48) {
            char data[97];
            unsigned bytes = v->boot_log_count - offset;
            if (bytes > 48) bytes = 48;
            for (unsigned i = 0; i < bytes; i++) {
                uint8_t byte = (uint8_t)v->boot_log[offset + i];
                data[i * 2] = hex[byte >> 4]; data[i * 2 + 1] = hex[byte & 15];
            }
            data[bytes * 2] = 0;
            rec_diag(dosvm_probe(v), "group=vm_boot_log vm=%u gen=%u offset=%u data=%s",
                     v->info.key.id, v->info.key.generation, offset, data);
            if (g_need_resched) schedule();
        }
    }
    v->boot_log_count = 0;
    uint32_t count = v->perf.sample_count;
    unsigned retained = ARRAY_SIZE(v->perf.sample);
    if (!count) return;
    rec_diag(dosvm_probe(v), "group=vm_perf_samples vm=%u gen=%u total=%u retained=%u", v->info.key.id,
             v->info.key.generation, count, count < retained ? count : retained);
    for (uint32_t row = 0, rows = count < retained ? count : retained; row < rows; row++) {
        uint32_t n = count > retained && row >= DOSVM_PERF_FIRST ?
            count - (retained - DOSVM_PERF_FIRST) + row - DOSVM_PERF_FIRST : row;
        const struct dosvm_perf_sample *s = &v->perf.sample[perf_sample_slot(n)];
        unsigned id = v->info.key.id;
        rec_diag(dosvm_probe(v), "group=vm_perf_video vm=%u n=%u ms=%u frames=%u flips=%u harvests=%u pages=%u present_rate=%u",
            id, n+1, s->ms, s->frames, s->flips, s->harvests, s->pages, s->present_rate);
        /* Companion row keeps maximum-width counters within 240 bytes. */
        rec_diag(dosvm_probe(v), "group=vm_perf_harvest vm=%u n=%u dirty_pages=%u harvest_us=%llu",
            id, n+1, s->pages, s->harvest_us);
        rec_diag(dosvm_probe(v), "group=vm_perf_present vm=%u n=%u converted=%u rows=%u present_us=%llu",
            id, n+1, s->converted, s->rows, s->present_us);
        rec_diag(dosvm_probe(v), "group=vm_perf_remap vm=%u n=%u port_remaps=%u remap_us=%llu burst_insn=%u latch_read_windows=%u",
            id, n+1, s->port_remaps, s->remap_us, s->burst_insn, s->latch_read_windows);
        static const char *const regs[DOSVM_VGA_REGS] = {
            "sr_index", "sr02", "sr_other", "gc_index", "gc04", "gc05", "gc_other", "crtc", "dac", "other"
        };
        for (unsigned i = 0; i < DOSVM_VGA_REGS; i++) if (s->port_count[i] || s->port_exits[i])
            rec_diag(dosvm_probe(v), "group=vm_perf_vga_port vm=%u n=%u reg=%s writes=%u handler_us=%llu exits=%u exit_us=%llu",
                id, n+1, regs[i], s->port_count[i], s->port_us[i], s->port_exits[i], s->port_exit_us[i]);
        rec_diag(dosvm_probe(v), "group=vm_perf_cpu vm=%u n=%u guest_us=%llu monitor_us=%llu log_us=%llu trapped=%u",
            id, n+1, s->guest_us, s->monitor_us, s->log_us, s->trapped);
        uint64_t wall_us = (uint64_t)s->ms * 1000u;
        uint64_t cpu_us = s->guest_us + s->monitor_us;
        rec_diag(dosvm_probe(v), "group=vm_perf_wall vm=%u n=%u monitor_permille=%llu off_cpu_us=%llu",
            id, n+1, wall_us ? s->monitor_us * 1000u / wall_us : 0, wall_us > cpu_us ? wall_us - cpu_us : 0);
        rec_diag(dosvm_probe(v), "group=vm_perf_share vm=%u n=%u wall_us=%llu vm_permille=%llu guest_permille=%llu idle_blocks=%u idle_reasons=%x busy_permille=%u",
            id, n+1, wall_us, wall_us ? (s->guest_us + s->monitor_us) * 1000u / wall_us : 0,
            wall_us ? s->guest_us * 1000u / wall_us : 0, s->idle_blocks, s->idle_reasons, s->busy_permille);
        rec_diag(dosvm_probe(v), "group=vm_idle_counts vm=%u n=%u int2f1680=%u int28=%u int16=%u hlt=%u",
            id, n+1, s->idle_count[DOSVM_IDLE_2F], s->idle_count[DOSVM_IDLE_28],
            s->idle_count[DOSVM_IDLE_16], s->idle_count[DOSVM_IDLE_HLT]);
        rec_diag(dosvm_probe(v), "group=vm_perf_rate vm=%u n=%u frames_mfps=%llu flips_mfps=%llu harvests_ps=%llu batched=%u",
            id, n+1, s->ms ? (uint64_t)s->frames * 1000000u / s->ms : 0,
            s->ms ? (uint64_t)s->flips * 1000000u / s->ms : 0,
            s->ms ? (uint64_t)s->harvests * 1000u / s->ms : 0, s->batched);
        for (unsigned i = 0; i < DOSVM_COST_COUNT; i++) if (s->cost_count[i])
            rec_diag(dosvm_probe(v), "group=vm_perf_cost vm=%u n=%u cause=%s exits=%u us=%llu avg_ns=%llu",
                id, n+1, perf_names[i], s->cost_count[i], s->cost_us[i],
                s->cost_us[i] * 1000u / s->cost_count[i]);
        rec_diag(dosvm_probe(v), "group=vm_perf_checkpoint vm=%u n=%u hits=%u segmented=%u fallback=%u",
                 id, n+1, s->return_hits, s->return_segmented, s->return_fallbacks);
        rec_diag(dosvm_probe(v), "group=vm_perf_tracker vm=%u n=%u armed=%u hits=%u expired=%u fallback=%u reacquired=%u segmented=%u",
                 id, n+1, s->return_armed, s->return_hits, s->return_expired,
                 s->return_fallbacks, s->return_reacquired, s->return_segmented);
        rec_diag(dosvm_probe(v), "group=vm_perf_exits vm=%u n=%u gp=%u pf=%u db=%u timer=%u other=%u pm=%u",
            id, n+1, s->exits[0], s->exits[1], s->exits[2], s->exits[3], s->exits[4], s->exits[5]);
        rec_diag(dosvm_probe(v), "group=vm_perf_pit vm=%u n=%u edges=%llu", id, n+1, s->edges);
        for (unsigned i = 0; i < 16; i += 8)
            rec_diag(dosvm_probe(v), "group=vm_perf_irq vm=%u n=%u first=%u counts=%u,%u,%u,%u,%u,%u,%u,%u", id, n+1, i,
                s->irqs[i], s->irqs[i+1], s->irqs[i+2], s->irqs[i+3], s->irqs[i+4], s->irqs[i+5], s->irqs[i+6], s->irqs[i+7]);
        for (unsigned i = 0; i < V86_INSNS; i++) if (s->insn[i])
            rec_diag(dosvm_probe(v), "group=vm_perf_v86 vm=%u n=%u cause=%u exits=%llu", id, n+1, i, s->insn[i]);
        if (g_need_resched) schedule(); /* slow polled UART must permit native work */
    }
    v->perf.sample_count = 0;
}
