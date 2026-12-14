/* DPMI 0.9 dispatch: protected-mode traps of a client at ring 3/IOPL 0,
 * software interrupts through the VM's protected-mode vectors, processor
 * exceptions through the client's handlers (locked-stack frame, far
 * return), virtual IRQs to protected-mode handlers or the default real-mode
 * reflection. DPMI 0.9 sections 2.3, 2.4, 3, 10, 17; Intel SDM Vol. 3A
 * 6.12 (INT n privilege check gives #GP(vector*8+2)), 6.8.1 (IOPL-sensitive
 * CLI/STI), 17.3.1.1 (RF for instruction breakpoints).
 * Research and decisions: docs/design/f3-acceptance.md, f3-04.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "dosvm_internal.h"

#define DPMI_RF (1u << 16)
static uint32_t pm_image(const struct dosvm *v, uint32_t eflags)
{ return (eflags & 0x0DD5u) | (v86_vif(&v->monitor) ? V86_IF : 0) | 2u; }
static bool is_default(struct dpmi_vec h, uint32_t base, unsigned count)
{ return h.sel == DPMI_HOST_CS && h.off >= base && h.off < base + count; }

/* Microsoft MS-DOS API Extensions sections 2-3; DPMI 0A00h/168Ah.
 * The name is a protected-mode pointer, never a DOS paragraph address.
 * Share the checked lookup, keeping the two callers' result conventions. */
bool dpmi_vendor_entry(struct dosvm *v, struct v86_frame *f)
{
    char name[7];
    uint32_t linear;
    if (!dpmi_client_ptr(v, f, (uint16_t)f->tf.ds, f->tf.esi, sizeof(name), false, &linear) ||
        dosvm_read(v, linear, name, sizeof(name)) || memcmp(name, "MS-DOS", sizeof(name))) return false;
    f->tf.es = DPMI_HOST_CS;
    if (v->dpmi.bits32) f->tf.edi = DPMI_PM_MSDOS;
    else dpmi_low(&f->tf.edi, DPMI_PM_MSDOS);
    return true;
}

static int msdos_entry(struct dosvm *v, struct v86_frame *f)
{
    struct v86_frame n = *f;
    uint32_t ip, cs;
    unsigned width = dpmi_width(v);
    if (!dpmi_pop(v, &n, &ip, width) || !dpmi_pop(v, &n, &cs, width))
        return dpmi_exception(v, f, 12, 0);
    n.tf.eip = ip;
    n.tf.cs = (uint16_t)cs;
    bool version = (uint16_t)f->tf.eax == 0;
    if (version) dpmi_low(&n.tf.eax, 0x0100); /* this implementation's extension version 1.0 */
    /* 0100h is allowed to fail: never give a client access to the kernel
     * LDT. Unknown functions fail too, preserving AX and other registers. */
    dpmi_carry(&n, !version);
    *f = n;
    return 0;
}

bool dpmi_handler_live(struct dosvm *v, struct dpmi_vec h)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_seg s;
    if (h.sel == DPMI_HOST_CS) return h.off <= DPMI_PM_LIMIT;
    if (!dpmi_code_selector(v, h.sel, h.off) || !dpmi_seg(v, h.sel, &s)) return false;
    if (h.sel & 4) {
        unsigned i = h.sel >> 3;
        if (d->owner[i] > d->clients) return false;
    }
    return dpmi_linear_owned(v, s.base + h.off, 1);
}

/* Worker-only diagnostics, outside the delivery transaction. Every master
 * IRQ vector update survives the generic startup trace's lifetime budget.
 * Descriptor snapshots distinguish a client stub from a host reflection or
 * a freed/non-present selector. No guest/PIC state is changed here. */
void dpmi_trace_irq_target(struct dosvm *v, const struct v86_frame *f, const char *event,
                           uint8_t vector, struct dpmi_vec h)
{
    if (!(g_boot.flags & CBI_F_VERBOSE)) return;
    struct dpmi_seg s = {0};
    bool valid = dpmi_seg(v, h.sel, &s);
    unsigned i = h.sel >> 3;
    bool ldt = (h.sel & 4) && i < DPMI_LDT_ENTRIES;
    klog("[dosvm] event=%s vm=%u gen=%u vec=%02x to=%04x:%08x valid=%u present=%u live=%u base=%08x limit=%08x access=%02x big=%u kind=%u owner=%u cs=%04x eip=%08x",
         event, v->info.key.id, v->info.key.generation, vector, h.sel, h.off,
         valid, s.present, dpmi_handler_live(v, h), s.base, s.limit, s.access, s.big,
         ldt ? v->dpmi.kind[i] : 0, ldt ? v->dpmi.owner[i] : 0,
         f->tf.cs & 0xFFFF, f->tf.eip);
}

uint32_t dpmi_fault_linear(struct dosvm *v, const struct v86_frame *f)
{
    struct dpmi_seg s;
    if (!v->frame_pm) return ((f->tf.cs & 0xFFFFu) << 4) + (uint16_t)f->tf.eip;
    return dpmi_seg(v, (uint16_t)f->tf.cs, &s) ? s.base + f->tf.eip : f->tf.eip;
}

void dpmi_watch_hits(struct dosvm *v, uint32_t dr6)
{
    for (unsigned i = 0; i < DPMI_WATCH; i++)
        if ((dr6 & (1u << i)) && v->dpmi.watch[i].used) v->dpmi.watch[i].hit = true;
}

/* Intel SDM Vol. 3B 18.2.3: B0-B3 can include disabled breakpoint
 * comparisons. Only allocated, locally enabled slots belong to this VM.
 * BS/BD/BT are independent causes and must survive this filtering. */
uint32_t dpmi_debug_status(const struct dosvm *v, uint32_t dr6)
{
    uint32_t enabled = 0;
    for (unsigned i = 0; i < DPMI_WATCH; i++)
        if (v->dpmi.watch[i].used && (v->dpmi.dr7 & (1u << (2 * i)))) enabled |= 1u << i;
    if (v->dpmi.return_steps && v->dpmi.return_slot < DPMI_WATCH &&
        (v->dpmi.dr7 & (1u << (2 * v->dpmi.return_slot))))
        enabled |= 1u << v->dpmi.return_slot;
    return (dr6 & ~15u) | (dr6 & enabled);
}

/* Software interrupt n through the protected-mode vector table (0.9 2.4.2:
 * client stack, IF unchanged except INT 0-7, which run with it clear). */
int dpmi_pm_interrupt(struct dosvm *v, struct v86_frame *f, uint8_t n)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_vec h = d->vec[n];
    if (is_default(h, DPMI_PM_INT, 256)) return dpmi_default_int(v, f, (uint8_t)(h.off - DPMI_PM_INT), false);
    if (!dpmi_handler_live(v, h)) { d->stats.stale++; return -EFAULT; }
    struct v86_frame n2 = *f;
    unsigned w = dpmi_width(v);
    if (!dpmi_push(v, &n2, pm_image(v, f->tf.eflags), w) || !dpmi_push(v, &n2, (uint16_t)f->tf.cs, w) ||
        !dpmi_push(v, &n2, f->tf.eip, w))
        return dpmi_exception(v, f, 12, 0);
    n2.tf.cs = h.sel;
    n2.tf.eip = h.off;
    n2.tf.eflags &= ~V86_TF;
    if (n < 8) v86_set_vif(&v->monitor, false);
    *f = n2;
    return 0;
}

/* fx-dosarea: the same delivery to a live client handler (never a host
 * offset) for the trap-entry route, or false with *f unchanged; the
 * ordinary route then takes the INT and reports any fault itself. A failed
 * push may have stored bytes below the client's ESP, exactly the bytes the
 * ordinary route stores again before its stack fault. f->tf.eip is already
 * the INT's return address. Windows 95/98 VMM: a protected-mode software
 * interrupt goes to the handler the client installed with INT 31h 0205h
 * without a switch to the virtual machine (DPMI 0.9 section 2.4). */
bool dpmi_pm_interrupt_fast(struct dosvm *v, struct v86_frame *f, uint8_t n)
{
    struct dpmi_vec h = v->dpmi.vec[n];
    if (h.sel == DPMI_HOST_CS || !dpmi_handler_live(v, h)) return false;
    struct v86_frame n2 = *f;
    unsigned w = dpmi_width(v);
    if (!dpmi_push(v, &n2, pm_image(v, f->tf.eflags), w) || !dpmi_push(v, &n2, (uint16_t)f->tf.cs, w) ||
        !dpmi_push(v, &n2, f->tf.eip, w))
        return false;
    n2.tf.cs = h.sel;
    n2.tf.eip = h.off;
    n2.tf.eflags &= ~V86_TF;
    if (n < 8) v86_set_vif(&v->monitor, false);
    *f = n2;
    return true;
}

static int default_exception(struct dosvm *v, struct v86_frame *f, unsigned n)
{
    /* 0.9 section 10.4: 0-5 and 7 are reflected as interrupts; 6 and
     * 08h-1Fh are fatal. Fatal here terminates this VM only. */
    if (n <= 5 || n == 7) return dpmi_pm_interrupt(v, f, (uint8_t)n);
    v->dpmi.stats.faults++;
    return -EFAULT;
}

/* DPMI stacks: a handler's private locked stack remains current on nested
 * PM entries. Switching back to hstack would overwrite registers pushed
 * there before the client switched away (DOOM's LSS ESP,[EDX+8]).
 * Research: docs/validation/2026-10-15-f3-23-pm-irq-stack.md. */
/* fx-duke3dperf round 2: per-step host instruction marks of the PM IRQ
 * delivery (tests/host/dosvm_exit_bench.c defines DPMI_DELIVER_PROBE); the
 * kernel compiles them out. */
#ifndef DPMI_DELIVER_PROBE
#define DPMI_DELIVER_PROBE(step) ((void)0)
#endif
static int handler_frame(struct dosvm *v, const struct v86_frame *f,
                         struct v86_frame *n, const uint32_t *frame, unsigned words)
{
    struct dpmi *d = &v->dpmi;
    bool nested = false;
    /* The newest record is this entry, not an enclosing handler. A child's
     * application stack must not inherit the parent's locked-stack scope. */
    for (unsigned i = 0; v->frame_pm && i + 1 < d->depth; i++) {
        const struct dpmi_record *r = &d->rec[i];
        if (r->client == d->clients && (r->kind == DPMI_REC_PMINT ||
            r->kind == DPMI_REC_EXCEPTION || r->kind == DPMI_REC_CALLBACK)) nested = true;
    }
    uint16_t ss = nested ? (uint16_t)f->tf.user_ss : DPMI_HOST_SS;
    struct dpmi_seg seg;
    if (!dpmi_seg(v, ss, &seg) || (ss & 3) != 3 || seg.dpl != 3) return -EFAULT;
    DPMI_DELIVER_PROBE(14);
    uint32_t top = nested ? (seg.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp) : d->lock_top;
    unsigned w = dpmi_width(v), bytes = words * w;
    if (top < bytes || (ss == DPMI_HOST_SS && top - bytes < DPMI_HSTACK_RESERVE)) return -ENOSPC;
    uint32_t esp = top - bytes, lin;
    if (!dpmi_ptr(v, ss, esp, bytes, true, &lin)) return -EFAULT;
    DPMI_DELIVER_PROBE(15);
    /* fx-duke3dperf round 2: the frame is one store of its validated range
     * (dpmi_ptr above), not one guarded copy per word: each dosvm_write
     * translates and checks its range again (host model: 1336 of the 9402
     * instructions of Duke Nukem 3D's timer exit went to the three calls of
     * one PM IRQ 0 frame). Same bytes, same order, the same EFAULT. */
    uint8_t bytes_out[8 * 4];   /* the largest frame: an exception's eight words */
    if (bytes > sizeof(bytes_out)) return -EFAULT;
    for (unsigned i = 0; i < words; i++) memcpy(bytes_out + i * w, &frame[i], w); /* little-endian words */
    if (dosvm_write(v, lin, bytes_out, bytes)) return -EFAULT;
    DPMI_DELIVER_PROBE(16);
    n->tf.user_ss = ss;
    n->tf.user_esp = nested && !seg.big ? (f->tf.user_esp & 0xFFFF0000u) | esp : esp;
    if (ss == DPMI_HOST_SS) d->lock_top = esp & ~3u;
    return 0;
}

/* fx-dosvm-beta1: name a client exception, and the hardware interrupt it
 * interrupted. Duke Nukem 3D (7821e95f) left IRQ 7 in service after
 * DOS/4GW's crash path (its register dump's 000Bh on a null FS/GS, its
 * selector sweep's 0001h) with no record of the fault itself. */
static int exception_irq(const struct dosvm *v)
{
    for (unsigned i = v->dpmi.depth; i-- > 0;)
        if (v->dpmi.rec[i].flags & DPMI_RF_HWINT) return v->dpmi.rec[i].isr_irq;
    return -1;
}
/* fx-jazznp: the budget (the first eight, then one per second) still bounds
 * a flood of one vector, but the first record of every other vector is
 * written: calibrations a99e03ba/78cd2fa9 spent it on RTM's #NP loads and
 * the client then exited with nothing recorded. suppressed= counts the
 * records left out before this one; the last exception is always kept. */
static void exception_record(struct dosvm *v, const struct v86_frame *f, unsigned n, uint32_t error, struct dpmi_vec h)
{
    struct dpmi *d = &v->dpmi;
    d->exc_last = (struct dpmi_exc_note){.error = error, .eip = f->tf.eip, .esp = f->tf.user_esp,
        .cs = (uint16_t)f->tf.cs, .ss = (uint16_t)f->tf.user_ss, .vector = (uint8_t)n,
        .depth = (uint8_t)d->depth, .tick = g_ticks};
    bool first = !(d->exc_vectors & (1u << n));
    if (!first && d->exc_records >= 8 && g_ticks - d->exc_record_tick < 1000) { d->exc_suppressed++; return; }
    d->exc_vectors |= 1u << n;
    d->exc_records++; d->exc_record_tick = g_ticks;
    uint16_t isr = v->monitor.pic[0].isr | (uint16_t)v->monitor.pic[1].isr << 8;
    uint8_t code[6] = {0}; uint32_t lin;
    bool bytes = v->frame_pm && dpmi_ptr(v, (uint16_t)f->tf.cs, f->tf.eip, sizeof(code), false, &lin) &&
        !dosvm_read(v, lin, code, sizeof(code));
    klog("[dpmi] exception vm=%u client=%u n=%02x error=%08x cs=%04x eip=%08x ss=%04x esp=%08x depth=%u irq=%d isr=%04x handler=%04x:%08x default=%u code=%02x%02x%02x%02x%02x%02x%s suppressed=%u",
         v->info.key.id, d->clients, n, error, (uint16_t)f->tf.cs, f->tf.eip, (uint16_t)f->tf.user_ss, f->tf.user_esp,
         d->depth, exception_irq(v), isr, h.sel, h.off, h.sel == DPMI_HOST_CS,
         code[0], code[1], code[2], code[3], code[4], code[5], bytes ? "" : "?", d->exc_suppressed);
    d->exc_suppressed = 0;
}
int dpmi_exception(struct dosvm *v, struct v86_frame *f, unsigned n, uint32_t error)
{
    struct dpmi *d = &v->dpmi;
    d->stats.exceptions++;
    if (n >= 32) return -EFAULT;
    struct dpmi_vec h = d->exc[n];
    exception_record(v, f, n, error, h);
    if (h.sel == DPMI_HOST_CS && h.off == DPMI_PM_EXC + n) return default_exception(v, f, n);
    if (!dpmi_handler_live(v, h)) { d->stats.stale++; return -EFAULT; }
    struct dpmi_record *r;
    if (dpmi_push_record(v, f, DPMI_REC_EXCEPTION, &r)) return -ENOSPC;
    uint32_t frame[8] = {DPMI_PM_EXCRET, DPMI_HOST_CS, error, f->tf.eip, (uint16_t)f->tf.cs,
                         pm_image(v, f->tf.eflags), f->tf.user_esp, (uint16_t)f->tf.user_ss};
    struct v86_frame n2 = *f;
    int e = handler_frame(v, f, &n2, frame, ARRAY_SIZE(frame));
    if (e) { dpmi_unwind(v, d->depth - 1); return e; }
    r->vector = (uint8_t)n;
    r->arg[0] = n2.tf.user_esp;
    n2.tf.cs = h.sel;
    n2.tf.eip = h.off;
    n2.tf.eflags = (f->tf.eflags & 0x0CD5u & ~V86_TF) | V86_IF | 2u;
    *f = n2;
    v86_set_vif(&v->monitor, false);
    return 0;
}

/* Pop the exception frame and restore the faulting context the handler may
 * have edited; the general and data segment registers are the handler's
 * (0.9: it must preserve them). The frame is read at the current SS:ESP
 * (after the far return, or below the return address when the handler
 * chained to the default): DOS/4GW's #GP handler moves the frame before
 * returning. The restored CS:EIP/SS:ESP are validated before any IRET. */
static int exception_unframe(struct dosvm *v, struct v86_frame *f, unsigned skip)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_record *r = d->depth ? &d->rec[d->depth - 1] : 0;
    unsigned w = dpmi_width(v);
    struct dpmi_seg ss;
    if (!r || r->kind != DPMI_REC_EXCEPTION || !dpmi_seg(v, (uint16_t)f->tf.user_ss, &ss)) {
        d->stats.stale++;
        return -EFAULT;
    }
    uint32_t esp = (ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp) + skip - 2 * w, lin;
    if (!dpmi_ptr(v, (uint16_t)f->tf.user_ss, esp, 8 * w, false, &lin)) { d->stats.stale++; return -EFAULT; }
    uint32_t value[6] = {0};
    for (unsigned i = 0; i < 6; i++)
        if (dosvm_read(v, lin + (2 + i) * w, &value[i], w)) return -EFAULT;
    struct v86_frame n = *f;
    n.tf.eip = value[1];
    n.tf.cs = (uint16_t)value[2];
    n.tf.eflags = (value[3] & 0x0DD5u) | V86_IF | 2u;
    /* fx-tfleak: a handler that returns TF in the frame steps the client
     * itself (DPMI debuggers); its single steps are then its own. The host
     * never leaves its TF in an exception frame (pm_trap retires it first). */
    d->client_tf = (value[3] & V86_TF) != 0;
    n.tf.user_esp = d->bits32 ? value[4] : (r->saved.tf.user_esp & 0xFFFF0000u) | (uint16_t)value[4];
    n.tf.user_ss = (uint16_t)value[5];
    dpmi_unwind(v, d->depth - 1);
    *f = n;
    v86_set_vif(&v->monitor, (value[3] & V86_IF) != 0);
    return 0;
}

/* The host's default protected-mode handler for vector n. Reached directly
 * (iret=false: nothing pushed) or by a client chaining to the address
 * 0204h returned (iret=true: an interrupt frame is on the client stack,
 * popped first so the action runs in the original caller's context). */
int dpmi_default_int(struct dosvm *v, struct v86_frame *f, uint8_t n, bool iret)
{
    if (iret) {
        struct v86_frame n2 = *f;
        uint32_t eip, cs, fl;
        unsigned w = dpmi_width(v);
        if (!dpmi_pop(v, &n2, &eip, w) || !dpmi_pop(v, &n2, &cs, w) || !dpmi_pop(v, &n2, &fl, w))
            return dpmi_exception(v, f, 12, 0);
        n2.tf.eip = eip;
        n2.tf.cs = (uint16_t)cs;
        n2.tf.eflags = (fl & 0x0DD5u) | V86_IF | 2u; /* virtual IF unchanged (0.9 2.3) */
        *f = n2;
    }
    uint16_t ax = (uint16_t)f->tf.eax;
    switch (n) {
    case 0x31:
        return dpmi_int31(v, f) < 0 ? -EFAULT : 0;
    case 0x2F:
        if ((ax==0x1600 || ax==0x160a) && v->detect_windows) return dosvm_windows_multiplex(v,f);
        if (ax == 0x1686) { dpmi_low(&f->tf.eax, 0); return 0; }
        if (ax == 0x168A) {
            if (dpmi_vendor_entry(v, f)) f->tf.eax &= ~0xFFu;
            return 0;
        }
        break;
    case 0x21: {
        if ((ax >> 8) == 0x4C || (ax >> 8) == 0x00 || (ax >> 8) == 0x31) return dpmi_terminate_int(v, f, 0x21, 0);
        if ((ax >> 8) == 0x2C && dosvm_dos_time(v, f)) return 0; /* fx-fsload */
        /* fx-t34-dos: 42h is register-only (reflected below); answered by
         * the monitor as the kernel would answer it, DX:AX and CF. */
        if ((ax >> 8) == 0x42 && dosvm_file_fast21) {
            struct dosvm_fast21 q = {0x42, (uint8_t)ax, (uint16_t)f->tf.ebx, 0, 0,
                ((uint32_t)(uint16_t)f->tf.ecx << 16) | (uint16_t)f->tf.edx, 0};
            if (dosvm_file_fast21(v, &q)) {
                dpmi_low(&f->tf.eax, (uint16_t)q.result);
                dpmi_low(&f->tf.edx, (uint16_t)(q.result >> 16));
                dpmi_carry(f, false);
                return 0;
            }
        }
        /* fx-dpmi21: the advertised MS-DOS extensions translate pointers;
         * register-only functions keep the plain reflection below. */
        int e = dpmi_dos_int21(v, f);
        if (e != -ENOSYS) return e;
        break;
    }
    case 0x33:
        if (dosvm_mouse_query(v, f)) return 0;
        break;
    case 0x67: {
        /* fx-wc2-ems: register-only LIM EMS functions answered here while
         * the real-mode vector is the EMM stub's own (dosvm_ems_direct):
         * no switch to real mode, stub exit, IRET and return stub. */
        int e = dosvm_ems_direct(v, f, DOSVM_EMS_PM);
        if (e != -ENOSYS) return e;
        break;
    }
    case 0x20: case 0x27:
        return dpmi_terminate_int(v, f, n, 0);
    case 0x10: {
        /* fx-modex: the BIOS calls with a pointer the MS-DOS extensions
         * support (palette, DAC block, write string; dpmi_dos.c). */
        int e = dpmi_dos_int10(v, f);
        if (e != -ENOSYS) return e;
        break;
    }
    default: break;
    }
    return dpmi_to_real_int(v, f, DPMI_REC_REFLECT, n, 0) ? -ENOSPC : 0;
}

/* Protected-mode handler of a virtual IRQ (from either mode) or of INT
 * 1Ch/23h/24h executed in real mode, on the locked stack with an IRET
 * frame returning to the host (0.9 sections 2.4.1, 3.1.2). */
int dpmi_enter_pm_handler(struct dosvm *v, struct v86_frame *f, uint8_t vector, uint8_t flags)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_vec h = d->vec[vector];
    if (!dpmi_handler_live(v, h)) { d->stats.stale++; return -EFAULT; }
    DPMI_DELIVER_PROBE(11);
    struct dpmi_record *r;
    if (dpmi_push_record(v, f, DPMI_REC_PMINT, &r)) return -ENOSPC;
    DPMI_DELIVER_PROBE(12);
    r->vector = vector;
    r->flags = flags;
    uint32_t frame[3] = {(flags & DPMI_RF_HWINT) ? DPMI_PM_IRQRET : DPMI_PM_SOFTRET, DPMI_HOST_CS,
                         (f->tf.eflags & 0x0CD5u) | (v86_vif(&v->monitor) ? V86_IF : 0) | 2u};
    struct v86_frame n;
    if (v->frame_pm) n = *f;
    else { memset(&n, 0, sizeof(n)); dpmi_gprs(&n, f); }
    int e = handler_frame(v, f, &n, frame, ARRAY_SIZE(frame));
    DPMI_DELIVER_PROBE(13);
    if (e) { dpmi_unwind(v, d->depth - 1); return e; }
    r->arg[0] = n.tf.user_esp + 3 * dpmi_width(v);
    n.tf.cs = h.sel;
    n.tf.eip = h.off;
    n.tf.eflags = (f->tf.eflags & 0x0CD5u & ~V86_TF) | V86_IF | 2u;
    dpmi_set_pm(v, true);
    *f = n;
    v86_set_vif(&v->monitor, false);
    return 0;
}

/* The interrupted context comes from the kernel record, never from the
 * guest stack, so the handler may IRET from any stack (handlers that copy
 * their frame to a private stack). IRQRET can skip abandoned nested records,
 * but only to this client's newest host-owned hardware continuation. With
 * no such continuation the return is forged or stale and ends the VM. */
static int pmint_return(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_record *r = d->depth ? &d->rec[d->depth - 1] : 0;
    if (!r || r->client != d->clients || r->kind != DPMI_REC_PMINT ||
        (r->flags & DPMI_RF_HWINT ? f->tf.eip != DPMI_PM_IRQRET : f->tf.eip != DPMI_PM_SOFTRET)) {
        unsigned depth = d->depth;
        r = 0;
        if (f->tf.eip == DPMI_PM_IRQRET) {
            for (unsigned n = depth; n; n--) {
                struct dpmi_record *candidate = &d->rec[n - 1];
                if (candidate->client != d->clients || !(candidate->flags & DPMI_RF_HWINT)) continue;
                r = candidate;
                for (unsigned i = n; i < depth; i++) dosvm_irq_complete(v, &d->rec[i]);
                dpmi_unwind(v, n);
                v->perf.isr_late_return++;
                uint64_t tick = g_ticks;
                if (!v->perf.isr_late_logged || tick - v->perf.isr_late_tick >= 1000) {
                    v->perf.isr_late_logged = true; v->perf.isr_late_tick = tick;
                    klog("[dosvm] isr late_return vm=%u gen=%u depth=%u skipped=%u cs=%04x eip=%08x",
                         v->info.key.id, v->info.key.generation, depth, depth - n,
                         f->tf.cs & 0xFFFF, f->tf.eip);
                }
                break;
            }
        }
        if (!r) { d->stats.stale++; return -EFAULT; }
    }
    struct dpmi_record rec = *r;
    struct v86_frame result = *f;
    dosvm_irq_complete(v, &rec);
    dpmi_unwind(v, d->depth - 1);
    dpmi_set_pm(v, rec.saved_pm);
    *f = rec.saved;
    f->tf.eflags &= ~(V86_VIF | V86_VIP);
    if (rec.flags & DPMI_RF_RESULTS) {
        dpmi_gprs(f, &result);
        f->tf.eflags = (f->tf.eflags & ~0x08D5u) | (result.tf.eflags & 0x08D5u);
    }
    dosvm_vif_restore(v, (rec.saved.tf.eflags & V86_VIF) != 0, DOSVM_IF_TRAMPOLINE);
    if (rec.flags & DPMI_RF_HWINT) {
        d->decode_valid = rec.decode_valid;
        d->decode_cs = rec.decode_cs;
        d->decode_eip = rec.decode_eip;
        d->decode_stack_valid = rec.decode_stack_valid;
        memcpy(d->decode_stack, rec.decode_stack, sizeof(d->decode_stack));
        d->decode_ds_valid = rec.decode_ds_valid;
        d->decode_stack_linear = rec.decode_stack_linear;
        d->decode_ds_base = rec.decode_ds_base;
    }
    return 0;
}

/* fx-dosvesa2: a VBE Function 0Ah entry (vbe_pm.inc) far-called its host
 * stub from the client's 32-bit code segment, in place in the ROM or from a
 * copy. Like a real VBE ROM's protected-mode code it bypasses the client's
 * INT 10h vector: DOS/4GW hooks that vector and passes VESA functions to
 * real mode untranslated, where the old private AX=C14Fh display start was
 * an unknown function (Duke Nukem 3D at 800x600, img55 trial: flips=0).
 * The entry is assembled for a 32-bit segment, so its far return is two
 * dwords whatever the client's default width (VBE Core 3.0, p. 58). */
_Static_assert(DPMI_HOST_CS == 0x1FFFu, "vbe_pm.inc HOST_CS");
static int vbe_entry(struct dosvm *v, struct v86_frame *f, uint32_t off)
{
    struct v86_frame n = *f;
    uint32_t eip, cs;
    if (!dpmi_pop(v, &n, &eip, 4) || !dpmi_pop(v, &n, &cs, 4)) return dpmi_exception(v, f, 12, 0);
    n.tf.eip = eip;
    n.tf.cs = (uint16_t)cs;
    int e = off == DPMI_PM_VBE_WINDOW ? dosvm_vbe_pm_window(v, &n) :
            off == DPMI_PM_VBE_START ? dosvm_vbe_pm_start(v, &n) : dosvm_vbe_pm_palette(v, &n);
    if (e < 0) return e;
    *f = n;
    return 0;
}

int dpmi_stub_trap(struct dosvm *v, struct v86_frame *f, uint32_t off)
{
    if (off < DPMI_PM_INT + 256) return dpmi_default_int(v, f, (uint8_t)off, true);
    if (off < DPMI_PM_EXC + 32) {
        unsigned n = off - DPMI_PM_EXC;
        int e = exception_unframe(v, f, 2 * dpmi_width(v));  /* chained: return address still on the stack */
        return e ? e : default_exception(v, f, n);
    }
    switch (off) {
    case DPMI_PM_IRQRET: case DPMI_PM_SOFTRET: return pmint_return(v, f);
    case DPMI_PM_EXCRET: return exception_unframe(v, f, 0);
    case DPMI_PM_CBRET: return dpmi_callback_return(v, f);
    case DPMI_PM_RAW: return dpmi_raw_to_real(v, f);
    case DPMI_PM_SAVE: return dpmi_far_return(v, f);
    case DPMI_PM_MSDOS: return msdos_entry(v, f);
    case DPMI_PM_VBE_WINDOW: case DPMI_PM_VBE_START: case DPMI_PM_VBE_PALETTE: return vbe_entry(v, f, off);
    default: return dpmi_exception(v, f, 13, 0);
    }
}

static bool fetch(struct dosvm *v, const struct v86_frame *f, const struct dpmi_seg *cs, unsigned i, uint8_t *b)
{
    uint32_t off = f->tf.eip + i;
    if (!cs->big) off &= 0xFFFFu;
    return off <= cs->limit && !dosvm_read(v, cs->base + off, b, 1);
}

/* INT n arrives as #GP(n*8+2) with EIP at the instruction (or INTO). */
static int software_int(struct dosvm *v, struct v86_frame *f, uint8_t n)
{
    struct dpmi_seg cs;
    if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs)) return dpmi_exception(v, f, 13, f->tf.err);
    unsigned len = 0;
    uint8_t op = 0, imm = 0;
    for (;;) {
        if (len >= 14 || !fetch(v, f, &cs, len, &op)) return dpmi_exception(v, f, 13, f->tf.err);
        len++;
        if (op == 0x66 || op == 0x67 || op == 0xF0 || op == 0xF2 || op == 0xF3 || op == 0x26 ||
            op == 0x2E || op == 0x36 || op == 0x3E || op == 0x64 || op == 0x65) continue;
        break;
    }
    if (op == 0xCD) {
        if (!fetch(v, f, &cs, len, &imm) || imm != n) return dpmi_exception(v, f, 13, f->tf.err);
        len++;
    } else if (!(op == 0xCE && n == 4)) return dpmi_exception(v, f, 13, f->tf.err);
    f->tf.eip += len;
    if (!cs.big) f->tf.eip &= 0xFFFFu;
    return dpmi_pm_interrupt(v, f, n);
}

/* ---- f3-06: POPF compatibility for flags-saving CLI sections ----
 * At CPL 3 and IOPL 0, CLI/STI trap but PUSHF/POPF/IRET do not, and POPF
 * and IRET leave IF unchanged (Intel SDM Vol. 2, POPF/IRET operation; DPMI
 * 0.9 section 2.4: they "may not modify the state of the interrupt flag").
 * A client that saves its flags and disables (`pushf; cli` ... `popf`, or
 * Watcom's `pushfd; pop eax; cli` ... `push eax; popfd`: DMX in DOOM,
 * zz-doom5) then stays virtually disabled, and its timer-tick waits never
 * end (I_StartupTimer, I_ShutdownSound). Windows 95's remedy (R. Chen,
 * "Getting MS-DOS games to run on Windows 95: The interrupt flag", The Old
 * New Thing, 2016-04-11): at the trapped CLI, when the code just before it
 * is that pattern and the saved image matches the current flags, copy the
 * virtual IF into the image's TF. The POPF or IRET that later loads the
 * image sets TF, and the single-step trap one instruction later tells the
 * host that the client re-enabled: the host clears TF and sets the virtual
 * IF. Nothing is stepped in between and IOPL stays 0. The independent
 * F3-44 bounded fallback below covers unobserved restores. An image saved
 * while virtually disabled is left
 * alone: its restore keeps IF clear, as on hardware. Once a client holds an
 * armed image, a single-step trap without a watchpoint hit is the host's
 * (a client debugger single-stepping it is not supported). */
static uint32_t *pop_register(struct v86_frame *f, uint8_t op)
{
    switch (op) {
    case 0x58: return &f->tf.eax;
    case 0x59: return &f->tf.ecx;
    case 0x5A: return &f->tf.edx;
    case 0x5B: return &f->tf.ebx;
    case 0x5D: return &f->tf.ebp;
    case 0x5E: return &f->tf.esi;
    case 0x5F: return &f->tf.edi;
    default: return 0;                      /* 5Ch POP ESP: not an image */
    }
}
/* Conservative instruction lengths for a forward walk, never a backwards
 * byte signature. Unsupported encodings stop the walk. No operand is read or
 * instruction executed here. A transfer ends the straight-line boundary proof. */
static unsigned flags_instruction(const uint8_t *b, unsigned n, bool big, uint8_t *opcode, unsigned *width)
{
    unsigned at = 0, w = big ? 4 : 2, a = w, imm = 0;
    bool modrm = false;
    uint8_t op;
    do {
        if (at >= n) return 0;
        op = b[at++];
        if (op == 0x66) { w = big ? 2 : 4; continue; }
        if (op == 0x67) { a = big ? 2 : 4; continue; }
        if (op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E || op == 0x64 || op == 0x65) continue;
        break;
    } while (true);
    *opcode = op; *width = w;
    if (op < 0x40 && (op & 7) <= 5) {
        modrm = (op & 7) < 4;
        imm = (op & 7) == 4 ? 1 : (op & 7) == 5 ? w : 0;
    } else if ((op >= 0x40 && op <= 0x61) || (op >= 0x90 && op <= 0x9F && op != 0x9A) ||
               op == 0xFA || op == 0xFB || op == 0xFC || op == 0xFD ||
               op == 0x06 || op == 0x07 || op == 0x0E || op == 0x16 || op == 0x17 || op == 0x1E || op == 0x1F) {
        /* no operands */
    } else if (op >= 0xB0 && op <= 0xBF) imm = op < 0xB8 ? 1 : w;
    else if (op == 0x68 || op == 0xA9) imm = w;
    else if (op == 0x6A || op == 0xA8 || (op >= 0xE4 && op <= 0xE7) || op == 0xCD) imm = 1;
    else if (op >= 0xA0 && op <= 0xA3) imm = a;
    else if (op == 0x69 || op == 0x6B || (op >= 0x80 && op <= 0x8F) ||
             op == 0xC0 || op == 0xC1 || op == 0xC6 || op == 0xC7 ||
             (op >= 0xD0 && op <= 0xD3) || op == 0xF6 || op == 0xF7 || op == 0xFE || op == 0xFF) {
        modrm = true;
        if (op == 0x69 || op == 0x81 || op == 0xC7) imm = w;
        else if (op == 0x6B || op == 0x80 || op == 0x82 || op == 0x83 || op == 0xC0 || op == 0xC1 || op == 0xC6) imm = 1;
    } else if (op == 0x0F) {
        if (at >= n) return 0;
        uint8_t ext = b[at++];
        if ((ext >= 0x40 && ext <= 0x4F) || (ext >= 0x90 && ext <= 0x9F) ||
            ext == 0xAF || ext == 0xB6 || ext == 0xB7 || ext == 0xBE || ext == 0xBF) modrm = true;
        else return 0;
    } else if (op >= 0xEC && op <= 0xEF) { /* port I/O */ }
    else return 0;
    if (modrm) {
        if (at >= n) return 0;
        unsigned m = b[at++], mod = m >> 6, reg = (m >> 3) & 7, rm = m & 7;
        if ((op == 0xFF && reg > 1) || (op == 0x8F && reg) ||
            ((op == 0xC6 || op == 0xC7) && reg)) return 0;
        if ((op == 0xF6 || op == 0xF7) && reg <= 1) imm = op == 0xF6 ? 1 : w;
        if (mod != 3) {
            if (a == 4 && rm == 4) {
                if (at >= n) return 0;
                unsigned base = b[at++] & 7;
                if (!mod && base == 5) at += 4;
            } else if (!mod && rm == (a == 4 ? 5u : 6u)) at += a;
            if (mod == 1) at++;
            if (mod == 2) at += a;
        }
    }
    at += imm;
    return at <= n && at <= 15 ? at : 0;
}
/* One proof, one local checked code window. Never reuse bytes across guest
 * execution, descriptor edits or hooks. A speculative refill failure falls
 * back to precisely the range the scalar proof would have read. */
struct flags_code { uint32_t at; unsigned n; uint8_t bytes[128]; };
static const uint8_t *flags_read(struct dosvm *v, const struct dpmi_seg *cs,
                                 struct flags_code *c, uint32_t at, unsigned n)
{
    if (at < c->at || at - c->at > c->n || n > c->n - (at - c->at)) {
        uint32_t linear = cs->base + at;
        unsigned count = PAGE_SIZE - (linear & (PAGE_SIZE - 1));
        if (count > sizeof(c->bytes)) count = sizeof(c->bytes);
        if (cs->limit - at < count - 1) count = cs->limit - at + 1;
        if (count < n || (linear >= 0xA0000 && linear < 0xC0000)) count = n;
        if (dosvm_read(v, linear, c->bytes, count)) {
            count = n;
            if (dosvm_read(v, linear, c->bytes, count)) return 0;
        }
        c->at = at; c->n = count;
    }
    return c->bytes + (at - c->at);
}
/* fx-16: *reached (optional) reports a decode that landed exactly on the
 * CLI. flags_instruction refuses every transfer, so such a decode is a
 * straight line from an observed boundary: the bytes before the CLI are
 * known instructions, a failed proof is a disproof, and the Windows 95
 * pattern rule (flags_pattern) must not arm. */
static bool flags_preceding_reach(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs,
                                  uint8_t *pop, unsigned *width, bool boundary_only, bool *reached);
static bool flags_preceding(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs,
                            uint8_t *pop, unsigned *width, bool boundary_only)
{ return flags_preceding_reach(v, f, cs, pop, width, boundary_only, 0); }
static bool flags_preceding_reach(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs,
                                  uint8_t *pop, unsigned *width, bool boundary_only, bool *reached)
{
    struct dpmi *d = &v->dpmi;
    if (reached) *reached = false;
    uint32_t at = d->decode_eip, end = f->tf.eip;
    if (!d->decode_valid || d->decode_cs != (uint16_t)f->tf.cs || at > end ||
        end > cs->limit || end - at > 4096) return false;
    uint8_t previous = 0, last = 0;
    unsigned previous_w = 0, last_w = 0;
    struct flags_code cache = {0};
    while (at < end) {
        uint8_t op;
        unsigned n = end - at < 15 ? end - at : 15, w;
        const uint8_t *bytes = flags_read(v, cs, &cache, at, n);
        if (!bytes) return false;
        unsigned len = flags_instruction(bytes, n, cs->big, &op, &w);
        if (!len) return false;
        previous = last; previous_w = last_w; last = op; last_w = w;
        at += len;
    }
    if (reached) *reached = at == end;
    if (boundary_only) return true;
    if (last == 0x9C) { *pop = 0; *width = last_w; return true; }
    if (previous != 0x9C || previous_w != last_w || !pop_register(f, last)) return false;
    *pop = last; *width = last_w; return true;
}

/* A save can live in a lower-addressed function called after the last
 * trapped OUT (DMX timer setup). Decode control flow from that known
 * boundary, never backwards from CLI. The snapshot permits root RET only
 * along paths with known stack effects and no writes that could replace
 * its return slots (absolute stores outside the stack are harmless).
 * Calls have their own checked return slots; indirect transfers stop. */
struct flags_path {
    uint32_t at;
    int32_t sp;
    uint8_t previous, last, previous_w, last_w, depth;
    bool stack_valid, ds_valid;
    struct { uint32_t pc; int32_t sp; bool valid; uint8_t width; } call[4];
};
static void flags_stack_store(struct flags_path *p, const struct dpmi *d, bool known, uint32_t address, unsigned bytes)
{
    uint64_t end = (uint64_t)address + bytes;
    if (!known || (address < (uint64_t)d->decode_stack_linear + sizeof(d->decode_stack) && end > d->decode_stack_linear))
        p->stack_valid = false;
    for (unsigned i = 0; i < p->depth; i++) {
        uint32_t slot = d->decode_stack_linear + (uint32_t)p->call[i].sp;
        if (!known || (address < (uint64_t)slot + 4 && end > slot)) p->call[i].valid = false;
    }
}
static unsigned flags_opcode(const uint8_t *b, unsigned n, bool big, unsigned *w)
{
    *w = big ? 4 : 2;
    for (unsigned i = 0; i < n; i++) {
        uint8_t op = b[i];
        if (op == 0x66) { *w = big ? 2 : 4; continue; }
        if (op == 0x67 || op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E || op == 0x64 || op == 0x65) continue;
        return i;
    }
    return n;
}
static bool flags_stack_effect(struct flags_path *p, const struct dpmi *d, const uint8_t *b,
                                unsigned pos, unsigned len, unsigned w, bool big)
{
    uint8_t op = b[pos];
    unsigned a = big ? 4 : 2;
    bool absolute = p->ds_valid;
    for (unsigned i = 0; i < pos; i++) {
        if (b[i] == 0x67) a = big ? 2 : 4;
        if (b[i] != 0x66 && b[i] != 0x67) absolute = false;
    }
    if ((op >= 0x50 && op <= 0x57) || op == 0x9C || op == 0x68 || op == 0x6A ||
        op == 0x06 || op == 0x0E || op == 0x16 || op == 0x1E) {
        p->sp -= w;
        flags_stack_store(p, d, true, d->decode_stack_linear + (uint32_t)p->sp, w);
    } else if ((op >= 0x58 && op <= 0x5F) || op == 0x9D || op == 0x07 || op == 0x1F) {
        if (op == 0x5C) return false; /* POP ESP */
        if (op == 0x1F) p->ds_valid = false;
        p->sp += w;
    } else if (op == 0x60) {
        p->sp -= 8 * w;
        flags_stack_store(p, d, true, d->decode_stack_linear + (uint32_t)p->sp, 8 * w);
    }
    else if (op == 0x61) p->sp += 8 * w;
    else if (op == 0x44 || op == 0x4C || op == 0x94 || op == 0xBC || op == 0x17) return false;
    else if (op == 0xA2 || op == 0xA3) {
        uint32_t off = a == 4 ? vm_u32(b + pos + 1) : vm_u16(b + pos + 1);
        flags_stack_store(p, d, absolute, d->decode_ds_base + off, op == 0xA2 ? 1 : w);
    }
    else {
        bool alu = op < 0x40 && (op & 7) < 4;
        bool group = op >= 0x80 && op <= 0x83;
        bool move = op == 0x88 || op == 0x89 || op == 0x8C || op == 0xC6 || op == 0xC7;
        bool load = op == 0x8A || op == 0x8B || op == 0x8D;
        bool rm_write = move || (alu && !(op & 2) && op < 0x38);
        if (alu || group || move || load || op == 0x86 || op == 0x87 || op == 0x8F ||
            op == 0x8E || op == 0xC0 || op == 0xC1 || (op >= 0xD0 && op <= 0xD3) ||
            op == 0xF6 || op == 0xF7 || op == 0xFE || op == 0xFF) {
            unsigned m = b[pos + 1], mod = m >> 6, reg = (m >> 3) & 7, rm = m & 7;
            if (op == 0x8E && reg == 2) return false; /* SS assignment */
            if (op == 0x8E && reg == 3) p->ds_valid = false;
            if ((load || (alu && (op & 2) && op < 0x38)) && reg == 4) return false;
            if (group && reg != 7) rm_write = true;
            if (op == 0x86 || op == 0x87) { rm_write = true; if (reg == 4) return false; }
            if (op == 0x8F) { rm_write = true; p->sp += w; }
            if (op == 0xC0 || op == 0xC1 || (op >= 0xD0 && op <= 0xD3) || op == 0xFE || op == 0xFF ||
                ((op == 0xF6 || op == 0xF7) && (reg == 2 || reg == 3))) rm_write = true;
            if (rm_write && mod != 3) {
                bool known = absolute && mod == 0 && rm == (a == 4 ? 5u : 6u);
                uint32_t off = known ? (a == 4 ? vm_u32(b + pos + 2) : vm_u16(b + pos + 2)) : 0;
                bool byte = op == 0x88 || op == 0x86 || op == 0x80 || op == 0x82 || op == 0xC6 ||
                    op == 0xC0 || op == 0xD0 || op == 0xD2 || op == 0xF6 || op == 0xFE;
                flags_stack_store(p, d, known, d->decode_ds_base + off, byte ? 1 : op == 0x8C ? 2 : w);
            }
            if (rm_write && mod == 3 && rm == 4) {
                if ((op != 0x81 && op != 0x83) || (reg != 0 && reg != 5)) return false;
                int32_t imm = op == 0x83 ? (int8_t)b[len - 1] : w == 4 ? (int32_t)vm_u32(b + len - 4) : (int16_t)vm_u16(b + len - 2);
                if (imm < -4096 || imm > 4096) return false;
                p->sp += reg == 0 ? imm : -imm;
            }
        } else if (op == 0x0F) {
            /* The supported two-byte instructions with a register result
             * cannot assign ESP in a return proof. SETcc writes invalidate
             * the root snapshot if their destination is memory. */
            unsigned ext = b[pos + 1], m = b[pos + 2];
            if (ext >= 0x90 && ext <= 0x9F) {
                if ((m >> 6) != 3) flags_stack_store(p, d, false, 0, 1);
            }
            else if (((m >> 3) & 7) == 4) return false;
        }
    }
    return p->sp >= -4096 && p->sp <= 4096;
}
static bool flags_control_preceding(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs,
                                    uint8_t *pop, unsigned *width)
{
    struct dpmi *d = &v->dpmi;
    if (!d->decode_valid || d->decode_cs != (uint16_t)f->tf.cs || f->tf.eip > cs->limit) return false;
    struct flags_path paths[32] = {{.at=d->decode_eip, .stack_valid=d->decode_stack_valid, .ds_valid=d->decode_ds_valid}};
    struct { uint32_t at; int32_t sp; unsigned depth; } seen[64];
    unsigned head = 0, tail = 1, visited = 0, budget = 4096;
    struct flags_code cache = {0};
    while (head < tail && budget) {
        struct flags_path p = paths[head++];
        while (budget && p.at <= cs->limit) {
            if (p.at == f->tf.eip) {
                if (p.last == 0x9C) { *pop = 0; *width = p.last_w; return true; }
                if (p.previous == 0x9C && p.previous_w == p.last_w && pop_register(f, p.last)) {
                    *pop = p.last; *width = p.last_w; return true;
                }
                break;
            }
            bool duplicate = false;
            for (unsigned i = 0; i < visited; i++)
                if (seen[i].at == p.at && seen[i].sp == p.sp && seen[i].depth == p.depth) { duplicate = true; break; }
            if (duplicate) break;
            if (visited < ARRAY_SIZE(seen)) {
                seen[visited].at = p.at; seen[visited].sp = p.sp; seen[visited++].depth = p.depth;
            }
            uint8_t op;
            unsigned n = cs->limit - p.at >= 14 ? 15 : cs->limit - p.at + 1, w;
            const uint8_t *b = flags_read(v, cs, &cache, p.at, n);
            if (!b) break;
            unsigned pos = flags_opcode(b, n, cs->big, &w);
            if (pos == n) break;
            op = b[pos];
            bool call = op == 0xE8, jump = op == 0xE9 || op == 0xEB;
            bool cond = op >= 0x70 && op <= 0x7F;
            bool near_cond = op == 0x0F && pos + 1 < n && b[pos + 1] >= 0x80 && b[pos + 1] <= 0x8F;
            if (call || jump || cond || near_cond) {
                unsigned imm_at = pos + (near_cond ? 2 : 1), iw = cond || op == 0xEB ? 1 : w;
                unsigned len = imm_at + iw;
                if (len > n || len > budget) break;
                budget -= len;
                int32_t rel = iw == 1 ? (int8_t)b[imm_at] : iw == 2 ? (int16_t)vm_u16(b + imm_at) : (int32_t)vm_u32(b + imm_at);
                uint32_t next = p.at + len, target = next + (uint32_t)rel;
                if (iw == 2 || !cs->big) target &= 0xFFFF;
                p.previous = p.last = 0;
                if (call) {
                    if (p.depth == ARRAY_SIZE(p.call)) break;
                    p.sp -= w;
                    flags_stack_store(&p, d, true, d->decode_stack_linear + (uint32_t)p.sp, w);
                    p.call[p.depth].pc = w == 2 ? next & 0xFFFFu : next;
                    p.call[p.depth].sp = p.sp; p.call[p.depth].width = (uint8_t)w; p.call[p.depth++].valid = true;
                    p.at = target;
                } else if (jump) p.at = target;
                else {
                    if (tail < ARRAY_SIZE(paths)) { paths[tail] = p; paths[tail++].at = target; }
                    p.at = next;
                }
                continue;
            }
            if (op == 0xC3) {
                if (pos + 1 > budget) break;
                budget -= pos + 1;
                uint32_t target = 0;
                if (p.depth) {
                    if (p.sp != p.call[p.depth - 1].sp || !p.call[p.depth - 1].valid || p.call[p.depth - 1].width != w) break;
                    target = p.call[--p.depth].pc;
                } else {
                    if (!p.stack_valid || p.sp < 0 || (unsigned)p.sp > sizeof(d->decode_stack) - w) break;
                    memcpy(&target, (const uint8_t *)d->decode_stack + p.sp, w);
                }
                p.sp += w; p.at = target; p.previous = p.last = 0;
                continue;
            }
            unsigned len = flags_instruction(b, n, cs->big, &op, &w);
            if (!len || len > budget || !flags_stack_effect(&p, d, b, pos, len, w, cs->big)) break;
            budget -= len;
            p.previous = p.last; p.previous_w = p.last_w; p.last = op; p.last_w = (uint8_t)w;
            p.at += len;
            if (!cs->big) p.at &= 0xFFFF;
        }
    }
    return false;
}
/* ---- fx-16: proven CLI sites and seed demand ----
 * T23 trial e831e685 (BOOT.LOG vm_perf banks n=7/n=8, DOOM full screen):
 * the monitor took 1.62-1.63 s of every 5 s, as much as DOOM itself.
 * 6536-6719 return-tracker checkpoints (#DB, 37 us each), 7236-7568 PM
 * CLI/STI traps at 57 us each (the forward proofs below) and, on every PM
 * trap, a boundary seed (up to 16 decoded instructions plus a stack
 * snapshot). All of that only keeps a fresh boundary for the next CLI's
 * proof, although DOOM/DMX execute the same few flags-saving CLI sites
 * thousands of times per second. Windows 95 inspected the code before the
 * CLI on every trap (R. Chen, The Old New Thing, 2016-04-11); here the
 * adjacency is proven once by the unchanged forward decode, the proven
 * bytes are kept, and every later CLI at that address compares them before
 * the live image check that already guards every arm. */
#define DPMI_SEED_IDLE_MS 1000u
/* fx-q1track: "before any site was proven" lapses DPMI_SEED_IDLE_MS after
 * the client's reset. Every flags-saving candidate CLI either caches a site
 * (settled) or restarts the demand by its miss, so an unsettled client that
 * long past its entry has executed no candidate and a seed proves nothing.
 * DOS Quake (DJGPP v2, its disable/enable through INT 31h 0900h/0901h, no
 * PM CLI at all; T23 trial 93d20d3f, gen=58564, cli_hits=cli_learned=
 * cli_missed=0) kept the return tracker re-seeded at every PM trap of the
 * game: armed=41,700 hits=27,793 per 5 s (#DB at 39 us), lean=0. */
static bool dpmi_seed_wanted(const struct dosvm *v)
{
    const struct dpmi *d = &v->dpmi;
    return (!d->cli_settled && g_ticks - d->cli_reset_tick < DPMI_SEED_IDLE_MS) ||
           g_ticks - d->cli_miss_tick < DPMI_SEED_IDLE_MS;
}
static struct dpmi_cli_site *cli_site_find(struct dosvm *v, const struct dpmi_seg *cs, uint32_t linear)
{
    struct dpmi *d = &v->dpmi;
    for (unsigned i = 0; i < DPMI_CLI_SITES; i++) {
        struct dpmi_cli_site *s = &d->cli_site[i];
        if (!s->used || s->linear != linear || s->big != cs->big || s->client != d->clients) continue;
        uint8_t code[DPMI_CLI_BYTES];
        if (dosvm_read(v, linear - s->len, code, s->len) || memcmp(code, s->code, s->len)) {
            s->used = 0;                 /* rewritten code: prove it again */
            return 0;
        }
        s->used = ++d->cli_clock ? d->cli_clock : 1;
        return s;
    }
    return 0;
}
/* distance: bytes before the CLI the proof covered (from its observed
 * boundary, or the inspected pattern). The kept window is always the
 * DPMI_CLI_BYTES before the CLI (a 15-byte instruction plus one), so a
 * rewritten instruction just before a short proof is noticed as well. */
static bool cli_site_store(struct dosvm *v, const struct v86_frame *f, const struct dpmi_seg *cs,
                           uint8_t pop, unsigned width, uint32_t distance, bool provisional)
{
    struct dpmi *d = &v->dpmi;
    (void)distance;
    unsigned len = f->tf.eip < DPMI_CLI_BYTES ? f->tf.eip : DPMI_CLI_BYTES;
    uint32_t linear = cs->base + f->tf.eip;
    if (!len || f->tf.eip < len) return false;
    struct dpmi_cli_site *slot = &d->cli_site[0];
    for (unsigned i = 0; i < DPMI_CLI_SITES; i++)
        if (!d->cli_site[i].used || d->cli_site[i].used < slot->used) slot = &d->cli_site[i];
    struct dpmi_cli_site s = {.linear = linear, .pop = pop, .width = (uint8_t)width,
        .len = (uint8_t)len, .big = cs->big, .client = (uint8_t)d->clients, .provisional = provisional};
    for (unsigned i = 0; i < DPMI_CLI_SITES; i++)   /* an upgrade replaces its own entry */
        if (d->cli_site[i].used && d->cli_site[i].linear == linear) { slot = &d->cli_site[i]; break; }
    if (dosvm_read(v, linear - len, s.code, len)) return false;
    s.used = ++d->cli_clock ? d->cli_clock : 1;
    *slot = s;
    d->cli_settled = true;
    return true;
}
/* fx-16, the Windows 95 rule (Chen, above): when no forward proof reaches
 * the CLI, the code immediately before it must be PUSHF, or PUSHF; POP r
 * with matching operand sizes (Watcom's `pushfd; pop eax; cli`, DMX). The
 * caller then still requires the saved image (stack top or register) to
 * equal the live flags image before it sets TF, the check Windows 95 also
 * made. T23/host evidence: DMX's timer service at 01df:00244264 is reached
 * through `sti; ... lss esp` from its dispatcher; no forward decode can
 * cross the stack switch, so the old monitor left virtual IF clear after
 * DMX's POPFD for the rest of the timer handler, blocking the SB16 IRQ DMX
 * had re-enabled with STI (1134 misses in the host DOOM replay). */
static bool flags_pattern(struct dosvm *v, const struct v86_frame *f, const struct dpmi_seg *cs,
                          uint8_t *pop, unsigned *width)
{
    uint8_t b[5];
    if (f->tf.eip < sizeof(b) || f->tf.eip - sizeof(b) > cs->limit ||
        dosvm_read(v, cs->base + f->tf.eip - sizeof(b), b, sizeof(b))) return false;
    unsigned normal = cs->big ? 4 : 2, other = cs->big ? 2 : 4;
    if (b[4] == 0x9C) {                                    /* [66] 9C | FA */
        *pop = 0; *width = b[3] == 0x66 ? other : normal;
        return true;
    }
    if (b[4] < 0x58 || b[4] > 0x5F || b[4] == 0x5C) return false;
    unsigned at = 3, pop_w = normal;                       /* [66] 9C [66] 5r | FA */
    if (b[at] == 0x66) { pop_w = other; at--; }
    if (b[at] != 0x9C) return false;
    unsigned push_w = at && b[at - 1] == 0x66 ? other : normal;
    if (push_w != pop_w) return false;
    *pop = b[4]; *width = pop_w;
    return true;
}
void dpmi_cli_sites_reset(struct dosvm *v)
{
    struct dpmi *d = &v->dpmi;
    memset(d->cli_site, 0, sizeof(d->cli_site));
    d->cli_settled = false;
    d->cli_reset_tick = g_ticks;
}
static void armed_prune(struct dosvm *v, const struct v86_frame *f, bool arming);
/* t23-dosperf (2026-10-25): every rule that arms a CLI ends on the
 * instruction physically before it. The forward proof requires the last
 * decoded instruction, which ends exactly at the CLI, to be PUSHF or POP r
 * after PUSHF; the control-flow proof clears its last instruction at every
 * jump, call and return, so the same holds on any path; the pattern rule
 * reads the same bytes (flags_pattern). The opcode of that instruction is
 * its last byte, at CS:EIP-1. When that byte is neither 9Ch nor 58h-5Fh,
 * no proof can succeed from any seed: the CLI is not a flags-saving site.
 * Warcraft II demo (DOS/4GW Professional 1.97), its event loop at
 * 01F7:0022BBC6: PUSHFW; POP AX; MOV EDX,1; MOV [EBP-4],AX; MOV [EBP-0Ch],EDX;
 * CLI ... MOV EAX,[EBP-6]; SAR EAX,16; TEST AH,2; JZ; STI. The image goes
 * to a local and comes back through STI, which traps; AX still equals the
 * live image, so the CLI was a candidate whose proofs failed on every
 * execution (T23 trial c42f556e: cli_hits=457 cli_learned=4
 * cli_missed=9232, then 25770). Each miss decoded up to 4096 bytes twice
 * and restarted the seed demand (dpmi_seed_wanted), which kept every port
 * exit off the lean path. Such a CLI now ends here, cheaply, as it did
 * after the proofs: no image is armed either way. Unknown bytes (unreadable,
 * offset 0 of a 16-bit segment) keep the full proofs. */
static bool flags_save_adjacent(struct dosvm *v, const struct v86_frame *f, const struct dpmi_seg *cs)
{
    uint32_t eip = f->tf.eip;
    uint8_t last;
    if (!eip || eip - 1 > cs->limit || dosvm_read(v, cs->base + eip - 1, &last, 1)) return true;
    return last == 0x9C || (last >= 0x58 && last <= 0x5F);
}
static bool arm_flags_image(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs,
                            struct dpmi_armed *planted)
{
    /* Neither forward proof changes the candidate image. If no possible
     * POP register or stack word even matches its low half, the old final
     * equality check cannot succeed. Keep the full proof for every match. */
    uint16_t want16 = (f->tf.eflags & 0x0CD5u) | V86_IF | 2u;
    bool candidate = false;
    for (unsigned op = 0x58; op <= 0x5F; op++) {
        uint32_t *r = pop_register(f, (uint8_t)op);
        if (r && (uint16_t)*r == want16) { candidate = true; break; }
    }
    if (!candidate) {
        struct dpmi_seg ss;
        uint32_t lin;
        uint16_t image;
        uint16_t sel = (uint16_t)f->tf.user_ss;
        if (!dpmi_seg(v, sel, &ss) || !dpmi_ptr(v, sel,
            ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp, 2, false, &lin) ||
            dosvm_read(v, lin, &image, 2) || image != want16) return false;
    }
    uint8_t pop;
    unsigned width;
    struct dpmi *d = &v->dpmi;
    if (!flags_save_adjacent(v, f, cs)) { d->cli.unprovable++; return false; }
    d->cli.candidates++;
    struct dpmi_cli_site *site = cli_site_find(v, cs, cs->base + f->tf.eip);
    bool reached = false;
    if (site && site->provisional && d->decode_valid && d->decode_cs == (uint16_t)f->tf.cs &&
        d->decode_eip < f->tf.eip && f->tf.eip - d->decode_eip <= 256) {
        /* A pattern site meets a nearby boundary before it: decode once
         * more (bounded, so an undecodable gap is not paid on every CLI). */
        if (flags_preceding_reach(v, f, cs, &pop, &width, false, &reached)) {
            cli_site_store(v, f, cs, pop, width, f->tf.eip - d->decode_eip, false);
            site = 0; d->cli.proved++;
            goto proven;
        }
        if (reached) {                                                   /* disproved */
            site->used = 0; d->cli.missed++;
            d->cli_miss_tick = g_ticks;
            return false;
        }
    }
    if (site) { pop = site->pop; width = site->width; d->cli.hits++; }
    else {
        /* fx-doomwin: only a CLI left without a cached site restarts the
         * seed demand (DPMI_SEED_IDLE_MS of return-tracker breakpoints and
         * stack snapshots), so that its next execution finds a fresh
         * boundary. A CLI just proven and cached needs no seed any more.
         * Before, every proof restarted the demand, and the control-flow
         * proof was never cached, so DOOM's few learned sites kept the
         * tracker arming 32-hop breakpoint chains for a second each time,
         * at every PM trap of the window's 25-40 thousand per second and
         * in its busy waits (title, menus, wipes): T23 trial 6c3b7800 bank
         * n=4, 11,241 checkpoint hits of 12,132 #DB exits (454 ms, 37 us
         * each); host DOOM replay, 12,282 of 17,940 #DB in 30 s. A control
         * proof is cached like a forward proof: both decode from an
         * observed boundary and clear the remembered instructions at every
         * transfer, so PUSHF [POP r] physically precedes the CLI either way
         * and the kept bytes guard the site (cli_site_find), as the live
         * image check guards every arm. */
        bool stored;
        if (flags_preceding_reach(v, f, cs, &pop, &width, false, &reached)) {
            d->cli.proved++;
            stored = cli_site_store(v, f, cs, pop, width, f->tf.eip - d->decode_eip, false);
        } else if (flags_control_preceding(v, f, cs, &pop, &width)) {
            d->cli.control++;
            stored = cli_site_store(v, f, cs, pop, width, 0, false);
        } else if (!reached && flags_pattern(v, f, cs, &pop, &width)) {
            d->cli.pattern++;
            stored = cli_site_store(v, f, cs, pop, width, 5, true);
        } else { d->cli.missed++; d->cli_miss_tick = g_ticks; return false; }
        if (!stored) d->cli_miss_tick = g_ticks;
    }
proven:;
    /* PUSHF's image of the real flags: IF set (the host never runs a client
     * disabled), IOPL 0, NT and TF clear, status flags as now (POP and the
     * trapped CLI change none). */
    /* PUSHFD also preserves AC/ID and the CPU's VIF/VIP transport bits.
     * The latter can survive a previous guarded PVI window (including a
     * PUSHFD stepped after POPFD), independently of the current frame.
     * Ignore only VIF/VIP in the proof; retain them in the planted image.
     * RF/VM are cleared by PUSHFD. All other equality checks stay exact. */
    uint32_t want = (f->tf.eflags & (width == 4 ? 0x00240CD5u : 0x0CD5u)) | V86_IF | 2u;
    if (!pop) {                             /* decoded PUSHF; CLI */
        struct dpmi_seg ss;
        uint16_t sel = (uint16_t)f->tf.user_ss;
        uint32_t lin, image = 0;
        if (!dpmi_seg(v, sel, &ss)) return false;
        uint32_t esp = ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp;
        if (!dpmi_ptr(v, sel, esp, width, true, &lin) || dosvm_read(v, lin, &image, width) ||
            (image & ~(V86_VIF | V86_VIP)) != want) return false;
        /* An old SS may alias this slot. Clean up before planting, so its
         * intact-image check cannot erase the replacement's TF. */
        armed_prune(v, f, true);
        image |= V86_TF;
        *planted = (struct dpmi_armed){.offset = esp, .image = image, .ss = sel, .width = (uint8_t)width,
                                       .client = (uint8_t)d->clients, .depth = (uint8_t)d->depth, .stack = true};
        return !dosvm_write(v, lin, &image, width);
    }
    uint32_t *r = pop_register(f, pop);
    if (!r || ((width == 4 ? *r : (uint16_t)*r) & ~(V86_VIF | V86_VIP)) != want) return false;
    armed_prune(v, f, true);
    *r |= V86_TF;
    *planted = (struct dpmi_armed){.width = (uint8_t)width, .client = (uint8_t)d->clients, .depth = (uint8_t)d->depth};
    return true;
}

/* 2026-10-25 (dos-dpmi-contract.md, "Selector 40h and nested saved flags
 * images"): the planted images still owned. Before, one owner flag was
 * replaced by every arm and cleared by every owned trap, so an enclosing
 * region's live image kept its TF without an owner and its POPF's #DB
 * reached the client (Warcraft II demo, 1:000576D0 around 1:00057608).
 * Now an image stays owned beside newer ones while it is provably live: a
 * stack image of this client on the current stack that the stack pointer
 * has not passed (at an arm, the slot the new image reuses counts as
 * passed) and whose bytes are unchanged. Everything else is forgotten at
 * the next arm or owned trap, as the flag was: register images (Watcom's
 * flags-in-EAX restore may never POPF), images popped into a register
 * (DOS/16M's INT 31h 0302h wrapper: POP CX / STI) and images on another
 * stack, whose planted TF is taken out first if they are still intact, so
 * no unowned TF is left behind. An observed pop permanently disqualifies
 * that slot from enclosing a later image, even after stack expansion. Its
 * token keeps the register-image lifetime until the next arm/owned trap:
 * the TF may still be in a register after the pop.
 *
 * fx-tfleak (2026-10-31): forgetting an image does not remove its TF. Duke
 * Nukem 3D (5dd86ddd, Beta image 847d5a3b) left the game with "[dpmi]
 * exception n=01 eip=0027624c code=595b8bc0c38d" at depth 0: Apogee's
 * TS_SetTaskRate keeps its PUSHFD; POP EAX; CLI image in ESI across calls to
 * TS_SetClockSpeed/TS_SetTimerToMaxTaskRate (each PUSHFD; POP EAX; CLI ...
 * PUSH EAX; POPFD) and restores it with MOV EAX,ESI; PUSH EAX; POPFD; POP
 * ESI. With IRQ 0 pending the f3-15 bound forced virtual IF inside the
 * region (cadence_clock cli_learned 9 -> 11 in that window), the inner CLI,
 * otherwise reached with IF clear, armed and pruned the register image, and
 * the outer POPFD's trap after POP ESI had no owner. So an image is only
 * forgotten silently when armed_unplant took its TF out of the intact
 * bytes; otherwise it leaves a loose token (client, depth, time), which
 * does not count as armed (recovery, seeds and bursts keep the f3-06 rule)
 * and only claims a single step that no other owner claims, in the same
 * client and depth, as flags_restored would. */
static void loose_add(struct dosvm *v, const struct dpmi_armed *a)
{
    struct dpmi *d = &v->dpmi;
    if (d->if_loose >= DPMI_IF_LOOSE_MAX) {
        memmove(&d->loose[0], &d->loose[1], (DPMI_IF_LOOSE_MAX - 1) * sizeof(d->loose[0]));
        d->if_loose = DPMI_IF_LOOSE_MAX - 1;
    }
    d->loose[d->if_loose++] = (struct dpmi_loose){.tick = g_ticks, .client = a->client, .depth = a->depth};
    d->cli.loose++;
}
/* The newest live token of this client and depth; expired tokens go. */
static bool loose_take(struct dosvm *v)
{
    struct dpmi *d = &v->dpmi;
    bool taken = false;
    unsigned kept = 0;
    for (unsigned i = d->if_loose; i-- > 0;) {
        const struct dpmi_loose *l = &d->loose[i];
        if (g_ticks - l->tick >= DPMI_IF_LOOSE_MS) continue;
        if (!taken && l->client == d->clients && l->depth == d->depth) { taken = true; continue; }
        kept |= 1u << i;
    }
    unsigned n = 0;
    for (unsigned i = 0; i < d->if_loose; i++) if (kept & (1u << i)) d->loose[n++] = d->loose[i];
    d->if_loose = (uint8_t)n;
    if (taken) d->cli.loose_claimed++;
    return taken;
}
static bool armed_live(struct dosvm *v, const struct v86_frame *f, const struct dpmi_armed *a, bool arming)
{
    if (a->client != v->dpmi.clients || !a->stack || a->popped || a->ss != (uint16_t)f->tf.user_ss) return false;
    struct dpmi_seg ss;
    uint32_t lin, image = 0;
    if (!dpmi_seg(v, a->ss, &ss)) return false;
    uint32_t esp = ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp;
    if (arming ? a->offset <= esp : a->offset < esp) return false;
    return dpmi_ptr(v, a->ss, a->offset, a->width, false, &lin) && !dosvm_read(v, lin, &image, a->width) &&
           image == a->image;
}
/* True when the TF was taken out of the intact image (no TF left). */
static bool armed_unplant(struct dosvm *v, const struct v86_frame *f, const struct dpmi_armed *a)
{
    uint32_t lin, image = 0;
    if (!a->stack || a->client != v->dpmi.clients || a->ss == (uint16_t)f->tf.user_ss) return false;
    if (!dpmi_ptr(v, a->ss, a->offset, a->width, true, &lin) || dosvm_read(v, lin, &image, a->width) ||
        image != a->image) return false;
    image &= ~V86_TF;
    return !dosvm_write(v, lin, &image, a->width);
}
static void armed_prune(struct dosvm *v, const struct v86_frame *f, bool arming)
{
    struct dpmi *d = &v->dpmi;
    unsigned kept = 0;
    for (unsigned i = 0; i < d->if_armed && i < DPMI_IF_ARMED_MAX; i++) {
        if (armed_live(v, f, &d->armed[i], arming)) d->armed[kept++] = d->armed[i];
        else if (!armed_unplant(v, f, &d->armed[i])) loose_add(v, &d->armed[i]);
    }
    d->if_armed = (uint8_t)kept;
}
static void armed_observe(struct dosvm *v, const struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    /* A loaded image must reach flags_restored first. In particular, a
     * physical IRQ can interrupt POPF before its pending single-step. */
    if (!d->if_armed || (f->tf.eflags & V86_TF)) return;
    struct dpmi_seg ss;
    if (!dpmi_seg(v, (uint16_t)f->tf.user_ss, &ss)) return;
    uint32_t esp = ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp;
    for (unsigned i = 0; i < d->if_armed && i < DPMI_IF_ARMED_MAX; i++) {
        struct dpmi_armed *a = &d->armed[i];
        /* A popped image cannot become an enclosing stack image again.
         * Its TF may still be in a register (or another private stack of
         * a flat SS). Keep the existing unlocated-image lifetime through
         * the next arm/owned trap, which retires it instead of nesting it. */
        if (a->stack && a->client == d->clients && a->ss == (uint16_t)f->tf.user_ss && a->offset < esp)
            a->popped = true;
    }
}
static void armed_push(struct dosvm *v, const struct dpmi_armed *planted)
{
    struct dpmi *d = &v->dpmi;
    if (d->if_armed >= DPMI_IF_ARMED_MAX) {
        /* Deeper nesting than tracked: take the TF out of the outermost
         * image (its POPF then restores nothing; IF recovery covers it). */
        const struct dpmi_armed *old = &d->armed[0];
        uint32_t lin, image = 0;
        if (old->stack && dpmi_ptr(v, old->ss, old->offset, old->width, true, &lin) &&
            !dosvm_read(v, lin, &image, old->width) && image == old->image) {
            image &= ~V86_TF;
            if (dosvm_write(v, lin, &image, old->width)) loose_add(v, old);
        } else loose_add(v, old);                      /* fx-tfleak: its TF may still load */
        memmove(&d->armed[0], &d->armed[1], (DPMI_IF_ARMED_MAX - 1) * sizeof(d->armed[0]));
        d->if_armed = DPMI_IF_ARMED_MAX - 1;
    }
    d->armed[d->if_armed++] = *planted;
}
/* An owned POPF/IRET trap loaded one planted image (the newest, by
 * nesting); only enclosing live images on this stack stay owned. */
static void armed_consume(struct dosvm *v, const struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (d->if_armed) d->if_armed--;
    armed_prune(v, f, false);
}

/* fx-tfleak: the instruction a planted TF steps after its POPF/IRET can be
 * PUSHF (RestoreInterrupts(flags); flags = DisableInterrupts(); inlined back
 * to back: PUSH EAX; POPFD; PUSHFD; POP EAX; CLI). PUSHF then saves the
 * host's TF, and that copy is the next region's image, loaded by its POPF
 * with no owner (its CLI is not armed: the copy no longer matches the live
 * flags). At the owned BS right after a PUSHF (CS:EIP-1 is 9Ch, no transfer
 * in between), the copy is the word at SS:(E)SP equal to the live flags,
 * TF included; take the TF out of it. */
static void flags_copy_unplant(struct dosvm *v, const struct v86_frame *f)
{
    struct dpmi_seg cs, ss;
    uint8_t op = 0;
    uint16_t image = 0;
    uint32_t lin;
    uint16_t sel = (uint16_t)f->tf.user_ss;
    if (!(f->tf.eflags & V86_TF) || !dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || !f->tf.eip ||
        f->tf.eip - 1 > cs.limit || dosvm_read(v, cs.base + f->tf.eip - 1, &op, 1) || op != 0x9C ||
        !dpmi_seg(v, sel, &ss) || !dpmi_ptr(v, sel, ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp, 2, true, &lin) ||
        dosvm_read(v, lin, &image, 2) || image != (uint16_t)f->tf.eflags) return;
    image &= (uint16_t)~V86_TF;
    dosvm_write(v, lin, &image, 2);
}
/* BS proves a stepped instruction even if it cleared saved TF. MOV/POP SS
 * defer this trap through the following instruction. Other faulting forms
 * retain TF until the monitor has handled them (CLI/INT/#PF). fx-tfleak:
 * with no armed image, a loose token of this client and depth owns it; a
 * client stepping itself through its exception frames owns every step. */
static bool flags_restored(struct dosvm *v, struct v86_frame *f, uint32_t dr6)
{
    struct dpmi *d = &v->dpmi;
    bool step = f->tf.vector == 1 ? (dr6 & (1u << 14)) != 0 : (f->tf.eflags & V86_TF) != 0;
    if (d->if_step || !step || d->client_tf) return false;
    if (d->if_armed) armed_consume(v, f);   /* enclosing regions' live images stay owned */
    else if (!loose_take(v)) return false;
    if (f->tf.vector == 1) flags_copy_unplant(v, f);
    f->tf.eflags &= ~V86_TF;
    dosvm_vif_restore(v, true, DOSVM_IF_POPF);
    d->stats.if_restored++;
    dosvm_trace(v, DOSVM_TRACE_FLAGS, f, 1, 1, 0);
    return true;
}
/* fx-tfleak: a planted image's POPF/IRET has retired (its TF is live, its
 * single step still due one instruction later) at a boundary where the
 * host is about to save this frame in a kernel record (an IRQ or mouse/IPX
 * callback) because virtual IF is already set (f3-15 forced restore, STI,
 * 0901h inside the region). The handler's own arms and owned traps forget
 * the image meanwhile, and the record would bring the TF back without an
 * owner after the IRET. The restore belongs to this boundary: POPF has no
 * interrupt shadow, the image set IF here, and it is retired before the
 * frame is saved (IRQ entry clears owned live TF, F3-34). No guest memory
 * is touched (callers may run with interrupts off); the next arm or owned
 * trap prunes the remaining images as usual. */
void dpmi_flags_boundary(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (!d->active || !v->frame_pm || !v86_vif(&v->monitor) || !(f->tf.eflags & V86_TF) || d->client_tf ||
        d->if_step || d->return_step || d->shadow_step) return;
    if (d->if_armed) d->if_armed--;
    else if (!loose_take(v)) return;
    f->tf.eflags &= ~V86_TF;
    d->stats.if_restored++;
}

/* f3-34: acquire actual boundaries through sparse execute breakpoints.
 * The remaining budget counts decoding and exceptional fallback TF steps.
 * The safety predicate also serves the independent f3-15 recovery path. */
#define DPMI_RETURN_STEPS 512u
#define DPMI_RETURN_HOPS 32u
static bool return_context(const struct dpmi *d, const struct v86_frame *f)
{
    return (uint16_t)f->tf.cs == d->return_cs && (uint16_t)f->tf.user_ss == d->return_ss &&
           d->depth == d->return_depth && d->clients == d->return_client;
}
static bool return_step_safe(struct dosvm *v, const struct v86_frame *f)
{
    struct dpmi_seg cs;
    uint8_t b[15];
    if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || f->tf.eip > cs.limit) return false;
    unsigned n = cs.limit - f->tf.eip >= 14 ? 15 : cs.limit - f->tf.eip + 1;
    if (dosvm_read(v, cs.base + f->tf.eip, b, n)) return false;
    /* This PC is an actual CPU boundary, not a static control-flow guess.
     * Inspect every legacy prefix so even REP/LOCK PUSHF cannot save host
     * TF. Ordinary instructions are executed/validated by the CPU; faults
     * cancel tracking in pm_trap. Only operations that save/load flags,
     * suppress #DB through SS, or change our code/context need exclusion. */
    unsigned pos = 0;
    while (pos < n) {
        uint8_t op = b[pos];
        if (op == 0x66 || op == 0x67 || op == 0xF0 || op == 0xF2 || op == 0xF3 ||
            op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E || op == 0x64 || op == 0x65) pos++;
        else break;
    }
    if (pos == n) return false;
    unsigned op = b[pos];
    if (op == 0x9C || op == 0x9D || op == 0xFA || op == 0xFB || op == 0x17 ||
        op == 0xCF || op == 0xCB || op == 0xCA || op == 0xEA || op == 0x9A ||
        op == 0xCD || op == 0xCC || op == 0xCE || op == 0xF1) return false;
    if ((op == 0x8E || op == 0xFF) && pos + 1 == n) return false;
    if (op == 0x8E && ((b[pos + 1] >> 3) & 7) == 2) return false;
    if (op == 0xFF && (((b[pos + 1] >> 3) & 7) == 3 || ((b[pos + 1] >> 3) & 7) == 5)) return false;
    if (op == 0x0F) {
        if (pos + 1 == n) return false;
        unsigned ext = b[pos + 1];
        if (ext == 0xB2 || ext == 0x34 || ext == 0x35 || ext == 0x05 || ext == 0x07 || ext == 0xAA) return false;
    }
    return true;
}

/* Recovery uses actual CPU boundaries, never a backwards opcode guess.
 * See docs/validation/2026-10-14-f3-15-virtual-if.md. The time bound also
 * covers a restore that retired before tracing began, or an unsafe barrier. */
#define DPMI_IF_STEPS 4096u
#define DPMI_IF_WAIT_MS 2u
#define DPMI_IF_RECORDS 16u
static bool if_step_context(const struct dpmi *d, const struct v86_frame *f, bool retired)
{
    return (uint16_t)f->tf.cs == (retired && d->if_restore_step ? d->if_target_cs : d->if_step_cs) &&
           (uint16_t)f->tf.user_ss == d->if_step_ss && d->depth == d->if_step_depth &&
           d->clients == d->if_step_client;
}
/* fx-raptorkbd: the time bound exists for a POPF/IRET that restored IF
 * where the monitor could not see it. Raptor's dialog loop (DOS/4GW;
 * dosraptor GFX/swdapi.c SWD_Dialog: _disable(); g_key = lastscan;
 * g_ascii = lastascii; lastscan = 0; lastascii = 0; _enable()) keeps seven
 * instructions under a plain CLI. With IRQ 1 pending at that CLI the
 * monitor stepped them; a 2 ms deschedule inside the region reached the
 * bound and IRQ 1's handler ran between the read and the clear of lastscan,
 * so Enter was lost (calibration a6ac1e89, Beta image ee36794b). When
 * every instruction since the client's own trapped CLI has been observed
 * (a retired recovery step, or a trap at the very boundary the client was
 * resumed at), no restore can have been missed and virtual IF is known to
 * be clear: the bound then waits until the trace breaks (an instruction
 * run unobserved, a lean exit, a mode switch or handler, an armed image,
 * which is not stepped) or DPMI_IF_TRACE_STEPS steps have retired. That
 * cap keeps a long traced region at about the stepping the 2 ms bound
 * already allowed (37 us per #DB exit on the T23). DOSEMU2's dpmi_timer
 * also times out only a CLI that follows a flags save (dpmi.c, "DOOM cli
 * work-around"); STI always ends the region. */
#define DPMI_IF_TRACE_STEPS 64u
static void if_trace_mark(struct dpmi *d, const struct v86_frame *f)
{
    d->if_trace_live = true;
    d->if_trace_cs = (uint16_t)f->tf.cs; d->if_trace_eip = f->tf.eip;
    d->if_trace_ss = (uint16_t)f->tf.user_ss; d->if_trace_esp = f->tf.user_esp;
    d->if_trace_depth = (uint8_t)d->depth; d->if_trace_client = (uint8_t)d->clients;
}
static void if_trace_drop(struct dpmi *d) { d->if_traced = d->if_trace_live = false; }
/* fx-claude-dosperf: the plain-CLI proof across a register-only PM INT
 * service retired at trap entry (dosvm.c fast_control: INT 21h AH=2Ch,
 * INT 1Ah AH=00h). T23 img23 (04876b555): Warcraft II polls AH=2Ch
 * 7.1-7.5k times a second from inside its own CLI region (cli_off per
 * call), so the entry route refused every call (control_fast time=0) and
 * each took the 28 us ordinary route. holds: if_trace_exit's boundary test
 * (no owned step is involved at such an entry). resume: the branch of
 * if_recovery_prepare that applies with IF clear and no IRQ pending, at the
 * frame the client resumes at. The caller checked that nothing is pending. */
bool dpmi_lean_trace_holds(const struct dosvm *v, const struct v86_frame *f)
{
    const struct dpmi *d = &v->dpmi;
    return d->if_traced && d->if_trace_live && (uint16_t)f->tf.cs == d->if_trace_cs && f->tf.eip == d->if_trace_eip &&
        (uint16_t)f->tf.user_ss == d->if_trace_ss && f->tf.user_esp == d->if_trace_esp &&
        d->depth == d->if_trace_depth && d->clients == d->if_trace_client;
}
void dpmi_lean_trace_resume(struct dosvm *v, const struct v86_frame *f)
{
    v->dpmi.if_traced = true;
    if_trace_mark(&v->dpmi, f);
}
/* At a PM exit, before any owned trap is consumed: the proof survives only
 * when the client is still at the boundary it was resumed at (the
 * instruction there trapped, faulted or was interrupted before it ran) or
 * the recovery step armed there has just retired (BS). */
static void if_trace_exit(struct dpmi *d, const struct v86_frame *f, uint32_t dr6)
{
    bool at = d->if_trace_live && (uint16_t)f->tf.cs == d->if_trace_cs && f->tf.eip == d->if_trace_eip &&
              (uint16_t)f->tf.user_ss == d->if_trace_ss && f->tf.user_esp == d->if_trace_esp &&
              d->depth == d->if_trace_depth && d->clients == d->if_trace_client;
    bool stepped = d->if_trace_live && d->if_step && f->tf.vector == 1 && (dr6 & (1u << 14)) &&
                   if_step_context(d, f, true);
    if (!at && !stepped) d->if_traced = false;
    d->if_trace_live = false;
}
static void if_recovery_record(struct dosvm *v, const struct v86_frame *f, uint64_t age,
                               const char *reason)
{
    struct dpmi *d = &v->dpmi;
    if (!(g_boot.flags & CBI_F_VERBOSE) || d->if_records >= DPMI_IF_RECORDS) return;
    d->if_records++;
    uint8_t code[16] = {0}; uint32_t stack[3] = {0}, lin;
    struct dpmi_seg cs, ss;
    bool code_ok = dpmi_seg(v, (uint16_t)f->tf.cs, &cs) && f->tf.eip <= cs.limit &&
        cs.limit - f->tf.eip >= sizeof(code) - 1 && !dosvm_read(v, cs.base + f->tf.eip, code, sizeof(code));
    bool stack_ok = dpmi_seg(v, (uint16_t)f->tf.user_ss, &ss) &&
        dpmi_ptr(v, (uint16_t)f->tf.user_ss, ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp,
                 sizeof(stack), false, &lin) && !dosvm_read(v, lin, stack, sizeof(stack));
    static const char hex[] = "0123456789abcdef";
    char bytes[33];
    for (unsigned i = 0; i < sizeof(code); i++) { bytes[i * 2] = hex[code[i] >> 4]; bytes[i * 2 + 1] = hex[code[i] & 15]; }
    bytes[32] = 0;
    uint32_t flags = irq_save();
    unsigned irr = v->monitor.pic[0].irr | (unsigned)v->monitor.pic[1].irr << 8;
    unsigned isr = v->monitor.pic[0].isr | (unsigned)v->monitor.pic[1].isr << 8;
    unsigned imr = v->monitor.pic[0].imr | (unsigned)v->monitor.pic[1].imr << 8;
    irq_restore(flags);
    /* Two bounded rows form one watchdog snapshot; dosvm_diag defers both
     * during a guest IRQ, so the UART cannot hold up the handler. */
    dosvm_diag(v, "group=vm_if_stall vm=%u gen=%u pc=%04x:%08x vif=%u arm=%u seed=%u:%04x:%08x irr=%04x isr=%04x imr=%04x ms=%llu steps=%u reason=%s",
        v->info.key.id, v->info.key.generation, f->tf.cs & 0xFFFF, f->tf.eip, v86_vif(&v->monitor),
        d->if_armed, d->decode_valid, d->decode_cs, d->decode_eip, irr, isr, imr, age, d->if_steps, reason);
    dosvm_diag(v, "group=vm_if_stall_image vm=%u gen=%u pc=%04x:%08x code=%s ss=%04x esp=%08x ok=%u,%u stack=%08x,%08x,%08x path=trap",
        v->info.key.id, v->info.key.generation, f->tf.cs & 0xFFFF, f->tf.eip, bytes,
        f->tf.user_ss & 0xFFFF, f->tf.user_esp, code_ok, stack_ok, stack[0], stack[1], stack[2]);
}
static void if_recovery_end(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (d->if_step && if_step_context(d, f, false)) f->tf.eflags &= ~V86_TF;
    d->if_waiting = d->if_step = d->if_restore_step = false;
    d->if_steps = 0;
}
static bool if_recovery_trap(struct dosvm *v, struct v86_frame *f, uint32_t dr6)
{
    struct dpmi *d = &v->dpmi;
    if (!d->if_step) return false;
    bool bs = f->tf.vector == 1 && (dr6 & (1u << 14));
    if (bs && if_step_context(d, f, true)) {
        f->tf.eflags &= ~V86_TF;
        d->if_steps++;
        if (d->if_restore_step && d->if_restore_vif &&
            f->tf.eip == d->if_target_eip && f->tf.user_esp == d->if_target_sp) {
            dosvm_vif_restore(v, true, DOSVM_IF_POPF);
            d->if_armed = false;
            d->stats.if_restored++;
            dosvm_boundary(v, f, "if_step_restore");
        }
        d->if_step = d->if_restore_step = false;
        /* B0-B3/BD/BT remain client events even when BS is monitor-owned. */
        return !(dr6 & (15u | (1u << 13) | (1u << 15)));
    }
    if (f->tf.vector >= 0x20 && f->tf.vector < 0x30) return false; /* not retirement */
    if (if_step_context(d, f, false)) f->tf.eflags &= ~V86_TF;
    d->if_step = d->if_restore_step = false; /* fault/debugger: do not claim a restore */
    return false;
}
static void if_recovery_arm(struct dosvm *v, struct v86_frame *f);
static void if_recovery_prepare(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    uint32_t flags = irq_save();
    dosvm_pic_cascade(&v->monitor);
    bool pending = dosvm_pic_pending(&v->monitor) >= 0 ||
        (v->mouse.pending_mask && v->mouse.mask && !v->mouse.active);
    uint64_t tick = g_ticks;
    irq_restore(flags);
    if (!v->frame_pm || v86_vif(&v->monitor) || !pending) {
        if_recovery_end(v, f);
        /* fx-raptorkbd: IF still clear and nothing pending: the client runs
         * on from here, and its next exit decides whether the proof holds. */
        if (v->frame_pm && !v86_vif(&v->monitor) && d->if_traced) if_trace_mark(d, f);
        else if_trace_drop(d);
        return;
    }
    /* Handlers/callbacks are not ordinary client code. F3-44 expires stale
     * hardware obligations by evidence/time; their retained late-return
     * continuations cannot lock virtual IF. Other host handler frames
     * still have an observed return and keep their explicit IF state. */
    for (unsigned i = 0; i < d->depth; i++) {
        const struct dpmi_record *r = &d->rec[i];
        bool handler = r->flags & DPMI_RF_HWINT ? !r->isr_expired :
            r->kind == DPMI_REC_PMINT || r->kind == DPMI_REC_EXCEPTION || r->kind == DPMI_REC_CALLBACK;
        if (!handler) continue;
        if_recovery_end(v, f);
        if_trace_drop(d);
        return;
    }
    if (!d->if_waiting) { d->if_waiting = true; d->if_wait_tick = tick; d->if_steps = 0; }
    uint64_t age = tick - d->if_wait_tick;
    /* Host stubs and halted clients are not ordinary client execution.
     * Do not turn a scheduling delay at such a boundary into IF evidence. */
    bool ordinary = (uint16_t)f->tf.cs != DPMI_HOST_CS && v->monitor.state != V86_HALTED;
    /* fx-raptorkbd: a region traced since its CLI holds no missed restore. */
    bool traced = d->if_traced && d->if_steps < DPMI_IF_TRACE_STEPS;
    if (ordinary && age >= DPMI_IF_WAIT_MS && !traced) {
        if_recovery_record(v, f, age, "time");
        if_recovery_end(v, f);
        if_trace_drop(d);
        /* A previously patched saved image can still load TF later. Keep
         * its owner until flags_restored consumes it; never orphan that TF. */
        dosvm_vif_restore(v, true, DOSVM_IF_FORCED);
        dosvm_boundary(v, f, "if_forced");
        return;
    }
    if_recovery_arm(v, f);
    if (d->if_traced) if_trace_mark(d, f);
}
/* The f3-15 recovery step towards a restore, while virtual IF is clear and
 * an IRQ is pending (if_recovery_prepare). */
static void if_recovery_arm(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (d->if_step || d->if_steps >= DPMI_IF_STEPS) return;
    /* fx-16: an armed saved image reports its own restore one instruction
     * after its POPF/IRET; stepping toward it only adds #DB exits (37 us
     * each on the T23). The time bound above still applies. */
    if (d->if_armed) return;
    /* Return acquisition is inactive when virtual IF is clear. Retire
     * its checkpoint before recovery; never clear a client's TF here. */
    if (d->return_steps && return_context(d, f)) dpmi_return_cancel(v);
    if (f->tf.eflags & (V86_TF | (1u << 14)) || d->dr7) return;
    struct dpmi_seg cs;
    uint8_t b[15]; unsigned w;
    if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || f->tf.eip > cs.limit) return;
    unsigned n = cs.limit - f->tf.eip >= 14 ? 15 : cs.limit - f->tf.eip + 1;
    if (dosvm_read(v, cs.base + f->tf.eip, b, n)) return;
    unsigned pos = flags_opcode(b, n, cs.big, &w);
    if (pos == n) return;
    bool restore = b[pos] == 0x9D || b[pos] == 0xCF;
    if (restore) {
        /* Exact boundary, checked image. TF was already set at instruction
         * entry, so BS occurs even when POPF/IRET clears it (Intel SDM).
         * Restrict IRET to ordinary same-ring frames, leaving CPU validation
         * and execution to the CPU. No speculative stack writes. */
        for (unsigned i = 0; i < pos; i++) if (b[i] != 0x66) return;
        struct v86_frame next = *f;
        uint32_t image;
        if (b[pos] == 0xCF) {
            uint32_t ip, sel;
            if (!dpmi_pop(v, &next, &ip, w) || !dpmi_pop(v, &next, &sel, w) ||
                !dpmi_pop(v, &next, &image, w) || (sel & 3) != 3 ||
                !dpmi_handler_live(v, (struct dpmi_vec){.off=ip, .sel=(uint16_t)sel})) return;
            next.tf.cs = (uint16_t)sel; next.tf.eip = ip;
        } else {
            if (!dpmi_pop(v, &next, &image, w)) return;
            next.tf.eip = cs.big ? f->tf.eip + pos + 1 : (uint16_t)(f->tf.eip + pos + 1);
        }
        if (image & (V86_VM | (1u << 14))) return;
        if ((image & V86_TF) && !d->if_armed) return; /* a client's debugger TF */
        d->if_restore_step = true;
        d->if_restore_vif = (image & V86_IF) != 0;
        d->if_target_cs = (uint16_t)next.tf.cs;
        d->if_target_eip = next.tf.eip; d->if_target_sp = next.tf.user_esp;
    } else if (!return_step_safe(v, f)) return;
    d->if_step_cs = (uint16_t)f->tf.cs; d->if_step_ss = (uint16_t)f->tf.user_ss;
    d->if_step_depth = (uint8_t)d->depth; d->if_step_client = (uint8_t)d->clients;
    d->if_step = true;
    f->tf.eflags |= V86_TF;
}

/* F3-45: only an exact interrupted context proves return outside the host
 * stubs. A flat selector can cover multiple private stacks, so even a move
 * above the original frame is not proof. Keep timed-out records as
 * continuations so a late host-owned trampoline still has its exact state.
 * Research/limits: execution-abi.md and f3-42-guest-isr-latency.md. */
void dpmi_irq_resync(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (!d->active) return;
    /* The normal return paths own these boundaries, even if the physical
     * timer interrupts just before the HLT/INT FE executes. */
    if ((v->frame_pm && (uint16_t)f->tf.cs == DPMI_HOST_CS) ||
        (!v->frame_pm && f->tf.cs == 0xF000 &&
         (f->tf.eip == DPMI_RM_RETURN || f->tf.eip == DPMI_RM_RETURN + 2))) return;
    for (unsigned n = d->depth; n; n--) {
        struct dpmi_record *r = &d->rec[n - 1];
        if (!(r->flags & DPMI_RF_HWINT) || (!r->isr_measured && !r->isr_expired) ||
            r->client != d->clients) continue;
        bool returned = r->saved_pm == v->frame_pm && f->tf.cs == r->saved.tf.cs &&
            f->tf.eip == r->saved.tf.eip && f->tf.user_ss == r->saved.tf.user_ss &&
            f->tf.user_esp == r->saved.tf.user_esp;
        if (returned) {
            bool vif = (r->saved.tf.eflags & V86_VIF) != 0;
            if_recovery_end(v, f);
            dpmi_return_cancel(v);
            for (unsigned i = n - 1; i < d->depth; i++) dosvm_irq_complete(v, &d->rec[i]);
            dpmi_unwind(v, n - 1);
            /* Preserve the exact returned context's live host-stack bytes
             * when the next IRQ allocates a frame. */
            dpmi_lock_below(v, f);
            d->decode_valid = d->decode_stack_valid = d->decode_ds_valid = false;
            v->perf.isr_retired++;
            dosvm_vif_restore(v, vif, DOSVM_IF_TRAMPOLINE);
            continue;
        }
        if (!r->isr_expired && g_ticks - r->isr_tick >= DPMI_ISR_WAIT_MS) {
            dosvm_isr_end(v, r);
            r->isr_measured = false;
            r->isr_expired = true;
            v->perf.isr_expired++;
        }
    }
}
/* A return value may be computed before the pops/RET. These complete
 * encodings write only registers other than SP; no future return slot can
 * be replaced. Length/operand bounds are checked by flags_instruction. */
static bool return_register_instruction(const uint8_t *b, unsigned pos)
{
    uint8_t op = b[pos];
    if (op == 0x8B || op == 0x8D) return ((b[pos + 1] >> 3) & 7) != 4;
    if (op == 0x89 || op == 0xC1 || op == 0xD1 || op == 0xD3)
        return (b[pos + 1] >> 6) == 3 && (b[pos + 1] & 7) != 4;
    if (op < 0x40 && (op & 7) < 4) {
        if (op >= 0x38) return true; /* CMP never assigns SP or memory */
        if (op & 2) return ((b[pos + 1] >> 3) & 7) != 4;
        return (b[pos + 1] >> 6) == 3 && (b[pos + 1] & 7) != 4;
    }
    return false;
}
#include "dpmi_return.inc"
static void return_boundary_seed(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (d->return_steps) {
        return_resume(v, f);
        if (d->return_steps || d->return_step) return;
    }
    if (!v86_vif(&v->monitor) || d->if_armed || (f->tf.eflags & (V86_TF | (1u << 14)))) return;
    /* fx-16: no CLI needs a fresh boundary while every flags-saving CLI is
     * a proven site; an in-flight acquisition above still completes. */
    if (!dpmi_seed_wanted(v)) { d->cli.seeds_skipped++; return; }
    d->cli.seeds++;
    struct dpmi_seg cs, ss;
    if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs) || !dpmi_seg(v, (uint16_t)f->tf.user_ss, &ss)) return;
    uint32_t at = f->tf.eip, consumed = 0;
    for (unsigned instructions = 0; instructions < 16; instructions++) {
        uint8_t b[15], decoded; unsigned w;
        if (at > cs.limit) return;
        unsigned n = cs.limit - at >= 14 ? 15 : cs.limit - at + 1;
        if (dosvm_read(v, cs.base + at, b, n)) return;
        unsigned pos = flags_opcode(b, n, cs.big, &w);
        if (pos == n) return;
        unsigned op = b[pos], len;
        /* Non-writing epilogue: segment pops, POPAD, ADD SP/ESP, IRET. */
        for (unsigned i = 0; i < pos; i++) if (b[i] != 0x66) return;
        if (op == 0xC3 || op == 0xC2) {
            if (op == 0xC2 && pos + 3 > n) return;
            uint32_t sp = ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp;
            uint32_t linear, target = 0;
            if (sp > UINT32_MAX - consumed ||
                !dpmi_ptr(v, (uint16_t)f->tf.user_ss, sp + consumed, w, false, &linear) ||
                dosvm_read(v, linear, &target, w) ||
                !dpmi_handler_live(v, (struct dpmi_vec){.sel=(uint16_t)f->tf.cs, .off=target})) return;
            /* A predicted PC is never proof. Prefer an execute fault; full
             * client DR allocation falls back to checked CPU steps. */
            d->return_steps = DPMI_RETURN_STEPS;
            d->return_hops = DPMI_RETURN_HOPS;
            d->return_tick = g_ticks; d->return_irqs = 0; d->return_replan = false;
            return_arm(v, f, (uint16_t)f->tf.cs, target);
            dosvm_boundary(v, f, "ret_seed");
            return;
        }
        if (op == 0xCF) {
            uint32_t sp = ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp;
            if (consumed > 64 || sp > UINT32_MAX - consumed) return;
            uint32_t linear, frame[4] = {0};
            if (!dpmi_ptr(v, (uint16_t)f->tf.user_ss, sp + consumed, 4 * w, false, &linear)) return;
            for (unsigned i = 0; i < 4; i++) if (dosvm_read(v, linear + i * w, &frame[i], w)) return;
            uint16_t selector = (uint16_t)frame[1]; /* IRETD discards the upper half */
            if ((selector & 3) != 3 || ((uint16_t)f->tf.cs & 3) != 3 ||
                selector == (uint16_t)f->tf.cs || /* tracking must start after IRET */
                (frame[2] & (V86_VM | V86_TF | (1u << 14))) ||
                !dpmi_handler_live(v, (struct dpmi_vec){.sel=selector, .off=frame[0]}) ||
                !dpmi_handler_live(v, (struct dpmi_vec){.sel=selector, .off=frame[3]})) return;
            struct dpmi_seg target; uint8_t first;
            if (!dpmi_seg(v, selector, &target) || dosvm_read(v, target.base + frame[0], &first, 1) ||
                first != 0xC3 || (target.big ? 4u : 2u) != w) return;
            d->return_steps = DPMI_RETURN_STEPS;
            d->return_hops = DPMI_RETURN_HOPS;
            d->return_tick = g_ticks; d->return_irqs = 0; d->return_replan = false;
            return_arm(v, f, selector, frame[3]); /* IRET -> RET -> caller */
            dosvm_boundary(v, f, "iret_seed");
            return;
        }
        len = flags_instruction(b, n, cs.big, &decoded, &w);
        if (op == 0x0F && pos + 1 < n && (b[pos + 1] == 0xA1 || b[pos + 1] == 0xA9)) {
            len = pos + 2; consumed += w;
        } else if (op == 0x1F || op == 0x07 || (op >= 0x58 && op <= 0x5F && op != 0x5C)) consumed += w;
        else if (op == 0x61) consumed += 8 * w;
        else if (op == 0x83 && pos + 2 < n && b[pos + 1] == 0xC4 && (int8_t)b[pos + 2] >= 0) {
            /* ADD SP updates only the low half even on a 32-bit stack. A
             * wrap invalidates our monotonically advancing frame offset. */
            if (w == 2 && (uint16_t)(f->tf.user_esp + consumed) > 0xFFFFu - b[pos + 2]) return;
            consumed += b[pos + 2];
        }
        else if (op != 0x90 && (!len || !return_register_instruction(b, pos))) return;
        if (!len || consumed > 64 || at > UINT32_MAX - len) return;
        at += len;
    }
}

/* t23-dosperf review: the monitor's own single step of the STI-shadowed
 * instruction while a virtual IRQ is deliverable (shadow_trap below, for a
 * physical IRQ at the shadowed address; fx-raptorkbd: also at the STI
 * itself). The BS trap after it ends the shadow and lets that exit
 * deliver. Only an instruction return_step_safe admits, and only while no
 * client TF, other owned step, return tracker or watchpoint is live. */
static void shadow_step_plant(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (!d->shadow || d->shadow_step || !v86_vif(&v->monitor) || (f->tf.eflags & (V86_TF | (1u << 14))) ||
        d->if_step || d->return_steps || d->return_step || d->dr7 || (uint16_t)f->tf.cs == DPMI_HOST_CS)
        return;
    uint32_t flags = irq_save();
    dosvm_pic_cascade(&v->monitor);
    bool pending = dosvm_pic_pending(&v->monitor) >= 0;
    irq_restore(flags);
    if (!pending || !return_step_safe(v, f)) return;
    d->shadow_step = true;
    d->shadow_step_ss = (uint16_t)f->tf.user_ss;
    d->shadow_step_depth = (uint8_t)d->depth;
    d->shadow_step_client = (uint8_t)d->clients;
    d->shadow_steps++;
    f->tf.eflags |= V86_TF;
}
/* PM CLI (FAh) and STI (FBh) at CPL 3 with IOPL 0: the virtual IF, the
 * fx-16 flags image of a flags-saving CLI and the STI shadow. next is the
 * address after the instruction (prefixes included), masked to the code
 * segment's size. emulate and the lean exit (dpmi_lean_flags) share it. */
static void pm_flags_insn(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs, uint8_t op, uint32_t next,
                          bool save_possible)
{
    struct dpmi *d = &v->dpmi;
    v->perf.cause = DOSVM_COST_PM_FLAGS;
    if (op == 0xFA) {
        v->perf.pm_flags.cli++;
        if (!v86_vif(&v->monitor)) v->perf.pm_flags.cli_off++;
        /* A fresh CLI starts a fresh ordinary-code grace period even if
         * virtual IF was already clear and an IRQ has long been pending. */
        d->if_waiting = false;
        d->if_steps = 0;
        /* An image armed by an enclosing region and still live keeps its
         * TF and its owner beside the new one (armed_push). */
        struct dpmi_armed planted;
        bool armed = save_possible && v86_vif(&v->monitor) && arm_flags_image(v, f, cs, &planted);
        if (armed) {
            armed_push(v, &planted);
            d->stats.if_armed++;
            v->perf.pm_flags.cli_armed++;
        }
        v86_set_vif(&v->monitor, false);
        dosvm_trace(v, DOSVM_TRACE_FLAGS, f, 0, armed, 0);
    } else if (!v86_vif(&v->monitor)) {
        v->perf.pm_flags.sti++;
        /* STI shadow: no IRQ before the next instruction retires. That
         * instruction is stepped only through shadow_step_plant, which
         * refuses PUSHF (TF would leak into its image: PUSHF does not trap
         * at IOPL 0 in protected mode). dpmi_pm_trap ends the shadow at the
         * first trap that is not an IRQ at that address. */
        dosvm_vif_restore(v, true, DOSVM_IF_STI);
        f->tf.eip = next;
        d->shadow = true;
        d->shadow_cs = (uint16_t)f->tf.cs;
        d->shadow_eip = f->tf.eip;
        if_trace_drop(d);
        /* fx-raptorkbd: an IRQ already pending is recognized after the
         * next instruction (Intel SDM Vol. 2B, STI), not at the next exit.
         * In a tight _disable()/_enable() loop that next exit is the
         * following CLI, so without this step the IRQ waited for a
         * physical interrupt to land in the few instructions after the
         * shadow (Raptor's dialog loop, a6ac1e89). */
        shadow_step_plant(v, f);
        return;
    } else v->perf.pm_flags.sti++;
    f->tf.eip = next;
    if (op == 0xFA) {                   /* fx-raptorkbd: the client's own CLI: IF known clear here */
        d->if_traced = true;
        if_trace_mark(d, f);
    }
}
/* #GP(0): IOPL-sensitive instructions the monitor virtualizes. */
static int emulate(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi_seg cs;
    if (!dpmi_seg(v, (uint16_t)f->tf.cs, &cs)) return dpmi_exception(v, f, 13, 0);
    int direct;
    if (dosvm_io_fast(v, f, &cs, &direct)) return direct;
    bool op32 = cs.big, a32 = cs.big, rep = false;
    uint16_t seg = (uint16_t)f->tf.ds;
    unsigned len = 0;
    uint8_t op = 0;
    for (;;) {
        if (len >= 15 || !fetch(v, f, &cs, len, &op)) return dpmi_exception(v, f, 13, 0);
        len++;
        switch (op) {
        case 0x66: op32 = !cs.big; continue;
        case 0x67: a32 = !cs.big; continue;
        case 0xF2: case 0xF3: rep = true; continue;
        case 0x26: seg = (uint16_t)f->tf.es; continue;
        case 0x2E: seg = (uint16_t)f->tf.cs; continue;
        case 0x36: seg = (uint16_t)f->tf.user_ss; continue;
        case 0x3E: seg = (uint16_t)f->tf.ds; continue;
        case 0x64: seg = (uint16_t)f->tf.fs; continue;
        case 0x65: seg = (uint16_t)f->tf.gs; continue;
        default: break;
        }
        break;
    }
    uint32_t next = f->tf.eip + len, mask = cs.big ? 0xFFFFFFFFu : 0xFFFFu;
    unsigned w = op32 ? 4 : 2;
    switch (op) {
    case 0xFA: case 0xFB:
        pm_flags_insn(v, f, &cs, op, next & mask, true);
        return 0;
    case 0xF4: v->perf.cause = DOSVM_COST_PM_HLT; v->monitor.state = V86_HALTED; break;
    case 0xE4: case 0xE5: case 0xE6: case 0xE7: case 0xEC: case 0xED: case 0xEE: case 0xEF: {
        uint16_t port = (uint16_t)f->tf.edx;
        if (op < 0xE8) {
            uint8_t p;
            if (!fetch(v, f, &cs, len, &p)) return dpmi_exception(v, f, 13, 0);
            port = p;
            next++;
        }
        unsigned bytes = (op & 1) ? w : 1;
        bool write = op & 2;
        uint32_t value = f->tf.eax;
        int e = v86_io(&v->monitor, port, bytes, write, &value);
        if (e) return e < 0 ? e : -EFAULT;
        if (!write) {
            uint32_t m = bytes == 4 ? 0xFFFFFFFFu : (1u << (bytes * 8)) - 1;
            f->tf.eax = (f->tf.eax & ~m) | (value & m);
        }
        break;
    }
    case 0x6C: case 0x6D: case 0x6E: case 0x6F: {
        bool write = op & 2;
        unsigned bytes = (op & 1) ? w : 1;
        uint32_t count = a32 ? f->tf.ecx : (uint16_t)f->tf.ecx;
        if (rep && !count) break;
        uint32_t *index = write ? &f->tf.esi : &f->tf.edi;
        uint16_t sel = write ? seg : (uint16_t)f->tf.es;
        uint32_t off = a32 ? *index : (uint16_t)*index, lin, value = 0;
        if (!dpmi_ptr(v, sel, off, bytes, !write, &lin)) return dpmi_exception(v, f, 13, 0);
        if (write && dosvm_read(v, lin, &value, bytes)) return dpmi_exception(v, f, 13, 0);
        /* f3-46: INS resolves its destination before the port read (the
         * device effect); a contained backing failure stops the VM. */
        if (!write && dosvm_pool_prefault(v, lin, bytes, true)) return -EFAULT;
        int e = v86_io(&v->monitor, (uint16_t)f->tf.edx, bytes, write, &value);
        if (e) return e < 0 ? e : -EFAULT;
        if (!write && dosvm_write(v, lin, &value, bytes)) return dpmi_exception(v, f, 13, 0);
        off += (f->tf.eflags & 0x400) ? 0u - bytes : bytes;
        if (a32) *index = off; else dpmi_low(index, off);
        if (rep) {
            count--;
            if (a32) f->tf.ecx = count; else dpmi_low(&f->tf.ecx, count);
            if (count) next = f->tf.eip;  /* one element per trap, restartable */
        }
        break;
    }
    case 0x0F: {
        /* fx-acc27: MOV r32,CR0 / MOV CR0,r32 as in v86_emulate. PMODE/W's
         * protected-mode EXEC (INT 21h 4B00h) path reads CR0 at CPL 3. */
        uint8_t code[2];
        if (!fetch(v, f, &cs, len, &code[0]) || !fetch(v, f, &cs, len + 1, &code[1]))
            return dpmi_exception(v, f, 13, 0);
        if ((code[0] != 0x20 && code[0] != 0x22) || ((code[1] >> 3) & 7))
            return dpmi_exception(v, f, 13, 0);
        uint32_t *reg = v86_gpr(f, code[1]);
        if (code[0] == 0x20) *reg = V86_GUEST_CR0;
        else if (*reg != V86_GUEST_CR0) return dpmi_exception(v, f, 13, 0);
        next += 2;
        break;
    }
    default:
        return dpmi_exception(v, f, 13, 0);
    }
    f->tf.eip = next & mask;
    return 0;
}

static int debug_trap(struct dosvm *v, struct v86_frame *f, uint32_t dr6)
{
    struct dpmi *d = &v->dpmi;
    dpmi_watch_hits(v, dr6);
    if (dr6 & 15) {
        for (unsigned i = 0; i < DPMI_WATCH; i++)
            if ((dr6 & (1u << i)) && d->watch[i].used && d->watch[i].type == 0) f->tf.eflags |= DPMI_RF;
        if (is_default(d->exc[1], DPMI_PM_EXC + 1, 1)) return 0;  /* recorded for 0B02h */
    }
    return dpmi_exception(v, f, 1, 0);
}
int dpmi_io_repeat(struct dosvm *v, struct v86_frame *f)
{ return emulate(v, f); }

/* The PM STI shadow covers exactly the next instruction (Intel SDM vol. 2,
 * STI; vol. 3, 6.8.3). pm_trap keeps the shadow across a physical IRQ (or
 * an owned execute fault) at the shadowed CS:EIP, since the IRQ may have
 * landed before that instruction retired; any other trap ends it. A loop
 * that retires at the same address (STI; JMP $, the interrupt waits of
 * DOS/4GW clients) makes that address no evidence: Codex review
 * 2026-10-25, 200 timer exits with IRQ1 pending left shadow=1, vif=1,
 * IRR=2 and no delivery (dpmi_deliver refuses under the shadow). So an IRQ
 * exit at the shadowed address with a virtual IRQ deliverable single-steps
 * the shadowed instruction once with the monitor's own TF (shadow_step,
 * owned in this stack/depth/client like the f3-15 recovery step): the BS
 * trap after it is the retirement evidence, ends the shadow and lets that
 * exit deliver. The step is planted only for an instruction
 * return_step_safe admits (never across PUSHF, which would save the TF,
 * POPF/IRET, an SS load whose #DB inhibition spans the next instruction,
 * INT, a far transfer or a host stub) and only while no client TF, other
 * owned step or watchpoint is live; otherwise the shadow is kept as
 * before. A fault of the stepped instruction takes the TF back and ends
 * the shadow, as pm_trap always did for a non-IRQ trap. */
static bool shadow_step_context(const struct dpmi *d, const struct v86_frame *f)
{
    return (uint16_t)f->tf.cs == d->shadow_cs && (uint16_t)f->tf.user_ss == d->shadow_step_ss &&
           d->depth == d->shadow_step_depth && d->clients == d->shadow_step_client;
}
static bool shadow_trap(struct dosvm *v, struct v86_frame *f, uint32_t dr6, bool irq, bool execute_fault)
{
    struct dpmi *d = &v->dpmi;
    bool at = (uint16_t)f->tf.cs == d->shadow_cs && f->tf.eip == d->shadow_eip;
    if (d->shadow_step) {
        bool mine = shadow_step_context(d, f);
        bool bs = f->tf.vector == 1 && (dr6 & (1u << 14));
        if (mine && irq && at) return false;    /* the IRQ landed before the stepped instruction: TF stays */
        if (mine) f->tf.eflags &= ~V86_TF;      /* never clear a TF that is not this step's */
        d->shadow_step = false;
        d->shadow = false;                      /* retired (BS) or faulted: the shadow is over either way */
        /* B0-B3/BD/BT remain client events even when BS is monitor-owned. */
        return mine && bs && !(dr6 & (15u | (1u << 13) | (1u << 15)));
    }
    if (!d->shadow) return false;
    if (!((irq || execute_fault) && at)) { d->shadow = false; return false; }
    if (irq) shadow_step_plant(v, f);
    return false;
}

static int pm_trap(struct dosvm *v, struct v86_frame *f, uint32_t cr2, uint32_t dr6)
{
    struct dpmi *d = &v->dpmi;
    if (!d->active) return -EFAULT;
    if_trace_exit(d, f, dr6);           /* fx-raptorkbd: before any owned step is consumed */
    unsigned vector = f->tf.vector;
    bool irq = vector >= 0x20 && vector < 0x30;
    /* Clear a retired STI shadow before consuming an owned #DB: the
     * early step return below must not extend it through the epilogue.
     * An IRQ at the shadowed address may plant the shadow step; its BS
     * trap is consumed here (shadow_trap). */
    bool execute_fault = vector == 1 && (dr6 & return_debug_bit(d));
    if (shadow_trap(v, f, dr6, irq, execute_fault)) return 0;
    bool recovery_step = d->if_step;
    if (if_recovery_trap(v, f, dr6)) return 0;
    if (irq) return_unstep(v, f, false);
    if (return_debug_trap(v, f, &dr6)) return 0;
    if (d->return_steps && d->depth == d->return_depth && d->clients == d->return_client && !irq)
        dpmi_return_cancel(v);          /* fault/interrupt, never clear client TF */
    if (irq) return 0;                                      /* physical IRQ, handled */
    /* Before anything else: an instruction trapping right after the POPF
     * (a CLI, an INT, a host stub) sees the restored IF first. */
    if (!recovery_step && flags_restored(v, f, dr6) && vector == 1 && !(dr6 & (15u | (1u << 13) | (1u << 15)))) return 0;
    switch (vector) {
    case 0:
        if (dosvm_compat_rte200(v, f)) return 0;
        return dpmi_exception(v, f, 0, f->tf.err);
    case 13:
        if ((f->tf.err & 3) == 2) {
            v->perf.cause = DOSVM_COST_PM_INT;
            return software_int(v, f, (uint8_t)(f->tf.err >> 3));
        }
        if (f->tf.err) return dpmi_exception(v, f, 13, f->tf.err);
        if ((uint16_t)f->tf.cs == DPMI_HOST_CS) return dpmi_stub_trap(v, f, f->tf.eip);
        return emulate(v, f);
    case 1: return debug_trap(v, f, dr6);
    case 7: fpu_handle_nm(); return 0;
    case 0x80: return dpmi_pm_interrupt(v, f, 0x80);         /* INT 80h: guest vector, never a syscall */
    case 14:
        /* Host fault resolution first (contract: exceptions undergo host
         * resolution before the client's handler). f3-06: a ring-3 access
         * to the supervisor-only VGA window A0000h-BFFFFh (error code P=1,
         * U=1: protection violation from user mode; CR2 captured before
         * interrupts were enabled) is a trapped device cycle, emulated on
         * the VM's VGA model with the client's 16/32-bit decoding. DOOM's
         * mode 13h/Y frame writes reach the model this way. */
        if (cr2 >= 0xA0000 && cr2 < 0xC0000 && (f->tf.err & 5) == 5) {
            if (dosvm_vga_retry(v, cr2, dpmi_fault_linear(v, f), true)) return 0;
            return dosvm_vga_fault_pm(v, f);
        }
        return dpmi_exception(v, f, 14, f->tf.err);
    default:
        if (vector < 32) return dpmi_exception(v, f, vector, f->tf.err);
        return -EFAULT;
    }
}

/* fx-27 lean port exits (dosvm.c lean_io). True when a #GP(0) at this
 * boundary of a VM with a DPMI client carries no monitor obligation of its
 * own: no STI shadow or IF recovery, no return tracker or client
 * watchpoint, no CLI-seed demand (fx-16 dpmi_seed_wanted), not a host stub
 * or single-step (PM), and not the saved return point of an open
 * hardware-interrupt record (dpmi_irq_resync). An armed flags image
 * (fx-16: a PUSHF image patched with TF at its CLI) is no obligation at an
 * I/O exit: without TF in the frame it has not been loaded yet, so
 * flags_restored does nothing, return_boundary_seed returns before any
 * seed or count, the bursts refuse every SP/ESP write beside it
 * (t23-dosperf, cvx_cpu.lock_sp), and with no IRQ
 * pending if_recovery_prepare only ends recovery. For such a PM exit
 * dpmi_pm_trap's work around an emulated IN/OUT reduces to the bookkeeping
 * of dpmi_lean_retire; the caller still requires that no virtual IRQ is
 * pending before it skips dpmi_deliver. */
bool dpmi_lean_eligible(const struct dosvm *v, const struct v86_frame *f)
{
    const struct dpmi *d = &v->dpmi;
    if (!d->active || d->shadow || d->if_waiting || d->if_step || d->if_restore_step ||
        d->return_steps || d->return_step || d->return_replan || d->dr7 || dpmi_seed_wanted(v))
        return false;
    if (v->frame_pm && ((uint16_t)f->tf.cs == DPMI_HOST_CS || (f->tf.eflags & (V86_TF | (1u << 14)))))
        return false;
    return dpmi_lean_quiet(v, f);
}
/* dpmi_irq_resync's predicate: true when f is not the saved return point of
 * an open hardware-interrupt record (a native late return to observe). An
 * OUT inside a handler is lean; reaching the interrupted context is not. */
bool dpmi_lean_quiet(const struct dosvm *v, const struct v86_frame *f)
{
    const struct dpmi *d = &v->dpmi;
    for (unsigned n = d->depth; n; n--) {
        const struct dpmi_record *r = &d->rec[n - 1];
        if (!(r->flags & DPMI_RF_HWINT) || (!r->isr_measured && !r->isr_expired) || r->client != d->clients) continue;
        if (r->saved_pm == v->frame_pm && f->tf.cs == r->saved.tf.cs && f->tf.eip == r->saved.tf.eip &&
            f->tf.user_ss == r->saved.tf.user_ss && f->tf.user_esp == r->saved.tf.user_esp) return false;
    }
    return true;
}
/* Exactly the state dpmi_pm_trap and dpmi_deliver leave after such an
 * exit with no deliverable IRQ: return_boundary_seed's skipped-seed count,
 * the decode seed at the returned boundary (no stack snapshot while no
 * seed is wanted), and if_recovery_end through if_recovery_prepare. */
void dpmi_lean_retire(struct dosvm *v, const struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (v->frame_pm) armed_observe(v, f);
    if (v86_vif(&v->monitor) && !d->if_armed) d->cli.seeds_skipped++;
    d->decode_valid = true;
    d->decode_cs = (uint16_t)f->tf.cs;
    d->decode_eip = f->tf.eip;
    d->decode_stack_valid = false;
    struct dpmi_seg ds;
    d->decode_ds_valid = dpmi_seg(v, (uint16_t)f->tf.ds, &ds) && ds.present;
    if (d->decode_ds_valid) d->decode_ds_base = ds.base;
    d->if_waiting = d->if_step = d->if_restore_step = false;
    d->if_steps = 0;
    if_trace_drop(d);                   /* fx-raptorkbd: the client runs on unobserved */
}

/* The decode seed at the boundary a PM trap returns to (valid: e == 0 in
 * PM): its CS:EIP, the root stack snapshot while a CLI proof may need it,
 * and the DS base. reacquired counts a checkpoint or replanned return. */
static void decode_boundary(struct dosvm *v, struct v86_frame *f, bool valid, bool reacquired)
{
    v->dpmi.decode_valid = valid;
    if (valid && reacquired) v->perf.return_reacquired++;
    v->dpmi.decode_cs = (uint16_t)f->tf.cs;
    v->dpmi.decode_eip = f->tf.eip;
    struct dpmi_seg ss, code, ds;
    uint32_t lin;
    v->dpmi.decode_stack_valid = valid && dpmi_seed_wanted(v) &&
        dpmi_seg(v, (uint16_t)f->tf.cs, &code) && dpmi_seg(v, (uint16_t)f->tf.user_ss, &ss) &&
        code.big == ss.big && dpmi_ptr(v, (uint16_t)f->tf.user_ss,
            ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp, sizeof(v->dpmi.decode_stack), false, &lin) &&
        !dosvm_read(v, lin, v->dpmi.decode_stack, sizeof(v->dpmi.decode_stack));
    if (v->dpmi.decode_stack_valid) v->dpmi.decode_stack_linear = lin;
    v->dpmi.decode_ds_valid = valid && dpmi_seg(v, (uint16_t)f->tf.ds, &ds) && ds.present;
    if (v->dpmi.decode_ds_valid) v->dpmi.decode_ds_base = ds.base;
}
int dpmi_pm_trap(struct dosvm *v, struct v86_frame *f, uint32_t cr2, uint32_t dr6)
{
    /* A physical IRQ can land between PUSHF, POP and CLI without changing
     * the guest context. Keep the older boundary only with a forward proof;
     * otherwise the IRQ PC becomes the new seed as before. */
    struct dpmi_seg cs;
    bool irq = f->tf.vector >= 0x20 && f->tf.vector < 0x30;
    /* fx-16: the boundary proof (a forward decode of up to 4096 bytes on
     * every physical IRQ in PM, i.e. most of the T23's 61 us timer exits)
     * only preserves a seed for a CLI proof; skip it while none is wanted. */
    bool seeding = dpmi_seed_wanted(v);
    if (irq) { if (seeding) v->dpmi.cli.irq_proofs++; else v->dpmi.cli.irq_proofs_skipped++; }
    bool keep = irq && seeding && dpmi_seg(v, (uint16_t)f->tf.cs, &cs) &&
                flags_preceding(v, f, &cs, 0, 0, true);
    /* The host IRQ-return stub restores an unchanged interrupted context,
     * including its forward-decode seed. Do not replace it with the CLI PC. */
    bool irq_return = f->tf.vector == 13 && !f->tf.err && (uint16_t)f->tf.cs == DPMI_HOST_CS &&
        f->tf.eip == DPMI_PM_IRQRET && v->dpmi.depth &&
        v->dpmi.rec[v->dpmi.depth - 1].kind == DPMI_REC_PMINT;
    dr6 = dpmi_debug_status(v, dr6);
    bool checkpoint = f->tf.vector == 1 && ((dr6 & return_debug_bit(&v->dpmi)) ||
        (v->dpmi.return_step && (dr6 & (1u << 14))));
    if (irq && v->dpmi.return_steps && v->dpmi.depth == v->dpmi.return_depth &&
        v->dpmi.clients == v->dpmi.return_client) {
        v->dpmi.return_irqs++;
        v->dpmi.return_replan = true;
    }
    int e = pm_trap(v, f, cr2, dr6);
    if (!e && v->frame_pm && f->tf.vector == 13 && !f->tf.err &&
        (v->perf.cause == DOSVM_COST_VGA_IO || (v->perf.cause == DOSVM_COST_PIT_PIC &&
         v->perf.io_port >= 0x40 && v->perf.io_port <= 0x43)))
        e = dosvm_port_bursts(v, f);
    bool replanning = !e && v->frame_pm && v->dpmi.return_replan &&
        v->dpmi.depth == v->dpmi.return_depth && v->dpmi.clients == v->dpmi.return_client;
    /* Preserve a flags save already reached before the IRQ; otherwise the
     * resumed CPU boundary supplies a fresh stack snapshot for its proof. */
    bool keep_resumed = replanning && seeding && dpmi_seg(v, (uint16_t)f->tf.cs, &cs) &&
        flags_preceding(v, f, &cs, 0, 0, true);
    /* The returned PC (including handler entry and emulated fall-through) is
     * a known instruction boundary. Never seed from a backwards guess. */
    if (!e && v->frame_pm) armed_observe(v, f);
    if (!e && v->frame_pm && !checkpoint) return_boundary_seed(v, f);
    /* Every checkpoint is an observed boundary: retain its independent
     * proof even while another prediction is in flight. */
    if ((!keep && !irq_return) || e || !v->frame_pm || checkpoint || (replanning && !keep_resumed))
        decode_boundary(v, f, !e && v->frame_pm, checkpoint || (replanning && !keep_resumed));
    return e;
}
/* t23-dosperf: a PM CLI or STI retired on the lean path (dosvm.c lean_io).
 * The instruction is emulate's (pm_flags_insn), followed by exactly the
 * boundary work dpmi_pm_trap does after such an emulated #GP(0): no IRQ
 * vector, no checkpoint, no return replanning (dpmi_lean_eligible held
 * before the instruction). True when the exit may return at once; false
 * when the CLI's proofs restarted the seed demand or return tracking (a
 * CLI that missed): the caller then runs the ordinary tail, as after a
 * lean port exit with work left. T23 trial c42f556e: Warcraft II's PM
 * CLI/STI exits cost 20.0 us each (bank n=4, 50,715 per 5 s) on the
 * ordinary path, against 6.0-7.4 us for lean port exits (DOOM, bank n=4). */
static bool lean_flags_boundary(struct dosvm *v, struct v86_frame *f)
{
    armed_observe(v, f);
    return_boundary_seed(v, f);
    decode_boundary(v, f, true, false);
    struct dpmi *d = &v->dpmi;
    if (dpmi_seed_wanted(v) || d->return_steps || d->return_step || d->return_replan) return false;
    /* if_recovery_prepare with no IRQ pending (lean_after checks it):
     * if_recovery_end, with no owned step (dpmi_lean_eligible). */
    d->if_waiting = d->if_step = d->if_restore_step = false;
    d->if_steps = 0;
    return true;
}
bool dpmi_lean_flags(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs, uint8_t op)
{
    pm_flags_insn(v, f, cs, op, (f->tf.eip + 1) & (cs->big ? UINT32_MAX : 0xFFFFu), true);
    return lean_flags_boundary(v, f);
}

/* Trap entry is IRQ-off: it must never decode a flags-saving region or
 * fault a guest stack/code page in. The caller proved a CLI cannot own a
 * flags image (the resident preceding byte is neither PUSHF nor POP r),
 * or IF was already clear. It also checked that no virtual IRQ is pending,
 * so STI cannot plant a step through return_step_safe's guest reads. */
void dpmi_entry_flags(struct dosvm *v, struct v86_frame *f, const struct dpmi_seg *cs, uint8_t op)
{
    pm_flags_insn(v, f, cs, op, (f->tf.eip + 1) & (cs->big ? UINT32_MAX : 0xFFFFu), false);
    /* Unlike an I/O exit, a fresh CLI is proof that IF is clear at this
     * boundary. Preserve if_traced so recovery cannot force IF on inside
     * a genuine plain-CLI critical region. No seed/page read is possible:
     * entry required no seed demand, and this instruction cannot arm one. */
    (void)lean_flags_boundary(v, f);
}

/* Asynchronous conventional-memory ESR. Use the same suspended continuation
 * and host real stack as interrupt reflection, but a far-return frame.
 * Unlike an IRQ this does not acknowledge or measure a virtual PIC source. */
int dpmi_to_real_call(struct dosvm *v, struct v86_frame *f, uint16_t cs, uint16_t ip,
                      uint16_t return_ip)
{
    struct dpmi *d = &v->dpmi;
    if (!v->frame_pm || !d->active || !dosvm_range(v, ((uint32_t)cs << 4) + ip, 1, false)) return -EFAULT;
    if (d->depth >= DPMI_DEPTH || d->rstack_top < DPMI_RSTACK_LEVEL) return -ENOSPC;
    /* Do not preserve the host's temporary single-step flag as client state. */
    if (return_unstep(v, f, false)) d->return_replan = true;
    unsigned depth = d->depth;
    struct dpmi_record *r;
    int e = dpmi_push_record(v, f, DPMI_REC_REFLECT, &r);
    if (e) return e;
    r->flags = DPMI_RF_HWINT; /* full register/selector/decode restoration */
    uint16_t ss, sp;
    if ((e = dpmi_rm_stack(v, &ss, &sp))) { dpmi_unwind(v, depth); return e; }
    uint16_t ret[2] = {return_ip, 0xf000};
    if (dosvm_write(v, ((uint32_t)ss << 4) + sp - 4, ret, sizeof(ret))) {
        dpmi_unwind(v, depth); return -EFAULT;
    }
    struct v86_frame n = {0};
    dpmi_gprs(&n, f);
    n.tf.user_ss = ss; n.tf.user_esp = sp - 4;
    n.tf.cs = cs; n.tf.eip = ip;
    n.tf.eflags = (f->tf.eflags & 0x08d5u) | V86_VM | V86_IF | 2u;
    dpmi_set_pm(v, false); v86_set_vif(&v->monitor, false); *f = n;
    return 0;
}

/* Virtual IRQ delivery while a client exists. Hooked vectors reach the
 * protected-mode handler; others keep the default real-mode reflection.
 * Guest IRQ vectors use the PM interrupt table, never the exception table. */
int dpmi_deliver(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    DPMI_DELIVER_PROBE(0);
    dpmi_irq_resync(v, f);
    DPMI_DELIVER_PROBE(1);
    dosvm_irq_release(v);
    DPMI_DELIVER_PROBE(2);
    return_resume(v, f);
    DPMI_DELIVER_PROBE(3);
    if (v->frame_pm) armed_observe(v, f);
    DPMI_DELIVER_PROBE(4);
    if_recovery_prepare(v, f);
    DPMI_DELIVER_PROBE(5);
    if (!v86_vif(&v->monitor) || v->monitor.shadow || d->shadow) return 0;
    dpmi_flags_boundary(v, f);      /* fx-tfleak: before the frame is saved, also after a forced restore */
    DPMI_DELIVER_PROBE(6);
    uint32_t flags = irq_save();
    dosvm_pic_cascade(&v->monitor);
    int irq = dosvm_pic_pending(&v->monitor);
    DPMI_DELIVER_PROBE(7);
    if (irq < 0) { irq_restore(flags); return 0; }
    uint8_t vector = (uint8_t)(v->monitor.pic[irq >> 3].base + (irq & 7));
    struct dpmi_vec h = d->vec[vector];
    bool hooked = !is_default(h, DPMI_PM_INT, 256);
    struct v86_frame from;
    if (!irq && (g_boot.flags & CBI_F_VERBOSE)) from = *f;
    if (!hooked && !v->frame_pm) {
        int e = dosvm_rm_irq_deliver(v, f);
        irq_restore(flags);
        if (!irq && !e && (g_boot.flags & CBI_F_VERBOSE))
            dosvm_trace(v, DOSVM_TRACE_IRQ0, &from, vector, f->tf.cs & 0xFFFF, f->tf.eip);
        return e;
    }
    if (d->depth >= DPMI_DEPTH || (!hooked && d->rstack_top < DPMI_RSTACK_LEVEL)) {
        irq_restore(flags);
        return -ENOSPC;                 /* nesting exhausted: this VM only */
    }
    if (return_unstep(v, f, false)) d->return_replan = true;
    DPMI_DELIVER_PROBE(8);
    /* Construct the complete frame before INTA. Keep arbitration and
     * commit in one bounded IRQ-disabled transaction: a rejected handler
     * or stack must leave the request pending, with no orphan ISR bit or
     * claimed delivery. Neither constructor sleeps or prints. */
    int e;
    if (!hooked) e = dpmi_to_real_int(v, f, DPMI_REC_REFLECT, (uint8_t)(h.off - DPMI_PM_INT), DPMI_RF_HWINT);
    else e = dpmi_enter_pm_handler(v, f, vector, DPMI_RF_HWINT);
    DPMI_DELIVER_PROBE(9);
    if (!e) {
        struct dpmi_record *r = &d->rec[d->depth - 1];
        dosvm_isr_begin(v, r, (unsigned)irq);
        dosvm_pic_ack(&v->monitor);
        v->monitor.stats.reflected_irqs++;
        v->monitor.stats.delivered[irq & 15]++;
        v->monitor.stats.last_vector = vector;
        v->monitor.state = V86_RUNNING;
        if (hooked) d->stats.irqs_pm++;
        v->trace.injected_cs = (uint16_t)f->tf.cs;
        v->trace.injected_eip = f->tf.eip;
    }
    irq_restore(flags);
    DPMI_DELIVER_PROBE(10);
    if (e && hooked && !dpmi_handler_live(v, h))
        dpmi_trace_irq_target(v, f, "pm_irq_invalid", vector, h);
    if (!irq && !e && (g_boot.flags & CBI_F_VERBOSE))
        dosvm_trace(v, DOSVM_TRACE_IRQ0, &from, vector, f->tf.cs & 0xFFFF, f->tf.eip);
    return e;
}
